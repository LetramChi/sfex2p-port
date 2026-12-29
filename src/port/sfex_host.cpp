/* sfex2p-port: ventana, opciones, controles, sonido de salida y arranque del .exe.
 *
 * Es main.cpp de psxrecomp (d5cab160, con cambios; PolyForm Noncommercial,
 * ver psxrecomp/LICENSE) sin lo que este juego no usa: de 25.654 lineas quedaron
 * unas 4.000. */

#include "../menu/menu_data.h"
#include "sfex_audio.h"
#include "sfex_clock.h"
#include "sfex_console.h"
#include "sfex_controllers.h"
#include "sfex_crash.h"
#include "sfex_data.h"
#include "sfex_draw.h"
#include "sfex_exact.h"
#include "sfex_execution.h"
#include "sfex_game.h"
#include "sfex_hash.h"
#include "sfex_hotkeys.h"
#include "sfex_icon.h"
#include "sfex_image.h"
#include "sfex_kernel.h"
#include "sfex_keybinds.h"
#include "sfex_log.h"
#include "sfex_card.h"
#include "sfex_rollback.h"
#include "../net/sfex_net.h"
#include "sfex_options.h"
#include "sfex_osd.h"
#include "sfex_overlay.h"
#include "sfex_path.h"
#include "sfex_record.h"
#include "sfex_replay.h"
#include "sfex_saves.h"
#include "sfex_sdl.h"
#include "sfex_settings.h"
#include "sfex_setup.h"
#include "sfex_state.h"
#include "sfex_training.h"
#include "sfex_wide.h"
#include "sfex_window.h"
#define STBI_NO_STDIO                   /* lo implementa sfex_icon.cpp */
#include "../third_party/stb/stb_image.h"

#include <SDL3/SDL_main.h>              /* solo aqui: trae WinMain */

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <mutex>
#include <thread>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <exception>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <iomanip>
#include <string>
#include <unordered_map>
#include <vector>

enum { PSX_MAX_PLAYERS = 2 };
static bool s_replay_terminal_boundary;

/* Adelantar: cuantas veces mas rapido, de 1.0 a 5.0. */
static inline double psx_fast_forward_preference(double value) {
    if (!std::isfinite(value)) return 4.0;
    if (value < 1.0) value = 1.0;
    if (value > 5.0) value = 5.0;
    return floor(value * 10.0 + 0.5) / 10.0;
}

/* Atajos en el control: un boton, un eje (100 y mas) o varios botones juntos (1000 + mascara). */
#define PSX_HOTKEY_PAD_COMBO_BASE 1000
typedef int (*PsxHotkeyButtonDown)(void *ctx, int sdl_button);
typedef int (*PsxHotkeyAxisValue)(void *ctx, int sdl_axis);
static inline int psx_hotkey_pad_single_button(int binding) {
    if (binding < PSX_HOTKEY_PAD_COMBO_BASE) return -1;
    const uint32_t mask = (uint32_t)(binding - PSX_HOTKEY_PAD_COMBO_BASE);
    if (!mask || (mask & (mask - 1u))) return -1;
    int code = 0;
    while (!(mask & (1u << code))) code++;
    return code;
}
static inline int psx_hotkey_pad_down(int binding, int direct_allowed, int back,
                                      PsxHotkeyButtonDown button_down,
                                      PsxHotkeyAxisValue axis_value, void *ctx) {
    if (binding <= 0) return 0;
    if (binding >= PSX_HOTKEY_PAD_COMBO_BASE) {
        const uint32_t mask = (uint32_t)(binding - PSX_HOTKEY_PAD_COMBO_BASE);
        if (!mask) return 0;
        if (psx_hotkey_pad_single_button(binding) >= 0 && !direct_allowed &&
            !button_down(ctx, back))
            return 0;
        for (int code = 0; code < 32; ++code)
            if ((mask & (1u << code)) && !button_down(ctx, code)) return 0;
        return 1;
    }
    if (!button_down(ctx, back)) return 0;
    if (binding < 100) return button_down(ctx, binding - 1);
    {
        const int axis = (binding - 100) / 2;
        const int v = axis_value ? axis_value(ctx, axis) : 0;
        return ((binding - 100) & 1) ? (v > 16000) : (v < -16000);
    }
}

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commdlg.h>
#endif

extern "C" {
    extern uint64_t psx_cycle_count;
    extern uint64_t s_frame_count;
    extern uint32_t g_overlay_region_floor;
    extern uint32_t g_text_image_lo;
    /* memory.c */
    extern uint32_t i_stat, i_mask;
    /* sfex_kernel_dispatch.c */
    extern int      g_psx_dispatch_depth;
}

/* memory.c */
extern "C" void     memory_init(const char* bios_path);
/* interrupts.c */
extern "C" void     psx_irq_set_cause_ptr(uint32_t *p);
extern "C" void     psx_set_midframe_audio_pump(void (*fn)(void));
extern "C" void     dirty_ram_register_text_image(uint32_t phys_lo,
                                                  const uint8_t *bytes,
                                                  uint32_t len);

extern "C" uint32_t dirty_ram_text_note_source_image(
    const uint8_t *loaded, uint32_t phys_lo, uint32_t len,
    const uint32_t *source_crc32, uint32_t source_count,
    uint32_t source_phys_lo, uint32_t source_len, uint32_t *first_phys);
/* Generated dispatcher, or game_dispatch_compat.c when it has no table. */
extern "C" const uint32_t *psx_game_source_page_crc32(uint32_t *count,
                                                      uint32_t *phys_lo,
                                                      uint32_t *len);

/* Tell the guard which pages of the executable the console loads differ from
 * the executable the static code was generated from (text_source_guard.h).
 * A disc of a set that carries the program with a per-disc code byte is the
 * case: its differing page must run from RAM, not from the other disc's
 * compiled function. `loaded` is not kept. */
static void note_text_source_image(const uint8_t *loaded, uint32_t phys_lo,
                                   uint32_t len, const char *what) {
    uint32_t count = 0, source_lo = 0, source_len = 0, first = 0;
    const uint32_t *crcs = psx_game_source_page_crc32(&count, &source_lo, &source_len);
    if (!crcs || count == 0) return;
    const uint32_t pages = dirty_ram_text_note_source_image(
        loaded, phys_lo, len, crcs, count, source_lo, source_len, &first);
    if (pages)
        std::fprintf(stdout,
            "sfex: text image guard: %u page(s) of the %s differ from the "
            "executable this build was generated from (first 0x%08X); code on "
            "those pages runs from RAM\n",
            pages, what, first | 0x80000000u);
}

enum : uint32_t { kExeBase = 0x80130000u, kExeSize = 0x000B5000u, kExeEntry = 0x801CA7D8u };

/* The game's program as it is on the disc: where it was translated from. The code in
 * memory is compared with it, so it is only used while it is still the same.
 * memory.c keeps the buffer. */
static void arm_text_image_guard(const std::string &disc_path) {
    static const char kProgram[] = "SLUS_011.05";
    SfexImage disc;
    SfexImage::File file;
    std::vector<uint8_t> data;
    if (disc.open(disc_path).empty() && disc.find(kProgram, file) && file.bytes > 2048u) {
        data.resize(file.bytes);
        if (!disc.read(file, data.data())) data.clear();
    }
    if (data.size() <= 2048u) {
        std::fprintf(stdout, "sfex: WARNING: %s could not be read from the disc\n", kProgram);
        return;
    }
    const uint32_t len = (uint32_t)data.size() - 2048u;     /* after its header */
    uint8_t *program = (uint8_t *)std::malloc(len);
    if (!program) return;
    std::memcpy(program, data.data() + 2048, len);
    dirty_ram_register_text_image(kExeBase & 0x1FFFFFFFu, program, len);
    note_text_source_image(program, kExeBase & 0x1FFFFFFFu, len, "game's program on the disc");
}

/* dma.c */
extern "C" void dma_init(void);

extern "C" void mdec_init(void);
extern "C" CPUState* debug_cpu_ptr;

/* timers.c */
extern "C" void timers_init(void);

/* interrupts.c */
extern "C" void interrupts_init(void);

extern "C" uint32_t psx_read_word(uint32_t addr);
extern "C" void     psx_write_word(uint32_t addr, uint32_t val);
extern "C" uint16_t psx_read_half(uint32_t addr);
extern "C" void     psx_write_half(uint32_t addr, uint16_t val);
extern "C" uint8_t  psx_read_byte(uint32_t addr);
extern "C" void     psx_write_byte(uint32_t addr, uint8_t val);

/* ---- SDL state ---- */
extern "C" {
SDL_Window* sdl_window = nullptr;
}
static PsxWindowFullscreen s_window_fullscreen;
static SDL_Renderer* sdl_renderer;
static SDL_Texture*  sdl_texture;
struct PlayerInput {
    int   kind = 0;            /* 0 nada, 1 teclado, 2 control */
    char  guid[40] = {0};      /* SDL joystick GUID string when kind==controller */
    int   deadzone = 3277;  /* raw SDL axis units, ~10% default */
    SDL_GameController* handle = nullptr;
    SDL_JoystickID      instance = -1;
    SDL_JoystickID      preferred_instance = -1; /* elegido en el menu */
    bool    rumbling = false;
    bool    rumble_warned = false;
    /* Keyboard seat temporarily driving an adopted pad (kind 1 -> 2);
     * reverts to keyboard when that pad goes away. Never persisted. */
    bool    adopted_pad = false;
};
static PlayerInput g_players[PSX_MAX_PLAYERS];

static int g_offline_pad_count = 2;
static uint32_t*     sdl_pixel_buf = nullptr;
static size_t        sdl_pixel_buf_capacity = 0;
static int           sdl_texture_width = 0;
static int           sdl_texture_height = 0;

static bool     s_disabled_frame_presented = false;
static bool     s_force_present_after_load = false;
static int s_sw_hold_valid = 0;
static SDL_Rect s_sw_hold_src;
static SDL_Rect s_sw_hold_dst;

static Uint64   s_fps_last_time = 0;
static uint64_t s_fps_last_frame = 0;
static std::string s_fps_base_title;
static bool     s_fps_on = false;
static uint64_t s_next_frame = 0;   /* sfex_pace */

static void present_session_reset(void) {
    s_disabled_frame_presented = false;
    s_force_present_after_load = false;
    s_sw_hold_valid = 0;
    s_fps_last_time = 0;
    s_fps_last_frame = 0;
    /* sfex2p-port: devolver el titulo sin la lectura de FPS antes de olvidarlo;
     * si no, el siguiente lo toma ya decorado y queda "[Game ...] [Game ...]". */
    if (sdl_window && !s_fps_base_title.empty())
        SDL_SetWindowTitle(sdl_window, s_fps_base_title.c_str());
    s_fps_base_title.clear();
    s_next_frame = 0;
}

static void fps_telemetry_toggle(void) {
    const bool enabled = s_fps_on = !s_fps_on;
    s_fps_last_time = 0;
    s_fps_last_frame = 0;
    if (!enabled && sdl_window && !s_fps_base_title.empty())
        SDL_SetWindowTitle(sdl_window, s_fps_base_title.c_str());
    if (!enabled)
        host_osd_set_status(NULL);
    s_fps_base_title.clear();
    host_osd_push(enabled ? "FPS readout on" : "FPS readout off", 1500);
}

/* Si la ventana pierde el foco con una tecla apretada (Alt+Tab), SDL la sigue dando por apretada:
 * las que se mantienen solo valen con la ventana al frente. */
static bool host_hotkey_input_focused(void) {
    if (!sdl_window) return true;
    return (SDL_GetWindowFlags(sdl_window) & SDL_WINDOW_INPUT_FOCUS) != 0;
}

static double g_fast_forward_preference = 4.0;
static bool g_fast_forward_toggle_mode = false;

/* Called from savestate_poll after a successful restore (before scheduler
 * longjmp). Clears present latches and forces the next vblank to show the
 * restored VRAM — including a blank if display was disabled in the snapshot. */
static void savestate_input_guard_arm(void);
extern "C" void psx_frontend_on_savestate_notify(int is_load, int slot, int ok) {
    char buf[64];
    const int disp = slot + 1;
    if (!is_load && ok)
        psx_savestate_menu_note_slots_changed();
    if (is_load && ok)
        savestate_input_guard_arm();
    if (slot == SAVESTATE_QUICK_SLOT) {
        snprintf(buf, sizeof(buf), "%s", is_load
                 ? (ok ? "Quick loaded" : "Quick load failed")
                 : (ok ? "Quick saved" : "Quick save failed"));
    } else if (is_load) {
        if (ok)
            snprintf(buf, sizeof(buf), "Loaded slot %d", disp);
        else
            snprintf(buf, sizeof(buf), "Load failed slot %d", disp);
    } else {
        if (ok)
            snprintf(buf, sizeof(buf), "Saved slot %d", disp);
        else
            snprintf(buf, sizeof(buf), "Save failed slot %d", disp);
    }
    host_osd_push(buf, 2000);
}

extern "C" void psx_frontend_on_savestate_refused(int is_load, int slot,
                                                  const char *reason) {
    (void)is_load; (void)slot;
    host_osd_push(reason, 3000);
}

extern "C" void psx_frontend_on_savestate_loaded(void) {
    s_replay_terminal_boundary = false;
    replay_session_on_state_restore();
    sfex_options_state_loaded();

    s_disabled_frame_presented = false;
    s_force_present_after_load = true;
    /* Re-anchor wall pacing + FPS baseline: admit may have blocked for seconds
     * in the load barrier with next_deadline in the past. */
    s_next_frame = 0;
    s_fps_last_time = 0;
    s_fps_last_frame = 0;
    /* Re-anchor guest-cycle→sample budgeting (pump clears queued PCM too). */
    sfex_audio_restart();
    gl_renderer_restage_vram_after_savestate();
    /* GL present-dirty early-out can skip SwapWindow when the restored frame
     * matches the last swap (typical on 2nd+ load of the same slot). Invalidate
     * tiles + force several swaps so the window actually updates. Safe no-op
     * when the GL pipeline was never brought up. */
    gl_renderer_invalidate_present();
}

static int           g_video_scale = 1;     /* internal-resolution SSAA factor */
static bool          g_video_aa    = true;
static int           g_video_post_aa = 0;   /* [video] antialiasing_mode / PSX_AA_MODE (GL_POST_AA_*) */
static float         g_video_bloom = 0.0f;
static int match_display_px_h(SDL_Window *window) { return psx_sdl_display_pixel_height(window); }
static bool          g_video_scanlines = false;
static float         g_video_scanline_strength = 0.5f;

extern "C" void psx_video_set_scanlines(int on, float strength) {
    g_video_scanlines = on ? true : false;
    if (strength >= 0.f && strength <= 1.f) g_video_scanline_strength = strength;
    gl_renderer_set_scanlines(g_video_scanlines ? 1 : 0,
                              g_video_scanline_strength);
}

static int           g_video_texfilter = PSX_TEXTURE_FILTER_NEAREST;
/* Sub-pixel vertex precision + perspective-correct UVs (PGXP-style). Visual
 * only: the PS1-visible GTE SXY FIFO stays integer, so guest-side culling and
 * SXY readback are untouched. Default off = the faithful floor. */
static int           g_video_geometry_correction   = 0;
static int           g_video_perspective_texturing = 0;
static int           g_video_texture_lod = 0, g_video_aniso = 1;
static int           g_video_dithering = 1;   /* [video] dithering / PSX_DITHERING */
static int           g_video_renderer = 1;

/* Resolucion interna elegida (internal_resolution.h). Auto es la de la pantalla. */
static int           g_video_internal_res = PSX_IR_SCALE(4);

static int           g_video_requested_scale = 1;
static bool          g_video_scale_applies = true;
static bool          g_video_hidpi_window = false;

static int video_scale_ceiling(void) {
    return g_video_renderer == 1 ? SFEX_GL_MAX_SCALE : SFEX_SOFT_MAX_SCALE;
}

static int effective_internal_resolution(void) {
    return psx_ir_ceiling(g_video_internal_res);
}

/* Resolve the Internal resolution preset into g_video_scale. display_px_h is
 * the monitor's pixel height for Match display (0 = not known yet: 1x until
 * the window exists). No-op while unset. */
static void apply_internal_resolution(int display_px_h) {
    const int preset = effective_internal_resolution();
    if (preset == PSX_IR_UNSET) return;
    g_video_scale = psx_resolve_internal_scale_ss_cap(preset, PSX_IR_DEFAULT_REF_LINES, display_px_h, video_scale_ceiling(), 1000, 0);
}

static std::string   g_bezel_path;      /* mod-owned OpenGL margin artwork */
/* sfex2p-port: margin artwork a title draws itself, handed over as pixels (no
 * file): ready from the very first frame, before the saves folder exists. */
static std::vector<unsigned char> g_bezel_pixels;
static int           g_bezel_pixels_w = 0, g_bezel_pixels_h = 0;
static int           g_mod_window_aspect_num = 0, g_mod_window_aspect_den = 0;
static int           g_fullscreen     = 0;  /* tri-state: 0 windowed, 1 borderless (desktop)
                                              * fullscreen, 2 exclusive fullscreen */
static int           g_video_screen   = 0;  /* 0=raw,1=crt,2=composite,3=trinitron (session) */
static int           g_video_win_w    = 0;    /* 0 = fit the display; see clamp_window_aspect */

static int           g_hotkey_pad_save_state_menu = 2040;/* select + r1 */
static int           g_hotkey_pad_fast_forward = 1528;   /* select + l1 (hold) */
static int           g_hotkey_pad_fast_forward_toggle = 0; /* unbound: latch fast-forward */
static uint32_t      g_savestate_input_guard_min_until = 0;
static uint32_t      g_savestate_input_guard_max_until = 0;
static int           g_headless       = 0;   static SDL_Window*   s_headless_gl_window = nullptr; /* separate from the host input/present window */

static int           g_low_latency_input = 1;
static int           g_video_vsync        = 1;
static double        g_host_refresh_hz = 0.0;
static double        g_host_refresh_max_hz = 0.0;   /* panel maximum (VRR) */
static constexpr double PSX_FRAME_PERIOD_MS = 1000.0 / 59.94;
static double        g_frame_period_ms = PSX_FRAME_PERIOD_MS;
static int           g_host_refresh_display_idx = -2;
static uint64_t      g_host_refresh_last_probe_ms = 0;

static int present_vsync_owns_cadence(void);
static int present_effective_swap_interval(void);
static int present_should_wall_pace(void);
static void apply_present_cadence(void);
static void refresh_host_display_cadence(int force_log, int force_probe);

static int           g_video_aspect_num = 4;
static int           g_video_aspect_den = 3;
static bool ensure_sdl_pixel_buf_capacity(size_t pixels) {
    if (pixels <= sdl_pixel_buf_capacity) return true;
    void* next = std::realloc(sdl_pixel_buf, pixels * sizeof(uint32_t));
    if (!next) {
        std::fprintf(stderr, "sfex: failed to allocate %zu present pixels\n", pixels);
        return false;
    }
    sdl_pixel_buf = (uint32_t*)next;
    sdl_pixel_buf_capacity = pixels;
    return true;
}

static void reset_mod_owned_presentation(void) {
    psx_keybinds_clear_session_players();
    sfex_draw->set_filter(g_video_texfilter);
    g_bezel_path.clear();
    g_bezel_pixels.clear();
    g_bezel_pixels_w = g_bezel_pixels_h = 0;
    g_mod_window_aspect_num = g_mod_window_aspect_den = 0;
    gl_renderer_set_present_shift_y(0);
    gpu_set_reveal_top_rows(0, 0, 0, 0);
    gpu_set_whole_page_rects(0);
    gl_renderer_set_picture_aspect(0, 0);
    gl_renderer_set_osd_in_game(0);
    gl_renderer_set_osd_in_band(0);
}

extern "C" int psx_mod_set_present_shift_y(int rows) {
    if (rows < 0 || rows > 64) {
        std::fprintf(stderr, "sfex: mod rejected present shift %d\n", rows);
        return 0;
    }
    gl_renderer_set_present_shift_y(rows);
    return 1;
}

extern "C" int psx_mod_set_reveal_top_rows(int top_a, int top_b, int height, int rows) {
    if (rows < 0 || rows > 64 || height < 0 || height > 512 ||
        (rows && (top_a < rows || top_b < rows))) {
        std::fprintf(stderr, "sfex: mod rejected reveal top rows %d\n", rows);
        return 0;
    }
    gpu_set_reveal_top_rows(top_a, top_b, height, rows);
    return 1;
}

extern "C" int psx_mod_set_picture_aspect(int num, int den) {
    if (num < 0 || den < 0 || (num == 0) != (den == 0) || num > 10000 || den > 10000 ||
        (den && (num < den || num > den * 3))) {
        std::fprintf(stderr, "sfex: mod rejected picture aspect %d:%d\n", num, den);
        return 0;
    }
    gl_renderer_set_picture_aspect(num, den);
    return 1;
}

extern "C" int psx_mod_set_whole_page_rects(int on) {
    gpu_set_whole_page_rects(on);
    return 1;
}

extern "C" int psx_mod_set_osd_in_band(int on) {
    gl_renderer_set_osd_in_band(on);
    return 1;
}

extern "C" int psx_mod_set_osd_in_game(int on) {
    gl_renderer_set_osd_in_game(on);
    return 1;
}

extern "C" int psx_mod_set_window_aspect(int num, int den) {
    if (num <= 0 || den <= 0 || num * 3 < den * 4 || num > den * 4) {
        std::fprintf(stderr, "sfex: mod rejected window aspect %d:%d\n", num, den);
        return 0;
    }
    g_mod_window_aspect_num = num;
    g_mod_window_aspect_den = den;
    return 1;
}

extern "C" int psx_mod_set_bezel_artwork(const char* path) {
    if (!path || !path[0]) {
        std::fprintf(stderr, "sfex: mod rejected empty bezel artwork path\n");
        return 0;
    }
    g_bezel_path = path;
    g_bezel_pixels.clear();
    g_bezel_pixels_w = g_bezel_pixels_h = 0;
    g_video_renderer = 1;
    std::fprintf(stdout, "sfex: mod selected bezel artwork %s\n",
                 g_bezel_path.c_str());
    return 1;
}

/* sfex2p-port: the same as psx_mod_set_bezel_artwork, from RGBA pixels the
 * title drew (copied). */
extern "C" int psx_mod_set_bezel_pixels(const void* rgba, int w, int h) {
    if (!rgba || w <= 0 || h <= 0 || w > 8192 || h > 8192) {
        std::fprintf(stderr, "sfex: mod rejected bezel pixels %dx%d\n", w, h);
        return 0;
    }
    const unsigned char* p = static_cast<const unsigned char*>(rgba);
    g_bezel_pixels.assign(p, p + (size_t)w * (size_t)h * 4u);
    g_bezel_pixels_w = w;
    g_bezel_pixels_h = h;
    g_bezel_path.clear();
    g_video_renderer = 1;
    std::fprintf(stdout, "sfex: mod selected bezel pixels %dx%d\n", w, h);
    return 1;
}

/* Logical present width for the SDL_Renderer (software) path; 640*scale at
 * 4:3, wider for wide aspects. Height is always 480*scale. Set at window
 * creation alongside SDL_RenderSetLogicalSize. */
static int           g_logical_w = 640;

/* Opening client size for the game window, from the primary display's usable
 * area (see window_size.h). An explicit width is clamped to fit; no width
 * opens a normal window at a whole multiple of 240 lines, about two thirds of
 * the usable height. Sizing from the panel rather than a fixed 1280 keeps a
 * 4K or 8K display from getting a small image far below the internal render
 * resolution. Keeps the given aspect: height = width*den/num. */
static void clamp_window_aspect(int* w, int* h, int num, int den) {
    SDL_Rect bounds;
    const int have_bounds =
        (SDL_GetDisplayUsableBounds(0, &bounds) == 0 && bounds.w > 0 && bounds.h > 0);
    psx_window_size(w, h, num, den, have_bounds,
                    have_bounds ? bounds.w : 0, have_bounds ? bounds.h : 0);
}

static void configure_core_gl_context_attributes() {
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    int major = 3, minor = 3;

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, major);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, minor);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
}

static bool          g_gl_active = false;    /* GL context live -> GL present path */

static void software_present_with_telemetry(SDL_Renderer *renderer) {
    SDL_RenderPresent(renderer);
    sfex_presented();
}

static int ensure_sdl_present_texture(int min_width, int min_height) {
    if (sdl_texture && min_width <= sdl_texture_width &&
        min_height <= sdl_texture_height) return 0;
    const int width = std::max(min_width, sdl_texture_width);
    const int height = std::max(min_height, sdl_texture_height);
    SDL_Texture* next = SDL_CreateTexture(sdl_renderer,
        SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, width, height);
    if (!next) {
        std::fprintf(stderr, "sfex: SDL_CreateTexture %dx%d failed: %s\n",
                     width, height, SDL_GetError());
        return -1;
    }
    SDL_SetTextureScaleMode(next,
                            g_video_aa ? SDL_ScaleModeLinear : SDL_ScaleModeNearest);
    if (sdl_texture) SDL_DestroyTexture(sdl_texture);
    sdl_texture = next;
    sdl_texture_width = width;
    sdl_texture_height = height;
    return 0;
}

static int ensure_sw_sdl_present(void) {
    if (!sdl_window)
        return -1;
    if (!sdl_renderer) {
#ifdef _WIN32
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengl");
#endif
        Uint32 rflags = SDL_RENDERER_ACCELERATED |
                        (present_effective_swap_interval() != 0
                             ? SDL_RENDERER_PRESENTVSYNC : 0u);
        sdl_renderer = SDL_CreateRenderer(sdl_window, -1, rflags);
        if (!sdl_renderer)
            sdl_renderer = SDL_CreateRenderer(sdl_window, -1, SDL_RENDERER_ACCELERATED);
        if (!sdl_renderer) {
            std::fprintf(stderr,
                         "sfex: netplay SW present: SDL_CreateRenderer failed: %s\n",
                         SDL_GetError());
            return -1;
        }
        const int tex_scale = g_video_scale;
        g_logical_w = 480 * g_video_aspect_num * tex_scale / g_video_aspect_den;
        if (g_logical_w < 1) g_logical_w = 640;
        SDL_RenderSetLogicalSize(sdl_renderer, g_logical_w, 480 * tex_scale);
    }
    if (!sdl_texture) {
        const int tex_scale = g_video_scale;
        if (ensure_sdl_present_texture(
                640 * tex_scale,
                512 * tex_scale) != 0) {
            std::fprintf(stderr,
                         "sfex: netplay SW present: SDL_CreateTexture failed: %s\n",
                         SDL_GetError());
            return -1;
        }
    }
    if (!sdl_pixel_buf) {
        int tex_scale = g_video_scale;
        if (tex_scale > SFEX_SOFT_MAX_SCALE) tex_scale = SFEX_SOFT_MAX_SCALE;
        if (!ensure_sdl_pixel_buf_capacity(
                (size_t)640 * tex_scale * 512 *
                tex_scale)) {
            std::fprintf(stderr, "sfex: netplay SW present: staging alloc failed\n");
            return -1;
        }
    }
    return 0;
}

static std::filesystem::path find_upward(std::filesystem::path start,
                                         const std::filesystem::path& marker) {
    std::error_code ec;
    start = host_absolute(start, ec);
    if (ec) start = std::filesystem::current_path();
    if (!std::filesystem::is_directory(start, ec)) start = start.parent_path();

    for (;;) {
        if (std::filesystem::exists(start / marker, ec)) return start;
        if (!start.has_parent_path() || start.parent_path() == start) break;
        start = start.parent_path();
    }
    return {};
}

static std::filesystem::path exe_dir_from_argv(const char* argv0) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path exe_dir;
#ifdef _WIN32
    // Authoritative: the real image path, regardless of how we were invoked.
    {
        wchar_t buf[MAX_PATH * 4];
        DWORD n = GetModuleFileNameW(NULL, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
        if (n > 0 && n < (DWORD)(sizeof(buf) / sizeof(buf[0]))) {
            exe_dir = fs::path(std::wstring(buf, buf + n)).parent_path();
        }
    }
#endif
    // Inside an AppImage the binary lives in a read-only mount and argv[0] can
    // be a bare name or symlink (launched via PATH / a .desktop file). $APPIMAGE
    // is the .AppImage's own path, so settings.toml anchors next to it.
    if (exe_dir.empty()) {
        if (const char* appimg = std::getenv("APPIMAGE"); appimg && appimg[0]) {
            exe_dir = host_absolute(appimg, ec).parent_path();
            if (ec) exe_dir.clear();
        }
    }
    if (exe_dir.empty() && argv0 && argv0[0]) {
        exe_dir = host_absolute(argv0, ec).parent_path();
        if (ec) exe_dir.clear();
    }
    // Last-ditch only (should be unreachable on a normal launch); a bare "." so
    // we never silently resolve against an unrelated cwd deeper in the tree.
    if (exe_dir.empty()) exe_dir = fs::path(".");
    return exe_dir;
}

static void load_host_keymap(const char *argv0) {
    namespace fs = std::filesystem;
    const fs::path config = exe_dir_from_argv(argv0) / "config.ini";
    std::error_code ec;
    if (fs::is_regular_file(config, ec))
        host_keymap_load(config.string().c_str());
    else if (fs::is_regular_file(fs::path("config.ini"), ec))
        host_keymap_load("config.ini");
    else
        host_keymap_load(nullptr);
}

static std::filesystem::path resolve_existing_runtime_path(const char* requested,
                                                           const char* argv0) {
    namespace fs = std::filesystem;
    if (!requested || !requested[0]) return {};

    std::error_code ec;
    fs::path p(requested);
    if (host_path_is_absolute(p))
        return fs::exists(p, ec) ? host_absolute(p, ec) : fs::path{};

    // Anchor exclusively on the exe directory — never cwd (see exe_dir_from_argv).
    const fs::path root = exe_dir_from_argv(argv0);
    fs::path direct = root / p;
    if (fs::exists(direct, ec)) return host_absolute(direct, ec);
    fs::path found = find_upward(root, p);
    if (!found.empty()) return host_absolute(found / p, ec);
    return {};
}

static std::filesystem::path sidecar_cfg_path(const char* argv0, const char* filename) {
    return exe_dir_from_argv(argv0) / filename;
}

static std::filesystem::path anchor_on_exe_dir(const char* argv0,
                                               const std::filesystem::path& p) {
    if (p.empty()) return p;
    return host_resolve(exe_dir_from_argv(argv0), p);
}

/* The same for a [memcard] value. A setup install keeps its cards one level
 * above the exe folder and stores them as "../saves", so a relative value can
 * hold a climb: fold it, and the card folder reads as <root>/saves everywhere
 * it is shown or compared. An absolute value is returned unchanged. */
static std::filesystem::path anchor_card_path(const char* argv0,
                                              const std::filesystem::path& p) {
    if (p.empty() || host_path_is_absolute(p)) return p;
    return anchor_on_exe_dir(argv0, p).lexically_normal();
}

static std::filesystem::path read_cached_path(const char* argv0, const char* filename) {
    std::ifstream f(sidecar_cfg_path(argv0, filename));
    if (!f.is_open()) return {};
    std::string line;
    std::getline(f, line);
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
        line.pop_back();
    }
    return line.empty() ? std::filesystem::path{}
                        : anchor_on_exe_dir(argv0, std::filesystem::path(line));
}

static void write_cached_path(const char* argv0, const char* filename,
                              const std::filesystem::path& path) {
    std::ofstream f(sidecar_cfg_path(argv0, filename), std::ios::trunc);
    // Relative inside the game folder so a moved portable folder still works;
    // read_cached_path anchors relative paths on the exe directory.
    if (f.is_open())
        f << sfex_settings_path(path, exe_dir_from_argv(argv0)) << "\n";
}

/* Nobody is at the screen: never block on a modal dialog or a file picker. */
static bool frontend_unattended() { return g_headless; }

/* The last warning shown to the player, and how many there have been. A
 * refused start reports the box its own check has just shown. */
static unsigned    s_player_message_seq = 0;
static std::string s_player_message_text;

static void launcher_warning(const char* title, const std::string& msg) {
    ++s_player_message_seq;
    s_player_message_text  = msg;
    std::fprintf(stderr, "%s: %s\n", title, msg.c_str());
    if (!frontend_unattended()) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, title, msg.c_str(), NULL);
}

static bool s_start_interactive = false;

/* El juego no puede empezar. `seq_before` es s_player_message_seq antes de la
 * comprobacion: si ella ya mostro su aviso, no se abre otro. El motivo queda en
 * el log. Devuelve el codigo de salida de main(). */
static int refuse_start(const char* kind, const char* title,
                        const std::string& sentence, unsigned seq_before,
                        int code = 1) {
    const bool shown = s_player_message_seq != seq_before;
    if (!shown && s_start_interactive && !frontend_unattended())
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, title, sentence.c_str(), NULL);
    sfex_logf("sfex: the game could not start (%s): %s\n", kind,
              shown ? s_player_message_text.c_str() : sentence.c_str());
    sfex_closing(kind);
    return code;
}

/* The same for a refusal with no check before it that could have shown a box. */
static int refuse_start(const char* kind, const char* title,
                        const std::string& sentence) {
    return refuse_start(kind, title, sentence, s_player_message_seq);
}

static std::string s_picker_game_name = "Street Fighter EX2 Plus";

static bool pick_runtime_file(const char* title, const char* filter,
                              std::filesystem::path& out, const char* cli_flag) {
    if (frontend_unattended()) {
        std::fprintf(stderr,
            "sfex: headless — cannot prompt for '%s'.\n"
            "  Supply it on the command line:  %s <path>   (or set it in game.toml).\n",
            title, cli_flag);
        return false;
    }
#ifdef _WIN32
    size_t filter_size = 0;                     // pares de textos, hasta uno vacio
    while (filter && filter[filter_size]) filter_size += std::strlen(filter + filter_size) + 1;
    const auto wide = [](const char* text, size_t size) {
        std::wstring w((size_t)MultiByteToWideChar(CP_UTF8, 0, text, (int)size, nullptr, 0), L'\0');
        if (!w.empty()) MultiByteToWideChar(CP_UTF8, 0, text, (int)size, &w[0], (int)w.size());
        return w;
    };
    const std::wstring wtitle = title && *title ? wide(title, std::strlen(title)) : std::wstring();
    std::wstring wfilter = filter_size ? wide(filter, filter_size) : std::wstring(1, L'\0');
    wfilter.push_back(L'\0');
    wchar_t path_buf[4096];
    std::memset(path_buf, 0, sizeof(path_buf));

    OPENFILENAMEW ofn;
    std::memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = NULL;
    ofn.lpstrFilter = wfilter.c_str();
    ofn.lpstrFile = path_buf;
    ofn.nMaxFile = (DWORD)(sizeof(path_buf) / sizeof(path_buf[0]));
    ofn.lpstrTitle = wtitle.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;

    if (!GetOpenFileNameW(&ofn)) return false;

    // Keep the path wide. Narrowing it through a legacy code page would lose
    // characters that page lacks, and libstdc++ reads narrow paths as UTF-8
    // anyway, so Shift-JIS bytes would throw in std::filesystem::path.
    out = std::filesystem::path(path_buf);
    return true;
#else
    (void)filter;
    (void)out;
    // No native GUI file picker on this platform (macOS/Linux): the file must be
    // named on the command line. Tell the user the exact flag + a full example
    // instead of a dead-end "requires a command-line path".
    std::fprintf(stderr,
        "sfex: no graphical file picker on this platform — '%s'\n"
        "  must be supplied on the command line:  %s <path>\n"
        "  Example:  ./<game-exe> --game game.toml "
        "--bios /path/to/SCPH1001.BIN --disc /path/to/game.cue\n"
        "  (or set the path in game.toml). See the game's README, \"Building From Source\".\n",
        title, cli_flag);
    return false;
#endif
}

/* Why the last disc was refused; empty when none was. */
static std::string s_disc_refused;

static bool disc_accepted(const std::filesystem::path& path)
{
    s_disc_refused = sfex_image_check(path);
    if (s_disc_refused.empty()) return true;
    launcher_warning("Disc image", s_disc_refused + "\n\n" + path.string());
    return false;
}

static std::filesystem::path resolve_persisted_disc_path(
    const std::filesystem::path& path, const std::filesystem::path& exe_dir) {
    return path.empty() ? path : host_resolve(exe_dir, path);
}

/* The disc to play: the one of the command line, else the known one, the one
 * chosen another time (disc.cfg) or the one the player picks now. */
static std::filesystem::path resolve_disc_for_runtime(const std::filesystem::path& known,
                                                      const char* disc_override,
                                                      const char* argv0) {
    std::error_code ec;
    if (disc_override && disc_override[0]) {
        const std::filesystem::path p = disc_override;
        return disc_accepted(p) ? p : std::filesystem::path{};
    }
    if (!known.empty()) {
        std::filesystem::path p = known;
        if (p.is_relative()) {
            const auto found = resolve_existing_runtime_path(known.string().c_str(), argv0);
            if (!found.empty()) p = found;
        }
        if (std::filesystem::exists(p, ec) && disc_accepted(p)) return p;
    }
    const auto cached = resolve_persisted_disc_path(read_cached_path(argv0, "disc.cfg"), exe_dir_from_argv(argv0));
    if (!cached.empty() && std::filesystem::exists(cached, ec) && disc_accepted(cached)) return cached;

    for (;;) {
        std::filesystem::path picked;
        if (!pick_runtime_file(
                ("Select " + s_picker_game_name + " disc image (.cue / .bin / .chd)").c_str(),
                "PS1 Disc Images (*.cue;*.bin;*.img;*.chd)\0*.cue;*.bin;*.img;*.chd\0All Files (*.*)\0*.*\0",
                picked, "--disc"))
            return {};
        if (disc_accepted(picked)) {
            write_cached_path(argv0, "disc.cfg", picked);
            return picked;
        }
    }
}

// Fallback memcard directory used when no game config (or its [runtime]
// block) specifies one: the executable's directory (authoritative, never cwd —
// see exe_dir_from_argv), so saves always live next to the binary.
static std::filesystem::path default_memcard_dir(const char* argv0) {
    return exe_dir_from_argv(argv0);
}

static void close_controller(void);
static void shutdown_runtime(void);

static int host_refresh_matches_guest_cadence(void) {
    if (g_host_refresh_hz <= 0.0)
        return 0;
    const double guest_hz = 1000.0 / PSX_FRAME_PERIOD_MS;
    return std::fabs(g_host_refresh_hz - guest_hz) <= guest_hz * 0.02;
}

static void refresh_host_display_cadence(int force_log, int force_probe) {
    if (!sdl_window)
        return;

    const uint64_t now_ms = SDL_GetTicks64();
    const int disp_idx = SDL_GetWindowDisplayIndex(sdl_window);
    if (!force_probe &&
        disp_idx == g_host_refresh_display_idx &&
        g_host_refresh_last_probe_ms != 0 &&
        now_ms >= g_host_refresh_last_probe_ms &&
        now_ms - g_host_refresh_last_probe_ms < 1000ull) {
        return;
    }
    g_host_refresh_last_probe_ms = now_ms ? now_ms : 1ull;

    double host_hz = 0.0, max_hz = 0.0;
    if (disp_idx >= 0) {
        SDL_DisplayMode dm;
        if (SDL_GetCurrentDisplayMode(disp_idx, &dm) == 0 &&
            dm.refresh_rate > 0) {
            host_hz = (double)dm.refresh_rate;
            /* The panel's maximum refresh at this size (VRR targets it). */
            max_hz = psx_sdl_display_max_refresh(disp_idx);
        }
    }
    if (max_hz < host_hz) max_hz = host_hz;
    g_host_refresh_max_hz = max_hz;

    const int display_changed = (disp_idx != g_host_refresh_display_idx);
    const int refresh_changed =
        std::fabs(host_hz - g_host_refresh_hz) > 0.05;
    if (!force_log && !display_changed && !refresh_changed)
        return;

    g_host_refresh_display_idx = disp_idx;
    g_host_refresh_hz = host_hz;
    g_frame_period_ms = PSX_FRAME_PERIOD_MS;
    if (host_refresh_matches_guest_cadence()) {
        g_frame_period_ms = 1000.0 / host_hz;
        std::printf("sfex: sync-to-host-refresh: pacing to %.1f Hz panel "
                    "(%.4f ms/frame)\n", host_hz, g_frame_period_ms);
    } else if (host_hz > 0.0) {
        std::printf("sfex: host panel %.1f Hz does not match guest "
                    "cadence; keeping %.2f Hz pacing\n",
                    host_hz,
                    g_frame_period_ms > 0.0 ? 1000.0 / g_frame_period_ms : 0.0);
    } else {
        std::printf("sfex: host refresh unknown; keeping %.2f Hz pacing\n",
                    g_frame_period_ms > 0.0 ? 1000.0 / g_frame_period_ms : 0.0);
    }
    apply_present_cadence();
}

static int present_vsync_owns_cadence(void) {
    if (g_video_vsync == 0 || g_video_vsync == 2 || psx_present_vsync_disabled())
        return 0;
    if (g_frame_period_ms <= 0.0)
        return 0;
    return host_refresh_matches_guest_cadence();
}

/* C accessor for the renderers (frame_pacing.h). The GL present-skip
 * optimisation must consult this before eliding a swap. */
extern "C" int psx_present_vsync_owns_cadence(void) {
    return present_vsync_owns_cadence();
}

static int present_effective_swap_interval(void) {
   /* unattended capture: never wait on a display */
    const int blocked = psx_present_vsync_disabled();
    return psx_present_sync_interval(g_video_vsync, blocked,
        g_frame_period_ms > 0.0 ? 1000.0 / g_frame_period_ms : 0.0,
        g_host_refresh_hz);
}

static int present_should_wall_pace(void) {
    /* Run the pacer even when driver vsync is SUPPOSED to own the cadence.
     *
     * Skipping it here trusts the swap to block, and a swap that does not
     * block leaves the guest with NO speed limit at all -- the game simply
     * free-runs. Measured on NVIDIA GL under a compositing WM: 45 s of
     * gameplay produced 4771 guest frames (~106 fps, 1.77x) with vsync
     * "owning" cadence, against 2651 (~58.9 fps, 1.00x) with PSX_VSYNC=0
     * forcing this pacer on. Nothing was held; it looked exactly like a stuck
     * fast-forward.
     *
     * This is safe to run alongside a vsync that DOES block, because
     * frame_pacer_wait() is deadline-based rather than a fixed sleep: if the
     * swap already consumed the period, `now >= next_deadline` and it returns
     * immediately after advancing the deadline. So it costs nothing where
     * vsync works and supplies the cap where it does not, which also means it
     * cannot add latency to the healthy path. */
    return g_frame_period_ms > 0.0;
}

static void apply_present_cadence(void) {
    const int interval = present_effective_swap_interval();
    if (g_gl_active)
        gl_renderer_set_swap_interval(interval);
    if (sdl_renderer)
        (void)SDL_RenderSetVSync(sdl_renderer, interval != 0 ? 1 : 0);
}

static void (*s_mod_closing)(void) = nullptr;   /* sfex2p-port */
extern "C" int sfex_restart_in_place(void);
extern "C" void psx_mod_set_closing_callback(void (*callback)(void)) { s_mod_closing = callback; }

static void shutdown_runtime(void) {
    if (s_replay_terminal_boundary)
        replay_session_checkpoint_at_boundary();
    sfex_rollback_report();
    sfex_net_stop(nullptr);
    replay_frontend_shutdown();   /* puts the player's settings and cards back */
    if (s_mod_closing) s_mod_closing();   /* sfex2p-port */
    memcard_flush_all();
    sfex_audio_close();
    close_controller();
}

/* ---- PSX_LIVE_FILE live commands (live_commands.h); OFF unless the env var is set ---- */

/* PS1 digital pad button bits (active-low: 0=pressed, 1=released).
 * Bit 0 = SELECT, Bit 1 = L3, Bit 2 = R3, Bit 3 = START,
 * Bit 4 = UP, Bit 5 = RIGHT, Bit 6 = DOWN, Bit 7 = LEFT,
 * Bit 8 = L2, Bit 9 = R2, Bit 10 = L1, Bit 11 = R1,
 * Bit 12 = TRIANGLE, Bit 13 = CIRCLE, Bit 14 = CROSS, Bit 15 = SQUARE.
 * L3/R3 (stick clicks) exist on a DualShock only; the wire reports them like
 * Beetle's dualshock.cpp does — straight from the button word, no mode mask. */
#define PAD_SELECT   (1 << 0)
#define PAD_L3       (1 << 1)
#define PAD_R3       (1 << 2)
#define PAD_START    (1 << 3)
#define PAD_UP       (1 << 4)
#define PAD_RIGHT    (1 << 5)
#define PAD_DOWN     (1 << 6)
#define PAD_LEFT     (1 << 7)
#define PAD_L2       (1 << 8)
#define PAD_R2       (1 << 9)
#define PAD_L1       (1 << 10)
#define PAD_R1       (1 << 11)
#define PAD_TRIANGLE (1 << 12)
#define PAD_CIRCLE   (1 << 13)
#define PAD_CROSS    (1 << 14)
#define PAD_SQUARE   (1 << 15)

struct ControllerSource {
    enum class Kind {
        None,
        Button,
        AxisPositive,
        AxisNegative,
    };

    Kind kind = Kind::None;
    int id = -1;
};

struct PsxButtonMap {
    uint16_t bit;               /* 0 = stick-direction slot (no digital bit alone) */
    const char* ini_name;
    std::vector<ControllerSource> sources;
    /* When set, a pressed stick-direction source also contributes this d-pad
     * bit in digital mode (ls_* -> Up/Down/Left/Right). */
    uint16_t fold_bit = 0;
};

static int controller_device_index = 0;
/* Default ~10% of SDL axis range (32767). Overridden per-player via settings. */
static int controller_deadzone = 3277;
static constexpr int kDefaultDeadzoneRaw = 3277;
static constexpr int kControllerMapN = 24;
using ControllerMap = std::array<PsxButtonMap, kControllerMapN>;
static ControllerMap controller_map = {{
    { PAD_UP,       "up",       {}, 0 },
    { PAD_DOWN,     "down",     {}, 0 },
    { PAD_LEFT,     "left",     {}, 0 },
    { PAD_RIGHT,    "right",    {}, 0 },
    { PAD_CROSS,    "cross",    {}, 0 },
    { PAD_CIRCLE,   "circle",   {}, 0 },
    { PAD_SQUARE,   "square",   {}, 0 },
    { PAD_TRIANGLE, "triangle", {}, 0 },
    { PAD_L1,       "l1",       {}, 0 },
    { PAD_R1,       "r1",       {}, 0 },
    { PAD_L2,       "l2",       {}, 0 },
    { PAD_R2,       "r2",       {}, 0 },
    { PAD_L3,       "l3",       {}, 0 },
    { PAD_R3,       "r3",       {}, 0 },
    { PAD_START,    "start",    {}, 0 },
    { PAD_SELECT,   "select",   {}, 0 },
    { 0, "ls_up",    {}, PAD_UP },
    { 0, "ls_down",  {}, PAD_DOWN },
    { 0, "ls_left",  {}, PAD_LEFT },
    { 0, "ls_right", {}, PAD_RIGHT },
    { 0, "rs_up",    {}, 0 },
    { 0, "rs_down",  {}, 0 },
    { 0, "rs_left",  {}, 0 },
    { 0, "rs_right", {}, 0 },
}};
/* Per-GUID overrides from input.ini [mapping.<guid>]. Absent GUID => global. */
static std::unordered_map<std::string, ControllerMap> controller_maps_by_guid;

static const ControllerMap& controller_map_for(const PlayerInput& p) {
    if (p.guid[0]) {
        auto it = controller_maps_by_guid.find(p.guid);
        if (it != controller_maps_by_guid.end()) return it->second;
    }
    return controller_map;
}

static std::string trim_copy(const std::string& s) {
    size_t first = 0;
    while (first < s.size() && std::isspace((unsigned char)s[first])) first++;
    size_t last = s.size();
    while (last > first && std::isspace((unsigned char)s[last - 1])) last--;
    return s.substr(first, last - first);
}

static std::string lower_copy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

static bool parse_bool_value(const std::string& value, bool fallback) {
    std::string v = lower_copy(trim_copy(value));
    if (v == "1" || v == "true" || v == "yes" || v == "on") return true;
    if (v == "0" || v == "false" || v == "no" || v == "off") return false;
    return fallback;
}

static ControllerSource parse_controller_source(const std::string& raw) {
    std::string s = lower_copy(trim_copy(raw));
    ControllerSource out;
    if (s.empty() || s == "none" || s == "disabled") return out;

    // recomp-ui pad capture persists axes as "name+" / "name-" (see
    // source_from_bind). Defaults historically omit the suffix for triggers
    // ("lefttrigger"). Accept both; strip the sign before name lookup.
    int dir = 0; // -1, 0 (unspecified), +1
    if (s.size() >= 2) {
        const char last = s.back();
        const char prev = s[s.size() - 2];
        if ((last == '+' || last == '-') &&
            (std::isalnum(static_cast<unsigned char>(prev)) || prev == '_')) {
            dir = (last == '+') ? +1 : -1;
            s.pop_back();
        }
    }

    auto as_button = [&](SDL_GameControllerButton b) -> ControllerSource {
        out.kind = ControllerSource::Kind::Button;
        out.id = b;
        return out;
    };
    auto as_axis = [&](SDL_GameControllerAxis a, int d) -> ControllerSource {
        // Unspecified direction → positive (triggers / capture default).
        out.kind = (d < 0) ? ControllerSource::Kind::AxisNegative
                           : ControllerSource::Kind::AxisPositive;
        out.id = a;
        return out;
    };

    if (s == "a") return as_button(SDL_CONTROLLER_BUTTON_A);
    if (s == "b") return as_button(SDL_CONTROLLER_BUTTON_B);
    if (s == "x") return as_button(SDL_CONTROLLER_BUTTON_X);
    if (s == "y") return as_button(SDL_CONTROLLER_BUTTON_Y);
    if (s == "back" || s == "view" || s == "select")
        return as_button(SDL_CONTROLLER_BUTTON_BACK);
    if (s == "start" || s == "menu")
        return as_button(SDL_CONTROLLER_BUTTON_START);
    if (s == "guide") return as_button(SDL_CONTROLLER_BUTTON_GUIDE);
    if (s == "leftstick") return as_button(SDL_CONTROLLER_BUTTON_LEFTSTICK);
    if (s == "rightstick") return as_button(SDL_CONTROLLER_BUTTON_RIGHTSTICK);
    // Shoulders are digital buttons. A trailing +/- from axis-style capture is
    // ignored so "leftshoulder+" still maps to L1 instead of becoming unbound.
    if (s == "leftshoulder" || s == "lb" || s == "l1")
        return as_button(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
    if (s == "rightshoulder" || s == "rb" || s == "r1")
        return as_button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
    if (s == "dpup" || s == "dpadup")
        return as_button(SDL_CONTROLLER_BUTTON_DPAD_UP);
    if (s == "dpdown" || s == "dpaddown")
        return as_button(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    if (s == "dpleft" || s == "dpadleft")
        return as_button(SDL_CONTROLLER_BUTTON_DPAD_LEFT);
    if (s == "dpright" || s == "dpadright")
        return as_button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);

    // Triggers: default "lefttrigger" and capture "lefttrigger+" both work.
    if (s == "lefttrigger" || s == "lt" || s == "l2")
        return as_axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT, dir == 0 ? +1 : dir);
    if (s == "righttrigger" || s == "rt" || s == "r2")
        return as_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, dir == 0 ? +1 : dir);

    // Stick axes (suffix required unless using a directional alias).
    if (s == "leftx") {
        if (dir == 0) return out;
        return as_axis(SDL_CONTROLLER_AXIS_LEFTX, dir);
    }
    if (s == "lefty") {
        if (dir == 0) return out;
        return as_axis(SDL_CONTROLLER_AXIS_LEFTY, dir);
    }
    if (s == "rightx") {
        if (dir == 0) return out;
        return as_axis(SDL_CONTROLLER_AXIS_RIGHTX, dir);
    }
    if (s == "righty") {
        if (dir == 0) return out;
        return as_axis(SDL_CONTROLLER_AXIS_RIGHTY, dir);
    }
    if (s == "lsright") return as_axis(SDL_CONTROLLER_AXIS_LEFTX, +1);
    if (s == "lsleft") return as_axis(SDL_CONTROLLER_AXIS_LEFTX, -1);
    if (s == "lsdown") return as_axis(SDL_CONTROLLER_AXIS_LEFTY, +1);
    if (s == "lsup") return as_axis(SDL_CONTROLLER_AXIS_LEFTY, -1);
    if (s == "rsright") return as_axis(SDL_CONTROLLER_AXIS_RIGHTX, +1);
    if (s == "rsleft") return as_axis(SDL_CONTROLLER_AXIS_RIGHTX, -1);
    if (s == "rsdown") return as_axis(SDL_CONTROLLER_AXIS_RIGHTY, +1);
    if (s == "rsup") return as_axis(SDL_CONTROLLER_AXIS_RIGHTY, -1);

    SDL_GameControllerButton button = SDL_GameControllerGetButtonFromString(s.c_str());
    if (button != SDL_CONTROLLER_BUTTON_INVALID)
        return as_button(button);

    SDL_GameControllerAxis axis = SDL_GameControllerGetAxisFromString(s.c_str());
    if (axis != SDL_CONTROLLER_AXIS_INVALID)
        return as_axis(axis, dir == 0 ? +1 : dir);

    return out;
}

static std::vector<ControllerSource> parse_source_list(const std::string& value) {
    std::vector<ControllerSource> sources;
    std::stringstream ss(value);
    std::string item;
    while (std::getline(ss, item, ',')) {
        ControllerSource source = parse_controller_source(item);
        if (source.kind != ControllerSource::Kind::None) {
            sources.push_back(source);
        }
    }
    return sources;
}

static void apply_sources_to_map(ControllerMap& map, const char* name,
                                 const char* sources) {
    for (auto& entry : map) {
        if (std::strcmp(entry.ini_name, name) == 0) {
            entry.sources = parse_source_list(sources);
            return;
        }
    }
}

static void set_default_controller_mapping_into(ControllerMap& map) {
    for (auto& entry : map) entry.sources.clear();
    apply_sources_to_map(map, "up",       "dpup");
    apply_sources_to_map(map, "down",     "dpdown");
    apply_sources_to_map(map, "left",     "dpleft");
    apply_sources_to_map(map, "right",    "dpright");
    apply_sources_to_map(map, "cross",    "a");
    apply_sources_to_map(map, "circle",   "b");
    apply_sources_to_map(map, "square",   "x");
    apply_sources_to_map(map, "triangle", "y");
    apply_sources_to_map(map, "l1",       "leftshoulder");
    apply_sources_to_map(map, "r1",       "rightshoulder");
    apply_sources_to_map(map, "l2",       "lefttrigger");
    apply_sources_to_map(map, "r2",       "righttrigger");
    apply_sources_to_map(map, "l3",       "leftstick");
    apply_sources_to_map(map, "r3",       "rightstick");
    apply_sources_to_map(map, "start",    "start");
    apply_sources_to_map(map, "select",   "back");
    apply_sources_to_map(map, "ls_up",    "lefty-");
    apply_sources_to_map(map, "ls_down",  "lefty+");
    apply_sources_to_map(map, "ls_left",  "leftx-");
    apply_sources_to_map(map, "ls_right", "leftx+");
    apply_sources_to_map(map, "rs_up",    "righty-");
    apply_sources_to_map(map, "rs_down",  "righty+");
    apply_sources_to_map(map, "rs_left",  "rightx-");
    apply_sources_to_map(map, "rs_right", "rightx+");
}

static void set_default_controller_mapping(void) {
    set_default_controller_mapping_into(controller_map);
    controller_maps_by_guid.clear();
}

static std::string default_input_ini_text(void) {
    return
        "; Street Fighter EX2 Plus - controller buttons. PSX buttons are active when any listed source is pressed.\n"
        "; Sources use SDL/Xbox names: a,b,x,y,back,start,leftshoulder,rightshoulder,\n"
        "; lefttrigger[/+],righttrigger[/+],leftstick,rightstick (stick clicks -> L3/R3),\n"
        "; dpup,dpdown,dpleft,dpright,leftx-/leftx+/lefty-/lefty+.\n"
        "; Axis capture may append +/−; both forms are accepted. PSX slots are digital.\n"
        "; Optional per-device overrides: [mapping.<sdl-guid>].\n"
        "\n"
        "[controller]\n"
        "enabled = true\n"
        "device = 0\n"
        "deadzone = 3277\n"
        "\n"
        "[mapping]\n"
        "up = dpup\n"
        "down = dpdown\n"
        "left = dpleft\n"
        "right = dpright\n"
        "cross = a\n"
        "circle = b\n"
        "square = x\n"
        "triangle = y\n"
        "l1 = leftshoulder\n"
        "r1 = rightshoulder\n"
        "l2 = lefttrigger\n"
        "r2 = righttrigger\n"
        "l3 = leftstick\n"
        "r3 = rightstick\n"
        "start = start\n"
        "select = back\n"
        "ls_up = lefty-\n"
        "ls_down = lefty+\n"
        "ls_left = leftx-\n"
        "ls_right = leftx+\n"
        "rs_up = righty-\n"
        "rs_down = righty+\n"
        "rs_left = rightx-\n"
        "rs_right = rightx+\n";
}

static void load_input_config(const char* argv0) {
    set_default_controller_mapping();

    namespace fs = std::filesystem;
    fs::path config_path = exe_dir_from_argv(argv0) / "input.ini";
    std::error_code ec;
    if (!fs::exists(config_path, ec)) {
        std::ofstream out(config_path, std::ios::binary);
        if (out) out << default_input_ini_text();
        psx_keybinds_init(argv0);
        return;
    }

    std::ifstream in(config_path);
    if (!in) {
        psx_keybinds_init(argv0);
        return;
    }

    bool controller_enabled = true;
    std::string section;
    std::string line;
    ControllerMap* guid_target = nullptr;
    while (std::getline(in, line)) {
        size_t comment = line.find_first_of(";#");
        if (comment != std::string::npos) line.resize(comment);
        line = trim_copy(line);
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            section = lower_copy(trim_copy(line.substr(1, line.size() - 2)));
            guid_target = nullptr;
            if (section.rfind("mapping.", 0) == 0) {
                const std::string guid = section.substr(8);
                if (!guid.empty()) {
                    /* Seed from the current global map (defaults + any
                     * [mapping] keys already parsed), then overlay GUID keys. */
                    if (!controller_maps_by_guid.count(guid))
                        controller_maps_by_guid[guid] = controller_map;
                    guid_target = &controller_maps_by_guid[guid];
                }
            }
            continue;
        }
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;

        std::string key = lower_copy(trim_copy(line.substr(0, eq)));
        std::string value = trim_copy(line.substr(eq + 1));
        if (section == "controller") {
            if (key == "enabled") {
                controller_enabled = parse_bool_value(value, controller_enabled);
            } else if (key == "device") {
                controller_device_index = std::max(0, std::atoi(value.c_str()));
            } else if (key == "deadzone") {
                controller_deadzone = std::max(0, std::min(32767, std::atoi(value.c_str())));
            }
        } else if (section == "mapping") {
            for (auto& entry : controller_map) {
                if (key == entry.ini_name) {
                    entry.sources = parse_source_list(value);
                    break;
                }
            }
        } else if (guid_target) {
            for (auto& entry : *guid_target) {
                if (key == entry.ini_name) {
                    entry.sources = parse_source_list(value);
                    break;
                }
            }
        }
    }

    if (!controller_enabled) {
        for (auto& entry : controller_map) entry.sources.clear();
        for (auto& kv : controller_maps_by_guid)
            for (auto& entry : kv.second) entry.sources.clear();
    }

    psx_keybinds_init(argv0);
}

static void rumble(PlayerInput& p, uint16_t low, uint16_t high, uint32_t ms) {
    if (SDL_GameControllerRumble(p.handle, low, high, ms) || p.rumble_warned) return;
    std::fprintf(stderr, "sfex: this controller does not rumble: %s\n", SDL_GetError());
    p.rumble_warned = true;
}

static void close_player(PlayerInput& p) {
    if (p.handle) {
        if (p.rumbling) rumble(p, 0, 0, 0);
        SDL_GameControllerClose(p.handle);
        p.handle = nullptr;
        p.instance = -1;
    }
    p.rumbling = false;
    p.rumble_warned = false;
}

static void close_controller(void) {
    for (int s = 0; s < PSX_MAX_PLAYERS; s++)
        close_player(g_players[s]);
}

static int device_claimed_by_other(int self_slot, SDL_JoystickID inst) {
    for (int o = 0; o < PSX_MAX_PLAYERS; o++) {
        if (o == self_slot) continue;
        if (g_players[o].handle && g_players[o].instance == inst) return 1;
    }
    return 0;
}

/* Open the SDL controller whose GUID matches p.guid. If no exact GUID match
 * exists (e.g. a different physical unit of the same model, or Steam's virtual
 * pad at an unpredictable slot), fall back to the first controller not already
 * claimed by another player. */
static void open_player(PlayerInput& p, int self_slot) {
    if (p.kind != 2 || p.handle) return;

    int chosen = -1, fallback = -1, valve_fallback = -1;
    const int joysticks = SDL_NumJoysticks();
    for (int i = 0; i < joysticks; i++) {
        if (!SDL_IsGameController(i)) continue;
        SDL_JoystickGUID g = SDL_JoystickGetDeviceGUID(i);
        char buf[40] = {0};
        SDL_JoystickGetGUIDString(g, buf, sizeof(buf));
        /* Development seats may explicitly choose the same physical pad.
         * Auto/fallback allocation still reserves a separate device per seat. */
        SDL_JoystickID inst = SDL_JoystickGetDeviceInstanceID(i);

        if (device_claimed_by_other(self_slot, inst)) continue;
        /* Do not let an earlier seat's fallback steal a later seat's explicit
         * selection. Two pads of the same model have the same GUID. */
        bool reserved = false;
        for (int o = 0; o < PSX_MAX_PLAYERS; ++o) {
            if (o != self_slot && g_players[o].kind == 2 &&
                g_players[o].preferred_instance == inst) reserved = true;
        }
        if (reserved && p.preferred_instance != inst) continue;
        if (p.preferred_instance == inst &&
            (!p.guid[0] || std::strcmp(buf, p.guid) == 0)) {
            chosen = i;
            break;
        }
        if (chosen < 0 && p.guid[0] && std::strcmp(buf, p.guid) == 0) chosen = i;
        /* SDL GUIDs carry the USB vendor/product little-endian at 4 and 8. */
        const unsigned vid = (unsigned)g.data[4] | ((unsigned)g.data[5] << 8);
        const unsigned pid = (unsigned)g.data[8] | ((unsigned)g.data[9] << 8);
        if (psx_controller_is_physical_valve_pad(vid, pid)) {
            if (valve_fallback < 0) valve_fallback = i;
        } else if (fallback < 0) {
            fallback = i;
        }
    }
    if (fallback < 0) fallback = valve_fallback;
    if (chosen < 0) chosen = fallback;
    if (chosen < 0) return;

    p.handle = SDL_GameControllerOpen(chosen);
    if (p.handle) {
        SDL_Joystick* joy = SDL_GameControllerGetJoystick(p.handle);
        p.instance = joy ? SDL_JoystickInstanceID(joy) : -1;
        p.preferred_instance = p.instance;
        /* Persist the GUID of the pad we actually opened so per-device
         * [mapping.<guid>] lookups match the live hardware (including the
         * first-available fallback when the saved GUID is offline). */
        {
            SDL_JoystickGUID g = SDL_JoystickGetDeviceGUID(chosen);
            SDL_JoystickGetGUIDString(g, p.guid, (int)sizeof(p.guid));
        }
        const char* name = SDL_GameControllerName(p.handle);
        std::fprintf(stdout, "sfex: opened controller for slot %d (instance %d): %s\n",
                     self_slot + 1, (int)p.instance,
                     name ? name : "(unnamed)");
        p.rumbling = false;
        p.rumble_warned = false;
    }
}

/* Forward the emulated DualShock's two motors to the SDL controller assigned
 * to the same PSX port. The large motor is variable-strength/low-frequency;
 * the small motor is fixed-strength/high-frequency. Active effects are renewed
 * every VBlank with a short lifetime so a crash or unplug cannot leave a host
 * controller vibrating indefinitely. */
static void update_controller_rumble(void) {
    for (int s = 0; s < PSX_MAX_PLAYERS; s++) {
        PlayerInput& p = g_players[s];
        uint8_t small = 0, large = 0;
        sio_get_pad_rumble(s, &small, &large);
        if (!p.handle) continue;
        const bool on = small || large;
        if (on || p.rumbling)
            rumble(p, (uint16_t)(large * 257u), small ? 0xFFFFu : 0u, on ? 100u : 0u);
        p.rumbling = on;
    }
}

/* El juego solo entiende el control digital: todos se presentan asi. */
static void connect_pad(int s) {
    if (psx_netplay_active()) return;    /* en red los dos lados ven siempre dos controles */
    sio_set_pad_connected(s, g_players[s].kind != 0);
    sio_set_pad_config_capable(s, 0);
    sio_set_pad_type(s, SIO_PAD_DIGITAL, 0x80, 0x80, 0x80, 0x80);
}

static void refresh_player_devices(void) {
    for (int s = 0; s < PSX_MAX_PLAYERS; s++) {
        PlayerInput& p = g_players[s];
        char active_guid[40] = {0};
        const bool attached = p.handle &&
                              SDL_GameControllerGetAttached(p.handle);
        if (p.handle) {
            SDL_Joystick* joy = SDL_GameControllerGetJoystick(p.handle);
            if (joy) SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(joy),
                                              active_guid,
                                              (int)sizeof(active_guid));
        }
        if (psx_controller_handle_needs_close(
                p.kind == 2, p.handle != nullptr, attached,
                p.guid, active_guid))
            close_player(p);
        if (p.adopted_pad && !p.handle) {
            p.kind = 1;              /* adopted pad unplugged: back to keyboard */
            p.adopted_pad = false;
            p.guid[0] = '\0';
        }
        if (p.kind == 2) open_player(p, s);
        {
            bool other_pad = false;
            for (int o = 0; o < PSX_MAX_PLAYERS; ++o)
                if (o != s && g_players[o].kind == 2) other_pad = true;
            if (psx_keyboard_seat_should_adopt_pad(s, p.kind, other_pad, 0)) {
                p.kind = 2;
                p.guid[0] = '\0';
                p.preferred_instance = -1;
                open_player(p, s);
                if (p.handle) {
                    p.adopted_pad = true;
                    std::fprintf(stdout, "sfex: keyboard seat %d "
                                 "adopted controller (instance %d); keyboard "
                                 "binds stay live\n", s + 1, (int)p.instance);
                } else {
                    p.kind = 1;
                }
            }
        }
        connect_pad(s);
    }
}

/* Se conecto o se saco un control: reparte de nuevo y avisa en pantalla por
 * cada jugador que gano o perdio el suyo. Cambiarlo desde el menu no pasa por aqui. */
static void pads_changed(bool removed) {
    SDL_JoystickID before[PSX_MAX_PLAYERS];
    for (int s = 0; s < PSX_MAX_PLAYERS; s++)
        before[s] = g_players[s].handle ? g_players[s].instance : -1;
    if (removed) close_controller();
    refresh_player_devices();
    std::string text;
    for (int s = 0; s < PSX_MAX_PLAYERS; s++) {
        const SDL_JoystickID now = g_players[s].handle ? g_players[s].instance : -1;
        if (now == before[s]) continue;
        char line[48];
        std::snprintf(line, sizeof line, "P%d controller %s", s + 1,
                      g_players[s].handle ? "connected" : "disconnected");
        if (!text.empty()) text += " / ";
        text += line;
    }
    if (!text.empty()) host_osd_push(text.c_str(), 3000);
}

static void set_player_device(PlayerInput& p, const std::string& dev) {
    p.guid[0] = '\0';
    p.adopted_pad = false;
    std::string d = lower_copy(trim_copy(dev));
    if (d.empty() || d == "none") { p.kind = 0; }
    else if (d == "keyboard")     { p.kind = 1; }
    else if (d == "auto" || d == "gamepad" || d == "controller") {
        /* First available SDL game controller (guid empty -> open_player falls
         * back to the first connected pad). Lets a user default to "my
         * controller" without pinning a specific GUID. */
        p.kind = 2;  /* p.guid already cleared above */
    }
    else {
        p.kind = 2;
        std::snprintf(p.guid, sizeof(p.guid), "%s", trim_copy(dev).c_str());
    }
}

static bool controller_source_pressed_h(SDL_GameController* h, const ControllerSource& source,
                                        int deadzone_raw) {
    if (!h) return false;
    const int dz = deadzone_raw > 0 ? deadzone_raw : controller_deadzone;

    switch (source.kind) {
    case ControllerSource::Kind::Button:       return SDL_GameControllerGetButton(h, (SDL_GameControllerButton)source.id);
    case ControllerSource::Kind::AxisPositive: return SDL_GameControllerGetAxis(h, (SDL_GameControllerAxis)source.id) > dz;
    case ControllerSource::Kind::AxisNegative: return SDL_GameControllerGetAxis(h, (SDL_GameControllerAxis)source.id) < -dz;
    default: return false;
    }
}

/* Keyboard -> PSX button word for `player` (1 or 2), via the configurable
 * keybinds.ini map (psx_keybinds). Defaults reproduce the old hardcoded layout
 * (arrows=d-pad, X/S/Z/A=Cross/Circle/Square/Triangle, Q/W/E/R=L1/R1/L2/R2,
 * Return=Start, RShift=Select) plus T/Y=L3/R3 stick clicks. */
static uint16_t pad_from_keyboard(int player) {
    /* Without input focus the keyboard reads as released: SDL's cached key
     * array can hold keys pressed while another application had focus. */
    if (!host_hotkey_input_focused()) return 0xFFFF;
    const Uint8* keys = SDL_GetKeyboardState(NULL);
    return psx_keybinds_pad_word(keys, player);
}

static bool source_is_stick_axis(const ControllerSource& s) {
    if (s.kind != ControllerSource::Kind::AxisPositive &&
        s.kind != ControllerSource::Kind::AxisNegative) return false;
    return s.id == SDL_CONTROLLER_AXIS_LEFTX  || s.id == SDL_CONTROLLER_AXIS_LEFTY ||
           s.id == SDL_CONTROLLER_AXIS_RIGHTX || s.id == SDL_CONTROLLER_AXIS_RIGHTY;
}

static uint16_t controller_pad_buttons(const ControllerMap& map,
                                       SDL_GameController* h,
                                       bool suppress_stick_axes,
                                       int deadzone_raw) {
    uint16_t buttons = 0xFFFF;  /* all released */
    if (!h) return buttons;
    for (const auto& entry : map) {
        for (const auto& source : entry.sources) {
            if (suppress_stick_axes && source_is_stick_axis(source)) continue;
            if (!controller_source_pressed_h(h, source, deadzone_raw)) continue;
            if (entry.bit)
                buttons &= (uint16_t)~entry.bit;
            if (entry.fold_bit && !suppress_stick_axes)
                buttons &= (uint16_t)~entry.fold_bit;
            break;
        }
    }
    return buttons;
}

/* Buttons for a player's selected device (0xFFFF = none pressed). `player` is
 * 1..5 — selects which keybinds.ini section drives a keyboard port. */
static uint16_t pad_buttons_for(const PlayerInput& p, int player, bool suppress_stick_axes) {
    if (p.kind == 1) return pad_from_keyboard(player);
    if (p.kind == 2)
        return controller_pad_buttons(controller_map_for(p), p.handle,
                                      suppress_stick_axes, p.deadzone);
    return 0xFFFF;
}

/* De donde salen los botones de un jugador en este cuadro. */
struct PadSources {
    bool device;    /* the slot's own assigned device (keyboard or controller) */
    bool keybinds;  /* keybinds.ini keyboard/mouse binds for this player       */
};

static uint64_t g_valve_echo_last_held_ms = 0;
static constexpr uint64_t kValveEchoWindowMs = 150;
static bool p1_valve_pad_input_held(SDL_GameController* h, int deadzone) {
    for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; ++b)
        if (SDL_GameControllerGetButton(h, (SDL_GameControllerButton)b))
            return true;
    for (int a = 0; a < SDL_CONTROLLER_AXIS_MAX; ++a) {
        const int v = SDL_GameControllerGetAxis(h, (SDL_GameControllerAxis)a);
        const bool trig = a == SDL_CONTROLLER_AXIS_TRIGGERLEFT ||
                          a == SDL_CONTROLLER_AXIS_TRIGGERRIGHT;
        if (trig ? v > 4096 : (v > deadzone || v < -deadzone)) return true;
    }
    return false;
}
static bool steam_desktop_echo_guard(void) {
    const PlayerInput& p = g_players[0];
    const bool valve = p.kind == 2 && p.handle &&
        psx_controller_is_physical_valve_pad(
            SDL_GameControllerGetVendor(p.handle),
            SDL_GameControllerGetProduct(p.handle));
    const uint64_t now = (uint64_t)SDL_GetTicks();
    const bool held = valve && p1_valve_pad_input_held(p.handle, p.deadzone);
    if (held) g_valve_echo_last_held_ms = now ? now : 1;
    return psx_steam_desktop_echo_active(valve, held, now,
                                         g_valve_echo_last_held_ms,
                                         kValveEchoWindowMs);
}
static bool steam_desktop_echo_event(const SDL_Event& ev) {
    if (ev.type != SDL_KEYDOWN) return false;
    return steam_desktop_echo_guard();
}

static PadSources pad_sources_for(const PlayerInput& p) {
    PadSources s;
    s.device   = (p.kind != 0);
    /* ...except Steam's desktop-layout echo of P1's own Valve pad. */
    s.keybinds = !(&p == &g_players[0] && steam_desktop_echo_guard());
    /* sfex2p-port: a seat set to a controller is that controller's alone.
     * Every seat defaults to the same keyboard map, so with P1 on a pad and
     * P2 on the keyboard each key drove both players. The keyboard stays
     * live for a keyboard seat that adopted a pad, and comes back when the
     * seat's controller is unplugged. */
    if (p.kind == 2 && !p.adopted_pad && p.handle) s.keybinds = false;
    return s;
}

static void savestate_input_guard_arm(void) {
    uint32_t now = (uint32_t)SDL_GetTicks();
    g_savestate_input_guard_min_until = now + 90u;
    g_savestate_input_guard_max_until = now + 700u;
}

static int any_controller_button_down(void) {
    const int n = SDL_NumJoysticks();
    for (int i = 0; i < n; i++) {
        if (!SDL_IsGameController(i)) continue;
        SDL_JoystickID inst = SDL_JoystickGetDeviceInstanceID(i);
        SDL_GameController* h = SDL_GameControllerFromInstanceID(inst);
        if (!h) h = SDL_GameControllerOpen(i);
        if (!h) continue;
        for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; b++) {
            if (SDL_GameControllerGetButton(h, (SDL_GameControllerButton)b))
                return 1;
        }
    }
    return 0;
}

static int savestate_resume_inputs_held(void) {
    const Uint8* keys = SDL_GetKeyboardState(NULL);
    /* A key latched across a focus change must not hold the resume guard. */
    if (keys && host_hotkey_input_focused()) {
        if (keys[SDL_SCANCODE_RETURN] || keys[SDL_SCANCODE_KP_ENTER] ||
            keys[SDL_SCANCODE_SPACE] || keys[SDL_SCANCODE_L])
            return 1;
        if (pad_from_keyboard(1) != 0xFFFFu)
            return 1;
    }
    return any_controller_button_down();
}

static int savestate_input_guard_active(void) {
    uint32_t now;
    if (g_savestate_input_guard_max_until == 0)
        return 0;
    now = (uint32_t)SDL_GetTicks();
    if ((int32_t)(now - g_savestate_input_guard_max_until) >= 0) {
        g_savestate_input_guard_min_until = 0;
        g_savestate_input_guard_max_until = 0;
        return 0;
    }
    if ((int32_t)(now - g_savestate_input_guard_min_until) >= 0 &&
        !savestate_resume_inputs_held()) {
        g_savestate_input_guard_min_until = 0;
        g_savestate_input_guard_max_until = 0;
        return 0;
    }
    return 1;
}

/* Los botones del jugador `s` en este momento, como los lee el juego (activo en bajo).
 * 0 = no tiene control. */
static int capture_pad(int s, uint16_t* out) {
    static bool s_dummy;                    /* Practice manejaba a P2 (sfex_training.c) */
    uint16_t dummy = 0xFFFFu;
    const bool from_dummy = s == 1 && sfex_training_p2(&dummy);
    const PlayerInput& p = g_players[s];
    const bool has_pad = p.kind == 1 || p.kind == 2;
    /* Se acaba de volver de un menu, o hay uno abierto: nada apretado. */
    const bool quiet = savestate_input_guard_active() || psx_host_ui_capture_active();

    if (from_dummy != s_dummy && s == 1) {
        s_dummy = from_dummy;
        connect_pad(s);
        if (from_dummy) sio_set_pad_connected(s, 1);
        else { *out = 0xFFFFu; return 1; }
    }
    if (!has_pad && !from_dummy) return 0;
    uint16_t held = 0xFFFFu, word = dummy;
    if (has_pad && !quiet) {
        const PadSources src = pad_sources_for(p);
        const uint16_t keys = src.keybinds ? pad_from_keyboard(s + 1) : (uint16_t)0xFFFFu;
        held = pad_buttons_for(p, s + 1, true) & keys;
        word &= pad_buttons_for(p, s + 1, false) & keys;    /* con la palanca en la cruz */
    }
    if (from_dummy) held = word;
    sfex_pad_filter(s, held, &word);
    *out = quiet ? (uint16_t)0xFFFFu : word;
    return 1;
}

/* While a replay plays, P1 is the replay's word; P2 stays plugged as it
 * was, neutral (a replay holds P1 only) unless the replay holds P2 too
 * (sfex2p-port fight replays: replay_session_p2). */
static uint16_t g_replay_p1_buttons = 0xFFFFu;
static uint8_t g_replay_p1_sticks[4] = {0x80, 0x80, 0x80, 0x80};
static void apply_replay_p1_to_sio(void) {
    uint16_t p2 = 0xFFFFu;
    uint8_t p2s[4] = {0x80, 0x80, 0x80, 0x80};
    replay_session_p2(&p2, p2s);
    sio_set_pad_state_slot(1, p2);
    sio_set_pad_sticks(1, p2s[0], p2s[1], p2s[2], p2s[3]);
    sio_set_pad_state_slot(0, g_replay_p1_buttons);
    sio_set_pad_sticks(0, g_replay_p1_sticks[0], g_replay_p1_sticks[1], g_replay_p1_sticks[2],
                       g_replay_p1_sticks[3]);
}

/* Live port swap (menu, CONTROLS > Controller 1 port): the first pad answers on console Port 2 and the
 * second on Port 1 (sio_set_pads_swapped). Like moving the plugs, it is host
 * state and is not saved in a save state. It needs no second player: in a
 * one-player title the pad moves to Port 2 and Port 1 is empty. */
static bool g_controller_ports_swapped = false;

static void controller_port_swap_sync(void) {
    sio_set_pads_swapped(g_controller_ports_swapped);
}

/* En red, el jugador de este PC usa su control 1, sea P1 o P2 en la partida. */
extern "C" uint16_t sfex_host_local_pad(void) {
    uint16_t word;
    return !g_headless && capture_pad(0, &word) ? word : (uint16_t)0xFFFFu;
}

static void sample_pad_into_sio(void) {
    if (psx_netplay_active()) return;    /* los pone sfex_net.c */
    controller_port_swap_sync();
    if (replay_session_owns_p1()) { apply_replay_p1_to_sio(); return; }
    if (g_headless) {
        sio_set_pad_state_slot(0, 0xFFFFu);
        sio_set_pad_state_slot(1, 0xFFFFu);
        return;
    }
    const int n = std::max(1, std::min(g_offline_pad_count, (int)PSX_MAX_PLAYERS));
    for (int s = 0; s < n; s++) {
        uint16_t word;
        if (!capture_pad(s, &word)) continue;
        sio_set_pad_state_slot(s, word);
        sio_set_pad_sticks(s, 0x80, 0x80, 0x80, 0x80);
        sio_request_pad_type(s, SIO_PAD_DIGITAL);
    }
}

#define PSX_HOTKEY_PAD_BUTTON(code) (1 + (int)(code))
#define PSX_HOTKEY_PAD_BUTTON_COMBO(mask) (1000 + (int)(mask))
#define PSX_HOTKEY_PAD_IS_BUTTON(value) ((value) > 0 && (value) < 100)
#define PSX_HOTKEY_PAD_IS_AXIS(value) ((value) >= 100 && (value) < 1000)
#define PSX_HOTKEY_PAD_IS_BUTTON_COMBO(value) ((value) >= 1000)
#define PSX_HOTKEY_PAD_BUTTON_CODE(value) ((value) - 1)
#define PSX_HOTKEY_PAD_AXIS_CODE(value) (((value) - 100) / 2)
#define PSX_HOTKEY_PAD_AXIS_POSITIVE(value) (((value) - 100) & 1)
#define PSX_HOTKEY_PAD_BUTTON_COMBO_MASK(value) ((value) - 1000)

static int normalize_hotkey_pad_binding(int binding, int fallback) {
    if (PSX_HOTKEY_PAD_IS_BUTTON(binding)) {
        int code = PSX_HOTKEY_PAD_BUTTON_CODE(binding);
        if (code >= 0 && code < SDL_CONTROLLER_BUTTON_MAX)
            return binding;
    } else if (PSX_HOTKEY_PAD_IS_BUTTON_COMBO(binding)) {
        int mask = PSX_HOTKEY_PAD_BUTTON_COMBO_MASK(binding);
        if (mask > 0)
            return binding;
    } else if (PSX_HOTKEY_PAD_IS_AXIS(binding)) {
        int code = PSX_HOTKEY_PAD_AXIS_CODE(binding);
        if (code >= 0 && code < SDL_CONTROLLER_AXIS_MAX)
            return binding;
    } else if (binding == 0) {
        return 0;
    }
    return fallback;
}

/* El control de P1, para los atajos. */
static int p1_host_button_down(void*, int code) {
    SDL_GameController* h = g_players[0].handle;
    if (!h || code < 0 || code >= SDL_CONTROLLER_BUTTON_MAX) return 0;
    return SDL_GameControllerGetButton(h, (SDL_GameControllerButton)code) != 0;
}
static int p1_host_axis_value(void*, int axis) {
    SDL_GameController* h = g_players[0].handle;
    if (!h || axis < 0 || axis >= SDL_CONTROLLER_AXIS_MAX) return 0;
    return SDL_GameControllerGetAxis(h, (SDL_GameControllerAxis)axis);
}

static int hotkey_shortcut_down(int binding) {
    if (!g_players[0].handle || binding == 0)
        return 0;
    return psx_hotkey_pad_down(binding, 0, SDL_CONTROLLER_BUTTON_BACK,
                               p1_host_button_down, p1_host_axis_value,
                               nullptr);
}

static int savestate_menu_open = 0;
static int savestate_menu_slot = 0;
static int savestate_menu_ignore_toggle_release = 0;
static SDL_Keycode savestate_menu_open_key = 0;
static int savestate_menu_key_direction = 0;

static void savestate_menu_sync_overlay(void) {
    psx_savestate_menu_set_state(savestate_menu_open, savestate_menu_slot);
}

static void savestate_menu_close(void) {
    savestate_menu_open = 0;
    savestate_menu_key_direction = 0;
    savestate_menu_sync_overlay();
    host_osd_push("Save states closed", 800);
}

static void savestate_menu_toggle(SDL_Keycode opened_by_key) {
    if (savestate_menu_open) {
        savestate_menu_close();
        return;
    }
    savestate_menu_open = 1;
    savestate_menu_ignore_toggle_release = 1;
    savestate_menu_open_key = opened_by_key;
    savestate_menu_sync_overlay();
}

static void savestate_menu_move(int delta) {
    savestate_menu_slot += delta;
    while (savestate_menu_slot < 0)
        savestate_menu_slot += 12;
    while (savestate_menu_slot >= 12)
        savestate_menu_slot -= 12;
    savestate_menu_sync_overlay();
}

static int savestate_submit_slot(int slot, int save) {
    if (sfex_net_on()) { host_osd_push("Save states are off in netplay", 1800); return 0; }
    if (!save && !savestate_slot_exists(slot)) {
        char msg[32];
        if (slot == SAVESTATE_QUICK_SLOT)
            snprintf(msg, sizeof(msg), "No quick save exists");
        else
            snprintf(msg, sizeof(msg), "Slot %d is empty", slot + 1);
        host_osd_push(msg, 1200);
        return 0;
    }
    if (!save)
        savestate_input_guard_arm();
    if (save) {
        return savestate_request_save(slot);
    } else {
        return savestate_request_load(slot);
    }
}

static void savestate_menu_submit(int save) {
    if (savestate_submit_slot(savestate_menu_slot, save) && savestate_menu_open) {
        savestate_menu_open = 0;
        savestate_menu_sync_overlay();
    }
}

static int savestate_menu_slot_from_key(SDL_Keycode key) {
    if (key >= SDLK_1 && key <= SDLK_9)
        return (int)(key - SDLK_1);
    if (key == SDLK_0)
        return 9;
    if (key == SDLK_MINUS)
        return 10;
    if (key == SDLK_EQUALS)
        return 11;
    return -1;
}

static void savestate_menu_handle_key(SDL_Keycode key, SDL_Scancode scancode,
                                      int mod, int repeat) {
    int slot;
    if (repeat)
        return;
    if (savestate_menu_open_key && key == savestate_menu_open_key)
        return;
    slot = savestate_menu_slot_from_key(key);
    if (slot >= 0) {
        savestate_menu_slot = slot;
        savestate_menu_sync_overlay();
        return;
    }
    if (host_keymap_match_event(HOST_KEYMAP_SAVE_STATE_MENU, (int)key,
                                (int)scancode, mod) ||
        key == SDLK_ESCAPE || key == SDLK_BACKSPACE) {
        savestate_menu_close();
    } else if (key == SDLK_LEFT || key == SDLK_UP) {
        savestate_menu_key_direction = -1;
    } else if (key == SDLK_RIGHT || key == SDLK_DOWN) {
        savestate_menu_key_direction = +1;
    } else if (key == SDLK_s) {
        savestate_menu_submit(1);
    } else if (key == SDLK_l) {
        savestate_menu_submit(0);
    } else if (key == SDLK_RETURN || key == SDLK_SPACE) {
        savestate_menu_submit((mod & KMOD_SHIFT) != 0);
    }
}

static void savestate_menu_poll_nav(uint32_t now_ms) {
    static int prev_load, prev_save, prev_cancel, prev_toggle;
    static int held_dir, last_step_ms;
    int prev = 0, next = 0, load = 0, save = 0, cancel = 0;
    int dir = 0;

    uint16_t buttons = pad_buttons_for(g_players[0], 1, true);
    const int lx = p1_host_axis_value(nullptr, SDL_CONTROLLER_AXIS_LEFTX);
    const Uint8 *keys = SDL_GetKeyboardState(nullptr);
    /* Without input focus the held arrows read as released. */
    const int kb = host_hotkey_input_focused() ? 1 : 0;
    /* Merge event taps and held keyboard-as-pad arrows before stepping.
     * Moving in both the event handler and this poll skipped two slots. */
    prev = savestate_menu_key_direction < 0 || (kb && keys[SDL_SCANCODE_LEFT]) ||
        (kb && keys[SDL_SCANCODE_UP]) || !(buttons & PAD_LEFT) || !(buttons & PAD_UP) || lx < -16000;
    next = savestate_menu_key_direction > 0 || (kb && keys[SDL_SCANCODE_RIGHT]) ||
        (kb && keys[SDL_SCANCODE_DOWN]) || !(buttons & PAD_RIGHT) || !(buttons & PAD_DOWN) || lx > 16000;
    savestate_menu_key_direction = 0;
    load = !(buttons & PAD_CROSS);
    save = !(buttons & PAD_SQUARE);
    cancel = !(buttons & PAD_CIRCLE);

    const int toggle = hotkey_shortcut_down(g_hotkey_pad_save_state_menu);
    if (savestate_menu_ignore_toggle_release) {
        if (!toggle)
            savestate_menu_ignore_toggle_release = 0;
    } else if (toggle && !prev_toggle) {
        cancel = 1;
    }
    prev_toggle = toggle;

    if (load && !prev_load)
        savestate_menu_submit(0);
    if (save && !prev_save)
        savestate_menu_submit(1);
    if (cancel && !prev_cancel)
        savestate_menu_close();
    prev_load = load;
    prev_save = save;
    prev_cancel = cancel;

    if (!savestate_menu_open)
        return;

    dir = next ? +1 : prev ? -1 : 0;
    if (!dir) {
        held_dir = 0;
        return;
    }
    if (dir != held_dir || (int32_t)(now_ms - (uint32_t)last_step_ms) >= 160) {
        savestate_menu_move(dir);
        held_dir = dir;
        last_step_ms = (int)now_ms;
    }
}

static void savestate_menu_poll_toggle_buttons(void) {
    static int was_down;
    int down = hotkey_shortcut_down(g_hotkey_pad_save_state_menu);
    if (down && !was_down)
        savestate_menu_toggle(0);
    was_down = down;
}

/* Latched fast-forward: [KeyMap] TurboToggle (default F9) or the [hotkeys]
 * fast_forward_toggle_pad shortcut flips this; while set, the manual
 * fast-forward block runs exactly as if Turbo were held. Cleared by the next
 * press, so a hold-to-run Turbo release never cancels a latched run. */
static int g_manual_turbo_latched = 0;

static void fast_forward_toggle_flip(void) {
    char msg[40];
    g_manual_turbo_latched = !g_manual_turbo_latched;
    if (!g_manual_turbo_latched) {
        host_osd_push("Fast forward: off", 900);
        return;
    }
    const double mult = g_fast_forward_preference;
    snprintf(msg, sizeof(msg), "Fast forward: %.1fx (locked)", mult);
    host_osd_push(msg, 900);
}

static void fast_forward_toggle_poll_buttons(void) {
    static int was_down;
    int down = hotkey_shortcut_down(g_hotkey_pad_fast_forward_toggle);
    static int primary_was_down;
    uint8_t host_keys[SDL_NUM_SCANCODES];
    psx_keybinds_host_keys(SDL_GetKeyboardState(NULL), host_keys);
    int primary_down = (host_hotkey_input_focused() &&
        host_keymap_down(HOST_KEYMAP_TURBO, host_keys, (int)SDL_GetModState())) ||
        hotkey_shortcut_down(g_hotkey_pad_fast_forward);
    if (g_fast_forward_toggle_mode && primary_down && !primary_was_down && !down)
        fast_forward_toggle_flip();
    primary_was_down = primary_down;
    if (down && !was_down)
        fast_forward_toggle_flip();
    was_down = down;
}

static void present_paused(void) {
    if (g_gl_active) {
        /* A menu can pause before the first guest present. Give its draw
         * callback a blank host frame when no held frame exists, or input
         * handled during draw (including Resume) can never release pause. */
        if (!gl_renderer_present_hold_last()) gl_renderer_present_blank();
    } else if (sdl_renderer) {
        SDL_SetRenderDrawColor(sdl_renderer, 0, 0, 0, 255);
        SDL_RenderClear(sdl_renderer);
        if (sdl_texture && s_sw_hold_valid)
            SDL_RenderCopy(sdl_renderer, sdl_texture, &s_sw_hold_src,
                           &s_sw_hold_dst);
        host_osd_draw_sdl(sdl_renderer);
        software_present_with_telemetry(sdl_renderer);
    }
}

/* Host pause (host_overlay.h, P1). Same freeze as the save-state menu: the
 * guest is held at the vblank present, the last frame keeps presenting and
 * audio is paused, until every psx_host_pause_push() has been popped. Nothing
 * pushes unless an overlay provider is registered, so titles without one never
 * enter this loop. */
static void host_pause_service(void);  /* in-game overlay glue (P6), below */
static bool host_pause_event(const SDL_Event& ev);  /* P3: input sink */
static void toggle_fullscreen(void) {
    const int target = s_window_fullscreen.mode ? 0 : (g_fullscreen ? g_fullscreen : 1);
    if (psx_window_fullscreen_set(sdl_window, &s_window_fullscreen, target) == 0) {
        apply_present_cadence();
        host_osd_push(target ? "Fullscreen" : "Windowed", 1500);
    } else
        host_osd_push("Fullscreen change failed", 1500);
}
/* F11 also works with a menu open: it is taken before the menus see it. */
static bool f11_fullscreen_event(const SDL_Event& ev) {
    if (ev.type != SDL_KEYDOWN) return false;

    const int key = (int)ev.key.key, scan = (int)ev.key.scancode, mod = (int)ev.key.mod;

    if (key != (int)SDLK_F11 || !host_keymap_match_event(HOST_KEYMAP_FULLSCREEN, key, scan, mod))
        return false;
    if (!ev.key.repeat) toggle_fullscreen();
    return true;
}
static bool host_pause_event(const SDL_Event& ev) {
    if (steam_desktop_echo_event(ev)) return true;
    if (f11_fullscreen_event(ev)) return true;
    return psx_host_input_sink_dispatch(&ev) != 0;
}

static uint64_t s_host_vblank_serial;          /* sfex2p-port: frame step */
static uint64_t s_host_step_serial = ~0ull;
static void host_pause_loop(void) {
    /* sfex2p-port: a frame step lets the rest of this vblank and the next
     * guest frame run; the pause holds again at the next vblank. */
    if (s_host_step_serial == s_host_vblank_serial) return;
    sfex_crash_pause(1);
    sfex_audio_pause(1);
    while (psx_host_pause_depth() > 0) {
        SDL_Event ev;
        while (!g_headless && SDL_PollEvent(&ev)) {
            if (host_pause_event(ev)) continue;
            if (ev.type == SDL_QUIT) {
                sfex_closing("window closed");
                shutdown_runtime();
                std::exit(0);
            } else if (ev.type == SDL_CONTROLLERDEVICEADDED) {
                pads_changed(false);
            } else if (ev.type == SDL_CONTROLLERDEVICEREMOVED) {
                pads_changed(true);
            }
        }
        host_pause_service();
        sfex_replay_pause_tick();
        if (psx_host_pause_take_step() && psx_host_pause_depth() > 0) {
            s_host_step_serial = s_host_vblank_serial;   /* sfex2p-port */
            break;
        }
        if (!g_headless) present_paused();
        SDL_Delay(g_headless ? 1 : 8);
    }
    sfex_audio_pause(0);
    sfex_crash_pause(0);
    /* Resume the way a savestate load does: the pacer's deadline is now in
     * the past, and without a re-anchor it pays the pause back as up to ~12
     * unpaced frames (a visible catch-up burst). Re-anchor presentation and
     * the FPS baseline, resync guest-cycle audio budgeting, and hold dynamic
     * resolution so the pause's wall time is not read as an overrun. */
    present_session_reset();
    sfex_audio_restart();
    /* Swallow the still-held resume press so it doesn't reach the game. */
    savestate_input_guard_arm();
}

/* Freeze guest in vblank present while the save-state slot menu is open. */
static void savestate_menu_host_pause_loop(void) {
    sfex_crash_pause(1);
    while (savestate_menu_open) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                sfex_closing("window closed");
                shutdown_runtime();
                std::exit(0);
            } else if (ev.type == SDL_CONTROLLERDEVICEADDED) {
                pads_changed(false);
            } else if (ev.type == SDL_CONTROLLERDEVICEREMOVED) {
                pads_changed(true);
            } else if (ev.type == SDL_KEYDOWN) {
                const SDL_Keymod mod = ev.key.mod;
                const SDL_Keycode key = ev.key.key;
                const SDL_Scancode scancode = ev.key.scancode;
                const int repeat = ev.key.repeat ? 1 : 0;

                savestate_menu_handle_key(key, scancode, (int)mod, repeat);
            } else if (ev.type == SDL_KEYUP) {
                const SDL_Keycode key = ev.key.key;

                if (savestate_menu_open_key == key)
                    savestate_menu_open_key = 0;
            }
        }
        savestate_menu_poll_nav((uint32_t)SDL_GetTicks());
        present_paused();
        SDL_Delay(8);
    }
    sfex_crash_pause(0);
    /* Swallow the close press; a just-queued save must not snapshot it. */
    savestate_input_guard_arm();
}

/* Move controller 1 to console Port 2, or back. Held buttons are
 * released, as after a pad reconnect. */
static void controller_port_swap_toggle(void) {
    g_controller_ports_swapped = !g_controller_ports_swapped;
    controller_port_swap_sync();
    savestate_input_guard_arm();
    host_osd_push(g_controller_ports_swapped ? "Controller 1 is in console port 2"
                                             : "Controller 1 is in console port 1",
                  1800);
}

static void recover_disconnected_controllers() {
    static uint64_t last_retry_ms = 0;
    const uint64_t now_ms = SDL_GetTicks64();
    for (int s = 0; s < PSX_MAX_PLAYERS; ++s) {
        const PlayerInput& p = g_players[s];
        const bool attached = p.handle && SDL_GameControllerGetAttached(p.handle);
        if (!psx_controller_recovery_needed(p.kind == 2, p.handle != nullptr,
                                             attached, now_ms, last_retry_ms))
            continue;
        if (p.handle)
            std::fprintf(stderr, "sfex: detached controller slot=%d instance=%d; recovering\n",
                         s + 1, (int)p.instance);
        last_retry_ms = now_ms;
        pads_changed(false);
        break;
    }
}

static bool drain_host_events() {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (steam_desktop_echo_event(ev)) continue;
        if (f11_fullscreen_event(ev)) continue;
        /* In-game overlay provider sees events first (host_overlay.h P3). */
        if (psx_host_input_sink_dispatch(&ev)) continue;
        if (ev.type == SDL_QUIT) {
            sfex_closing("window closed");
            shutdown_runtime();
            std::exit(0);
        } else if (ev.type == SDL_CONTROLLERDEVICEADDED) {
            pads_changed(false);
        } else if (ev.type == SDL_CONTROLLERDEVICEREMOVED) {
            bool ours = false;
            for (int s = 0; s < PSX_MAX_PLAYERS; s++) {
                if (ev.gdevice.which == g_players[s].instance) { ours = true; break; }
            }
            if (ours) {
                pads_changed(true);
            }
        } else if (ev.type == SDL_KEYDOWN) {
            const SDL_Keymod mod = ev.key.mod;
            const SDL_Keycode key = ev.key.key;
            const SDL_Scancode scancode = ev.key.scancode;
            const int key_repeat = ev.key.repeat ? 1 : 0;

            if (!key_repeat &&
                     host_keymap_match_event(HOST_KEYMAP_SAVE_STATE_MENU,
                                             (int)key, (int)scancode,
                                             (int)mod)) {
                savestate_menu_toggle(key);
            }
            else if (!key_repeat &&
                     (host_keymap_match_event(HOST_KEYMAP_QUICK_SAVE,
                                              (int)key, (int)scancode, (int)mod) ||
                      host_keymap_match_event(HOST_KEYMAP_QUICK_LOAD,
                                              (int)key, (int)scancode, (int)mod))) {
                const int save = host_keymap_match_event(HOST_KEYMAP_QUICK_SAVE,
                                                        key, scancode, mod);
                const int load = host_keymap_match_event(HOST_KEYMAP_QUICK_LOAD,
                                                        key, scancode, mod);
                if (save && load)
                    host_osd_push("Quick save/load bindings conflict", 2000);
                else
                    savestate_submit_slot(SAVESTATE_QUICK_SLOT, save);
            }
            else if (!key_repeat &&
                     host_keymap_match_event(HOST_KEYMAP_TURBO_TOGGLE,
                                             (int)key, (int)scancode,
                                             (int)mod)) {
                fast_forward_toggle_flip();
            }
            else if (!key_repeat &&
                     host_keymap_match_event(HOST_KEYMAP_DISPLAY_PERF,
                                             (int)key, (int)scancode,
                                             (int)mod)) {
                fps_telemetry_toggle();
            }
            else if (!key_repeat &&
                     host_keymap_match_event(HOST_KEYMAP_SCANLINES,
                                             (int)key, (int)scancode,
                                             (int)mod)) {
                psx_video_set_scanlines(g_video_scanlines ? 0 : 1,
                                        g_video_scanline_strength);
                char msg[48];
                std::snprintf(msg, sizeof(msg), "Scanlines %s",
                              g_video_scanlines ? "on" : "off");
                host_osd_push(msg, 1200);
            }
            /* Host volume: config.ini [KeyMap] VolumeUp/VolumeDown
             * (defaults: keypad +/-). 5% steps; shows right-side bar. */
            else if (host_keymap_match_event(HOST_KEYMAP_VOLUME_UP,
                                              (int)key, (int)scancode,
                                              (int)mod)) {
                host_volume_adjust(+5);
            } else if (host_keymap_match_event(HOST_KEYMAP_VOLUME_DOWN,
                                                (int)key, (int)scancode,
                                                (int)mod)) {
                host_volume_adjust(-5);
            }
            /* Fullscreen toggle: Alt+Enter (F11 has its own handler). Toggles between
             * windowed and the CONFIGURED tri-state mode (g_fullscreen: 1
             * borderless desktop fullscreen keeping the desktop resolution
             * and letterboxing the image, or 2 exclusive fullscreen — a
             * real display-mode change). Track the selected live mode:
             * borderless deliberately leaves SDL's fullscreen bit clear. */
            else if (!key_repeat &&
                     host_keymap_match_event(HOST_KEYMAP_FULLSCREEN,
                                             (int)key, (int)scancode,
                                             (int)mod)) {
                toggle_fullscreen();
            }
        }
    }
    return true;
}

static const char *g_replay_cli_path = nullptr;
static SfexNetConfig s_net = { SFEX_NET_DIRECT, nullptr, nullptr, nullptr, 0, -1, 6, nullptr };
static bool s_net_wanted;
/* sfex2p-port: this start loads a replay or a save state of its own. */
extern "C" int psx_starts_from_file(void) {
    return g_replay_cli_path != nullptr;
}
static const char *g_replay_cli_verdict = nullptr;
static bool g_replay_cli_fast = false;
static std::string s_replay_saved_settings;
static const CPUState *s_replay_cpu = nullptr;

extern "C" void replay_host_osd(const char *text, int ms) {
    std::fprintf(stdout, "replay_osd: %s\n", text);
    std::fflush(stdout);
    host_osd_push(text, ms);
}

extern "C" int replay_host_identity(ReplayIdentity *id, char *why, size_t cap) {
    return replay_identity_current(id, 0, 0, why, cap);
}

extern "C" int replay_host_load_anchor(const void *data, size_t size) {
    return savestate_request_load_blob_quiet(data, size);
}
extern "C" int replay_host_take_load_result(void) {
    if (savestate_take_load_completed()) return 1;
    if (savestate_take_load_failed()) return -1;
    return 0;
}

static std::string replay_mods_fingerprint(void) {
    std::string out;
    for (char c : sfex_options_fingerprint())
        if (c >= 0x21 && c <= 0x7e && out.size() < 200) out.push_back(c);
    return out.empty() ? std::string("none") : out;
}

static std::string replay_settings_capture(void) {
    char text[1024];
    std::snprintf(text, sizeof(text),
                  "cd_speed=1\ncd_instant_rate=0\nturbo_loads=0\nturbo_load_wall=0\n"
                  "p1_connected=%d\np1_config_capable=%d\nmods=%s\n"
                  "cd_game_speed=1\nauto_skip_fmv=0\nidle_skip=0\n"
                  "p1_analog=%d\np2_connected=%d\np2_config_capable=%d\np2_analog=%d\n",
                  sio_get_pad_connected(0), sio_get_pad_config_capable(0), replay_mods_fingerprint().c_str(),
                  sio_get_pad_analog(0),
                  sio_get_pad_connected(1), sio_get_pad_config_capable(1), sio_get_pad_analog(1));
    return text;
}

static void replay_settings_apply_text(const char *text, char *differs, size_t cap) {
    if (differs && cap) differs[0] = 0;
    for (const char *p = text ? text : ""; *p;) {
        const char *end = std::strchr(p, '\n');
        const std::string line = end ? std::string(p, (size_t)(end - p)) : std::string(p);
        p = end ? end + 1 : p + line.size();
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        const int v = std::atoi(value.c_str());
        bool ok = true;
        if (key == "p1_connected" || key == "p2_connected") sio_set_pad_connected(key[1] - '1', v ? 1 : 0);
        else if (key == "p1_config_capable" || key == "p2_config_capable")
            sio_set_pad_config_capable(key[1] - '1', v ? 1 : 0);
        else if (key == "p1_analog" || key == "p2_analog") {
            /* A type change resets the pad's config latch: apply only a change. */
            const int slot = key[1] - '1';
            if (sio_get_pad_analog(slot) != v) sio_set_pad_type(slot, v, 0x80, 0x80, 0x80, 0x80);
        }
        else if (key == "mods") ok = value == replay_mods_fingerprint();
        else ok = false;
        if (!ok && differs && cap) {
            const size_t n = std::strlen(differs);
            std::snprintf(differs + n, cap - n, "%s%s", n ? ", " : "", key == "mods" ? "enabled mods" : key.c_str());
        }
    }
}

extern "C" void replay_host_settings_apply(const char *settings, char *differs, size_t cap) {
    s_replay_saved_settings = replay_settings_capture();
    replay_settings_apply_text(settings, differs, cap);
}
extern "C" void replay_host_settings_restore(void) {
    replay_settings_apply_text(s_replay_saved_settings.c_str(), nullptr, 0);
}

static_assert(MEMCARD_SIZE == REPLAY_FILE_CARD_BYTES, "replay card images are whole cards");
extern "C" int replay_host_cards_install(const uint8_t *images, uint32_t mask) {
    if (memcard_replay_begin(images, mask) != 0) return 0;
    return 1;
}
extern "C" void replay_host_cards_restore(void) {
    memcard_replay_end();
}

extern "C" const uint8_t *replay_host_ram(void) { return g_psx_ram; }
extern "C" uint64_t replay_host_cycle(void) { return psx_cycle_count; }
extern "C" int replay_host_state_digest(uint32_t out[4]) {
    if (!s_replay_cpu) return 0;
    out[0] = netplay_core_digest(s_replay_cpu);
    out[1] = netplay_av_digest();
    out[2] = netplay_aux_digest();
    out[3] = netplay_baseline_ext_digest();
    return 1;
}

extern "C" int replay_host_can_record(char *why, size_t cap) {
    char slot0[600];
    if (!savestate_slot_path(0, slot0, sizeof(slot0))) {
        std::snprintf(why, cap, "save states are not available for this game"); return 0;
    }
    return 1;
}
extern "C" int replay_host_recording_input_contract(uint64_t *profile, char *why, size_t cap) {
    return replay_sio_input_contract(profile, why, cap);
}
extern "C" int replay_host_request_anchor(void) { return savestate_request_anchor(); }
extern "C" int replay_host_take_anchor(uint8_t **data, size_t *size, uint8_t *cards, uint32_t *mask) {
    return savestate_take_anchor(data, size, cards, mask);
}
extern "C" void replay_host_settings_capture(char *out, size_t cap) {
    std::snprintf(out, cap, "%s", replay_settings_capture().c_str());
}

/* P1 as the host would deliver it this frame, for takeover. */
static void replay_live_p1(uint16_t *buttons, uint8_t sticks[4]) {
    std::memset(sticks, 0x80, 4);
    if (g_headless || !capture_pad(0, buttons)) *buttons = 0xFFFFu;
}

static void replay_exit(int status, const char *origin) {
    std::fflush(stdout);
    sfex_closing(origin);
    sfex_rollback_report();
    std::exit(status);
}

extern "C" int replay_host_fast_forward(void) { return g_manual_turbo_latched; }
extern "C" void replay_host_set_fast_forward(int enabled) { g_manual_turbo_latched = enabled; }
extern "C" void replay_host_exit(int status, const char *origin) { replay_exit(status, origin); }

static std::string net_player_name(void);
static void replay_frame_boundary(void) {
    if (s_net_wanted && psx_mod_game_started()) {
        static std::string name;
        s_net_wanted = false;
        name = net_player_name();
        s_net.name = name.c_str();
        sfex_net_start(&s_net);
    }
    if (!replay_frontend_configured()) {
        ReplayFrontendConfig c{};
        c.record_boot_anchor = 0;
        c.play_path = g_replay_cli_path;
        c.verdict_path = g_replay_cli_verdict;
        c.record_path = nullptr;
        c.record_boot = (replay_recording_requested());
        c.exit_at_end = sfex_rollback_testing() != 0;
        c.fast_play = g_replay_cli_fast;
        c.record_at = -1;
        c.record_frames = 0;
        replay_frontend_configure(&c);
    }
    uint16_t live, b;
    uint8_t sticks[4], out[4];
    live = 0xFFFFu; std::memset(sticks, 0x80, sizeof sticks);
    if (replay_session_state() == REPLAY_LOADING || replay_session_state() == REPLAY_PLAYING)
        replay_live_p1(&live, sticks);
    if (replay_frontend_prepare(live, sticks, &b, out)) {
        g_replay_p1_buttons = b;
        std::memcpy(g_replay_p1_sticks, out, 4);
    }
}

static void replay_record_sampled_input(void) {
    uint8_t sticks[4];
    if (replay_session_two_players()) {      /* sfex2p-port: P2 of this boundary */
        sio_get_pad_sticks(1, sticks);
        replay_session_note_p2(sio_get_pad_buttons_slot(1), sticks);
    }
    sio_get_pad_sticks(0, sticks);
    replay_frontend_observe(sio_get_pad_buttons_slot(0), sticks);
}

/* Esperando al rival: la ventana sigue viva, el juego no avanza. */
extern "C" void sfex_host_net_wait(unsigned waited_ms) {
    static uint64_t last;
    const uint64_t now = SDL_GetTicks();
    SDL_Delay(1);
    if (g_headless || now - last < 16u) return;
    last = now;
    drain_host_events();
    if (waited_ms > 500u) {              /* que se vea por que esta quieto */
        host_osd_push("Netplay: waiting for the other player", 300);
        present_paused();
    }
    sfex_crash_pause(1);                 /* no es que el juego se haya trabado */
    sfex_crash_pause(0);
}
/* El menu: se puede abrir una sala o buscar una? */
extern "C" int sfex_net_can_start(void) { return psx_mod_game_started() && replay_session_state() != REPLAY_PLAYING; }
extern "C" int sfex_host_at_mode_select(void) {
    return psx_mod_read_byte(0x801DDEBDu) == 4 && psx_mod_read_byte(0x800D0553u) == 0;    /* docs/RAM_MAP.md */
}

/* sfex2p-port: see host_overlay.h. */
static int s_host_hold_image = 0;
extern "C" void psx_host_hold_image(int vblanks) { s_host_hold_image = vblanks > 0 ? vblanks : 0; }

static bool host_slow_hold(void) {
    const int pct = psx_host_speed_percent();
    if (pct >= 100 || psx_host_pause_depth() > 0 ||
        g_frame_period_ms <= 0.0)
        return true;
    const double hold_ms = g_frame_period_ms * (100.0 / (double)pct - 1.0);
    const uint64_t freq = SDL_GetPerformanceFrequency();
    const uint64_t until = SDL_GetPerformanceCounter() + (uint64_t)((double)freq * hold_ms / 1000.0);
    sfex_crash_pause(1);
    while (SDL_GetPerformanceCounter() < until && psx_host_pause_depth() == 0 &&
           psx_host_speed_percent() < 100) {
        if (!drain_host_events()) { sfex_crash_pause(0); return false; }
        host_pause_service();
        SDL_Delay(1);
    }
    sfex_crash_pause(0);
    present_session_reset();
    sfex_audio_restart();
    return true;
}

/* La imagen del cuadro que el juego acaba de terminar. */
static void show_frame(void) {
    if (s_host_hold_image > 0) {
        s_host_hold_image--;
        return;
    }

    /* ---- Display from our VRAM ---- */
    GpuDisplayInfo di;
    gpu_get_display_info(&di);
    if (s_force_present_after_load && g_gl_active)
        gl_renderer_flush_cpu_uploads();
    if (di.disabled || di.width == 0 || di.height == 0) {
        /* After savestate load, always restage once even if we blanked
         * earlier in the session -- otherwise the window keeps a stale
         * pre-load frame while vblanks (and FPS) keep advancing. */
        if (!s_disabled_frame_presented || s_force_present_after_load) {
            s_disabled_frame_presented = true;
            s_force_present_after_load = false;
            if (g_gl_active) {
                gl_renderer_present_blank();
            } else {
                if (!sdl_renderer && ensure_sw_sdl_present() != 0)
                    return;
                if (sdl_renderer) {
                    SDL_SetRenderDrawColor(sdl_renderer, 0, 0, 0, 255);
                    SDL_RenderClear(sdl_renderer);
                    host_osd_draw_sdl(sdl_renderer);
                    software_present_with_telemetry(sdl_renderer);
                }
            }
        }
        return;
    }
    s_disabled_frame_presented = false;
    s_force_present_after_load = false;
    if (g_gl_active) {
        const uint64_t began = SDL_GetPerformanceCounter();
        gl_renderer_present_vram((int)di.display_x, (int)di.display_y, (int)di.width, (int)di.height,
                                 g_video_aa ? 1 : 0);
        g_sfex_show_ms += (double)(SDL_GetPerformanceCounter() - began) * 1000.0 / (double)SDL_GetPerformanceFrequency();
        return;
    }

    /* Drawn by the CPU: one texture the size of the picture, stretched to the window. */
    const int tex_scale = g_video_scale;
    const int src_w = (int)di.width * tex_scale, src_h = (int)di.height * tex_scale;
    if ((!sdl_renderer || !sdl_texture) && ensure_sw_sdl_present() != 0) return;
    if (!ensure_sdl_pixel_buf_capacity((size_t)src_w * (size_t)src_h) ||
        ensure_sdl_present_texture(src_w, src_h) != 0) return;
    {
    sfex_soft_picture(sdl_pixel_buf, src_w * (int)sizeof(uint32_t),
                      (int)di.display_x, (int)di.display_y, (int)di.width, (int)di.height);
    SDL_Rect src = { 0, 0, src_w, src_h };
    SDL_UpdateTexture(sdl_texture, &src, sdl_pixel_buf, src_w * (int)sizeof(uint32_t));
    /* One black row below, or linear sampling blends the bottom edge with old texels. */
    if (src_h < sdl_texture_height) {
        const std::vector<uint32_t> black((size_t)src_w, 0xFF000000u);
        SDL_Rect pad = { 0, src_h, src_w, 1 };
        SDL_UpdateTexture(sdl_texture, &pad, black.data(), src_w * (int)sizeof(uint32_t));
    }
    SDL_Rect dst = { 0, 0, g_logical_w, 480 * tex_scale };
    SDL_SetRenderDrawColor(sdl_renderer, 0, 0, 0, 255);
    SDL_RenderClear(sdl_renderer);
    SDL_RenderCopy(sdl_renderer, sdl_texture, &src, &dst);
    host_osd_draw_sdl(sdl_renderer);
    s_sw_hold_src = src;
    s_sw_hold_dst = dst;
    s_sw_hold_valid = 1;

    /* Vsync self-heal. PRESENTVSYNC is only armed when driver vsync owns
     * cadence; the wall-clock pacer otherwise holds 59.94 Hz. Under some
     * driver states (observed: NVIDIA GL with the swap queue wedged)
     * SwapBuffers blocks ~1.5 s per present, dragging the whole
     * emulation to ~0.7 fps for minutes (freeze dump 1781045865:
     * 8/8 main-thread samples inside wglSwapBuffers). If presents
     * block pathologically several times in a row, drop driver vsync
     * for the rest of the session; wall-clock pacing takes over. */
    {
        const Uint64 t0 = SDL_GetPerformanceCounter();
        software_present_with_telemetry(sdl_renderer);
        const Uint64 t1 = SDL_GetPerformanceCounter();
        const Uint64 freq = SDL_GetPerformanceFrequency();
        const Uint64 present_ms = (t1 >= t0 && freq) ? ((t1 - t0) * 1000u) / freq : 0;
        if (!psx_present_vsync_disabled() && present_ms > 250) {
            if (psx_present_note_slow() >= 3 &&
                SDL_RenderSetVSync(sdl_renderer, 0) == 0) {
                psx_present_disable_vsync();
            }
        }
    }
    }
}

static void present_frame(void) {
    sfex_lag_frame();
    ++s_host_vblank_serial;
    /* The guest just finished the previous input frame. A clean quit during
     * this host boundary can keep its exact terminal state until new input. */
    struct ReplayTerminalBoundary {
        ReplayTerminalBoundary() { s_replay_terminal_boundary = true; }
        ~ReplayTerminalBoundary() { s_replay_terminal_boundary = false; }
    } replay_terminal_boundary;
    /* Guest quantum for this vblank is complete. Drop top-level-resume armed
     * by any resume_at (savestate / selfcheck / RB) during that quantum — the
     * next tick has a live native chain under its dispatch again. */
    psx_scheduler_top_level_resume_clear();

    s_frame_count++;

    if (s_fps_on) {
        const Uint64 now = SDL_GetPerformanceCounter();
        const Uint64 frequency = SDL_GetPerformanceFrequency();
        if (!s_fps_last_time) {
            s_fps_last_time = now;
            s_fps_last_frame = s_frame_count;
            if (sdl_window && s_fps_base_title.empty()) {
                const char *title = SDL_GetWindowTitle(sdl_window);
                if (title) s_fps_base_title = title;
            }
        } else if (frequency && now - s_fps_last_time >= frequency) {
            const double seconds = (double)(now - s_fps_last_time) / (double)frequency;
            const double fps = (double)(s_frame_count - s_fps_last_frame) / seconds;
            const double speed = fps * PSX_FRAME_PERIOD_MS / 1000.0;
            if (!g_headless && sdl_window) {
                char title[256];
                    snprintf(title, sizeof(title), "%s  [Game %.0f fps %.2fx]",
                             s_fps_base_title.c_str(), fps, speed);
                {
                    double sfps;
                    unsigned hitch, worst;
                    sfex_present_rate(&sfps, &hitch, &worst);
                    size_t l = strlen(title);
                    snprintf(title + l, sizeof(title) - l, " [Present %.1f fps, %u hitch, max %u ms]",
                             sfps, hitch, worst);
                }
                SDL_SetWindowTitle(sdl_window, title);
            }
            if (!g_headless) {
                char osd[96];
                    snprintf(osd, sizeof(osd), "Game %.0f FPS  %.2fx",
                             fps, speed);
                const size_t used = strlen(osd);
                if (used + 3 < sizeof osd && sfex_net_on()) {
                    osd[used] = osd[used + 1] = ' ';
                    if (!sfex_net_status(osd + used + 2, sizeof osd - used - 2)) osd[used] = 0;
                }
                host_osd_set_status(osd);
            }
            std::fprintf(stderr, "[FPS] game: %.1f fps (%.2fx) | frames: %llu\n",
                         fps, speed, (unsigned long long)s_frame_count);
            std::fflush(stderr);
            s_fps_last_time = now;
            s_fps_last_frame = s_frame_count;
        }
    }

    if (!g_headless) {
        /* Pump SDL events to prevent window freeze. */
        if (!drain_host_events()) return;
        host_pause_service();
        recover_disconnected_controllers();
        savestate_menu_poll_toggle_buttons();
        fast_forward_toggle_poll_buttons();
        if (savestate_menu_open)
            savestate_menu_host_pause_loop();
        if (psx_host_pause_depth() > 0 && !psx_netplay_active())
            host_pause_loop();
        if (!host_slow_hold()) return;
    }
    if (g_headless && psx_host_pause_depth() > 0)
        host_pause_loop();

    s_replay_terminal_boundary = false;
    replay_frame_boundary();
    sample_pad_into_sio();
    replay_record_sampled_input();
    if (!g_headless) update_controller_rumble();

    memcard_service();   /* sfex2p-port: pending save files */
    if (sfex_rewind_pending()) return;   /* se vuelve atras: este cuadro no se muestra */

    bool manual_turbo_requested = false;
    const int title_speed = psx_host_speed_percent();
    {
        const Uint8* keys = SDL_GetKeyboardState(NULL);
        uint8_t host_keys[SDL_NUM_SCANCODES];
        psx_keybinds_host_keys(keys, host_keys);
        const bool kb_turbo = host_hotkey_input_focused() &&
            host_keymap_down(HOST_KEYMAP_TURBO, host_keys, (int)SDL_GetModState()) &&
            !steam_desktop_echo_guard();
        manual_turbo_requested = !psx_netplay_active() && (g_manual_turbo_latched || (!g_fast_forward_toggle_mode &&
            (kb_turbo || hotkey_shortcut_down(g_hotkey_pad_fast_forward))));
    }

    /* En camara lenta o rapida, sin sonido. */
    sfex_audio_frame(title_speed != 100 || sfex_rewind_busy());

    if (g_headless) {
        return;
    }

    refresh_host_display_cadence(0, 0);

    bool manual_turbo_active = false;

    /* Adelantar: se muestra un cuadro de cada tantos. */
    {
        static int turbo_skip = 0;
        static int turbo_was_down = 0;
        if (manual_turbo_requested || title_speed > 100) {
            const double mult = manual_turbo_requested ? g_fast_forward_preference
                                                       : (double)title_speed / 100.0;
            const int present_every = (int)std::ceil(mult);
            manual_turbo_active = true;
            if (manual_turbo_requested && !turbo_was_down && !g_manual_turbo_latched) {
                char msg[40];
                snprintf(msg, sizeof(msg), "Fast forward: %.1fx", mult);
                host_osd_push(msg, 900);
            }
            turbo_was_down = 1;
            if (mult >= 1.0 && g_frame_period_ms > 0.0) {
                sfex_pace(&s_next_frame, g_frame_period_ms / (double)mult);
            }
            turbo_skip = (turbo_skip + 1) % present_every;
            if (turbo_skip != 0) {
                return;  /* skip render this frame */
            }
        } else {
            turbo_skip = 0;
            turbo_was_down = 0;
        }
    }

    {
        /* Primero la imagen y despues la espera: lo que se apreto se ve apenas esta calculado, no un
         * cuadro despues. Con "Low latency input" apagado, al reves (cuadros mas parejos). */
        if (g_low_latency_input) { show_frame(); sfex_lag_shown(); }
        if (!manual_turbo_active && present_should_wall_pace()) {
            sfex_pace(&s_next_frame, g_frame_period_ms * sfex_net_pace());
        }

        if (g_low_latency_input) {
            SDL_GameControllerUpdate();  /* refresh pad state after the wait */
            SDL_PumpEvents(); // retain native timing when no policy exists
            sample_pad_into_sio();
            /* sfex2p-port: the guest reads these words, not the early sample. */
            {
                uint8_t s1[4], s2[4];
                sio_get_pad_sticks(0, s1);
                sio_get_pad_sticks(1, s2);
                replay_session_amend_boundary(sio_get_pad_buttons_slot(0), s1,
                                              sio_get_pad_buttons_slot(1), s2);
            }
        }
        sfex_lag_read();
        if (!g_low_latency_input) { show_frame(); sfex_lag_shown(); }
    }

}

/* ---- Live video apply (host_overlay.h P4) ------------------------------- */
static std::filesystem::path g_overlay_settings_path;  /* settings.toml */

static PsxHostVideoSettings video_now(void) {
    return { s_window_fullscreen.mode, g_video_renderer, g_video_internal_res, g_video_vsync };
}

/* Lo que se cambio en el menu: se aplica ahora y se guarda. Quien dibuja, al reiniciar. */
static void video_apply(const PsxHostVideoSettings& next) {
    const PsxHostVideoSettings now = video_now();
    if (next.fullscreen != now.fullscreen &&
        psx_window_fullscreen_set(sdl_window, &s_window_fullscreen, next.fullscreen) == 0)
        apply_present_cadence();
    if (next.vsync != now.vsync && next.vsync >= -1 && next.vsync <= 2) {
        g_video_vsync = next.vsync;
        apply_present_cadence();
    }
    SfexSettings us = SfexSettings::load(g_overlay_settings_path);
    if (next.internal_resolution != now.internal_resolution && next.internal_resolution != PSX_IR_UNSET) {
        g_video_internal_res = next.internal_resolution;
        const int before = g_video_scale;
        int applied = 0;
        if (g_gl_active && gl_renderer_internal_scale_live_capable()) {
            apply_internal_resolution(match_display_px_h(sdl_window));
            applied = gl_renderer_set_internal_scale_live(g_video_scale);
        }
        g_video_scale = applied ? applied : before;
        if (applied) std::fprintf(stdout, "sfex: internal scale %dx (live)\n", applied);
        else std::fprintf(stdout, "sfex: the internal resolution changes when the game restarts\n");
        if (const char* id = psx_ir_id_for(next.internal_resolution)) us.set("video.internal_resolution", id);
    }
    us.set("video.fullscreen", std::to_string(next.fullscreen));
    us.set("video.vsync", next.vsync == 0 ? "off" : next.vsync < 0 ? "adaptive" : next.vsync == 2 ? "vrr" : "on");
    us.set("video.renderer", next.renderer ? "opengl" : "software");
    (void)us.save(g_overlay_settings_path);
}

static std::string g_session_disc_fp;
static std::filesystem::path g_launcher_disc_path;

namespace {
}

/* [timing] guest_cycle_scale_gate reader: main RAM only, side-effect free
 * (aligned little-endian word of the given size). */
extern "C" uint8_t* memory_get_ram_ptr(void);

#include <mutex>

/* main()'s arguments, for the in-game menu's seamless relaunch. */
static int g_main_argc = 0;
static char** g_main_argv = nullptr;

namespace {
std::mutex g_ovl_mu;
const PsxMenuProvider* g_ovl = nullptr;   /* attached provider */
bool g_ovl_on = false;
std::atomic<int> g_ovl_pause_wanted{0};
bool g_ovl_pause_held = false;
std::atomic<int> g_ovl_reload_binds{0};
std::atomic<int> g_ovl_exit{0};            /* PSX_MENU_EXIT_* + 1; 0 = none */
std::atomic<int> g_ovl_state_req{0};       /* menu save/load: slot + 1, | 0x100 = save; 0 = none */
bool g_ovl_video_pending = false;
PsxHostVideoSettings g_ovl_video_post{};
PsxHostVideoSettings g_ovl_video_current{};

/* Only the main thread reads live runtime state. Provider draw callbacks
 * consume a coherent snapshot under the same mutex as their posted edits. */
int mh_netplay_active(void) { return psx_netplay_active(); }
void mh_refresh_snapshot() {
    const PsxHostVideoSettings current = video_now();
    std::lock_guard<std::mutex> lk(g_ovl_mu);
    g_ovl_video_current = current;
}

bool g_ovl_devices_pending = false;
MenuDevices g_ovl_devices{};

std::string g_ovl_argv0, g_ovl_name, g_ovl_keybinds;

bool ovl_open(void) { return g_ovl && g_ovl->is_open && g_ovl->is_open(g_ovl->ctx); }

int mh_set_paused(int paused) {
    if (paused && sfex_net_on()) return 0;
    g_ovl_pause_wanted = paused ? 1 : 0;
    return 1;
}
void mh_video_get(PsxHostVideoSettings* out) {
    if (!out) return;
    std::lock_guard<std::mutex> lk(g_ovl_mu);
    *out = g_ovl_video_current;
}
int mh_video_apply(const PsxHostVideoSettings* next) {
    std::lock_guard<std::mutex> lk(g_ovl_mu);
    g_ovl_video_post = *next;
    g_ovl_video_pending = true;
    return next->renderer != g_ovl_video_current.renderer;
}
struct OvlModSet { std::string p, f, o, v; };
std::vector<OvlModSet> g_ovl_mod_posts;
int mh_mod_set(const char* p, const char* f, const char* o, const char* v) {
    if (!p || !f || !v || psx_netplay_active()) return 0;    /* cambian el juego: en red, los dos iguales */
    std::lock_guard<std::mutex> lk(g_ovl_mu);
    g_ovl_mod_posts.push_back({p, f, o ? o : "", v});
    return o ? psx_mod_option_live_capable(p, f) : 0;
}
void mh_reload_bindings(void) { g_ovl_reload_binds = 1; }
void mh_request_exit(int how) {
    g_ovl_exit = (how < PSX_MENU_EXIT_QUIT || how > PSX_MENU_EXIT_RELAUNCH ? PSX_MENU_EXIT_QUIT : how) + 1;
}
/* Save states from the menu: the hotkey menu's slots and rules
 * (savestate_submit_slot), applied on the main thread. */
int mh_state_slot_count(void) { return SAVESTATE_SLOTS; }
int mh_state_available(void) {
    return mh_netplay_active() ? 0 : 1;
}
int mh_state_info(int slot, long long* mtime) {
    if (slot < 0 || slot >= SAVESTATE_SLOTS || !savestate_slot_exists(slot)) return 0;
    int64_t t = 0;
    if (mtime) *mtime = savestate_slot_mtime(slot, &t) ? (long long)t : 0;
    return 1;
}
int mh_state_thumb(int slot, unsigned* argb, int w, int h) {
    if (slot < 0 || slot >= SAVESTATE_SLOTS || !argb || w <= 0 || h <= 0) return 0;
    return savestate_read_thumb(slot, reinterpret_cast<uint32_t*>(argb), w, h);
}
int mh_state_request(int slot, int save) {
    if (slot < 0 || slot >= SAVESTATE_SLOTS || !mh_state_available()) return 0;
    if (!save && !savestate_slot_exists(slot)) return 0;
    g_ovl_state_req = (slot + 1) | (save ? 0x100 : 0);
    return 1;
}
int mh_state_save(int slot) { return mh_state_request(slot, 1); }
int mh_state_load(int slot) { return mh_state_request(slot, 0); }
void mh_devices_get(MenuDevices* out) {
    for (int i = 0; i < PSX_MAX_PLAYERS; ++i) {
        const PlayerInput& p = g_players[i];
        out->kind[i] = p.adopted_pad ? 1 : p.kind;      /* un control prestado al teclado no se guarda */
        std::snprintf(out->guid[i], sizeof out->guid[i], "%s", p.guid);
        out->instance[i] = p.preferred_instance;
    }
}
void mh_devices_set(const MenuDevices* next) {
    std::lock_guard<std::mutex> lk(g_ovl_mu);
    g_ovl_devices = *next;
    g_ovl_devices_pending = true;
}
void mh_info(MenuInfo* out) {
    out->title = g_ovl_name.c_str();
    out->keybinds_path = g_ovl_keybinds.c_str();
    out->pages = sfex_settings_menu(g_overlay_settings_path, sfex_options_pages());
}

/* Session rows of the in-game menu (PsxMenuHost session_*): window size,
 * volume, the controller 1 port and a same-disc reinsert. The provider may
 * call from its draw thread, so a change is posted here and applied on the
 * main thread at the next host_pause_service; until then get answers the
 * posted value, so the row does not jump back. */
std::atomic<int> g_ovl_sess_scale{0}, g_ovl_sess_volume{-1}, g_ovl_sess_port{-1};
/* Restart game: the next relaunch is a cold boot. */
std::atomic<int> g_ovl_restart_cold{0};
/* sfex2p-port: value 2 asks for it without a new process (same window). */
std::atomic<int> g_ovl_restart_warm{0};
/* Bordes suaves y tramado, que se ven al momento. La fila contesta el valor pedido hasta que
 * se aplica. */
bool ovl_look_row(int setting) {
    return setting == PSX_MENU_SESSION_ANTIALIASING || setting == PSX_MENU_SESSION_DITHERING;
}
std::atomic<int> g_ovl_look_posted[PSX_MENU_SESSION_DITHERING + 1];
std::atomic<bool> g_ovl_look_posted_init{false};
void ovl_look_posted_reset(void) {
    for (auto& v : g_ovl_look_posted) v = -1;
    g_ovl_look_posted_init = true;
}
std::atomic<int> g_ovl_sess_aa{-1}, g_ovl_sess_dither{-1};
int ovl_look_get(int setting, int* out) {
    if (!g_ovl_look_posted_init || !ovl_look_row(setting)) return 0;
    const int posted = g_ovl_look_posted[setting].load();
    *out = posted >= 0 ? posted : setting == PSX_MENU_SESSION_ANTIALIASING ? g_video_post_aa : gl_renderer_dithering();
    return 1;
}
int ovl_look_set(int setting, int value) {
    if (!g_ovl_look_posted_init || !ovl_look_row(setting) || value < 0 || value > 2) return 0;
    (setting == PSX_MENU_SESSION_ANTIALIASING ? g_ovl_sess_aa : g_ovl_sess_dither) = value;
    g_ovl_look_posted[setting] = value;
    return 1;
}
/* Main thread. */
void ovl_look_service(void) {
    const int aa = g_ovl_sess_aa.exchange(-1);
    const int dither = g_ovl_sess_dither.exchange(-1);
    if (aa < 0 && dither < 0) return;
    if (aa >= 0) { g_video_post_aa = aa; (void)gl_renderer_set_post_aa(aa); }
    if (dither >= 0) { g_video_dithering = dither; gl_renderer_set_dithering(dither); }
}

int ovl_window_scale_now(void) {
    int w = g_video_win_w;
    if (w <= 0 && sdl_window) SDL_GetWindowSize(sdl_window, &w, nullptr);
    return std::max(1, std::min(4, (w + 160) / 320));
}
int mh_session_enabled(int setting) {
    if (setting >= PSX_MENU_SESSION_INTERNAL_RESOLUTION && setting <= PSX_MENU_SESSION_TEXTURE_FILTERING &&
        !ovl_look_row(setting)) return 0;
    switch (setting) {
    case PSX_MENU_SESSION_WINDOW_SCALE: return sdl_window && s_window_fullscreen.mode == 0;
    case PSX_MENU_SESSION_VOLUME: return 1;
    case PSX_MENU_SESSION_CONTROLLER_PORT: return 1;
    case PSX_MENU_SESSION_RESTART_GAME:
    case PSX_MENU_SESSION_PGXP:
    case PSX_MENU_SESSION_CRT_FILTER: return !psx_netplay_active();
    case PSX_MENU_SESSION_INTERNAL_RESOLUTION:
    case PSX_MENU_SESSION_ANTIALIASING:
    case PSX_MENU_SESSION_SCANLINES:
    case PSX_MENU_SESSION_SMOOTHING:
    case PSX_MENU_SESSION_TEXTURE_FILTERING:
    case PSX_MENU_SESSION_DITHERING: return 1;
    }
    return 0;
}
int mh_session_get(int setting, int* out) {
    if (!out) return 0;
    switch (setting) {
    case PSX_MENU_SESSION_WINDOW_SCALE: {
        const int posted = g_ovl_sess_scale.load();
        *out = posted ? posted : ovl_window_scale_now();
        return 1;
    }
    case PSX_MENU_SESSION_VOLUME: {
        const int posted = g_ovl_sess_volume.load();
        *out = posted >= 0 ? posted : host_volume_get();
        return 1;
    }
    case PSX_MENU_SESSION_CONTROLLER_PORT: {
        const int posted = g_ovl_sess_port.load();
        *out = posted >= 0 ? posted : (g_controller_ports_swapped ? 1 : 0);
        return 1;
    }
    }
    if (setting >= PSX_MENU_SESSION_INTERNAL_RESOLUTION && setting <= PSX_MENU_SESSION_DITHERING)
        return ovl_look_get(setting, out);
    return 0;
}
int mh_session_set(int setting, int value) {
    if (!mh_session_enabled(setting)) return 0;
    switch (setting) {
    case PSX_MENU_SESSION_WINDOW_SCALE:
        if (value < 1 || value > 4) return 0;
        g_ovl_sess_scale = value;
        return 1;
    case PSX_MENU_SESSION_VOLUME:
        if (value < 0 || value > 100) return 0;
        g_ovl_sess_volume = value;
        return 1;
    case PSX_MENU_SESSION_CONTROLLER_PORT:
        if (value != 0 && value != 1) return 0;
        g_ovl_sess_port = value;
        return 1;
    case PSX_MENU_SESSION_RESTART_GAME:
        if (value != 1 && value != 2) return 0;
        g_ovl_restart_cold = 1;
        g_ovl_restart_warm = value == 2;
        return 1;
    }
    if (setting >= PSX_MENU_SESSION_INTERNAL_RESOLUTION && setting <= PSX_MENU_SESSION_DITHERING)
        return ovl_look_set(setting, value);
    return 0;
}
void ovl_session_service(void) {
    if (const int scale = g_ovl_sess_scale.exchange(0)) {
        if (sdl_window && s_window_fullscreen.mode == 0) {
            const int w = scale * 320;
            SDL_SetWindowSize(sdl_window, w,
                              w * g_video_aspect_den / std::max(1, g_video_aspect_num));
            g_video_win_w = w;
        }
    }
    const int volume = g_ovl_sess_volume.exchange(-1);
    if (volume >= 0) host_volume_set(volume);
    const int port = g_ovl_sess_port.exchange(-1);
    if (port >= 0 && (port != 0) != g_controller_ports_swapped) controller_port_swap_toggle();
    ovl_look_service();
}
std::string g_ovl_session_disc;
void ovl_relaunch_into_game(void) {
    const std::string& disc = g_ovl_session_disc;
    const char* extra[3] = {"--no-launcher", "--disc", disc.c_str()};
    psx_relaunch_self_with(g_main_argc, g_main_argv, extra, disc.empty() ? 1 : 3);
}

const PsxMenuHost g_menu_host = {
    mh_set_paused, mh_netplay_active, mh_video_get, mh_video_apply,
    mh_mod_set, mh_reload_bindings, mh_request_exit,
    mh_info, mh_devices_get, mh_devices_set,
    mh_state_slot_count, mh_state_available, mh_state_info, mh_state_thumb, mh_state_save, mh_state_load,
    mh_session_get, mh_session_set, mh_session_enabled,
    psx_menu_replay_menu,
};

int ovl_sink(const void* ev, void*) { return g_ovl && g_ovl->event ? g_ovl->event(g_ovl->ctx, ev) : 0; }
void ovl_draw(int w, int h, void*) { if (g_ovl && g_ovl->draw) g_ovl->draw(g_ovl->ctx, w, h); }
}  // namespace

static std::string net_player_name(void) { return SfexSettings::load(g_overlay_settings_path).text("netplay.name"); }

/* Main thread, once per GL context (windowed OpenGL only). */
#include "recomp_ui_psx_menu.h"

static void recomp_overlay_setup(const char* argv0, const std::string& title) {
    const PsxMenuProvider* p = recomp_ui_psx_menu_provider();
    if (g_ovl_on || !g_gl_active || g_headless) return;
    const std::filesystem::path dir = exe_dir_from_argv(argv0);
    g_ovl_name = title;
    g_ovl_argv0 = argv0 ? argv0 : "";
    g_ovl_keybinds = (dir / "keybinds.ini").string();
    mh_refresh_snapshot();
    if (!p->attach || !p->attach(p->ctx, sdl_window, SDL_GL_GetCurrentContext(), &g_menu_host)) return;
    g_ovl = p;
    psx_host_set_input_sink(ovl_sink, nullptr);
    psx_host_overlay_set_draw_cb(ovl_draw, nullptr);
    g_ovl_on = true;
    std::fprintf(stdout, "sfex: in-game menu ready (%s)\n", p->name ? p->name : "provider");
}

static void host_pause_service(void) {
    if (!g_ovl_on) return;
    mh_refresh_snapshot();
    ovl_session_service();
    if (psx_menu_take_open_request() && !ovl_open() && g_ovl->set_open)
        g_ovl->set_open(g_ovl->ctx, 1);      /* sfex2p-port: a replay ended */
    psx_host_set_ui_capture(ovl_open());
    const bool want = g_ovl_pause_wanted != 0 && ovl_open();
    if (want && !g_ovl_pause_held) g_ovl_pause_held = psx_host_pause_push("overlay") != 0;
    else if (!want && g_ovl_pause_held) { psx_host_pause_pop(); g_ovl_pause_held = false; }
    PsxHostVideoSettings video{};
    bool have_video = false;

    MenuDevices post{};
    bool have_devices = false;

    std::vector<OvlModSet> mods;
    {
        std::lock_guard<std::mutex> lk(g_ovl_mu);
        if (g_ovl_video_pending) { video = g_ovl_video_post; have_video = true; g_ovl_video_pending = false; }

        if (g_ovl_devices_pending) { post = g_ovl_devices; have_devices = true; g_ovl_devices_pending = false; }

        mods.swap(g_ovl_mod_posts);
    }
    if (have_video) video_apply(video);

    if (have_devices) {
        SfexSettings settings = SfexSettings::load(g_overlay_settings_path);
        bool changed = false;
        for (int i = 0; i < PSX_MAX_PLAYERS; ++i) {
            PlayerInput& p = g_players[i];
            const int kind = std::max(0, std::min(2, post.kind[i]));
            const std::string guid = kind == 2 ? post.guid[i] : "";
            const SDL_JoystickID instance = (SDL_JoystickID)(kind == 2 ? post.instance[i] : -1);
            if (p.kind == kind && (kind != 2 || (guid == p.guid && instance == p.preferred_instance))) continue;
            const std::string device = kind == 0 ? "none" : kind == 1 ? "keyboard" : guid.empty() ? "gamepad" : guid;
            close_player(p);
            set_player_device(p, device);
            p.preferred_instance = instance;
            settings.set(("controller.p" + std::to_string(i + 1) + "_device").c_str(), device);
            changed = true;
        }
        if (changed) {
            refresh_player_devices();
            (void)settings.save(g_overlay_settings_path);
        }
    }

    if (!mods.empty()) {
        for (const OvlModSet& m : mods) {
            if (m.o.empty()) {
                (void)psx_mod_feature_enable(m.p.c_str(), m.f.c_str(), m.v == "true");
            } else if (const int done = sfex_settings_menu_set(m.p.c_str(), m.o.c_str(), m.v.c_str()); done >= 0) {
                if (!done) host_osd_push("Could not save settings.toml.", 2500);
            } else {
                (void)psx_mod_feature_set_option(m.p.c_str(), m.f.c_str(), m.o.c_str(), m.v.c_str());
                (void)psx_mod_set_option_live(m.p.c_str(), m.f.c_str(), m.o.c_str(), m.v.c_str());
            }
        }
        (void)psx_mod_save_selection();
    }
    if (const int req = g_ovl_state_req.exchange(0)) {
        const int slot = (req & 0xff) - 1;
        (void)savestate_submit_slot(slot, (req & 0x100) ? 1 : 0);
    }
    if (g_ovl_reload_binds.exchange(0)) {
        psx_keybinds_init(g_ovl_argv0.c_str());
        load_input_config(g_ovl_argv0.c_str());
        load_host_keymap(g_ovl_argv0.c_str());
    }

    mh_refresh_snapshot();
    if (const int code = g_ovl_exit.exchange(0)) {
        const int how = code - 1;
        if (how == PSX_MENU_EXIT_RELAUNCH && g_ovl_restart_warm.exchange(0)) {   /* sfex2p-port */
            if (s_mod_closing) s_mod_closing();
            if (sfex_restart_in_place()) {
                g_ovl_restart_cold = 0;
                return;
            }
        }
        if (how == PSX_MENU_EXIT_RELAUNCH) {
            std::fprintf(stdout, "sfex: in-game menu -> relaunch into the game\n");
            std::fflush(stdout);
            sfex_closing("restart from the menu");
            shutdown_runtime();
            std::fprintf(stderr, "sfex: relaunching\n");
            ovl_relaunch_into_game();
            std::fprintf(stderr, "sfex: relaunch failed (%s)\n", std::strerror(errno));
            std::exit(0); /* relaunch failed: leave rather than run torn down */
        }
        sfex_closing("quit from the menu");
        shutdown_runtime();
        std::exit(0);
    }
}

/* Los ajustes de imagen; su valor de fabrica esta en sfex_settings.cpp. */
static void apply_picture_settings(const SfexSettings& s) {
    auto index = [&](const char* id, std::initializer_list<const char*> values) {
        int n = 0;
        for (const char* v : values) { if (s.is(id, v)) return n; ++n; }
        return 0;
    };
    g_video_renderer = index("video.renderer", {"software", "opengl"});
    g_video_vsync = index("video.vsync", {"off", "on", "vrr", "adaptive"});
    if (g_video_vsync == 3) g_video_vsync = -1;
    if (!s.is("video.internal_resolution", "default"))
        psx_ir_parse(s.text("video.internal_resolution").c_str(), &g_video_internal_res);
    g_video_post_aa = index("video.antialiasing_mode", {"off", "fxaa", "fxaa_hq"});
    g_video_bloom = (float)s.real("video.bloom");
    g_video_texture_lod = index("video.texture_lod", {"off", "mipmap"});
    g_video_aniso = s.number("video.anisotropic_filtering");
    g_video_dithering = index("video.dithering", {"off", "on", "fine"});
    g_video_screen = index("video.crt_filter", {"raw", "crt", "composite", "trinitron"});
    g_video_scanlines = s.flag("video.scanlines");
    g_video_scanline_strength = (float)s.real("video.scanline_strength");
    g_video_aa = s.flag("video.antialiasing");
    g_video_texfilter = s.is("video.texture_filtering", "nearest") ? PSX_TEXTURE_FILTER_NEAREST
        : s.is("video.texture_filtering", "bilinear") ? PSX_TEXTURE_FILTER_BILINEAR
        : s.is("video.texture_filtering", "xbr") ? PSX_TEXTURE_FILTER_XBR : PSX_TEXTURE_FILTER_STABLE_WORLD;
    g_video_geometry_correction = s.flag("video.geometry_correction") ? 1 : 0;
    g_video_perspective_texturing = s.flag("video.perspective_texturing") ? 1 : 0;
}
static std::filesystem::path setting_path(const SfexSettings& s, const char* id) {
    const std::string text = s.text(id);
    try { return std::filesystem::u8path(text); }
    catch (const std::exception&) { return std::filesystem::path(text); }   /* de antes, en la pagina de Windows */
}
/* La carpeta del juego: la del ejecutable en el paquete portable; en una copia del repositorio,
 * la de mas arriba que lo es (el ejecutable queda en build-release/, y disc/ y saves/ fuera). */
static std::filesystem::path game_root(const char* argv0) {
    const std::filesystem::path base = exe_dir_from_argv(argv0);
    std::error_code ec;
    if (std::filesystem::exists(base / "licenses" / "psxrecomp-LICENSE", ec)) return base;
    std::filesystem::path at = base;
    for (int i = 0; i < 8; ++i) {
        for (const char* marker : {".gitignore", ".git", "CMakeLists.txt"})
            if (std::filesystem::exists(at / marker, ec)) return at;
        if (at.parent_path() == at) break;
        at = at.parent_path();
    }
    return base;
}

int main(int argc, char** argv) {
    g_main_argc = argc;
    g_main_argv = argv;
    /* Force line-buffered output so messages appear even if killed. */
    std::setvbuf(stdout, nullptr, _IOLBF, BUFSIZ);
    std::setvbuf(stderr, nullptr, _IOLBF, BUFSIZ);
    std::fprintf(stderr, "sfex: main() entered\n");
#ifdef _WIN32
    if (GetACP() != CP_UTF8) {
        std::fprintf(stderr,
            "sfex: UTF-8 code page not active (ANSI code page %u, "
            "Windows 10 1903+ needed); non-ASCII file paths may fail\n",
            (unsigned)GetACP());
    }
#endif
    std::fprintf(stderr, "sfex: execution=%s identity=%s\n",
                 PSX_EXECUTION_NAME, PSX_EXECUTION_ID);
    std::fflush(stderr);

    /* Lo antes posible: tambien informa lo que falle al arrancar. */
    sfex_crash_install();

  /* Explicit firmware diagnostic; no title config. */
    const char* disc_override_path = nullptr;
    bool        force_no_launcher = false;
    /* --game-mode / --no-game-mode: -1 = detect. */
    int         cli_game_mode     = -1;
    int         cli_renderer   = -1;   /* 0=software 1=opengl 2=vulkan */
    const char* cli_window_title = nullptr;  /* label windows in a fleet */
    const char* cli_memcard_dir = nullptr;   /* isolate writable state in a fleet */
    std::vector<std::string> cli_path_arg_storage;
    cli_path_arg_storage.reserve((size_t)argc);
    auto is_cli_option = [](const char* arg) {
        return arg && arg[0] == '-' && arg[1] == '-';
    };
    auto consume_path_arg = [&](int& i) -> const char* {
        const int first = i + 1;
        std::string combined;
        std::string best;
        int best_index = first;
        for (int j = first; j < argc; ++j) {
            if (j != first && is_cli_option(argv[j])) break;
            if (!combined.empty()) combined += " ";
            combined += argv[j];

            std::error_code ec;
            if (std::filesystem::exists(std::filesystem::path(combined), ec)) {
                best = combined;
                best_index = j;
            }
        }
        if (best.empty()) {
            best = argv[first];
            best_index = first;
        }
        i = best_index;
        cli_path_arg_storage.push_back(std::move(best));
        return cli_path_arg_storage.back().c_str();
    };
    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--replay") == 0 && i + 1 < argc) {
            g_replay_cli_path = argv[++i];
        } else if (std::strcmp(argv[i], "--replay-verdict") == 0 && i + 1 < argc) {
            g_replay_cli_verdict = argv[++i];
        } else if ((std::strcmp(argv[i], "--rollback-test") == 0 || std::strcmp(argv[i], "--rollback-stress") == 0) && i + 1 < argc) {
            const int every = argv[i][11] == 's';
            sfex_rollback_test(std::atoi(argv[++i]), every);
        } else if (std::strcmp(argv[i], "--net-host") == 0) {
            s_net_wanted = true;
        } else if (std::strcmp(argv[i], "--net-join") == 0 && i + 1 < argc) {
            s_net_wanted = true;
            s_net.peer = argv[++i];
        } else if (std::strcmp(argv[i], "--net-room") == 0 && i + 1 < argc) {
            s_net_wanted = true;
            s_net.code = argv[++i];
            s_net.room = std::strcmp(s_net.code, "host") ? SFEX_NET_JOIN : SFEX_NET_CREATE;
        } else if (std::strcmp(argv[i], "--net-port") == 0 && i + 1 < argc) {
            s_net.port = (uint16_t)std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--net-delay") == 0 && i + 1 < argc) {
            s_net.delay = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--net-rollback") == 0 && i + 1 < argc) {
            s_net.rollback = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--net-tape") == 0 && i + 1 < argc) {
            s_net.tape = argv[++i];
        } else if (std::strcmp(argv[i], "--rewind-test") == 0) {
            sfex_rewind_test();
        } else if (std::strcmp(argv[i], "--rollback-stage") == 0 && i + 1 < argc) {
            const int stage = std::atoi(argv[++i]);
            if (stage >= 1 && stage <= 19) sfex_test_stage = stage;
        } else if (std::strcmp(argv[i], "--replay-fast") == 0) {
            g_replay_cli_fast = true;
        } else if (std::strcmp(argv[i], "--disc") == 0 && i + 1 < argc) {
            disc_override_path = consume_path_arg(i);
        } else if (std::strcmp(argv[i], "--memcard-dir") == 0 && i + 1 < argc) {
            cli_memcard_dir = consume_path_arg(i);
        } else if (std::strcmp(argv[i], "--renderer") == 0 && i + 1 < argc) {
            const char* r = argv[++i];
            if      (std::strcmp(r, "software") == 0) cli_renderer = 0;
            else if (std::strcmp(r, "opengl")   == 0) cli_renderer = 1;
        } else if (std::strcmp(argv[i], "--window-title") == 0 && i + 1 < argc) {
            cli_window_title = argv[++i];
        } else if (std::strcmp(argv[i], "--no-launcher") == 0) {
            force_no_launcher = true;
        } else if (std::strcmp(argv[i], "--game-mode") == 0) {
            cli_game_mode = 1;
        } else if (std::strcmp(argv[i], "--no-game-mode") == 0) {
            cli_game_mode = 0;
        } else if (std::strcmp(argv[i], "--headless") == 0) {
            g_headless = 1;
            force_no_launcher = true;
        }
    }
    if (const char *e = std::getenv("PSX_HEADLESS")) {
        if (e[0] && e[0] != '0') {
            g_headless = 1;
            force_no_launcher = true;
        }
    }
    s_start_interactive =
        !g_headless && !force_no_launcher;

  
    /* disc/ y saves/ parten de aqui. */
    const std::filesystem::path root = game_root(argv[0]);
    std::filesystem::path memcard_dir = root / "saves";
    std::filesystem::path memcard1_path;   /* explicit slot-1 .mcd (empty => dir/card1.mcd) */
    std::filesystem::path memcard2_path;   /* explicit slot-2 .mcd (empty => dir/card2.mcd) */
    std::string player_device[PSX_MAX_PLAYERS];
    int  player_deadzone[PSX_MAX_PLAYERS];
    for (int i = 0; i < PSX_MAX_PLAYERS; ++i) {
        player_device[i] = (i == 0) ? "keyboard" : "none";

        player_deadzone[i] = kDefaultDeadzoneRaw;
    }

    std::string window_title = "Street Fighter EX2 Plus";
    int resolved_audio_buffer_ms = 60;

    std::filesystem::path resolved_disc = root / "disc" / "Street Fighter EX2 Plus (USA).cue";
    s_picker_game_name = window_title;

    /* Los ajustes del jugador (sfex_settings.cpp). */
    const std::filesystem::path settings_path = exe_dir_from_argv(argv[0]) / "settings.toml";
    g_overlay_settings_path = settings_path;
    const SfexSettings us = SfexSettings::load(settings_path);
    /* La tarjeta de video se elige al abrir el programa: si recien ahora quedo escrita (ajustes
     * copiados de otro PC), se abre de nuevo y este proceso solo espera. */
    if (!us.is("video.gpu", "auto") && sfex_card_set(us.text("video.gpu").c_str())) {
        const int code = sfex_card_reopen();
        if (code >= 0) return code;
    }
    apply_picture_settings(us);
    host_volume_set(us.number("audio.volume"));
    g_fullscreen = us.number("video.fullscreen");
    g_video_win_w = us.number("video.window_width");
    g_low_latency_input = us.flag("video.low_latency_input") ? 1 : 0;
    g_hotkey_pad_save_state_menu = normalize_hotkey_pad_binding(us.number("hotkeys.save_state_menu_pad"), 0);
    g_hotkey_pad_fast_forward = normalize_hotkey_pad_binding(us.number("hotkeys.fast_forward_pad"), 0);
    g_hotkey_pad_fast_forward_toggle = normalize_hotkey_pad_binding(us.number("hotkeys.fast_forward_toggle_pad"), 0);
    if (us.has("hotkeys.fast_forward_speed"))
        g_fast_forward_preference = psx_fast_forward_preference(us.real("hotkeys.fast_forward_speed"));
    g_fast_forward_toggle_mode = us.is("hotkeys.fast_forward_mode", "toggle");
    if (us.has("disc.path") && !disc_override_path)
        resolved_disc = resolve_persisted_disc_path(setting_path(us, "disc.path"), exe_dir_from_argv(argv[0]));
    if (us.has("memcard.card1")) memcard1_path = anchor_card_path(argv[0], setting_path(us, "memcard.card1"));
    if (us.has("memcard.card2")) memcard2_path = anchor_card_path(argv[0], setting_path(us, "memcard.card2"));
    for (int i = 0; i < PSX_MAX_PLAYERS; ++i) {
        const std::string pad = "controller.p" + std::to_string(i + 1);
        player_device[i] = us.text((pad + "_device").c_str());
        player_deadzone[i] = us.number((pad + "_deadzone").c_str());
    }
    resolved_audio_buffer_ms = us.number("audio.buffer_ms");

    if (cli_memcard_dir) {
        memcard_dir = std::filesystem::path(cli_memcard_dir);
        if (memcard_dir.is_relative())
            memcard_dir = exe_dir_from_argv(argv[0]) / memcard_dir;
        memcard_dir = memcard_dir.lexically_normal();
        memcard1_path.clear();
        memcard2_path.clear();
        std::error_code memcard_ec;
        std::filesystem::create_directories(memcard_dir, memcard_ec);
        if (memcard_ec) {
            std::fprintf(stderr,
                "sfex: cannot create --memcard-dir %s: %s\n",
                memcard_dir.string().c_str(), memcard_ec.message().c_str());
            return refuse_start("memcard_dir", "Save folder could not be created",
                "The folder for memory cards could not be created, so the game cannot start.\n\n" +
                memcard_dir.string() + "\n\n" + memcard_ec.message());
        }
        std::fprintf(stdout, "sfex: CLI writable-state directory = %s\n",
                     memcard_dir.string().c_str());
    }

    /* sfex2p-port: the disc image is gone, but its files were kept. */
    if (!disc_override_path) {
        std::filesystem::path found = resolved_disc;
        if (!found.empty() && found.is_relative())
            found = resolve_existing_runtime_path(found.string().c_str(), argv[0]);
        const std::filesystem::path kept = sfex_data_choose(
            memcard_dir, found, SfexDataAsk::Look);
        if (kept != found) resolved_disc = kept;
    }

    /* Lo que el jugador eligio (sfex_options.cpp). */
    {
        sfex_options_initialize(exe_dir_from_argv(argv[0]) / "mods");
    }

    /* Steam Deck en modo juego: a pantalla completa. */
    if (cli_game_mode < 0) {
        const char *desktop = std::getenv("XDG_CURRENT_DESKTOP"), *deck = std::getenv("GAMESCOPE_WAYLAND_DISPLAY"),
                   *pad_ui = std::getenv("SteamGamepadUI");
        cli_game_mode = (desktop && std::strstr(desktop, "gamescope")) || (deck && *deck) ||
                        (pad_ui && !std::strcmp(pad_ui, "1"));
    }
    if (cli_game_mode && !g_headless) g_fullscreen = 1;
    const bool title_start = s_start_interactive && !disc_override_path;

    {
        /* The disc check shows its own box for an image it cannot open or
         * that lacks its .sbi; a cancelled picker shows none. */
        const unsigned disc_messages = s_player_message_seq;
        if (title_start) {
            SfexFirstRun ask;
            ask.saves = memcard_dir;
            ask.disc = resolved_disc;
            if (!ask.disc.empty() && ask.disc.is_relative()) {
                auto found = resolve_existing_runtime_path(ask.disc.string().c_str(), argv[0]);
                if (!found.empty()) ask.disc = found;
            }
            std::error_code first_ec;
            if (ask.disc.empty() || !std::filesystem::exists(ask.disc, first_ec)) {
                auto cached = read_cached_path(argv[0], "disc.cfg");
                if (!cached.empty())
                    ask.disc = resolve_persisted_disc_path(cached, exe_dir_from_argv(argv[0]));
            }
            ask.title = window_title;
            ask.fullscreen = g_fullscreen != 0;
            ask.remember = [&](const std::filesystem::path& p) {
                write_cached_path(argv[0], "disc.cfg", p);
                /* A disc remembered in settings.toml comes first: update it too. */
                const auto settings_file = exe_dir_from_argv(argv[0]) / "settings.toml";
                SfexSettings us = SfexSettings::load(settings_file);
                if (us.has("disc.path")) {
                    us.set("disc.path", sfex_settings_path(p, exe_dir_from_argv(argv[0])));
                    (void)us.save(settings_file);
                }
            };
            resolved_disc = sfex_setup_run(ask);
            if (resolved_disc.empty()) {   /* the player quit */
                sfex_closing("no disc chosen");
                SDL_Quit();
                return 0;
            }
        }
        resolved_disc = resolve_disc_for_runtime(resolved_disc, disc_override_path, argv[0]);
        if (resolved_disc.empty() && !s_disc_refused.empty())
            return refuse_start("wrong_disc", "Disc image", s_disc_refused, disc_messages);
        if (resolved_disc.empty()) {
            std::fprintf(stderr, "sfex: no disc image selected; exiting.\n");
            return refuse_start("no_disc", "No disc selected",
                "No disc image was selected, so the game cannot start.",
                disc_messages);
        }
        /* sfex2p-port: from its own files when they are there. A match neither
         * starts nor needs the copy: both give the same disc. */
        if (!disc_override_path)
            resolved_disc = sfex_data_choose(
                memcard_dir, resolved_disc, SfexDataAsk::Boot);
    }

    sfex_options_commit(resolved_disc);
        reset_mod_owned_presentation();
    sfex_options_activate();

    if (cli_renderer   >= 0) g_video_renderer = cli_renderer;
    if (cli_window_title)    window_title     = cli_window_title;
    std::string memcard_dir_str  = memcard_dir.string();
    std::string disc_path_str = resolved_disc.string();

    /* A replay belongs to the session it started in. */
    replay_frontend_reset();
    g_ovl_session_disc = resolved_disc.string();
    ovl_look_posted_reset();

    psx_cycles_reset_for_boot();
    present_session_reset();
    memory_init("");

    {
        /* Before gpu_init(), which hands over the video memory. Without a window
         * there is no OpenGL, except in the hidden-OpenGL mode. */
        const bool opengl = g_video_renderer == 1 && !g_headless;
        sfex_draw = opengl ? &SFEX_DRAW_GL : &SFEX_DRAW_SOFT;
        std::fprintf(stdout, "sfex: renderer = %s\n", opengl ? "opengl" : "software");
    }
    gpu_init();
    apply_internal_resolution(match_display_px_h(nullptr));
    if (g_video_scale < 1) g_video_scale = 1;
    {
        const int ceiling = (g_video_renderer == 1) ? SFEX_GL_MAX_SCALE
                                                    : SFEX_SOFT_MAX_SCALE;
        if (g_video_scale > ceiling) {
            std::fprintf(stdout, "sfex: supersampling %dx clamped to %dx "
                         "maximum\n", g_video_scale, ceiling);
            g_video_scale = ceiling;
        }
    }
    sfex_draw->set_scale(g_video_scale);
    /* The scale we asked the backend for. Read it before the reflection below:
     * the GL backend's sfex_draw->scale() reports its REAL internal scale, which is
     * still 0/1 until the GL context comes up later, so g_video_scale does not
     * hold the effective factor at this point. */
    const int requested_scale = g_video_scale;
    g_video_requested_scale = requested_scale;
    g_video_scale_applies = true;
    g_video_scale = sfex_draw->scale(); /* reflect any clamp / alloc fallback */
    sfex_draw->set_filter(g_video_texfilter);
    sfex_exact_set(g_video_geometry_correction, g_video_perspective_texturing);
    gl_renderer_set_pgxp_depth(0);
    gl_renderer_set_texture_lod(g_video_texture_lod, g_video_aniso);
    gl_renderer_set_dithering(g_video_dithering);
    gl_renderer_set_pgxp_color_perspective(1);
    gl_renderer_set_pgxp_seam(0);
    gl_renderer_set_pgxp_depth_threshold(4096.0f);
 /* retired legacy presentation */
    gl_renderer_set_scanlines(g_video_scanlines ? 1 : 0,
                              g_video_scanline_strength);
    std::fprintf(stdout, "sfex: exact vertices %s, perspective textures %s\n",
                 sfex_exact_geometry ? "on" : "off", sfex_exact_perspective ? "on" : "off");
    gl_renderer_set_display_aspect(g_video_aspect_num, g_video_aspect_den);
    if (const int ir = effective_internal_resolution(); ir != PSX_IR_UNSET) {
        const char* lbl = psx_ir_label_for(ir);
        char custom[32];
        if (!lbl) {
            std::snprintf(custom, sizeof custom, "%d lines", ir);
            lbl = custom;
        }
        if (ir == PSX_IR_DISPLAY && requested_scale <= 1)
            std::fprintf(stdout,
                         "sfex: internal resolution %s (reference %d lines): "
                         "measured when the game window opens\n", lbl, PSX_IR_DEFAULT_REF_LINES);
        else
            std::fprintf(stdout,
                         "sfex: internal resolution %s (reference %d lines): "
                         "%dx requested\n", lbl, PSX_IR_DEFAULT_REF_LINES, requested_scale);
    }
    if (requested_scale > 1 || g_video_texfilter)
        std::fprintf(stdout,
                     "sfex: supersampling %dx (antialiasing %s, texture filter %s)\n",
                     requested_scale, g_video_aa ? "on" : "off",
                     g_video_texfilter ? "bilinear" : "nearest");
    if (g_video_screen != 0)
        std::fprintf(stdout, "sfex: screen-colour model %s\n",
                     g_video_screen == 1 ? "crt" : g_video_screen == 2 ? "composite"
                                                 : "trinitron");
    dma_init();
    mdec_init();
    timers_init();
    interrupts_init();
    sio_init();
    for (int s = 0; s < PSX_MAX_PLAYERS; ++s) {
        set_player_device(g_players[s], player_device[s]);
        g_players[s].preferred_instance = -1;
        g_players[s].deadzone = player_deadzone[s];
    }
    for (int s = 0; s < PSX_MAX_PLAYERS; s++) connect_pad(s);
    spu_init();
    cdrom_init(disc_path_str.empty() ? NULL : disc_path_str.c_str());

    if (!disc_path_str.empty() && !cdrom_has_disc())
        return refuse_start("disc_not_mounted", "Disc image", "The game files could not be opened:\n\n" + disc_path_str);

    if (!disc_path_str.empty()) {
        /* What a recording is played against. By content, so a .chd, the .bin
         * it came from and data/ share recordings. */
        replay_identity_set_product("SLUS-01105", disc_path_str.c_str(), "");
        replay_identity_set_content_hasher([](const char* path, uint8_t out[32]) -> int {
            return sfex_image_sha256(std::filesystem::u8path(path), out);
        });
    }

    gpu_set_power_on_video_mode(0);   /* NTSC */
    arm_text_image_guard(disc_path_str);

    {
        std::string mc1 = memcard1_path.string();
        std::string mc2 = memcard2_path.string();
        sfex_saves_open(memcard_dir_str.c_str(), mc1.c_str(), mc2.c_str());
    }
    {
        std::atexit(memcard_flush_all);
        sfex_crash_watch();
    }
    sfex_game_start_arm(kExeEntry);

  if (g_headless) {
    psx_set_midframe_audio_pump(sfex_audio_pump);
    sfex_audio_pump();
  }

  if (g_headless) {
    std::fprintf(stdout, "sfex: headless frontend enabled\n");
  } else {
    /* ---- SDL init ---- */
    /* Scale quality governs SDL's logical-size -> window scaling. Linear when
     * antialiasing is on so the (super)sampled frame stays smooth when the
     * window is resized; nearest preserves crisp pixels otherwise. */
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, g_video_aa ? "1" : "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    /* Prefer SDL's own HIDAPI driver over platform-native so Steam's virtual
     * Xbox controller (injected by Steam Input / Remote Play) is enumerated
     * as a game controller rather than a raw HID device. */
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "0");
    /* SDL3 aliases the SDL2-era PS5 rumble hint to enhanced reports. Enabling
     * it also preserves DualSense rumble on the explicit SDL2 fallback. */
    SDL_SetHintWithPriority(SDL_HINT_JOYSTICK_HIDAPI_PS5_RUMBLE, "1",
                            SDL_HINT_OVERRIDE);
    /* ...but HIDAPI's Xbox sub-driver is OFF by default on Windows (Xbox pads are
     * normally RAWINPUT/XInput there). With RAWINPUT disabled above, a PHYSICAL
     * Xbox One/Series controller would be claimed by nobody -> not a GameController
     * -> zero input (PS5 DualSense works regardless: its HIDAPI driver is on by
     * default). Enable the HIDAPI Xbox driver so HIDAPI handles Xbox pads too. */
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_XBOX, "1");
    /* Direct launches also need SDL's opt-in Steam Controller driver. */
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_STEAM, "1");
    if (!SDL_WasInit(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER)) {
#ifdef SDL_HINT_WINDOWS_DPI_AWARENESS
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
#endif
#ifdef SDL_HINT_WINDOWS_DPI_SCALING
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_SCALING, "0");
#endif
        const Uint32 flags = (SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER);
        if (SDL_Init(flags) != 0) {
            std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
            return refuse_start("video_init", "Game window could not be opened",
                std::string("The video system could not be started, so the game "
                            "cannot start.\n\nSDL_Init: ") + SDL_GetError());
        }
    }
    load_input_config(argv[0]);
    controller_deadzone = kDefaultDeadzoneRaw;
    for (int s = 0; s < PSX_MAX_PLAYERS; ++s) {
        if (player_deadzone[s] >= 0)
            g_players[s].deadzone = std::max(0, std::min(32767, player_deadzone[s]));
        else
            g_players[s].deadzone = controller_deadzone;
    }
    controller_deadzone = g_players[0].deadzone;
    refresh_player_devices();  /* open SDL handles to match the player config */

    /* Unattended capture opens no host audio device; the SPU mix is tapped. */
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0) {
        (void)sfex_audio_open(resolved_audio_buffer_ms);
    }
    /* Always register: SPU advance is guest-cycle budgeted and must not
     * depend on a successful host open (Win↔Linux aux/spu fork). Routed
     * through the gated wrapper so turbo mute/sink still apply. */
    psx_set_midframe_audio_pump(sfex_audio_pump);
    /* Establish the cycle-zero audio epoch before the first device deadline.
     * Otherwise the first D-1 quiet-prefix service becomes the epoch and shifts
     * every nominal 768-cycle sample boundary. */
    sfex_audio_pump();

    Uint32 win_flags = SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE;
    if (g_video_renderer == 1) {
        configure_core_gl_context_attributes();
        win_flags |= SDL_WINDOW_OPENGL;
        /* Opt-in high-pixel-density drawable: only when the player asked for
         * more than native resolution, so the default window, OSD and bezel
         * maths stay exactly as they were. */
        g_video_hidpi_window = g_video_scale_applies &&
            (g_video_requested_scale > 1 ||
             effective_internal_resolution() == PSX_IR_DISPLAY);
        if (g_video_hidpi_window)
            win_flags |= PSX_SDL_WINDOW_HIGH_DENSITY;
    }
    int game_w = g_video_win_w, game_h = 0;
    clamp_window_aspect(&game_w, &game_h, g_video_aspect_num, g_video_aspect_den);
    if (g_mod_window_aspect_num > 0 && game_h > 0 &&
        (int64_t)game_w * g_mod_window_aspect_den < (int64_t)game_h * g_mod_window_aspect_num) {
        /* Misma altura, ventana mas ancha; si no cabe, se achica entera. */
        game_w = (int)((int64_t)game_h * g_mod_window_aspect_num / g_mod_window_aspect_den);
        SDL_Rect ub;
        if (SDL_GetDisplayUsableBounds(0, &ub) == 0 && ub.w > 0 && game_w > ub.w * 95 / 100) {
            game_w = ub.w * 95 / 100;
            game_h = (int)((int64_t)game_w * g_mod_window_aspect_den / g_mod_window_aspect_num);
        }
    }
    SDL_DisplayMode port_dm{};
    if (g_mod_window_aspect_num > 0 &&
        SDL_GetCurrentDisplayMode(0, &port_dm) == 0 && port_dm.w > 0 && port_dm.h > 0) {
        const int num = g_mod_window_aspect_num, den = g_mod_window_aspect_den;
        int kh = std::max(480, port_dm.h * 3 / 4 / 8 * 8);
        int kw = (int)((int64_t)kh * num / den);
        SDL_Rect ub;
        const int have_ub = SDL_GetDisplayUsableBounds(0, &ub) == 0 && ub.w > 0 && ub.h > 0;
        const int max_w = (have_ub ? ub.w : port_dm.w) * 95 / 100;
        const int max_h = have_ub ? ub.h - 48 : port_dm.h * 95 / 100;
        if (kw > max_w) { kw = max_w; kh = (int)((int64_t)kw * den / num); }
        if (kh > max_h) { kh = max_h; kw = (int)((int64_t)kh * num / den); }
        if (kh > game_h) { game_w = kw; game_h = kh; }
    }
    sdl_window = SDL_CreateWindow(
        window_title.c_str(),
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        game_w, game_h,
        win_flags
    );
    if (!sdl_window) {
        std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        return refuse_start("video_init", "Game window could not be opened",
            std::string("The game window could not be created, so the game "
                        "cannot start.\n\nSDL_CreateWindow: ") + SDL_GetError());
    }
    sfex_icon_apply(sdl_window);
    s_window_fullscreen = {};
    if (psx_window_fullscreen_set(sdl_window, &s_window_fullscreen, g_fullscreen) != 0)
        std::fprintf(stderr, "Fullscreen setup failed: %s\n", SDL_GetError());

    /* Host refresh: if the window's current panel matches the guest cadence,
     * record it so driver vsync can own cadence. Re-probed while running so
     * mixed-refresh multi-monitor moves cannot leave this latched at startup. */
    refresh_host_display_cadence(1, 1);

    /* OpenGL backend: create the GL context now. On failure, relabel the
     * facade back to software (rasterization already runs through software in
     * this phase) and fall through to the SDL_Renderer present path below. */
    if (g_video_renderer == 1) {
        /* Match display: the monitor's pixel height, now that the window says
         * which monitor. glb_set_scale only records the request; the hr
         * surface is allocated at context init below. */
        const int ir = effective_internal_resolution();
        if (g_video_scale_applies && ir != PSX_IR_UNSET &&
            (ir == PSX_IR_DISPLAY)) {
            const int dh = match_display_px_h(sdl_window);
            const int s = psx_resolve_internal_scale_ss_cap(ir, PSX_IR_DEFAULT_REF_LINES, dh, SFEX_GL_MAX_SCALE, 1000, 0);
            sfex_draw->set_scale(s);
            g_video_requested_scale = s;
            const char *label = psx_ir_label_for(ir);
            std::fprintf(stdout, "sfex: internal resolution %s: "
                         "%d px -> %dx requested\n",
                         label ? label : "custom", dh, s);
        }
        gl_renderer_set_swap_interval(present_effective_swap_interval()); /* applied at context init */

        (void)gl_renderer_set_post_aa(g_video_post_aa);
        gl_renderer_set_bloom(g_video_bloom);
        g_gl_active = (gl_renderer_init_context(sdl_window) != 0);
        recomp_overlay_setup(argv[0], s_picker_game_name);

        if (!g_bezel_pixels.empty() && g_gl_active) {
            gl_renderer_set_bezel(g_bezel_pixels.data(), g_bezel_pixels_w, g_bezel_pixels_h);
            std::fprintf(stdout, "sfex: bezel artwork %dx%d (title pixels)\n",
                         g_bezel_pixels_w, g_bezel_pixels_h);
        } else if (!g_bezel_path.empty() && g_gl_active) {
            const std::filesystem::path bp = host_resolve(
                exe_dir_from_argv(argv[0]), std::filesystem::path(g_bezel_path));
            std::vector<unsigned char> file;
            /* fs::path stream: the exe directory is a wide Windows path, which
             * a narrow fopen() of bp.string() cannot open when it is non-ASCII. */
            std::ifstream bf(bp, std::ios::binary | std::ios::ate);
            if (bf.is_open()) {
                const std::streamoff len = bf.tellg();
                if (len > 0) {
                    file.resize((size_t)len);
                    bf.seekg(0, std::ios::beg);
                    if (!bf.read(reinterpret_cast<char*>(file.data()),
                                 (std::streamsize)file.size()))
                        file.clear();
                }
            }
            int bw = 0, bh = 0, bc = 0;
            unsigned char *px = file.empty() ? nullptr
                : stbi_load_from_memory(file.data(), (int)file.size(), &bw, &bh, &bc, 4);
            if (px) {
                gl_renderer_set_bezel(px, bw, bh);
                stbi_image_free(px);
                std::fprintf(stdout, "sfex: bezel artwork %dx%d from %s\n",
                             bw, bh, bp.string().c_str());
            } else {
                std::fprintf(stdout, "sfex: bezel artwork not loaded: %s\n",
                             bp.string().c_str());
            }
        }
        if (g_gl_active) gl_renderer_present_blank();
        if (!g_gl_active) {
            sfex_draw = &SFEX_DRAW_SOFT;
        } 
        g_video_scale = sfex_draw->scale();
    }

    /* The OpenGL force above is a Windows-only workaround for the GDI
     * presentation hang; macOS/Linux have no GDI path, so let SDL choose its
     * native backend (Metal on Apple Silicon). PRESENTVSYNC removes tearing;
     * fall back progressively if a driver can't provide vsync/accel. */
  if (!g_gl_active) {
#ifdef _WIN32
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengl");
#endif
    /* PRESENTVSYNC only when driver vsync owns cadence; otherwise the
     * wall-clock pacer holds 59.94Hz (may tear). */
    Uint32 rflags = SDL_RENDERER_ACCELERATED |
                    (present_effective_swap_interval() != 0
                         ? SDL_RENDERER_PRESENTVSYNC : 0u);
    sdl_renderer = SDL_CreateRenderer(sdl_window, -1, rflags);
    if (!sdl_renderer)
        sdl_renderer = SDL_CreateRenderer(sdl_window, -1, SDL_RENDERER_ACCELERATED);
    if (!sdl_renderer) {
        std::fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        return refuse_start("video_init", "Game window could not be opened",
            std::string("The picture output could not be created, so the game "
                        "cannot start.\n\nSDL_CreateRenderer: ") + SDL_GetError());
    }

    {
        const int tex_scale = g_video_scale;
        g_logical_w = 480 * g_video_aspect_num * tex_scale / g_video_aspect_den;
        SDL_RenderSetLogicalSize(sdl_renderer, g_logical_w, 480 * tex_scale);
    }
  }

    {
        /* The CPU present path only runs above 1x on the software backend
         * (<= SFEX_SOFT_MAX_SCALE); under OpenGL it is native (see
         * active_scale), so an 8K GL scale never sizes this buffer by S^2. */
        int tex_scale = g_video_scale;
        if (tex_scale > SFEX_SOFT_MAX_SCALE) tex_scale = SFEX_SOFT_MAX_SCALE;
        if (!ensure_sdl_pixel_buf_capacity(
                (size_t)640 * tex_scale * 512 *
                tex_scale)) {
            std::fprintf(stderr, "failed to allocate %dx staging buffer\n", tex_scale);
            return refuse_start("video_init", "Game window could not be opened",
                "There was not enough memory for the picture at " +
                std::to_string(tex_scale) + "x internal resolution, so the game "
                "cannot start. Choose a lower resolution.");
        }
    }

  if (!g_gl_active) {
    const int tex_scale = g_video_scale;
    if (ensure_sdl_present_texture(
            640 * tex_scale,
            512 * tex_scale) != 0) {
        std::fprintf(stderr, "SDL_CreateTexture failed: %s\n", SDL_GetError());
        return refuse_start("video_init", "Game window could not be opened",
            std::string("The picture surface could not be created, so the game "
                        "cannot start.\n\nSDL_CreateTexture: ") + SDL_GetError());
    }
  }
  }

    /* Register vblank presentation callback. */
    gpu_set_vblank_callback(present_frame);

    /* Initialize CPU state. */
    CPUState cpu;
    std::memset(&cpu, 0, sizeof(cpu));
    /* R3000A load-delay interlock init (Beetle: BACKED_LDWhich=0x20 = no pending
     * load; ReadFudge=0 so the first load gets no fudge). Rest is correctly 0. */
    cpu.ld_which_t = 0x20;
    psx_icache_reset();   /* all I-cache lines cold at reset */

    cpu.read_word = psx_read_word;

    /* R3000A reset state. */
    cpu.pc = 0xBFC00000u;
    cpu.cop0[12] = 0x00400000u; /* SR: BEV=1 (boot exception vectors) */

    load_host_keymap(argv[0]);

    {
        savestate_configure(memcard_dir.string().c_str(), SFEX_KERNEL_ID, kExeEntry, "states", 0);
    }

    s_replay_cpu = &cpu;

    /* Wire the CAUSE.IP2 mirror. IP2 is combinational on real hardware and has
     * to track (I_STAT & I_MASK) through raises, acks and mask writes; this
     * hands interrupts.c the one location it is allowed to maintain. Also
     * performs the power-on recompute. */
    psx_irq_set_cause_ptr(&cpu.cop0[13]);

    debug_cpu_ptr = &cpu;       /* sfex_crash.c */

    /* Execute. */
    std::fprintf(stdout, "sfex: executing from PC=0x%08X\n", cpu.pc);

    std::fprintf(stdout, "sfex: thread scheduler = %s (PSX_HLE_SCHEDULER)\n",
                 "HLE (deterministic TCB)");
    std::fflush(stdout);

    psx_scheduler_run(&cpu);

    /* El juego es un lazo sin fin: llegar aqui es que una funcion salto a la
     * direccion 0. */
    psx_fatal_halt("the game code ended (jump to address 0)");
    return 1;
}
