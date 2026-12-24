/* sfex2p-port: ventana, opciones, controles, sonido de salida y arranque del .exe.
 *
 * Es main.cpp de psxrecomp (d5cab160 + patches/psxrecomp; PolyForm Noncommercial,
 * ver psxrecomp/LICENSE) sin el launcher, las salas en red ni lo que este juego no
 * compila o no llama: de 25.654 lineas quedaron 16.450. Se sigue recortando por
 * partes (docs/NATIVO.md, "paso 4"). */


#include <recomp_input.h>
#include "audio_sync.h"
#include "audio_catchup.h"
/* main.cpp — Phase 3 runtime entry point.
 *
 * Loads BIOS ROM, initializes CPU state + SDL display, calls into
 * the recompiled reset vector. BIOS drives execution; SDL presents
 * VRAM at each vblank via callback from gpu_vblank_tick().
 */

#include "cpu_state.h"
#include "psx_board.h"
#include "mod_netplay.h"
#include "netplay_host_startup.hpp"
#include "mod_memory.h"
#include "mod_texture_banks.h"
#include "execution_profile.h"
#include "regional_launch.h"
#include "projection_scale.hpp"
#include "projection_scale_config.hpp"
#include "player_settings.h"
#include "mod_controller_source.h"
#include "window_size.h"     /* default game-window size */
#include "internal_resolution.h" /* [video] internal_resolution and the player setting */
#include "mod_internal_resolution.h"
#include "dynamic_resolution.h"  /* [video] dynamic_resolution: the step controller */
#include "render_thread.h"        /* rt_get_stats: queue backpressure (dynres) */
#include "psx_scheduler.h"   /* psx_scheduler_run — deterministic TCB scheduler */
#include "parity_trace.h"    /* general two-process control-flow parity ring */
#include "device_trace.h"    /* general two-process device-event cycle ring */
#include "psx_interpreter.h"
#include "cdrom.h"
#include "turbo_loads_gate.h"
#include "fntrace.h"
#include "text_xlate.h"
#include "boot_state.h"
#include "source_stateio_identity.h"
#include "bios_hle.h"
#include "bios_hle_plan.h"
#include "psx_bios_known_images.h"
#include "psx_bios_backend.h"
#include "psx_cycles.h"
#include "starvation_ring.h"
#include "load_accel.h"
#include "savestate.h"
#include "tas_checkpoint.h"
#include "replay_identity.h"
#include "replay_session.h"
#include "replay_frontend.h"
#include "replay_input_scope.h"
static bool s_replay_guest_restored;
static bool s_replay_terminal_boundary;
#include "netplay_state_digest.h"
#include "psx_sha256.h"
#include "psx_openxr.h"
#include "atomic_file_write.h"
#include "openxr_ready_state.h"
#include "psx_rewind.h"
#include "psx_savestate_menu.h"
#include "host_osd.h"
#include "psx_capture.h"
#include "local_mouse_sdl.h"
#include "pad_external_input.h"
#include "host_keymap.h"
#include "png_write.h"       /* png_write_rgb — present_shot readback */
#include "overlay_capture.h"
#include "overlay_loader.h"
#include "autocompile.h"
#include "code_provider.h"
#include "host_span_ring.h"
#include "headroom_counters.h"
#include "live_commands.h"
#include "stderr_async.h"
#include "input_replay.h"

extern "C" void psx_overlay_static_get_stats(uint64_t *, uint64_t *, uint64_t *, uint64_t *);

extern "C" void psx_event_step_conservative_env_init(void);
/* Host lifecycle glue; generated guest code does not use this callback. */
extern "C" void debug_server_set_shutdown_callback(void (*shutdown)(void));
/* memory.c's last-word-store record for the idle-loop detector. */
extern "C" int g_psx_track_last_store;
extern "C" uint32_t g_guest_last_store_addr, g_guest_last_store_val;
#include "overlay_backend.h"
#include "gpu.h"
#include "draw_distance.h"
#include "mod_immediate.h"
#include "display_scanout.h"
#include "pgxp.h"
#include "pgxp_deprecation.hpp"
#include "pgxp_session.h"
#include "interrupts.h"
#include "psx_video_timing.h"
#include "present_ring.h"
#include "load_transition_ring.h"
#include "gpu_sw_renderer.h"
#include "gpu_render.h"
#include "gpu_gl_renderer.h"
#include "presentation_gpu.h"
#include "render_pass.h"
/* Declarations only: STB_IMAGE_IMPLEMENTATION lives in psx_window_icon.cpp. */
#define STBI_NO_STDIO
#include "../third_party/stb_image.h"
#include "gpu_vk_renderer.h"
#include "frame_pacing.h"
#include "present_sync.h"
#include "latency_ring.h"
#include "sio.h"
#include <recomp_input_effects.h>
#include "psx_jogcon_ffb.h"
#include "psx_jogcon_ffb_sdl.h"
#ifndef PSX_MAX_PLAYERS
#define PSX_MAX_PLAYERS 2
#endif
#ifndef PSX_MEMCARD_SLOTS
#define PSX_MEMCARD_SLOTS 2   /* runtime.cmake MEMCARD_SLOTS */
#endif
#include "psx_netplay.h"
#include "psx_stick.h"       /* radial SDL-stick -> DualShock response transform */
#include "psx_trigger.h"     /* continuous SDL trigger -> 0..255 magnitude */
#include "mod_pad_transform.h"
#include "digital_pad_snapshot.h"
#include "psx_hotkey_pad.h"   /* host shortcut bindings, direct claims */
#include "psx_stick_fold.h"   /* default-map digital stick fold (host layer) */
#include "psx_controller_type.h" /* mapped wheel-name classification */
#include "psx_netplay_rb.h"
#include "psx_selfcheck.h"
#include "psx_lobby_client.h"
#include "netplay_bios_settle.h"
#include "netplay_lan_rtt.h"
#include "netplay_exit_reason.h"
#include "netplay_lan_version.h"
#include "start_refusal.h"
#include "host_time.h"

#include "spu.h"
#include "audio_trace.h"
#include "spu_shadow.h"

/* Shared clock-domain bridge: band-limited polyphase resampler + P-only DRC.
 * The SPU renders at a fixed 44100/60 per wall-clock frame while the host
 * consumes on its own crystal; with no resampling/DRC the queue slowly drifts
 * to underrun (silence gaps). The bridge resamples ~1:1 with a <=+/-0.5% ratio
 * trim to hold the ring near target -- no gaps. See recomp_audio_drc.h. */
#include "recomp_audio_drc.h"
#include "memcard.h"
#include "debug_server.h"
#include "host_sampler.h"
#include "crash_trace.h"
#include "bios_phase_report.h"
#include "interp_report.h"
#include "freeze_heartbeat.h"
#include "config_loader.h"
#include "game_mode.h"
#include "bios_rom_alias.h"
#include "host_path.h"
#include "launcher_device.h"
#include "guncon_map.h"

#include "fast_forward.h"
#include "game_options.h"
#include "mod_plugins.h"
#include "mod_local_input_policy.h"
#include "mod_session_baseline.h"
#include "host_enhancements.h"
#include "func_override.h"
#include "mod_runtime.h"
#include "video_texture_filter.h"
#include "video_telemetry.h"
#include "host_launch_timing.h"
#include "mod_packages.h"
#include "present_image_ring.h"
#include "gpu_timeline.h"
#include "crc32.h"
#include "disc_identity.h"
#include "disc_content_hash.h"
#include "sbi_setup.h"
#include "disc_roster.h"
#include "program_set_lock.h"
#include "disc_path.h"
#include "disc_boot_image.h" /* text-image guard: the boot EXE on the disc */
#include "psx_keybinds.h"
#include "host_overlay.h"
#include "psx_disc_tray.h"
#include "psx_runtime_menu.h"
#include "psx_host_menu.h"
#include "psx_menu_host.h"     /* optional in-game menu hooks (P1 pause, ...) */    /* configurable keyboard->DualShock keybinds (keybinds.ini) */
#include "psx_window_icon.h"

#include "recomp_launcher.h"   /* shared recomp-ui Dear ImGui launcher */

#include "launcher_vsync.h"

#include "psx_sdl.h"
#include "controller_binding_snapshot.h"
#include "window_fullscreen.h"

/*
 * SDL_main.h is a single-header implementation in SDL3. Keep it in the one
 * translation unit that defines main(); including it through psx_sdl.h makes
 * every SDL-using source emit WinMain under MinGW.
 */
#include <SDL3/SDL_main.h>

#include "psx_sdl_audio.h"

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
#include "psx_path_utf8.h"
#include <fstream>
#include <iterator>
#include <sstream>
#include <iomanip>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <commdlg.h>
#include "psx_win_utf8.h"
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <netdb.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#ifndef PSX_DEFAULT_BIOS_PATH
/* Compile-time fallback name only — not an implicit player choice.
 * Runtime default with no explicit pick is bios/openbios.bin (see
 * resolve_bios_for_runtime / docs/BIOS_SELECTION.md). */
#define PSX_DEFAULT_BIOS_PATH "bios/SCPH1001.BIN"
#endif
#ifndef PSX_BUNDLED_BIOS_PATH
#define PSX_BUNDLED_BIOS_PATH "bios/openbios.bin"
#endif
#ifndef PSX_DEFAULT_GAME_CONFIG_PATH
#define PSX_DEFAULT_GAME_CONFIG_PATH ""
#endif
#ifndef PSX_WINDOW_TITLE
#define PSX_WINDOW_TITLE "psxrecomp"
#endif
#ifndef DEFAULT_DEBUG_PORT
#error DEFAULT_DEBUG_PORT must be defined by the runtime target.
#endif

extern "C" uint64_t gte_get_exec_count(void);

/* Cross-language globals defined in C translation units. Declared extern "C" at
 * file scope so MSVC gives them C linkage (matching the C definitions); without
 * this MSVC name-mangles the C++ references and they fail to link. GCC/Clang do
 * not mangle namespace-scope variables, so this is a no-op there. The existing
 * block-scope `extern` redeclarations inside functions inherit this C linkage. */
extern "C" {
    extern uint64_t psx_cycle_count;
    extern uint64_t s_frame_count;
    extern uint32_t g_overlay_region_floor;
    extern uint32_t g_text_image_lo;
    extern int      g_psx_cps_mode;
    extern uint64_t g_slice_fired, g_slice_irq_taken, g_dirty_ram_insns_run;
    extern uint64_t g_dirty_window_dispatches;
    extern uint32_t g_slice_exit_pc, g_slice_exit_reason, g_slice_exit_iter;
    extern uint32_t g_slice_exit_dispatchable, g_slice_exit_dirty, g_slice_exit_in_text, g_slice_exit_want;
    /* memory.c */
    extern uint32_t i_stat, i_mask;
    extern uint64_t g_guest_store_count;
    extern uint64_t g_vblank_ack_count;
    /* interrupts.c */
    extern uint64_t g_vblank_raise_count, g_vblank_deliver_count;
    /* dirty_ram_interp.c */
    extern uint64_t g_dirty_ram_blocks_run;
    extern uint64_t g_dirty_pump_count;
    /* overlay_loader.c */
    extern int      g_call_unit_depth;
    /* psx_bios_backend.c */
    extern int      g_psx_dispatch_depth;
}

/* Presentation-only movie timeline. Loads and rollback replace the guest
 * history even when the restored cycle matches the last presented cycle. */
static uint64_t s_fmv_timeline_epoch = 1;

/* memory.c */
extern "C" void     memory_init(const char* bios_path);
/* psx_ram_geometry.c: drop a plugin's 8 MiB request before the next boot. */
extern "C" void     psx_ram_reset_size_request(void);
extern "C" void     memory_set_sr_ptr(const uint32_t *p);
/* interrupts.c */
extern "C" void     psx_irq_set_cause_ptr(uint32_t *p);
extern "C" void     psx_set_midframe_audio_pump(void (*fn)(void));
extern "C" uint32_t memory_get_bios_checksum(void);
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
            "psxrecomp: text image guard: %u page(s) of the %s differ from the "
            "executable this build was generated from (first 0x%08X); code on "
            "those pages runs from RAM\n",
            pages, what, first | 0x80000000u);
}

/* Arm the dirty-RAM text-image guard with the boot EXE bytes. The guard is
 * load-bearing: dispatch native-safety (dirty_ram_text_native_ok) and the
 * fntrace alternate game-start latch both key off the registered image, so
 * every install must arm it — not just repo checkouts that happen to carry a
 * loose EXE copy next to game.toml. Source order:
 *   1. The local EXE file from game.toml (dev checkouts; recompiler input).
 *   2. The boot EXE extracted from the mounted disc image (end-user installs
 *      — the disc is the same bytes the BIOS loads, i.e. the true reference).
 * Registration passes ownership of the malloc'd buffer to memory.c. */
static void arm_text_image_guard(const std::string &exe_path,
                                 uint32_t load_address,
                                 const std::string &disc_path) {
    const uint32_t phys_lo = load_address & 0x1FFFFFFFu;
    /* The console loads the mounted disc's boot EXE, whichever image becomes
     * the reference below. Read it first so the source-image check always
     * judges the bytes that will be in RAM. */
    uint32_t disc_len = 0;
    std::string disc_name;
    uint8_t *disc_img = psx_read_disc_boot_image(exe_path, disc_path, &disc_len, &disc_name);
    /* 1. Local EXE file (skip the 2048-byte PS-X EXE header). */
    if (!exe_path.empty()) {
        std::ifstream ef(exe_path, std::ios::binary | std::ios::ate);
        if (ef) {
            std::streamsize sz = ef.tellg();
            if (sz > 2048) {
                uint32_t img_len = (uint32_t)(sz - 2048);
                uint8_t *img = (uint8_t *)std::malloc(img_len);
                if (img) {
                    ef.seekg(2048, std::ios::beg);
                    if (ef.read((char *)img, img_len)) {
                        dirty_ram_register_text_image(phys_lo, img, img_len);
                        std::fprintf(stdout,
                            "psxrecomp: text image guard armed (0x%08X..0x%08X, local EXE)\n",
                            load_address, load_address + img_len);
                        if (disc_img)
                            note_text_source_image(disc_img, phys_lo, disc_len,
                                                   "mounted disc's boot executable");
                        else
                            note_text_source_image(img, phys_lo, img_len,
                                                   "local boot executable");
                        std::free(disc_img);
                        return;
                    }
                    std::free(img);
                }
            }
        }
    }
    /* 2. The boot EXE from the disc image. */
    if (disc_img) {
        dirty_ram_register_text_image(phys_lo, disc_img, disc_len);
        std::fprintf(stdout,
            "psxrecomp: text image guard armed (0x%08X..0x%08X, disc %s)\n",
            load_address, load_address + disc_len, disc_name.c_str());
        note_text_source_image(disc_img, phys_lo, disc_len,
                               "mounted disc's boot executable");
        return;
    }
    std::fprintf(stdout,
        "psxrecomp: WARNING: text image guard NOT armed (no local EXE, no disc "
        "boot EXE) — no statically compiled game function will run; the game's "
        "own code is interpreted\n");
}

/* dma.c */
extern "C" void dma_init(void);

/* mdec.c */
extern "C" void mdec_init(void);
extern "C" int  mdec_recently_active(uint32_t within_frames);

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
extern "C" void     psx_host_write_half(uint32_t addr, uint16_t val);
/* Guest-side data-read wrappers: same as psx_read_* but charge PS1 main-RAM
 * read wait states (R3000A has no D-cache). Wired to cpu->read_* below so the
 * timing applies to recompiled + interpreted guest loads, not debug/device reads. */
extern "C" uint32_t psx_guest_read_word(uint32_t addr);
extern "C" uint16_t psx_guest_read_half(uint32_t addr);
extern "C" uint8_t  psx_guest_read_byte(uint32_t addr);

/* ---- SDL state ---- */
extern "C" {
SDL_Window* sdl_window = nullptr;
}
static PsxWindowFullscreen s_window_fullscreen;
static SDL_Renderer* sdl_renderer;
static SDL_Texture*  sdl_texture;
/* Per-player input device routing (PSX ports 1 & 2). Seeded from the
 * [controller] settings the launcher writes; the runtime opens the matching
 * SDL controller (or uses the keyboard) and feeds each PSX pad slot. */
static bool g_offer_frame_interpolation=true;
struct PlayerInput {
    int   kind = 0;            /* 0=none, 1=keyboard, 2=controller, 3=PS1 Mouse, 4=GunCon */
    char  guid[40] = {0};      /* SDL joystick GUID string when kind==controller */
    /* Pad input mode (PSXRecompV4::PadMode): 1=analog (default), 2=digital.
     * Game-owned plugins may register a trusted per-sample presentation policy
     * for title-specific switching, but the global launcher/config surface only
     * persists analog or digital. */
    int   mode = PSXRecompV4::PAD_MODE_ANALOG;
    int   deadzone = 3277;  /* raw SDL axis units, ~10% default */
    SDL_GameController* handle = nullptr;
    SDL_JoystickID      instance = -1;
    SDL_JoystickID      preferred_instance = -1; /* live launcher choice only */
    uint8_t rumble_small = 0;
    uint8_t rumble_large = 0;
    bool    rumble_known = false;
    bool    rumble_warned = false;
    bool    steering_wheel = false;
    /* Keyboard seat temporarily driving an adopted pad (kind 1 -> 2);
     * reverts to keyboard when that pad goes away. Never persisted. */
    bool    adopted_pad = false;
    /* EXPERIMENTAL JogCon force feedback on this pad's SDL haptics
     * ([controller] experimental_jogcon_force_feedback; psx_jogcon_ffb.h). */
    PsxJogconHaptic    ffb_haptic = {nullptr, -1, -1};
    PsxJogconFfbDriver ffb = {{0, 0}, 0};
    bool               ffb_probed = false;
};
/* game.toml [controller] experimental_jogcon_force_feedback(_invert). */
static bool g_jogcon_ffb = false;
static bool g_jogcon_ffb_invert = false;
static PlayerInput g_players[PSX_MAX_PLAYERS];
static double g_mouse_sensitivity = 1.0;
static bool   g_mouse_sensitivity_set = false;
static bool   g_mouse_capture_wanted = true;   /* mouse_capture; MouseCapture hotkey toggles */
static bool   g_mouse_capture_set = false;
static bool   g_mouse_captured = false;        /* SDL relative mode is on */
static double g_mouse_frac[2] = { 0.0, 0.0 };  /* sub-count remainder per axis */

/* Offline SIO sample loop bound (from game.toml players; clamped). */
static int g_offline_pad_count = 2;
/* Set when [controller] lock_mode pins every seat to digital — blocks the
 * DualShock-on-tap hack from settings.toml / Lobby Settings / match_caps. */
static int g_force_digital_pads = 0;
static bool g_controller_mode_locked = false;
/* Offline seat ceiling from game.toml players, optionally capped at 2 when
 * the launcher Multitap toggle is off (3+ player titles). Netplay ignores
 * this and arms multitap whenever session slot_count > 2. */
static void apply_offline_pad_count(int game_players, bool multitap_enabled)
{
    int n = game_players > 0 ? game_players : 1;
    if (n > PSX_MAX_PLAYERS) n = PSX_MAX_PLAYERS;
    if (game_players >= 3 && !multitap_enabled && n > 2)
        n = 2;
    g_offline_pad_count = n;
}
/* ARGB8888 staging buffer. The 576-row maximum preserves the full interlaced
 * PAL active canvas; wide frames can require more than the canonical width. */
static uint32_t*     sdl_pixel_buf = nullptr;
static size_t        sdl_pixel_buf_capacity = 0;
static int           sdl_texture_width = 0;
static int           sdl_texture_height = 0;

typedef void (*ModFrameHook)(void);

static std::vector<ModFrameHook>& mod_frame_hooks() {
    static std::vector<ModFrameHook> hooks;
    return hooks;
}

static void mod_call_frame_hooks() {
    auto& hooks = mod_frame_hooks();
    const size_t count = hooks.size();
    for (size_t i = 0; i < count; i++) hooks[i]();
}

/* Present-path session state — must reset on rematch (function-local statics
 * survive soft-return and poison FMV/FPS after session_reboot). */
static bool     s_disabled_frame_presented = false;
static bool     s_force_present_after_load = false;
static void     dynres_note_savestate_loaded(void);   /* dynamic resolution hold */
/* §33 SW hold-last: sdl_texture is 640x512; Live only uploads the active
 * display rect. Resim must reuse that src/dst — RenderCopy(NULL,NULL) sticks
 * the image in the upper-left corner (user-confirmed). */
static int s_sw_hold_valid = 0;
static SDL_Rect s_sw_hold_src;
static SDL_Rect s_sw_hold_dst;

/* After LOADED: optional freeze probe (PSX_POST_LOAD_PROBE=1). Off by default. */
static int      s_post_load_probe_enabled = -1; /* -1 = unread env */
static int      s_post_load_probe_left = 0;
static int      s_post_load_probe_i = 0;
static uint64_t s_post_load_probe_gp00 = 0;
static uint64_t s_post_load_probe_skip_tot = 0;
static uint64_t s_post_load_probe_swap_tot = 0;
static uint64_t s_post_load_probe_dirty_tot = 0;
static uint64_t s_post_load_probe_gp0_tot = 0;
static uint64_t s_post_load_probe_vb_raise0 = 0;
static uint64_t s_post_load_probe_vb_deliv0 = 0;
static uint64_t s_post_load_probe_vb_ack0 = 0;
static uint64_t s_post_load_probe_dirty_blks0 = 0;
static uint64_t s_post_load_probe_chk_entry0 = 0;
static uint64_t s_post_load_probe_chk_fsr0 = 0;
static uint64_t s_post_load_probe_chk_fnone0 = 0;
static uint64_t s_post_load_probe_chk_mid0 = 0;
static uint64_t s_post_load_probe_chk_eval0 = 0;
static uint64_t s_post_load_probe_chk_deliv0 = 0;
static uint64_t s_post_load_probe_cyc0 = 0;
static uint64_t s_post_load_probe_ci_unit0 = 0;
static uint64_t s_post_load_probe_ci_supp0 = 0;
static uint64_t s_post_load_probe_ci_none0 = 0;
static uint64_t s_post_load_probe_ci_sr0 = 0;
static uint64_t s_post_load_probe_ci_deliv0 = 0;
static uint64_t s_post_load_probe_ci_enter0 = 0;
static uint64_t s_post_load_probe_adv_calls0 = 0;
static uint64_t s_post_load_probe_adv_sum0 = 0;
static uint64_t s_post_load_probe_svc0 = 0;
static uint64_t s_post_load_probe_dirty_insns0 = 0;
static uint64_t s_post_load_probe_dirty_pump0 = 0;
static uint64_t s_post_load_probe_stores0 = 0;
static uint64_t s_post_load_probe_idle_n0 = 0;
static uint64_t s_post_load_probe_idle_cyc0 = 0;
static uint64_t s_post_load_probe_hz_hits0 = 0;
static uint64_t s_post_load_probe_hz_cyc0 = 0;
static Uint64   s_post_load_probe_host_t0 = 0;
static int      s_post_load_probe_stall_run = 0;
static int      s_post_load_probe_in_stall = 0;
#define POST_LOAD_STALL_PC_CAP 8
static uint32_t s_stall_pc[POST_LOAD_STALL_PC_CAP];
static uint32_t s_stall_pc_n[POST_LOAD_STALL_PC_CAP];
static int      s_stall_pc_used = 0;
#define POST_LOAD_LIVE_PC_CAP 8
static uint32_t s_live_pc[POST_LOAD_LIVE_PC_CAP];
static uint32_t s_live_pc_n[POST_LOAD_LIVE_PC_CAP];
static int      s_live_pc_used = 0;

static int post_load_probe_env_on(void) {
    if (s_post_load_probe_enabled < 0) {
        const char *e = std::getenv("PSX_POST_LOAD_PROBE");
        s_post_load_probe_enabled = (e && e[0] == '1') ? 1 : 0;
    }
    return s_post_load_probe_enabled;
}
static Uint64   s_fps_last_time = 0;
static uint64_t s_fps_last_frame = 0;
static std::string s_fps_base_title;
static int      s_fps_telemetry_enabled = -1; /* -1 = unread env */
static FramePacer s_frame_pacer = { 0 };
static int      s_turbo_present_skip = 0;
static int      s_fmv_skip_present_skip = 0;
/* Netplay + depth24: present every other vblank (admit still every tick). */
static int      s_netplay_depth24_present_skip = 0;
static uint32_t s_fmv_skip_last_mdec = 0;
static int      s_fmv_skip_hold = 0;
/* Depth24 FMV cutover: blank the first depth24+MDEC presents after leaving
 * depth24 or a *long* MDEC idle so one-frame RGB888 junk never reaches the
 * window. Short inter-frame gaps must not re-arm this (BPE ~15fps flicker). */
static int      s_d24_prev_mdec = 0;
static int      s_d24_saw_gap = 0;
static int      s_d24_cutover_blank = 0;
/* Savestate restore → audio pump: re-anchor last_cycles (declared early so
 * psx_frontend_on_savestate_loaded can set it). */
static int      g_audio_cycle_resync = 0;

/* Declared early: present_session_reset zeros it on rematch. */
static int sdl_audio_fadein_left = 0;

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
    s_frame_pacer = FramePacer{ 0 };
    s_turbo_present_skip = 0;
    s_fmv_skip_present_skip = 0;
    s_netplay_depth24_present_skip = 0;
    s_fmv_skip_last_mdec = 0;
    s_fmv_skip_hold = 0;
    s_d24_prev_mdec = 0;
    s_d24_saw_gap = 0;
    s_d24_cutover_blank = 0;
    sdl_audio_fadein_left = 0;
    /* Soft-exit can leave deferred present / flush reentrancy armed; gpu_init
     * does not clear them. Rematch then no-ops every flush → black window. */
    gpu_vblank_clear_deferred_present();
}

static int fps_telemetry_enabled(void) {
    if (s_fps_telemetry_enabled < 0) {
        const char *e = std::getenv("PSX_FPS_TELEMETRY");
        s_fps_telemetry_enabled = (e && e[0] && e[0] != '0') ? 1 : 0;
    }
    return s_fps_telemetry_enabled;
}

static void fps_telemetry_toggle(void) {
    const int enabled = fps_telemetry_enabled() ? 0 : 1;
    s_fps_telemetry_enabled = enabled;
    s_fps_last_time = 0;
    s_fps_last_frame = 0;
    if (!enabled && sdl_window && !s_fps_base_title.empty())
        SDL_SetWindowTitle(sdl_window, s_fps_base_title.c_str());
    if (!enabled)
        host_osd_set_status(NULL);
    s_fps_base_title.clear();
    host_osd_push(enabled ? "FPS readout on" : "FPS readout off", 1500);
}

/* Hold-to-act host hotkeys must not fire while the game window does not hold
 * keyboard focus.
 *
 * SDL_GetKeyboardState() returns a CACHED array that SDL updates from events.
 * A key whose key-UP is delivered to some other window stays latched in that
 * array with nothing to clear it -- and the canonical way to move focus away
 * is Alt+TAB, where TAB is exactly the fast-forward bind. The game then runs
 * at the fast-forward multiplier with no key held, indefinitely. Regaining
 * focus makes SDL reconcile the array, which is why the symptom "stops" the
 * moment you click back into the window and press anything.
 *
 * Gating on real input focus fixes that and is independently correct: a
 * hold-to-turbo must not run while the player is typing in another
 * application. Edge-triggered hotkeys are unaffected -- they go through
 * host_keymap_match() on real key EVENTS, which are only delivered to the
 * focused window in the first place.
 *
 * No window (headless, or before the window exists) means focus is not a
 * concept here; do not suppress in that case. */
static bool host_hotkey_input_focused(void) {
    if (!sdl_window) return true;
    return (SDL_GetWindowFlags(sdl_window) & SDL_WINDOW_INPUT_FOCUS) != 0;
}

static double g_fast_forward_preference = 4.0;
static bool g_fast_forward_toggle_mode = false;
static double manual_fast_forward_multiplier(void) {
    return psx_fast_forward_target(g_fast_forward_preference,
                                  std::getenv("PSX_FAST_FORWARD_SPEED"));
}

static void post_load_probe_stall_pc_note(uint32_t pc) {
    if (!pc) return;
    for (int i = 0; i < s_stall_pc_used; i++) {
        if (s_stall_pc[i] == pc) {
            if (s_stall_pc_n[i] < 0xffffffffu) s_stall_pc_n[i]++;
            return;
        }
    }
    if (s_stall_pc_used >= POST_LOAD_STALL_PC_CAP) return;
    s_stall_pc[s_stall_pc_used] = pc;
    s_stall_pc_n[s_stall_pc_used] = 1;
    s_stall_pc_used++;
}

static void post_load_probe_stall_pc_dump(const char *why) {
    if (s_stall_pc_used <= 0) return;
    std::fprintf(stderr, "post_load_probe stall_pcs (%s):", why);
    for (int i = 0; i < s_stall_pc_used; i++) {
        std::fprintf(stderr, " 0x%08X×%u",
                     (unsigned)s_stall_pc[i], (unsigned)s_stall_pc_n[i]);
    }
    std::fprintf(stderr, "\n");
}

static void post_load_probe_live_pc_note(uint32_t pc) {
    if (!pc) return;
    for (int i = 0; i < s_live_pc_used; i++) {
        if (s_live_pc[i] == pc) {
            if (s_live_pc_n[i] < 0xffffffffu) s_live_pc_n[i]++;
            return;
        }
    }
    if (s_live_pc_used >= POST_LOAD_LIVE_PC_CAP) return;
    s_live_pc[s_live_pc_used] = pc;
    s_live_pc_n[s_live_pc_used] = 1;
    s_live_pc_used++;
}

static void post_load_probe_live_pc_dump(const char *why) {
    if (s_live_pc_used <= 0) return;
    std::fprintf(stderr, "post_load_probe live_pcs (%s):", why);
    for (int i = 0; i < s_live_pc_used; i++) {
        std::fprintf(stderr, " 0x%08X×%u",
                     (unsigned)s_live_pc[i], (unsigned)s_live_pc_n[i]);
    }
    std::fprintf(stderr, "\n");
}

static void post_load_probe_arm(void) {
    if (!post_load_probe_env_on()) {
        s_post_load_probe_left = 0;
        g_plp_cycle_diag = 0;
        return;
    }
    extern uint64_t g_vblank_raise_count, g_vblank_deliver_count, g_vblank_ack_count;
    extern uint64_t g_dirty_ram_blocks_run;
    extern uint64_t g_dirty_ram_insns_run;
    extern uint64_t g_dirty_pump_count;
    extern uint64_t g_guest_store_count;
    uint64_t e = 0, fsr = 0, fn = 0, mid = 0, ev = 0, id = 0;
    psx_interrupt_check_path_diag(&e, &fsr, &fn, &mid, &ev, &id);
    uint64_t ci_u = 0, ci_s = 0, ci_n = 0, ci_sr = 0, ci_d = 0, ci_e = 0;
    overlay_loader_get_ci_skip_diag(&ci_u, &ci_s, &ci_n, &ci_sr, &ci_d, &ci_e);
    uint64_t hz_h = 0, hz_c = 0;
    psx_vsync_query_hle_horizon_totals(&hz_h, &hz_c);
    g_plp_cycle_diag = 1;
    g_plp_adv_calls = 0;
    g_plp_adv_max_chunk = 0;
    g_plp_adv_sum = 0;
    g_plp_svc_calls = 0;
    s_post_load_probe_left = 300;
    s_post_load_probe_i = 0;
    s_post_load_probe_gp00 = gpu_get_gp0_count();
    s_post_load_probe_skip_tot = 0;
    s_post_load_probe_swap_tot = 0;
    s_post_load_probe_dirty_tot = 0;
    s_post_load_probe_gp0_tot = 0;
    s_post_load_probe_vb_raise0 = g_vblank_raise_count;
    s_post_load_probe_vb_deliv0 = g_vblank_deliver_count;
    s_post_load_probe_vb_ack0 = g_vblank_ack_count;
    s_post_load_probe_dirty_blks0 = g_dirty_ram_blocks_run;
    s_post_load_probe_chk_entry0 = e;
    s_post_load_probe_chk_fsr0 = fsr;
    s_post_load_probe_chk_fnone0 = fn;
    s_post_load_probe_chk_mid0 = mid;
    s_post_load_probe_chk_eval0 = ev;
    s_post_load_probe_chk_deliv0 = id;
    s_post_load_probe_cyc0 = psx_get_cycle_count();
    s_post_load_probe_ci_unit0 = ci_u;
    s_post_load_probe_ci_supp0 = ci_s;
    s_post_load_probe_ci_none0 = ci_n;
    s_post_load_probe_ci_sr0 = ci_sr;
    s_post_load_probe_ci_deliv0 = ci_d;
    s_post_load_probe_ci_enter0 = ci_e;
    s_post_load_probe_adv_calls0 = 0;
    s_post_load_probe_adv_sum0 = 0;
    s_post_load_probe_svc0 = 0;
    s_post_load_probe_dirty_insns0 = g_dirty_ram_insns_run;
    s_post_load_probe_dirty_pump0 = g_dirty_pump_count;
    s_post_load_probe_stores0 = g_guest_store_count;
    s_post_load_probe_idle_n0 = g_idle_skip_count;
    s_post_load_probe_idle_cyc0 = g_idle_skip_cycles;
    s_post_load_probe_hz_hits0 = hz_h;
    s_post_load_probe_hz_cyc0 = hz_c;
    s_post_load_probe_host_t0 = SDL_GetPerformanceCounter();
    s_post_load_probe_stall_run = 0;
    s_post_load_probe_in_stall = 0;
    s_stall_pc_used = 0;
    s_live_pc_used = 0;
    gl_renderer_present_probe_reset();
    std::fprintf(stderr,
                 "savestate: post_load_probe armed (300 vblanks; "
                 "PSX_POST_LOAD_PROBE=1; live_pc/ci/adv diag on)\n");
}

static void post_load_probe_on_vblank(int turbo_active, int present_reached) {
    if (s_post_load_probe_left <= 0) return;
    s_post_load_probe_i++;
    s_post_load_probe_left--;

    uint64_t skip = 0, swap = 0, dirty_marks = 0;
    int force_left = 0;
    gl_renderer_present_probe_take(&skip, &swap, &dirty_marks, &force_left);
    s_post_load_probe_skip_tot += skip;
    s_post_load_probe_swap_tot += swap;
    s_post_load_probe_dirty_tot += dirty_marks;

    const uint64_t gp0_now = gpu_get_gp0_count();
    const uint64_t gp0_delta = gp0_now - s_post_load_probe_gp00;
    s_post_load_probe_gp00 = gp0_now;
    s_post_load_probe_gp0_tot += gp0_delta;

    extern uint64_t g_vblank_raise_count, g_vblank_deliver_count, g_vblank_ack_count;
    extern uint64_t g_dirty_ram_blocks_run;
    extern uint32_t i_stat, i_mask;
    extern CPUState *debug_cpu_ptr;
    const uint64_t vb_r = g_vblank_raise_count - s_post_load_probe_vb_raise0;
    const uint64_t vb_d = g_vblank_deliver_count - s_post_load_probe_vb_deliv0;
    const uint64_t vb_a = g_vblank_ack_count - s_post_load_probe_vb_ack0;
    s_post_load_probe_vb_raise0 = g_vblank_raise_count;
    s_post_load_probe_vb_deliv0 = g_vblank_deliver_count;
    s_post_load_probe_vb_ack0 = g_vblank_ack_count;
    const uint64_t dirty_blks = g_dirty_ram_blocks_run - s_post_load_probe_dirty_blks0;
    s_post_load_probe_dirty_blks0 = g_dirty_ram_blocks_run;

    uint32_t tcb = 0, gp_a = 0, gp_b = 0, gp_reg = 0;
    uint32_t sr = 0, cause = 0;
    int iec = 0, im2 = 0;
    if (debug_cpu_ptr) {
        gp_reg = debug_cpu_ptr->gpr[28];
        tcb = psx_sched_current_tcb(debug_cpu_ptr);
        sr = debug_cpu_ptr->cop0[12];    /* COP0 Status */
        cause = debug_cpu_ptr->cop0[13]; /* COP0 Cause */
        iec = (sr & 0x1u) ? 1 : 0;
        im2 = (sr & (1u << 10)) ? 1 : 0;
        /* func_8004FD14 frame-counter compare at 0x800501E8. */
        if (debug_cpu_ptr->read_word) {
            gp_a = debug_cpu_ptr->read_word(gp_reg + 2552u);
            gp_b = debug_cpu_ptr->read_word(gp_reg + 2632u);
        }
    }
    /* Hot-path check_interrupts attribution (not delivery_needed — that only
     * samples at present time and was misleading). */
    uint64_t chk_e = 0, chk_fsr = 0, chk_fn = 0, chk_mid = 0, chk_ev = 0, chk_id = 0;
    psx_interrupt_check_path_diag(&chk_e, &chk_fsr, &chk_fn, &chk_mid, &chk_ev, &chk_id);
    const uint64_t d_entry = chk_e - s_post_load_probe_chk_entry0;
    const uint64_t d_fsr = chk_fsr - s_post_load_probe_chk_fsr0;
    const uint64_t d_fnone = chk_fn - s_post_load_probe_chk_fnone0;
    const uint64_t d_mid = chk_mid - s_post_load_probe_chk_mid0;
    const uint64_t d_eval = chk_ev - s_post_load_probe_chk_eval0;
    const uint64_t d_irqd = chk_id - s_post_load_probe_chk_deliv0;
    s_post_load_probe_chk_entry0 = chk_e;
    s_post_load_probe_chk_fsr0 = chk_fsr;
    s_post_load_probe_chk_fnone0 = chk_fn;
    s_post_load_probe_chk_mid0 = chk_mid;
    s_post_load_probe_chk_eval0 = chk_ev;
    s_post_load_probe_chk_deliv0 = chk_id;
    const uint64_t cyc_now = psx_get_cycle_count();
    const uint64_t d_cyc = cyc_now - s_post_load_probe_cyc0;
    s_post_load_probe_cyc0 = cyc_now;

    uint64_t ci_u = 0, ci_s = 0, ci_n = 0, ci_sr = 0, ci_d = 0, ci_e = 0;
    overlay_loader_get_ci_skip_diag(&ci_u, &ci_s, &ci_n, &ci_sr, &ci_d, &ci_e);
    const uint64_t d_ci_unit = ci_u - s_post_load_probe_ci_unit0;
    const uint64_t d_ci_supp = ci_s - s_post_load_probe_ci_supp0;
    const uint64_t d_ci_none = ci_n - s_post_load_probe_ci_none0;
    const uint64_t d_ci_sr = ci_sr - s_post_load_probe_ci_sr0;
    const uint64_t d_ci_deliv = ci_d - s_post_load_probe_ci_deliv0;
    const uint64_t d_ci_enter = ci_e - s_post_load_probe_ci_enter0;
    s_post_load_probe_ci_unit0 = ci_u;
    s_post_load_probe_ci_supp0 = ci_s;
    s_post_load_probe_ci_none0 = ci_n;
    s_post_load_probe_ci_sr0 = ci_sr;
    s_post_load_probe_ci_deliv0 = ci_d;
    s_post_load_probe_ci_enter0 = ci_e;

    const uint64_t adv_calls = g_plp_adv_calls;
    const uint64_t adv_sum = g_plp_adv_sum;
    const uint32_t adv_max = g_plp_adv_max_chunk;
    const uint64_t svc_calls = g_plp_svc_calls;
    const uint64_t d_adv_calls = adv_calls - s_post_load_probe_adv_calls0;
    const uint64_t d_adv_sum = adv_sum - s_post_load_probe_adv_sum0;
    const uint64_t d_svc = svc_calls - s_post_load_probe_svc0;
    s_post_load_probe_adv_calls0 = adv_calls;
    s_post_load_probe_adv_sum0 = adv_sum;
    s_post_load_probe_svc0 = svc_calls;
    g_plp_adv_max_chunk = 0; /* per-frame max */

    extern uint64_t g_dirty_ram_insns_run;
    extern uint64_t g_dirty_pump_count;
    extern uint64_t g_guest_store_count;
    const uint64_t d_dirty_insns = g_dirty_ram_insns_run - s_post_load_probe_dirty_insns0;
    const uint64_t d_dirty_pump = g_dirty_pump_count - s_post_load_probe_dirty_pump0;
    const uint64_t d_stores = g_guest_store_count - s_post_load_probe_stores0;
    s_post_load_probe_dirty_insns0 = g_dirty_ram_insns_run;
    s_post_load_probe_dirty_pump0 = g_dirty_pump_count;
    s_post_load_probe_stores0 = g_guest_store_count;

    const uint64_t d_idle_n = g_idle_skip_count - s_post_load_probe_idle_n0;
    const uint64_t d_idle_cyc = g_idle_skip_cycles - s_post_load_probe_idle_cyc0;
    s_post_load_probe_idle_n0 = g_idle_skip_count;
    s_post_load_probe_idle_cyc0 = g_idle_skip_cycles;

    uint64_t hz_h = 0, hz_c = 0;
    psx_vsync_query_hle_horizon_totals(&hz_h, &hz_c);
    const uint64_t d_hz_hits = hz_h - s_post_load_probe_hz_hits0;
    const uint64_t d_hz_cyc = hz_c - s_post_load_probe_hz_cyc0;
    s_post_load_probe_hz_hits0 = hz_h;
    s_post_load_probe_hz_cyc0 = hz_c;

    const Uint64 host_now = SDL_GetPerformanceCounter();
    const Uint64 host_freq = SDL_GetPerformanceFrequency();
    const double host_ms = (host_freq > 0)
        ? (1000.0 * (double)(host_now - s_post_load_probe_host_t0) /
           (double)host_freq)
        : 0.0;
    s_post_load_probe_host_t0 = host_now;

    GpuDisplayInfo di;
    gpu_get_display_info(&di);
    const int rect_dirty = (di.width > 0 && di.height > 0)
        ? gl_renderer_present_rect_dirty((int)di.display_x, (int)di.display_y,
                                         (int)di.width, (int)di.height)
        : 0;

    CDROMDebugState cd;
    cdrom_debug_snapshot(&cd);
    const int cd_wait = cdrom_savestate_cd_wait_active();
    const int boost_left = cdrom_savestate_boost_vblanks_remaining();
    const int xa = cdrom_xa_stream_active();

    const uint32_t irq_pc = psx_last_irq_check_pc();
    const uint32_t resume_pc = psx_compiled_irq_resume_pc();
    extern uint32_t g_debug_current_func_addr;
    extern uint32_t g_debug_last_store_pc;
    extern int g_psx_dispatch_depth;
    const uint32_t func = g_debug_current_func_addr;
    const uint32_t store_pc = g_debug_last_store_pc;
    const uint32_t live_pc = debug_cpu_ptr ? debug_cpu_ptr->pc : 0u;
    const uint32_t live_ra = debug_cpu_ptr ? debug_cpu_ptr->gpr[31] : 0u;
    const int unit_depth = overlay_loader_call_unit_depth();
    const int disp_depth = g_psx_dispatch_depth;
    int cooldown_left = 0;
    int in_exc = 0;
    psx_get_freeze_diag(NULL, NULL, &in_exc, &cooldown_left, NULL, NULL);

    const int stalled = (gp0_delta == 0);
    if (stalled) {
        s_post_load_probe_stall_run++;
        s_post_load_probe_in_stall = 1;
        post_load_probe_stall_pc_note(irq_pc ? irq_pc : resume_pc);
        post_load_probe_stall_pc_note(func);
        post_load_probe_live_pc_note(live_pc);
    } else if (s_post_load_probe_in_stall) {
        std::fprintf(stderr,
                     "post_load_probe STALL_END at #%d after %d vblanks "
                     "(irq_pc=0x%08X resume=0x%08X func=0x%08X "
                     "live=0x%08X ra=0x%08X unit=%d disp=%d)\n",
                     s_post_load_probe_i, s_post_load_probe_stall_run,
                     (unsigned)irq_pc, (unsigned)resume_pc, (unsigned)func,
                     (unsigned)live_pc, (unsigned)live_ra,
                     unit_depth, disp_depth);
        post_load_probe_stall_pc_dump("end");
        post_load_probe_live_pc_dump("end");
        s_post_load_probe_in_stall = 0;
        s_post_load_probe_stall_run = 0;
        s_stall_pc_used = 0;
        s_live_pc_used = 0;
    }

    /* Dense samples during soft-stall; otherwise first 32 + every 15. */
    const int log_line =
        stalled ||
        (s_post_load_probe_i <= 32) ||
        (s_post_load_probe_i % 15 == 0) ||
        (s_post_load_probe_left == 0);
    if (log_line) {
        std::fprintf(stderr,
            "post_load_probe #%d: live=0x%08X ra=0x%08X "
            "irq_pc=0x%08X resume=0x%08X func=0x%08X "
            "store=0x%08X idle=0x%08X unit=%d disp=%d turbo=%d reached=%d "
            "swap=%llu skip=%llu dirty_marks=%llu force=%d rect_dirty=%d "
            "fb=%ux%u@(%u,%u) dis=%d d24=%d gp0=%llu "
            "cd(pend=%d cmd=0x%02X dly=%d read=%d rdly=%d xa=%d wait=%d boost=%d) "
            "exc=%d cool=%d istat=0x%X imask=0x%X "
            "vb(r=%llu d=%llu a=%llu) tcb=0x%08X "
            "gp9f8=%d gpA48=%d dirty_blks=%llu dins=%llu dpump=%llu stores=%llu "
            "sr=0x%08X iec=%d im2=%d cause=0x%08X cyc=%llu host_ms=%.2f "
            "chk(e=%llu fsr=%llu fn=%llu mid=%llu eval=%llu irq=%llu) "
            "ci(unit=%llu supp=%llu none=%llu sr=%llu deliv=%llu enter=%llu) "
            "adv(n=%llu sum=%llu max=%u svc=%llu) "
            "idle_skip(n=%llu cyc=%llu) hz(n=%llu cyc=%llu)\n",
            s_post_load_probe_i,
            (unsigned)live_pc, (unsigned)live_ra,
            (unsigned)irq_pc, (unsigned)resume_pc, (unsigned)func,
            (unsigned)store_pc, (unsigned)g_idle_skip_last_pc,
            unit_depth, disp_depth,
            turbo_active, present_reached,
            (unsigned long long)swap, (unsigned long long)skip,
            (unsigned long long)dirty_marks, force_left, rect_dirty,
            (unsigned)di.width, (unsigned)di.height,
            (unsigned)di.display_x, (unsigned)di.display_y,
            di.disabled ? 1 : 0, di.depth24 ? 1 : 0,
            (unsigned long long)gp0_delta,
            cd.pending_pending, (unsigned)cd.pending_cmd, cd.pending_delay,
            cd.reading, cd.read_delay, xa, cd_wait, boost_left,
            in_exc, cooldown_left, (unsigned)i_stat, (unsigned)i_mask,
            (unsigned long long)vb_r, (unsigned long long)vb_d,
            (unsigned long long)vb_a, (unsigned)tcb,
            (int)gp_a, (int)gp_b, (unsigned long long)dirty_blks,
            (unsigned long long)d_dirty_insns, (unsigned long long)d_dirty_pump,
            (unsigned long long)d_stores,
            (unsigned)sr, iec, im2, (unsigned)cause,
            (unsigned long long)d_cyc, host_ms,
            (unsigned long long)d_entry, (unsigned long long)d_fsr,
            (unsigned long long)d_fnone, (unsigned long long)d_mid,
            (unsigned long long)d_eval, (unsigned long long)d_irqd,
            (unsigned long long)d_ci_unit, (unsigned long long)d_ci_supp,
            (unsigned long long)d_ci_none, (unsigned long long)d_ci_sr,
            (unsigned long long)d_ci_deliv, (unsigned long long)d_ci_enter,
            (unsigned long long)d_adv_calls, (unsigned long long)d_adv_sum,
            (unsigned)adv_max, (unsigned long long)d_svc,
            (unsigned long long)d_idle_n, (unsigned long long)d_idle_cyc,
            (unsigned long long)d_hz_hits, (unsigned long long)d_hz_cyc);
    }
    if (s_post_load_probe_left == 0) {
        if (s_post_load_probe_in_stall) {
            post_load_probe_stall_pc_dump("done-still-stalled");
            post_load_probe_live_pc_dump("done-still-stalled");
        }
        g_plp_cycle_diag = 0;
        std::fprintf(stderr,
            "post_load_probe DONE: n=%d swap_tot=%llu skip_tot=%llu "
            "dirty_tot=%llu gp0_tot=%llu\n",
            s_post_load_probe_i,
            (unsigned long long)s_post_load_probe_swap_tot,
            (unsigned long long)s_post_load_probe_skip_tot,
            (unsigned long long)s_post_load_probe_dirty_tot,
            (unsigned long long)s_post_load_probe_gp0_tot);
    }
}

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
    s_replay_guest_restored = true;
    s_replay_terminal_boundary = false;
    replay_session_on_state_restore();
    ++s_fmv_timeline_epoch;
    psx_local_mouse_reset();
    mod_runtime_on_savestate_loaded();
    dynres_note_savestate_loaded();

    s_disabled_frame_presented = false;
    s_force_present_after_load = true;
    /* Re-anchor wall pacing + FPS baseline: admit may have blocked for seconds
     * in the load barrier with next_deadline in the past. */
    s_frame_pacer = FramePacer{ 0 };
    s_fps_last_time = 0;
    s_fps_last_frame = 0;
    /* Re-anchor guest-cycle→sample budgeting (pump clears queued PCM too). */
    g_audio_cycle_resync = 1;
    /* Depth24 FMV: drop ephemeral present hold/cutover so restored VRAM shows.
     * Upload span came back with the GPU snap; treat MDEC as already active if
     * depth24 is on so we don't full-black the first post-load presents. */
    gpu_depth24_on_savestate_loaded();
    s_d24_cutover_blank = 0;
    s_d24_saw_gap = 0;
    s_d24_prev_mdec = gpu_display_is_depth24() ? 1 : 0;
    /* Depth24 load skipped framebuffer-sized CPU→GPU uploads — including the
     * full-VRAM boot_state blit — so restage the mirror into the FBO/image
     * before present. Otherwise post-FMV menus miss texture pages. Safe
     * no-ops when that backend was never brought up. */
    gl_renderer_restage_vram_after_savestate();
    vk_renderer_restage_vram_after_savestate();
    /* GL present-dirty early-out can skip SwapWindow when the restored frame
     * matches the last swap (typical on 2nd+ load of the same slot). Invalidate
     * tiles + force several swaps so the window actually updates. Safe no-op
     * when the GL pipeline was never brought up. */
    gl_renderer_invalidate_present();
    post_load_probe_arm();
}

/* [video] options, resolved from the game config (defaults: native + AA). */
static int           g_video_scale = 1;     /* internal-resolution SSAA factor */
/* Linear present filtering for this session: the title's [video]
 * antialiasing, or the player's Smooth scaling setting (session_host_look). */
static bool          g_video_aa    = true;
static int           g_video_post_aa = 0;   /* [video] antialiasing_mode / PSX_AA_MODE (GL_POST_AA_*) */
static int           g_video_post_aa_env = -1; /* one-run override survives mod resolution */
static float         g_video_bloom = 0.0f;  /* [video] bloom (PSX_BLOOM overrides) */
static std::string   g_video_post_shader;   /* [video] post_shader (PSX_POST_SHADER overrides) */
static int           g_video_ss_milli = 1000; /* [video] supersample / PSX_SUPERSAMPLE */
static bool          g_video_mod_supersample_chosen = false;

/* [video] match_display_max_lines (0 = none): the display height Match
 * display and its dynamic-resolution floor resolve
 * against, capped. On an 8K panel Match display x1.5 asks 27x, past the
 * full-VRAM surface, where the high-resolution window engages and dynamic
 * resolution cannot step; a title can cap it at, say, 4K lines. */
static int g_video_match_max_lines = 0;
static int g_video_ss_disable_at_lines = 0;
static int display_supersample(SDL_Window *window) {
    return psx_ir_display_supersample(g_video_ss_milli,
        psx_sdl_display_pixel_height(window), g_video_ss_disable_at_lines);
}
static int match_display_px_h(SDL_Window *window) {
    const int h = psx_sdl_display_pixel_height(window);
    return (g_video_match_max_lines > 0 && h > g_video_match_max_lines)
               ? g_video_match_max_lines : h;
}
/* FMV present reconstruction (VIDEO_FMV_FILTER_*), pushed to the GL renderer
 * once the session's look is resolved. Only consulted while g_video_aa is on. */
static int           g_video_fmv_filter = PSXRecompV4::VIDEO_FMV_FILTER_DEFAULT;
/* Scanline post-process (host display enhancement). Off by default; set for
 * the session from the title's [video] scanlines and the player's CRT filter
 * settings, then
 * changed for the session only by the PSX_SCANLINES env override, the F6
 * hotkey, or the `scanline` TCP command. Strength 0..1 is the dark-gap depth.
 * Pushed to the GL renderer each present alongside the FMV filter. */
static bool          g_video_scanlines = false;
static float         g_video_scanline_strength = 0.5f;

/* Single point that changes scanline state: keeps the g_video_* mirror (used by
 * the hotkey and startup banner) in lockstep with the GL renderer, so the F6
 * hotkey, the PSX_SCANLINES env override, and the `scanline` TCP command can be
 * mixed without drifting. Declared extern "C" so debug_server.c can call it. */
extern "C" void psx_video_set_scanlines(int on, float strength) {
    g_video_scanlines = on ? true : false;
    if (strength >= 0.f && strength <= 1.f) g_video_scanline_strength = strength;
    gl_renderer_set_scanlines(g_video_scanlines ? 1 : 0,
                              g_video_scanline_strength);
}

/* Texture filtering for this session (PSX_TEXTURE_FILTER_*): the title's
 * [video] texture_filtering, or the player's Texture filtering setting. */
static int           g_video_texfilter = PSX_TEXTURE_FILTER_NEAREST;
static int           g_mod_texfilter = -1;
static bool          g_video_texfilter_from_env = false;
/* A trusted plugin may choose the title's look, but an explicit player filter
 * choice keeps its documented priority, including across session setup. */
static int session_texture_filter(int mod_mode) {
    if (g_video_texfilter_from_env) return g_video_texfilter;
    PsxHostEnhRequests req;
    psx_host_enh_requests(&req);
    if (req.image && req.image_texture_filter != PSX_HOST_ENH_DEFAULT)
        return req.image_texture_filter;
    return mod_mode < 0 ? g_video_texfilter : mod_mode;
}

/* Sub-pixel vertex precision + perspective-correct UVs (PGXP-style). Visual
 * only: the PS1-visible GTE SXY FIFO stays integer, so guest-side culling and
 * SXY readback are untouched. Default off = the faithful floor. */
static int           g_video_geometry_correction   = 0;
static int           g_video_perspective_texturing = 0;
static int           g_video_pgxp_cpu_mode         = 0;
static float         g_video_pgxp_tolerance        = 0.5f;
/* game.toml [video] tuning. Session arming selects dataflow-only/no-clamp
 * defaults in hook builds unless the title supplied an explicit value. */
static int           g_video_pgxp_tolerance_set = 0;
static int           g_video_pgxp_position_fallback_set = 0;
static int           g_video_pgxp_position_fallback   = 1;
static int           g_video_pgxp_preserve_projection = 0;
/* PGXP renderer features (G1.14); PSX_PGXP_DEPTH / _COLOR / _SEAM override. */
static int           g_video_pgxp_depth_buffer = 0;
static int           g_video_fmv_chroma = 0;   /* [video] fmv_chroma_smoothing / PSX_FMV_CHROMA */
/* [video] texture_lod / anisotropic_filtering; PSX_TEXTURE_LOD / PSX_ANISO. */
static int           g_video_texture_lod = 0, g_video_aniso = 1;
static int           g_video_accurate_blending = 1;   /* [video] accurate_blending / PSX_ACCURATE_BLENDING */
static int           g_video_dithering = 1;   /* [video] dithering / PSX_DITHERING */
static int resolve_host_dithering(int mode) {
    if (const char* value = std::getenv("PSX_DITHERING")) return std::atoi(value);
    return mode;
}
static int           g_video_pgxp_color_correction = 0;
static int           g_video_pgxp_seam = 0;
static float         g_video_pgxp_depth_threshold = 4096.0f;
/* [video] pgxp_mod_only (G1.12): the title ships PGXP through its own
 * mod, which is then the one switch -- the [video]
 * geometry_correction / perspective_texturing / pgxp_cpu_mode values are not
 * applied and the launcher hides its Perspective textures row. */
static int           g_video_pgxp_mod_only            = 0;
static int           g_video_renderer = PSXRecompV4::DEFAULT_VIDEO_RENDERER;

/* The session's internal resolution (internal_resolution.h): the title's
 * [video] internal_resolution, or the player's Internal resolution setting
 * (session_internal_resolution). The value supersedes the legacy
 * supersampling factor (g_video_scale) once set; PSX_IR_UNSET leaves the
 * factor as game.toml wrote it. Auto (PSX_IR_AUTO) is Match display with
 * dynamic resolution on. PSX_INTERNAL_RESOLUTION lives apart in
 * g_video_internal_res_env: it wins for the run, so two local peers sharing
 * one install stay independent. */
static int           g_video_internal_res = PSX_IR_UNSET;
static int           g_video_internal_res_env = PSX_IR_UNSET;
/* The title's baseline, captured when the config loads: its internal
 * resolution and dynamic resolution, its legacy supersampling factor and its
 * [video] supersample. Every session start restores it before the mod's
 * player's setting applies, so a rematch never inherits the last session's
 * scale. */
static PsxHostResolution g_title_resolution = {PSX_IR_UNSET, 0, 720, 1000};
static int           g_title_scale = 1;
static int           g_title_ss_milli = 1000;
/* Dynamic resolution (dynamic_resolution.h): the internal resolution above is
 * the ceiling, and the GL scale steps down to the floor only while the game
 * would miss frames. The player's Automatic resolution setting turns it on or
 * off; without it the title's [video] dynamic_resolution stands. The
 * floor is the title's [video] dynamic_resolution_min. PSX_DYNRES=0/1 and
 * PSX_DYNRES_MIN win for one run. */
static int           g_video_dynres = 0;
static int           g_video_dynres_min = 720;
static int           g_video_dynres_env = -1;
static int           g_video_dynres_min_env = PSX_IR_UNSET;
/* The controller and its per-interval books (dynres_tick). */
struct DynresHost {
    bool active = false;
    DynresController ctl{};
    uint64_t last_t = 0;
    uint64_t last_pacer = 0;
    GlHostLedger last_ledger{};
    uint64_t pacer_ticks = 0;     /* frame_pacer_wait, while active */
    uint64_t step_ticks = 0;      /* the step taken after the last sample */
    int drawable_w = 0, drawable_h = 0;
    bool game_started = false;
    double hold_request_s = 0.0;  /* asked by an event (savestate load) */
    const char *hold_reason = "";
    unsigned long long last_windows = 0;
    /* the last step, for the trace and the dynres command */
    int step_from = 0, step_to = 0;
    double step_ms = 0.0, step_interval_ms = 0.0;
    bool step_measure_next = false;
    FILE *trace = nullptr;
    double t0_s = 0.0;
    /* Render-thread mode (dynres_tick_rt): the render thread's per-frame
     * costs and the queue's backpressure replace the wall-time model. */
    bool rt_mode = false;
    DynrtController rt{};
    GlRthCosts last_costs{};
    uint64_t last_bp_ns = 0;
    /* Smooth motion's generated frames (dynres_tick_rt). */
    uint64_t last_gen = 0, last_gen_meas = 0, last_gen_cost_ns = 0;
    double gen_mean_s = 0.0, gen_pending_s = 0.0;
    unsigned long long rt_last_windows = 0;
    bool rt_trace_header = false;
    double rt_win_cpu_ms = 0.0, rt_win_gpu_ms = 0.0;   /* last window's means */
    double rt_acc_cpu = 0.0, rt_acc_gpu = 0.0;
    uint64_t rt_acc_frames = 0, rt_acc_gpu_frames = 0;
};
static DynresHost g_dynres;
/* A savestate load re-stages VRAM and re-anchors pacing: hold for a while. */
static void dynres_note_savestate_loaded(void) { g_dynres.hold_request_s = 2.0; }

static int           g_video_ref_lines = PSX_IR_DEFAULT_REF_LINES;
/* The scale asked of the backend before its own clamp (GL reports its real
 * scale only after context init), and whether that request applies (netplay
 * software-only forces 1x). Used for the opt-in HiDPI window and Match display. */
static int           g_video_requested_scale = 1;
static bool          g_video_scale_applies = true;
static bool          g_video_hidpi_window = false;

static int video_scale_ceiling(void) {
    return g_video_renderer == 1 ? GL_MAX_INTERNAL_SCALE : SW_MAX_INTERNAL_SCALE;
}

/* Session priority: environment override, a title mod's request
 * (psx_mod_set_internal_resolution), then the session's choice: the Internal
 * Resolution mod's, or the title's baseline.
 * Auto renders at its ceiling, Match display; dynres_requested() says whether
 * the scale may step down under it. */
static int effective_internal_resolution(void) {
    const uint32_t mod_lines = psx_mod_internal_resolution_request();
    return psx_ir_ceiling(g_video_internal_res_env != PSX_IR_UNSET ? g_video_internal_res_env
        : mod_lines ? (int)mod_lines : g_video_internal_res);
}

/* Resolve the Internal resolution preset into g_video_scale. display_px_h is
 * the monitor's pixel height for Match display (0 = not known yet: 1x until
 * the window exists). No-op while unset. */
static void apply_internal_resolution(int display_px_h) {
    const int preset = effective_internal_resolution();
    if (preset == PSX_IR_UNSET && !g_video_mod_supersample_chosen) return;
    g_video_scale = psx_host_enh_render_scale(preset, g_video_ref_lines,
        display_px_h, video_scale_ceiling(), display_supersample(nullptr), g_video_match_max_lines,
        g_title_scale, g_video_mod_supersample_chosen);
}

static std::string   g_bezel_path;      /* mod-owned OpenGL margin artwork */
/* sfex2p-port: margin artwork a title draws itself, handed over as pixels (no
 * file): ready from the very first frame, before the saves folder exists. */
static std::vector<unsigned char> g_bezel_pixels;
static int           g_bezel_pixels_w = 0, g_bezel_pixels_h = 0;
/* sfex2p-port: aspecto de la VENTANA pedido por el mod (0 = el del juego). El
 * juego sigue con su aspecto (pillarbox); solo la ventana nace mas ancha. */
static int           g_mod_window_aspect_num = 0, g_mod_window_aspect_den = 0;
static int           g_fullscreen     = 0;  /* tri-state: 0 windowed, 1 borderless (desktop)
                                              * fullscreen, 2 exclusive fullscreen */
static int           g_video_screen   = 0;  /* 0=raw,1=crt,2=composite,3=trinitron (session) */
static int           g_video_win_w    = 0;    /* 0 = fit the display; see clamp_window_aspect */
static bool          g_audio_spu_hq   = false; /* SPU float-shadow, session (env overrides) */
/* The host audio device's sample rate: the runtime's built-in output rate
 * (not a player setting; the SPU mixes at 44.1 kHz). */
static constexpr int g_audio_freq     = 44100;
static int           g_auto_skip_fmv  = 0;   /* skip FMVs the instant they're detected */
/* Local rewind is opt-in: the snap ring is whole-machine state on a frame
 * cadence, too much to charge every host for a feature many never open. The
 * session's values come from the player's Rewind settings (settings.toml);
 * session_host_look() sets them, off by default. */
static int           g_rewind_enabled = 0;
/* sfex2p-port: built with -DPSX_REWIND=OFF. The menu hides the controls; a
 * saved setting, F8 or the pad shortcut must not turn it on either. Not in
 * psx_rewind.c: that file is part of the execution identity. */

static constexpr bool kRewindBuilt = false;

static void rewind_toggle(void) { if (kRewindBuilt) (void)psx_rewind_toggle(); }
static int           g_rewind_depth  = 50;  /* local rewind snap count (50/100/150/200) */
static int           g_rewind_interval = 15; /* frames between snaps (1/4/8/12/15) */
/* The title's look: its game.toml [video] screen_kind / scanlines /
 * scanline_strength / antialiasing / texture_filtering / fmv_filter and
 * [audio] spu_hq, captured when the config loads. The player's CRT filter,
 * image filtering and enhanced audio settings resolve over it at every session
 * start (session_host_look); without them it is exactly what the title ships. */
static PsxHostLook   g_title_look = {0, 0, 50, 1, 0, 0, 0, 1};
static std::string g_title_post_shader;
static PsxHostPostLook g_title_post_look = {0, 0.0f, nullptr};
static int           g_hotkey_pad_rewind = 1272;       /* select + r3 */
static int           g_hotkey_pad_save_state_menu = 2040;/* select + r1 */
static int           g_hotkey_pad_fast_forward = 1528;   /* select + l1 (hold) */
static int           g_hotkey_pad_fast_forward_toggle = 0; /* unbound: latch fast-forward */
/* Direct host shortcuts the running title allows (bit per PSX_MOD_SHORTCUT_*,
 * psx_mod_allow_direct_shortcut); cleared at every mod session start. */
static uint32_t      g_direct_shortcut_allowed = 0;
/* SDL buttons of P1's gamepad (or the debug host layer) currently claimed by
 * a direct shortcut and removed from the guest pad; see psx_hotkey_pad.h. */
static uint32_t      g_p1_claimed_buttons = 0;
static uint32_t      g_p1_claim_latched = 0;
/* Title-declared direct shortcut ([controller] direct_shortcut / _button):
 * the launcher captures that action as one button and defaults it there. */
static int           g_title_direct_shortcut = -1;
static int           g_title_direct_button = -1;
/* [controller] select_shortcuts = false: the title uses Select combinations
 * itself, so the Select + button shortcuts start unbound (saved settings
 * still win). */
static int           g_title_select_shortcuts = 1;

/* psx_mod_set_host_rumble: per-seat title rumble, stamped with the rumble
 * VBlank. The shared input owner composes and expires the two sources. */
static ri_haptics* g_haptics = nullptr;
static ri_haptics* controller_haptics() {
    if (!g_haptics) {
        const ri_haptic_profile profile = {100u, 0u};
        g_haptics = ri_haptics_create(PSX_MAX_PLAYERS, profile);
        if (!g_haptics) std::abort();
    }
    return g_haptics;
}
static uint32_t          g_rumble_vblank = 0;

static uint32_t      g_savestate_input_guard_min_until = 0;
static uint32_t      g_savestate_input_guard_max_until = 0;
static int           g_headless       = 0;   /* debug/CI frontend: no SDL window/audio */
/* Test frontend: the full windowed runtime (presenter, frame interpolation,
 * render passes) in a window that is never shown. For automated checks of
 * presentation features without putting a window on the desktop; drive it
 * over TCP like --headless. */
static int           g_hidden_window  = 0;
static int           g_headless_opengl = 0;   /* explicit GL validation; fail instead of fallback */
static SDL_Window*   s_headless_gl_window = nullptr; /* separate from the host input/present window */

/* FMV instant-skip via the game's OWN end-of-movie path. Tomba's MDEC player
 * (FUN_8001efe8) tears a movie down when the streamed frame number reaches that
 * movie's per-movie total minus 3; writing the current movie's total down to
 * g_fmv_skip_end_total makes the player end it on the next frame — a natural end
 * that reaches EVERY movie. g_fmv_skip_total_table = base of the per-movie u16
 * total table; g_fmv_skip_movie_id = guest addr of the current-movie-id byte.
 * 0 table => fall back to START injection. See [video] fmv_skip_* in game.toml. */
static uint32_t      g_fmv_skip_total_table = 0;
static uint32_t      g_fmv_skip_movie_id    = 0;
static int           g_fmv_skip_end_total   = 3;
/* fmv_skip_no_xa: detect FMVs on MDEC activity alone (silent RAM-preloaded
 * movies never stream XA, so the default MDEC+XA detector misses them —
 * Tomba2's Whoopee Camp logo). Presentation-side fast-forward only. */
static int           g_fmv_skip_no_xa       = 0;
static int           g_fmv_skip_no_xa_hold  = 4;
/* Low-latency present options (see [video] in config_loader). Measured on a
 * 60Hz box the dominant input->photon cost is NOT vsync at the swap (that
 * blocks ~tens of us) but that input is sampled ~one pacer-wait (~13.6ms)
 * before the frame the CPU then renders from it. g_low_latency_input re-samples
 * the pad AFTER the wall-clock pacer (just before present) so the next CPU frame
 * reads near-fresh input. g_video_vsync controls the GL swap interval
 * (1=vsync/tear-free, 0=immediate/lowest display latency+tearing, -1=adaptive);
 * it trims the display-side scanout latency the CPU-side ring can't see.
 *
 * A deadline pacer caps guest speed even if the driver ignores swap blocking.
 * A matching panel can supply the guest clock; a faster panel synchronizes
 * scanout while the pacer retains the guest cadence. Do not equate clock
 * ownership with the swap interval or high-refresh fullscreen can tear. */
static int           g_low_latency_input = 1;
/* [video] render_thread (docs/RENDER_THREAD.md): the GL backend runs on its
 * own thread. Started at the first vblank once the context and every startup
 * GL call are done; s_render_thread_tried keeps it to one attempt. */
static int           g_render_thread = 0;
static bool          g_launcher_vulkan_available = false;
static bool          g_offer_render_pipeline = true;
static bool          g_launcher_quick_controls = false;  /* game.toml [launcher] quick_controls */
static int           g_render_thread_frames = 2;
/* [video] frame_generation (docs/FRAME_GENERATION.md), with the render thread. */
static int           g_frame_generation = 0; /* retired legacy presentation */
static int           g_frame_generation_method = 0;   /* [video] frame_generation_method: 0 redraw, 1 reprojection */
/* [video] present_thread (docs/RENDER_THREAD.md), with the render thread. */
static int           g_present_thread = 0;
/* The player's persisted pipeline choice (game.toml default < settings.toml),
 * before any PSX_* env override for this run. The launcher seeds from and
 * saves to these so a one-run env A/B is never written to settings.toml.
 * The pipeline starts once at boot: a change applies at next launch. */
static int           g_render_thread_pref = 0;
static int           g_present_thread_pref = 0;
static int           g_frame_generation_pref = 0;
static int           g_present_thread_slots = 3;
static int           s_render_thread_tried = 0;
static int           g_video_vsync        = 1;
static int           g_frame_interpolation = 0; /* retired legacy presentation */
static int           g_frame_interpolation_fps = 0;
static int           g_frame_interpolation_blend =
    PSX_MOD_FRAME_INTERPOLATION_LINEAR;
static int           g_frame_interpolation_blend_default =
    PSX_MOD_FRAME_INTERPOLATION_LINEAR;
/* Presentation is sped up this VBlank (manual fast-forward, turbo-through-
 * loads, FMV auto-skip, TCP turbo). Render passes are refused meanwhile. */
static int           s_presentation_fast_forward = 0;
/* Mod-owned blend source; reset_mod_owned_presentation() sets VBLANK. */
static int           g_frame_interpolation_source =
    PSX_MOD_FRAME_SOURCE_VBLANK;
static std::array<int, PSX_MAX_PLAYERS> g_mod_controller_mode_override =
    [] {
        std::array<int, PSX_MAX_PLAYERS> modes{};
        modes.fill(-1);
        return modes;
    }();
struct ModControllerPresentationPolicy {
    PSXModControllerPresentationCallback callback = nullptr;
    int initial_mode = PSXRecompV4::PAD_MODE_ANALOG;
    int config_capable = 0;
};
static ModControllerPresentationPolicy
    g_mod_controller_policy[PSX_MAX_PLAYERS];
static_assert((int)PSX_MOD_CONTROLLER_ANALOG ==
              (int)PSXRecompV4::PAD_MODE_ANALOG);
static_assert((int)PSX_MOD_CONTROLLER_DIGITAL ==
              (int)PSXRecompV4::PAD_MODE_DIGITAL);
static double        g_host_refresh_hz = 0.0;
static double        g_host_refresh_max_hz = 0.0;   /* panel maximum (VRR) */
static constexpr double PSX_FRAME_PERIOD_MS = 1000.0 / 59.94;
static double        g_guest_frame_period_ms = PSX_FRAME_PERIOD_MS;
static double        g_frame_period_ms = PSX_FRAME_PERIOD_MS;
static int           g_host_refresh_display_idx = -2;
static uint64_t      g_host_refresh_last_probe_ms = 0;
static bool          g_mod_native_vblank_rate = false;
static uint32_t      g_mod_native_vblank_fps = 0;
/* Activation-time request. -1 means no enabled mod owns load acceleration. */
static int           g_mod_load_wall_multiplier = -1;
static int           g_mod_load_release_frames = -1;
static int           g_mod_disc_speed_divisor = -1;
static int           g_mod_disc_instant_rate = -1;

static int present_vsync_owns_cadence(void);
static int present_effective_swap_interval(void);
static int present_should_wall_pace(void);
static void apply_present_cadence(void);
static void refresh_host_display_cadence(int force_log, int force_probe);
static void log_present_cadence(void);

/* FMV auto-skip detection hooks (cdrom.c / mdec.c). */
extern "C" int      cdrom_xa_stream_active(void);
extern "C" uint32_t mdec_get_decode_count(void);

/* Debug observability: expose the RESOLVED FMV-skip + config state so the TCP
 * debug server can report the runtime truth (which game.toml path actually loaded,
 * and what auto_skip_fmv / the frame-count-table params resolved to) instead of us
 * inferring it from the .toml on disk. Set once in main() after the config path is
 * resolved. */
const char *g_active_config_path = nullptr;

/* Display aspect W:H (default 4:3 = native). Wider aspects enable the
 * widescreen hack: GTE X-squash + stretched present (see [video] aspect_ratio
 * in config_loader.h). */
static int           g_video_depth24_trailing_margin = 8;
static int           g_video_aspect_num = 4;
static int           g_video_aspect_den = 3;
/* [video] fov_scale — VR perspective multiplier on the GTE projection distance
 * H (1.0 = faithful). env PSX_GTE_FOV_SCALE overrides it. */
static double        g_fov_scale = 1.0;
/* Resize-driven widescreen. The user's fixed aspect is still used to shape the
 * initial window; after the game window exists these values follow its live
 * aspect, clamped to 4:3..the widest mode offered by the title. */
static bool          g_ws_adaptive_view = false;
static int           g_ws_adaptive_max_num = 16;
static int           g_ws_adaptive_max_den = 9;
static bool ensure_sdl_pixel_buf_capacity(size_t pixels) {
    if (pixels <= sdl_pixel_buf_capacity) return true;
    void* next = std::realloc(sdl_pixel_buf, pixels * sizeof(uint32_t));
    if (!next) {
        std::fprintf(stderr, "psxrecomp: failed to allocate %zu present pixels\n", pixels);
        return false;
    }
    sdl_pixel_buf = (uint32_t*)next;
    sdl_pixel_buf_capacity = pixels;
    return true;
}
/* [netplay] content_negotiation (opt-in, default off). Off keeps every netplay
 * session vanilla (mods cleared), the LAN MOTK1 wire protocol, lobby caps
 * without mod fields, and the neutral headless idle pad. */
static int g_netplay_content_negotiation = 0;
static int title_netplay_aspect_index(int num, int den) {
    if (num <= 0 || den <= 0) return 0;
    return num * 9 == den * 21 ? 2 : num * 9 == den * 16 ? 1 : 0;
}
/* Install the netplay session's mod plan without touching the persisted
 * offline selection. Default: vanilla (clear every mod). Opted in: the
 * host-published lobby plan, or the locally selected verified plan for a
 * direct/LAN session without published caps (peers then compare its
 * fingerprint before guest execution). */
static bool netplay_commit_mods(const std::filesystem::path& disc,
                                std::string* error) {
    if (psx_mod_netplay_profile()) {
        const PsxLobbyMatchCaps* caps = psx_lobby_match_caps();
        const int num = caps && caps->valid ? caps->aspect_num : g_video_aspect_num;
        const int den = caps && caps->valid ? caps->aspect_den : g_video_aspect_den;
        const int index = title_netplay_aspect_index(num, den);
        if (!psx_mod_netplay_set_aspect(index)) (void)psx_mod_netplay_set_aspect(0);
        return PSXRecompV4::mod_runtime_commit_netplay(disc, error);
    }
    if (!g_netplay_content_negotiation)
        return PSXRecompV4::mod_runtime_commit_netplay_view(disc, error);
    const PsxLobbyMatchCaps* caps = psx_lobby_match_caps();
    return (!caps || !caps->valid)
        ? PSXRecompV4::mod_runtime_commit_for_direct_netplay(disc, error)
        : PSXRecompV4::mod_runtime_commit_for_netplay(disc, error);
}
/* game.toml [netplay] local_viewport = "vertical_split": during real netplay,
 * present only this peer's native split-screen half and stretch it to the
 * window. Presentation-only; the guest still renders the original framebuffer. */
static int g_netplay_local_viewport = 0; /* 0 off, 1 vertical split */
/* Optional aspect for netplay local-view extraction. Mirrors trusted mod aspect
 * activation, but remains game.toml opt-in so normal netplay stays vanilla. */
static int g_netplay_local_viewport_aspect = 0; /* 0 off, 1 16:9, 2 21:9, 3 adaptive, 4 fixed mod choice */
/* [netplay] local_viewport_renderer = "projection": widen the projection into
 * the local half instead of rendering native-wide columns beside it. */
static int g_netplay_local_viewport_projection = 0;
/* Native-wide per-camera views ([netplay] local_viewport_renderer =
 * "native_wide"). Projection views keep the shared presentation path. */
static bool netplay_local_viewport_native_wide(void) {
    return g_netplay_local_viewport == 1 && !g_netplay_local_viewport_projection;
}

/* [widescreen] auto_ui_size from game.toml; a mod may override it per session
 * (psx_mod_set_widescreen_hud_size), reset_mod_owned_presentation restores. */
static bool g_ws_auto_ui_proportional_cfg = false;

extern "C" int psx_mod_set_fixed_display_aspect(
    uint32_t numerator, uint32_t denominator) {
    if (numerator == 0 || denominator == 0 ||
        numerator > 99 || denominator > 99 ||
        3u * numerator < 4u * denominator) {
        std::fprintf(stderr,
            "psxrecomp: mod rejected invalid display aspect %u:%u\n",
            (unsigned)numerator, (unsigned)denominator);
        return 0;
    }
    g_video_aspect_num = (int)numerator;
    g_video_aspect_den = (int)denominator;
    g_ws_adaptive_view = false;
    // A title can select a fixed view after adaptive Fit has already updated
    // the live drawable. Both renderers must finish using the new aspect.
    gl_renderer_set_display_aspect(g_video_aspect_num, g_video_aspect_den);
    vk_renderer_set_display_aspect(g_video_aspect_num, g_video_aspect_den);
    std::fprintf(stdout, "psxrecomp: mod selected fixed display aspect %u:%u\n",
                 (unsigned)numerator, (unsigned)denominator);
    return 1;
}

extern "C" int psx_mod_set_adaptive_display_aspect(
    uint32_t max_numerator, uint32_t max_denominator) {
    const bool uncapped = max_numerator == 0 && max_denominator == 0;
    if (!uncapped && (max_numerator == 0 || max_denominator == 0 ||
        max_numerator > 99 || max_denominator > 99 ||
        3u * max_numerator < 4u * max_denominator)) {
        std::fprintf(stderr,
            "psxrecomp: mod rejected invalid adaptive display aspect %u:%u\n",
            (unsigned)max_numerator, (unsigned)max_denominator);
        return 0;
    }
    g_ws_adaptive_view = true;
    g_ws_adaptive_max_num = (int)max_numerator;
    g_ws_adaptive_max_den = (int)max_denominator;
    if (uncapped) {
        std::fprintf(stdout,
            "psxrecomp: mod selected adaptive display aspect "
            "(initial %d:%d, fit to window, no upper aspect limit)\n",
            g_video_aspect_num, g_video_aspect_den);
    } else std::fprintf(stdout,
        "psxrecomp: mod selected adaptive display aspect "
        "(initial %d:%d, range 4:3 through %u:%u)\n",
        g_video_aspect_num, g_video_aspect_den,
        (unsigned)max_numerator, (unsigned)max_denominator);
    return 1;
}

/*
 * Mod-owned session state: what a trusted plugin's psx_mod_* setters (or the
 * netplay local viewport, through the same setters) change and no launcher
 * control owns. Called at every session start, BEFORE activation: by
 * start_mod_session() in main(), immediately before
 * mod_runtime_activate_plugins(). The first boot and the lobby rematch both
 * run that sequence after their commit or netplay clear.
 *
 * The rematch is the only in-process second session, and the session before
 * it is always a netplay match: an offline session ends the process, and only
 * a netplay match launched from the lobby soft-returns. Netplay clears the mod
 * plan, so no plugin activated before a rematch. What can leak today is the
 * Fit and fixed aspect apply_netplay_local_viewport_aspect() set, into an
 * offline rematch. The rest is defensive, for the state listed here only; see
 * docs/MOD_PACKAGES.md "Session starts" for what is exempt and why (the
 * renderer and fixed aspect are launcher controls; enhancement guest/GPU-DMA
 * arenas, texture-packet registrations and retained texture banks retain
 * process lifetime unless the title explicitly declares session resources).
 *
 * Function-entry hooks need nothing here: the commit or netplay clear empties
 * upstream's hook table, and only activation rebuilds it.
 *
 * The first call captures the pre-activation scalars (mod_session_baseline.h)
 * and changes nothing that is not already at its initial value, so the first
 * session -- every run that never soft-returns -- behaves exactly as before.
 * Later calls restore those scalars and also clear the 8 MiB RAM request
 * (memory_init() at session_reboot re-latches it) and the texture-bank
 * resolver and batching flag, which a plugin sets in activation.
 */
static PSXModSessionBaseline g_mod_owned_baseline;
static int launcher_vsync_preference(void) {
    return g_mod_owned_baseline.captured ? g_mod_owned_baseline.values.video_vsync : g_video_vsync;
}

static void reset_mod_owned_presentation(void) {
    psx_mod_internal_resolution_reset();
    memcard_set_extension_codec(nullptr, nullptr);
    debug_server_request(0);
    psx_local_mouse_clear();
    psx_keybinds_clear_session_players();
    PSXModSessionScalars live;
    live.video_vsync = g_video_vsync;
    live.frame_interpolation = g_frame_interpolation;
    live.frame_interpolation_fps = g_frame_interpolation_fps;
    live.auto_skip_fmv = g_auto_skip_fmv;
    live.guest_frame_period_ms = g_guest_frame_period_ms;
    live.frame_period_ms = g_frame_period_ms;
    /* psx_mod_set_frame_interpolation / _native_vblank_rate force vsync off;
     * _auto_skip_fmv changes guest-visible FMV timing. */
    const int first = psx_mod_session_baseline_apply(
        &g_mod_owned_baseline, &live, g_mod_native_vblank_rate ? 1 : 0);
    g_video_vsync = live.video_vsync;
    g_frame_interpolation = 0; /* retired legacy presentation */
    g_frame_interpolation_fps = live.frame_interpolation_fps;
    g_auto_skip_fmv = live.auto_skip_fmv;
    g_guest_frame_period_ms = live.guest_frame_period_ms;
    g_frame_period_ms = live.frame_period_ms;
    g_mod_native_vblank_rate = false;
    g_mod_native_vblank_fps = 0;
    g_mod_texfilter = -1;
    g_video_texfilter_from_env = false;
    gr_set_texture_filter(g_video_texfilter);
    if (!first) {
        psx_ram_reset_size_request();
        psx_mod_set_texture_bank_resolver(nullptr);
        psx_mod_set_texture_bank_batching(0);
    }
    /* Fit / capped resize-driven aspect. The fixed aspect is the launcher's
     * (and netplay's) to set, so it is left alone here. */
    g_ws_adaptive_view = false;
    g_ws_adaptive_max_num = 16;
    g_ws_adaptive_max_den = 9;
    gpu_ws_set_auto_ui_proportional(g_ws_auto_ui_proportional_cfg ? 1 : 0);
    psx_mod_set_world_scene_predicate(nullptr);
    gpu_ws_set_native_scene_predicate(nullptr);
    /* Projection recovery and its clipping belong to this session's mod. */
    psx_mod_set_native_wide_projection_correction(0);
    psx_mod_set_retained_scene_predicate(nullptr);
    psx_mod_set_adaptive_backdrop_preload(0);
    (void)psx_mod_set_draw_distance_clamp(0);
    psx_mod_immediate_reset();  /* [[mod_immediate.sites]] selectors */
    /* [timing] guest_cycle_scale mod gate: shut until this session's
     * activation opens it (an online match clears the plan, so a mod-gated
     * scale never carries into netplay). */
    psx_mod_set_guest_cycle_scale_gate(0);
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
    g_frame_interpolation_blend = g_frame_interpolation_blend_default;
    g_frame_interpolation_source = PSX_MOD_FRAME_SOURCE_VBLANK;
    /* A title mod's PGXP request: only this session's activation may set it;
     * the renderer setup takes it and combines it with the [video] baseline
     * and the player's settings (pgxp_session.h). */
    psx_pgxp_session_reset();
    /* The player's look, audio, resolution and rewind settings become this
     * session's requests (host_enhancements.h), resolved at the renderer
     * setup. */
    psx_host_enh_reset();
    /* Render-pass counters, the disabled-after-faults latch and any open
     * plan generation belong to the session that made them. */
    render_pass_reset_session();
}

/* The disc a session mounts: a disc-patching mod's private patched image when
 * the committed plan built one, else the stock disc, which stays untouched
 * (master behaviour). Every session start calls it after its commit. */
static std::string session_disc_path(const std::filesystem::path& stock_disc) {
    const std::filesystem::path& mod_disc =
        PSXRecompV4::mod_runtime_effective_disc_path();
    if (mod_disc.empty()) return stock_disc.string();
    std::fprintf(stdout,
        "psxrecomp: stock disc remains %s; mounting private mod cache %s\n",
        stock_disc.string().c_str(), mod_disc.string().c_str());
    return mod_disc.string();
}

extern "C" int psx_mod_set_present_shift_y(int rows) {
    if (rows < 0 || rows > 64) {
        std::fprintf(stderr, "psxrecomp: mod rejected present shift %d\n", rows);
        return 0;
    }
    gl_renderer_set_present_shift_y(rows);
    return 1;
}

extern "C" int psx_mod_set_reveal_top_rows(int top_a, int top_b, int height, int rows) {
    if (rows < 0 || rows > 64 || height < 0 || height > 512 ||
        (rows && (top_a < rows || top_b < rows))) {
        std::fprintf(stderr, "psxrecomp: mod rejected reveal top rows %d\n", rows);
        return 0;
    }
    gpu_set_reveal_top_rows(top_a, top_b, height, rows);
    return 1;
}

extern "C" int psx_mod_set_picture_aspect(int num, int den) {
    if (num < 0 || den < 0 || (num == 0) != (den == 0) || num > 10000 || den > 10000 ||
        (den && (num < den || num > den * 3))) {
        std::fprintf(stderr, "psxrecomp: mod rejected picture aspect %d:%d\n", num, den);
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
        std::fprintf(stderr, "psxrecomp: mod rejected window aspect %d:%d\n", num, den);
        return 0;
    }
    g_mod_window_aspect_num = num;
    g_mod_window_aspect_den = den;
    return 1;
}

extern "C" int psx_mod_set_bezel_artwork(const char* path) {
    if (!path || !path[0]) {
        std::fprintf(stderr, "psxrecomp: mod rejected empty bezel artwork path\n");
        return 0;
    }
    g_bezel_path = path;
    g_bezel_pixels.clear();
    g_bezel_pixels_w = g_bezel_pixels_h = 0;
    g_video_renderer = 1;
    std::fprintf(stdout, "psxrecomp: mod selected bezel artwork %s\n",
                 g_bezel_path.c_str());
    return 1;
}

/* sfex2p-port: the same as psx_mod_set_bezel_artwork, from RGBA pixels the
 * title drew (copied). */
extern "C" int psx_mod_set_bezel_pixels(const void* rgba, int w, int h) {
    if (!rgba || w <= 0 || h <= 0 || w > 8192 || h > 8192) {
        std::fprintf(stderr, "psxrecomp: mod rejected bezel pixels %dx%d\n", w, h);
        return 0;
    }
    const unsigned char* p = static_cast<const unsigned char*>(rgba);
    g_bezel_pixels.assign(p, p + (size_t)w * (size_t)h * 4u);
    g_bezel_pixels_w = w;
    g_bezel_pixels_h = h;
    g_bezel_path.clear();
    g_video_renderer = 1;
    std::fprintf(stdout, "psxrecomp: mod selected bezel pixels %dx%d\n", w, h);
    return 1;
}

extern "C" int psx_mod_set_load_acceleration(
    uint32_t wall_clock_multiplier, uint32_t release_frames) {
    /* Host pacing only changes how fast wall-clock time is fed to a load; every
     * guest frame, CD deadline, interrupt and callback still happens, so a high
     * multiplier cannot desync the guest -- it just approaches "as fast as the
     * host can". Ceiling raised from 16 for the same reason as disc speed:
     * players set this as an integer and want to find their own limit. */
    if (wall_clock_multiplier > PSX_MOD_LOAD_ACCEL_MAX || release_frames > 60) {
        std::fprintf(stderr,
            "psxrecomp: mod rejected load acceleration "
            "(multiplier %u, release frames %u)\n",
            (unsigned)wall_clock_multiplier, (unsigned)release_frames);
        return 0;
    }
    g_mod_load_wall_multiplier = (int)wall_clock_multiplier;
    g_mod_load_release_frames = (int)release_frames;
    return 1;
}

extern "C" int psx_mod_set_disc_speed(
    uint32_t divisor, uint32_t instant_max_per_frame) {
    /* Any positive divisor is arithmetically safe: cdrom.c divides the sector
     * delay by it and floors the result at CDROM_MIN_DELAY, and XA streaming
     * keeps authentic timing regardless. The old 2-or-4 allowlist was policy,
     * not a hardware constraint, and it blocked players from finding the
     * highest speed their game tolerates (GH TombaRecomp#5). Games expose the
     * value as a player-set integer, so accept the full sane range and let the
     * mod's own description carry the risk warning. */
    if (divisor > PSX_MOD_DISC_SPEED_MAX ||
        (divisor == 0 &&
         (instant_max_per_frame < 1 || instant_max_per_frame > 256))) {
        std::fprintf(stderr,
            "psxrecomp: mod rejected disc speed "
            "(divisor %u, instant budget %u)\n",
            (unsigned)divisor, (unsigned)instant_max_per_frame);
        return 0;
    }
    g_mod_disc_speed_divisor = (int)divisor;
    g_mod_disc_instant_rate =
        divisor == 0 ? (int)instant_max_per_frame : -1;
    return 1;
}

/* [widescreen] per-game hooks (see config_loader.h): anchor scratch addr for
 * tagged sprite prims + HUD SPRT center-squash. Inert at 0/false. */
static uint32_t      g_ws_anchor_addr = 0;
static bool          g_ws_hud_sprt = false;
/* Runtime-only transition cleanup; kept out of gpu.h because generated game
 * units include that ABI header and do not need this frontend-only setter. */
extern "C" void gpu_ws_set_clear_reveal(int on);
extern "C" void gpu_ws_set_precise_nclip(int on);
extern "C" void gpu_ws_set_netplay_local_viewport(int enabled, int slot);
extern "C" int gpu_ws_netplay_local_viewport_base_x(void);
extern "C" int gpu_ws_netplay_local_viewport_width(void);
extern "C" void gpu_ws_set_nw_textured_edges(int on, int scale_pct);
extern "C" void gpu_ws_set_signed_x_bound_sites(const uint32_t*, const uint32_t*, int);
extern "C" void gpu_ws_set_masked_reject_sites(const uint32_t*, const uint32_t*, const uint32_t*, int);
/* Widescreen engages at game entry (fntrace_is_game_started): the BIOS boot
 * — Sony logo, PS logo, shell — presents authentic 4:3 with no GTE squash.
 * Starts true when the configured aspect is already 4:3 (nothing to engage). */
static bool          g_ws_engaged = true;
/* Wide-aspect strategy: native-wide (render the wider FOV into a wider frame,
 * present 1:1 — the GTE is NOT squashed) vs. the legacy squash hack. Default
 * native-wide; toggle live via the ws_nw TCP command for A/B comparison. */
static int           g_ws_native_wide = 1;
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

static int aspect_gcd(int a, int b) {
    while (b) { int t = a % b; a = b; b = t; }
    return a > 0 ? a : 1;
}

static int64_t aspect_gcd64(int64_t a, int64_t b) {
    if (a < 0) a = -a;
    if (b < 0) b = -b;
    while (b) { int64_t t = a % b; a = b; b = t; }
    return a > 0 ? a : 1;
}

static void netplay_local_viewport_projection_aspect(
    int present_num, int present_den, int* proj_num, int* proj_den) {
    if (!proj_num || !proj_den) return;
    *proj_num = present_num;
    *proj_den = present_den;

    if (g_netplay_local_viewport != 1 ||
        !psx_netplay_active() ||
        !gpu_last_frame_vertical_split_screen() ||
        present_num * 3 <= present_den * 4) {
        return;
    }

    GpuDisplayInfo di;
    gpu_get_display_info(&di);
    if (di.disabled || di.depth24 || di.width < 2 || di.height == 0)
        return;

    /* The normal widescreen squash assumes a 4:3 source. A split-screen peer
     * source is half the display, which spans 4:3 at whatever pixel aspect
     * its mode has, so the half is a 2:3 view and the equivalent aspect that
     * produces source_aspect / target_aspect as the X squash factor is
     *
     *   effective = (4:3) * target / (2:3) = 2 * target
     *
     * (The earlier (display_w/2)/display_h source assumed square pixels and
     * under-widened 512-wide splits.) */
    int64_t n = (int64_t)present_num * 2;
    int64_t d = (int64_t)present_den;
    if (n <= 0 || d <= 0) return;
    int64_t gcd = aspect_gcd64(n, d);
    n /= gcd;
    d /= gcd;
    if (n <= 0 || d <= 0 || n > INT32_MAX || d > INT32_MAX)
        return;

    *proj_num = (int)n;
    *proj_den = (int)d;
}

static int g_ws_projection_num = 4;
static int g_ws_projection_den = 3;
static int g_ws_projection_mode = -1;
extern "C" void gte_set_fov_scale(int num, int den);

static void refresh_widescreen_projection() {
    if (g_ws_engaged && !fntrace_is_game_started()) {
        g_ws_engaged = false;
        g_ws_projection_mode = -1;
        gte_set_display_aspect(4, 3);
        gpu_ws_configure(4, 3, g_ws_anchor_addr, 0, 0);
    }
    /* VR FOV: scale the GTE projection distance H (fov = 2*atan(w/(2H))).
     * Independent of the widescreen squash; identity by default. */
    if (g_fov_scale > 0.0 && g_fov_scale != 1.0)
        gte_set_fov_scale(1000, psx_projection_scale_denominator(g_fov_scale));
    else
        gte_set_fov_scale(1, 1);
    if (!g_ws_engaged) return;

    const bool wide = g_video_aspect_num * 3 != g_video_aspect_den * 4;
    const bool local_native_wide =
        g_netplay_local_viewport == 1 && !g_netplay_local_viewport_projection &&
        psx_netplay_active() && gpu_last_frame_vertical_split_screen();
    /* Native-wide local views follow the title's own renderer offline;
     * projection local views keep their per-camera projection throughout. */
    const bool native_wide = (g_netplay_local_viewport == 1 &&
                              (g_netplay_local_viewport_projection || psx_netplay_active()))
        ? local_native_wide
        : (g_ws_native_wide != 0);
    /* Squash changes the GTE projection, which the guest sees: never while
     * widescreen is a netplay peer's own-view presentation. */
    const int mode = wide ? (native_wide ? 2 : (gpu_ws_local_view_only() ? 0 : 1))
                          : 0;
    int proj_num = g_video_aspect_num;
    int proj_den = g_video_aspect_den;
    if (mode == 1) {
        netplay_local_viewport_projection_aspect(
            g_video_aspect_num, g_video_aspect_den, &proj_num, &proj_den);
    }

    if (mode == g_ws_projection_mode &&
        proj_num == g_ws_projection_num &&
        proj_den == g_ws_projection_den) {
        return;
    }

    g_ws_projection_mode = mode;
    g_ws_projection_num = proj_num;
    g_ws_projection_den = proj_den;
    gte_set_display_aspect(mode == 1 ? proj_num : 4,
                           mode == 1 ? proj_den : 3);
    gpu_ws_configure(proj_num, proj_den, g_ws_anchor_addr,
                     g_ws_hud_sprt ? 1 : 0, mode);
}

/* Follow the host window without feeding its absolute pixel size into guest
 * rendering. Only the ratio matters: gpu_ws_configure derives the PSX-native
 * sidecar width from it, just as the fixed 16:9/21:9 modes do. */
static void update_adaptive_widescreen() {
    if (!g_ws_adaptive_view || !sdl_window) return;

    int width = 0, height = 0;
    SDL_GetWindowSize(sdl_window, &width, &height);
    if (width <= 0 || height <= 0) return;
    /* A local pair consumes two physical viewports. The title's projection
     * and wide sidecar describe ONE pane; the compositor combines them. */
    if(gl_renderer_local_pair_presentation_active())width/=2;

    int num = width, den = height;
    /* A nominal 4:3 client can be one physical pixel wider after fractional-DPI
     * conversion (for example 960x720 -> 2161x1620 at 225%).  Keep that
     * rounding pixel in the identity fallback instead of engaging an almost-
     * identity widescreen squash and its cull guard. */
    if ((int64_t)(width - 1) * 3 <= (int64_t)height * 4) {
        num = 4; den = 3;
    } else if (g_ws_adaptive_max_num > 0 && g_ws_adaptive_max_den > 0 &&
               (int64_t)width * g_ws_adaptive_max_den >=
               (int64_t)height * g_ws_adaptive_max_num) {
        num = g_ws_adaptive_max_num;
        den = g_ws_adaptive_max_den;
    } else {
        int divisor = aspect_gcd(num, den);
        num /= divisor;
        den /= divisor;
    }
    /* Native-wide margins live in a GL surface g_wide_w*S wide, which the
     * driver limit bounds (on a 16384 limit, 1024 native columns at 16x and
     * 910 at 8K's 18x: about 38:9 and 34:9 at a 320-px display). The backend
     * refuses a wider one and that frame drops to a 1x CPU present without
     * the margins, so narrow the aspect to the widest the surface holds; the
     * window pillarboxes the rest. A no-op unless the surface would be
     * refused. */
    if (g_ws_native_wide && (int64_t)num * 3 > (int64_t)den * 4)
        gl_renderer_fit_wide_aspect(gpu_ws_display_width(), &num, &den);
    if (num == g_video_aspect_num && den == g_video_aspect_den) return;

    g_video_aspect_num = num;
    g_video_aspect_den = den;
    gl_renderer_set_display_aspect(num, den);
    vk_renderer_set_display_aspect(num, den);
    if (sdl_renderer) {
        g_logical_w = (int)((int64_t)480 * num * g_video_scale / den);
        SDL_RenderSetLogicalSize(sdl_renderer, g_logical_w, 480 * g_video_scale);
    }

    refresh_widescreen_projection();
}

/* SDL GL attributes are global inputs to the next context creation.  Set the
 * runtime requirements immediately before every GL window, because launcher
 * teardown resets them and macOS otherwise supplies a legacy 2.1 context. */
static void configure_core_gl_context_attributes() {
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    int major = 3, minor = 3;

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, major);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, minor);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
}

static bool          g_gl_active = false;    /* GL context live -> GL present path */
static bool          g_vk_active = false;    /* Vulkan context live -> VK present path */

/* present_shot — capture the COMPOSED present surface, i.e. the frame after the
 * backend has fitted the display buffer to the window, so the PNG carries the
 * aspect the player is actually looking at.
 *
 * screenshot / screenshot_file / screenshot_hires all resolve the display
 * buffer BEFORE that fit: on a 508x256 display in a 4:3 window they answer
 * 508x256 while the window shows 640x480. Correct for faithfulness work, wrong
 * for anything aspect-shaped — a widescreen change moves the GTE squash and the
 * present fit, which is exactly the stage those captures skip.
 *
 * Staged here and fulfilled by whichever backend owns the present: the SDL
 * software path reads back via SDL_RenderReadPixels, the GL path via
 * glReadPixels before SwapWindow (gpu_gl_renderer.c).
 *
 * THREADING: the request is written from a debug-server command handler on the
 * emu thread (debug_server_poll safe point), but GL fulfilment can run on the
 * frame-interpolation thread (gpu_gl_renderer.c interp_present -> gl_swap_with_osd),
 * so the path buffer and the pending flag are mutex-guarded and the counters are
 * atomic. present_shot_take() CLAIMS the request under the lock, so two present
 * paths can never fulfil the same shot.
 *
 * A staged shot is OVERWRITTEN by a later request rather than refused (the same
 * choice savestate's request_save_inner makes). A present that never arrives —
 * a static frame, a backend that stops presenting — therefore cannot wedge the
 * command: the next request simply replaces it. */
static std::mutex       s_present_shot_mtx;
static char             s_present_shot_path[512];
static bool             s_present_shot_pending = false;
static std::atomic<int> s_present_shot_seq{0};   /* bumps on every completion */
static std::atomic<int> s_present_shot_ok{0};    /* 1 = last completion wrote a PNG */

/* All software swaps, including display-disabled and held frames. Query only
 * the owning SDL renderer; never synchronize another render thread. */
static void software_present_capture(SDL_Renderer *renderer);
static void software_present_with_telemetry(SDL_Renderer *renderer) {
    software_present_capture(renderer);
    int width = 0, height = 0;

    SDL_GetRenderOutputSize(renderer, &width, &height);

    psx_video_telemetry_compose(PSX_VIDEO_SOFTWARE, gr_scale(), 0, 0,
                               width, height, 0, 0);

    psx_video_telemetry_present(SDL_RenderPresent(renderer) ? 1 : 0);

}

extern "C" int present_shot_take(char *out, int n)
{
    if (!out || n <= 0) return 0;
    std::lock_guard<std::mutex> lk(s_present_shot_mtx);
    if (!s_present_shot_pending) return 0;
    std::snprintf(out, (size_t)n, "%s", s_present_shot_path);
    s_present_shot_pending = false;   /* claimed */
    return 1;
}

/* ok = 1 only when a PNG actually landed on disk. seq advances either way so a
 * client polling it always terminates; ok tells it whether the file exists. */
extern "C" void present_shot_done(int ok)
{
    s_present_shot_ok.store(ok ? 1 : 0, std::memory_order_release);
    s_present_shot_seq.fetch_add(1, std::memory_order_release);
}

/* All SDL presents, including a paused host menu, serve composed captures. */
static void software_present_capture(SDL_Renderer *renderer) {
    /* Fulfil a staged present_shot here: after RenderCopy + OSD, before
     * RenderPresent, the renderer holds exactly the composed frame the player
     * sees — including the logical-size aspect fit that every buffer-level
     * capture misses. Reading back costs a GPU sync, so it only runs when a
     * shot was explicitly requested. */
    char shot_path[512];
    const bool shot_requested = present_shot_take(shot_path, (int)sizeof(shot_path)) != 0;
    const bool capture_requested = psx_capture_wants_readback() != 0;
    if (shot_requested || capture_requested) {
        int ow = 0, oh = 0;
        uint8_t *packed = NULL;

        SDL_Surface *surf = SDL_RenderReadPixels(renderer, NULL);
        if (surf) {
            SDL_Surface *conv = SDL_ConvertSurface(surf, SDL_PIXELFORMAT_RGB24);
            SDL_DestroySurface(surf);
            if (conv) {
                ow = conv->w; oh = conv->h;
                packed = (uint8_t *)std::malloc((size_t)ow * oh * 3);
                if (packed) {
                    /* SDL rows are pitch-aligned; png_write_rgb wants packed. */
                    for (int y = 0; y < oh; y++)
                        std::memcpy(packed + (size_t)y * ow * 3,
                                    (const uint8_t *)conv->pixels + (size_t)y * conv->pitch,
                                    (size_t)ow * 3);
                }
                SDL_DestroySurface(conv);
            }
        }

        int wrote = 0;
        if (capture_requested) psx_capture_store_frame(packed, ow, oh);
        if (shot_requested && packed && ow > 0 && oh > 0) {
            FILE *pf = std::fopen(shot_path, "wb");
            if (pf) {
                wrote = png_write_rgb(pf, packed, (uint32_t)ow, (uint32_t)oh);
                std::fclose(pf);
            }
        }
        std::free(packed);
        if (shot_requested) present_shot_done(wrote);
    }
}

/* Present straight from the FBO (fast, no readback). Set PSX_GL_FORCE_CPU_PRESENT=1
 * to force the software readout path instead — a diagnostic/fallback that also
 * keeps CPU VRAM current every frame (so screenshots reflect the screen). */
static int           g_gl_fbo_present = 1;

/* Cleared on lobby soft-return so rematch can re-arm CPU-auth GPU lock. */
static int s_netplay_sw_gpu_locked;
/* Netplay + user OpenGL: dual-raster (SW@1× authority + GL@Nx present) or
 * fallback SW-only + CPU→GL present when dual could not arm. */
static int s_netplay_gl_present;
/* Netplay SW-only path: sim at scale 1 (no SW SSAA hi-res mirror).
 * Dual-raster OpenGL uses g_video_scale for the hr FBO; SW stays 1 via
 * glb_set_scale. Cleared on lobby soft-return. */
static int s_netplay_sim_native_scale;

/* True while netplay owns the GPU path: CPU VRAM is digest/snap authority. */
static int netplay_cpu_auth_gpu(void) {
    return s_netplay_sw_gpu_locked || s_netplay_gl_present ||
           s_netplay_sim_native_scale;
}

/* Dual-raster present quality: GL FBO at settings SSAA, SW@1× for snaps. */
static int netplay_gl_dual_quality(void) {

    return s_netplay_gl_present && g_gl_active && g_gl_fbo_present &&
           gl_renderer_cpu_auth_dual();

}

static int ensure_sdl_present_texture(int min_width, int min_height) {
    if (sdl_texture && min_width <= sdl_texture_width &&
        min_height <= sdl_texture_height) return 0;
    const int width = std::max(min_width, sdl_texture_width);
    const int height = std::max(min_height, sdl_texture_height);
    SDL_Texture* next = SDL_CreateTexture(sdl_renderer,
        SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, width, height);
    if (!next) {
        std::fprintf(stderr, "psxrecomp: SDL_CreateTexture %dx%d failed: %s\n",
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

/* Create SDL_Renderer + streaming texture for software present. Used when
 * netplay runs without a live GL context (software renderer selected, or GL
 * init failed). CPU-auth + OpenGL present does not need this. */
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
                         "psxrecomp: netplay SW present: SDL_CreateRenderer failed: %s\n",
                         SDL_GetError());
            return -1;
        }
        /* Netplay CPU-auth: size logical/texture at 1× (sim has no hi-res
         * mirror). Offline SSAA preference stays in g_video_scale. */
        const int tex_scale = netplay_cpu_auth_gpu() ? 1 : g_video_scale;
        g_logical_w = 480 * g_video_aspect_num * tex_scale / g_video_aspect_den;
        if (g_logical_w < 1) g_logical_w = 640;
        SDL_RenderSetLogicalSize(sdl_renderer, g_logical_w, 480 * tex_scale);
    }
    if (!sdl_texture) {
        const int tex_scale = netplay_cpu_auth_gpu() ? 1 : g_video_scale;
        if (ensure_sdl_present_texture(
                640 * tex_scale,
                (int)PSX_DISPLAY_PRESENT_MAX_HEIGHT * tex_scale) != 0) {
            std::fprintf(stderr,
                         "psxrecomp: netplay SW present: SDL_CreateTexture failed: %s\n",
                         SDL_GetError());
            return -1;
        }
    }
    if (!sdl_pixel_buf) {
        int tex_scale = netplay_cpu_auth_gpu() ? 1 : g_video_scale;
        if (tex_scale > SW_MAX_INTERNAL_SCALE) tex_scale = SW_MAX_INTERNAL_SCALE;
        if (!ensure_sdl_pixel_buf_capacity(
                (size_t)640 * tex_scale * PSX_DISPLAY_PRESENT_MAX_HEIGHT *
                tex_scale)) {
            std::fprintf(stderr, "psxrecomp: netplay SW present: staging alloc failed\n");
            return -1;
        }
    }
    return 0;
}

/* Turbo-through-loads (step 4). C linkage: debug_server.c reads/toggles the
 * enable and reports the frame counter. Enabled by game.toml [runtime]
 * turbo_loads (opt-in per game) or the turbo_loads TCP command. */
extern "C" {
int      g_turbo_loads_enabled = 0;
uint64_t g_turbo_loads_frames  = 0;   /* vblanks run unpaced (observability) */
int      g_turbo_audio_sink_enabled = 0;
int      g_turbo_audio_sink_active = 0;
uint64_t g_turbo_audio_sink_frames = 0; /* guest SPU frames advanced, not queued */
}
static int g_turbo_audio_sink_config_enabled = 0;
/* The CD predicate already excludes XA and holds across ordinary inter-file
 * gaps. A short engage debounce rejects a one-frame controller blip without
 * leaving a visible authentic-paced prefix on every real load. Once engaged,
 * a symmetric release debounce rides through tiny late-sector/IRQ gaps. This
 * changes host presentation/pacing only; guest cycles and input sampling keep
 * advancing normally. */
#define TURBO_LOADS_RELEASE_FRAMES 6
/* Zero multiplier retains the historical uncapped turbo behavior. */
static int g_turbo_load_wall_multiplier = 0;
static int g_turbo_load_release_frames = TURBO_LOADS_RELEASE_FRAMES;
static bool g_fast_loading_optout = false;   /* game.toml [runtime] fast_loading_optout */
static SDL_AudioDeviceID sdl_audio_device;
static uint64_t audio_host_closes, audio_stream_clears, audio_bridge_inits;
static void audio_clear_tracked(SDL_AudioDeviceID device) {
    ++audio_stream_clears;
    psx_sdl_audio_clear(device);
}
static void audio_close_tracked(SDL_AudioDeviceID device) {
    ++audio_host_closes;
    psx_sdl_audio_close(device);
}
static int16_t       sdl_audio_buf[2048 * 2];

/* DRC bridge. Producer (sdl_audio_pump) runs on the main loop thread under
 * SDL_LockAudioDevice; consumer (sdl_drc_callback) runs on the SDL audio
 * thread. */
static rab_bridge s_drc;

static bool       s_drc_ready = false;

/* Observability + A/B. PSXRECOMP_AUDIO_LEGACY=1 keeps the historical push model
 * (SDL_QueueAudio, no bridge) so the underrun baseline can be measured against
 * the bridge from a single build; default (unset) = bridge/pull model. Output
 * health is surfaced through the audio_stats TCP command (no stderr probe). */
static bool audio_legacy_mode(void) {
    static int v = -1;
    if (v < 0) { const char* e = getenv("PSXRECOMP_AUDIO_LEGACY"); v = (e && *e && *e != '0') ? 1 : 0; }
    return v != 0;
}
/* Legacy-mode underrun counter: incremented when the SDL queue is found empty
 * at pump time (the device was silence-filling = an audible gap). */
static uint64_t g_legacy_underruns = 0;
/* Set at unmute so the pump resyncs its bridge-underrun baseline past the
 * intentional mute-drain instead of reporting it as gaps. */
int g_audio_unmute_resync = 0;
/* Actual device rate the host opened at (bridge mode may differ from 44100;
 * the T3 tap ring runs at this rate and its WAV dump must say so). */
extern "C" {
int g_audio_host_rate = 44100;
}

static void sdl_drc_callback(void* /*user*/, Uint8* stream, int len) {
    if (!s_drc_ready) { std::memset(stream, 0, (size_t)len); return; }
    int frames = len / (int)(2 * sizeof(int16_t)); /* stereo S16 */
    rab_pull(&s_drc, reinterpret_cast<int16_t*>(stream), frames);
    /* T3 tap in bridge mode: the exact device-rate bytes the host consumes.
     * This callback is the tap's single writer while the bridge is active. */
    audio_trace_pcm(AUDIO_TAP_HOST, reinterpret_cast<const int16_t*>(stream),
                    frames);
}

static std::filesystem::path find_upward(std::filesystem::path start,
                                         const std::filesystem::path& marker) {
    std::error_code ec;
    start = PSXRecompV4::host_absolute(start, ec);
    if (ec) start = std::filesystem::current_path();
    if (!std::filesystem::is_directory(start, ec)) start = start.parent_path();

    for (;;) {
        if (std::filesystem::exists(start / marker, ec)) return start;
        if (!start.has_parent_path() || start.parent_path() == start) break;
        start = start.parent_path();
    }
    return {};
}

// The directory the running executable lives in — the SINGLE anchor for every
// runtime file (game.toml, disc, BIOS, settings.toml, caches, memcards, sidecar
// .cfg). Deliberately NEVER the current working directory: a game must launch
// identically whether started from its own folder, a shortcut, a shell in some
// other directory, or a debugger. On Windows GetModuleFileNameW is the
// authoritative source (independent of argv[0], which can be relative/bare and
// would otherwise get resolved against cwd by fs::absolute). $APPIMAGE and
// argv[0] are non-Windows / fallback sources only.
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
            exe_dir = PSXRecompV4::host_absolute(appimg, ec).parent_path();
            if (ec) exe_dir.clear();
        }
    }
    if (exe_dir.empty() && argv0 && argv0[0]) {
        exe_dir = PSXRecompV4::host_absolute(argv0, ec).parent_path();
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

/* "<exe name>.game.toml" beside the executable, when that file exists; empty
 * otherwise. A folder that holds several programs of one set (Resident Evil 2:
 * a Leon exe and a Claire exe) gives each exe its own game config this way,
 * while settings, key binds and saves stay shared. A folder with one program
 * has no such file and uses the build's default config name as before. */
static const PsxBoardFrontend* s_board_inputs=nullptr;
static bool board_input_role(int role,PsxBoardInputInfo* out) {
    if (!s_board_inputs || !out) return false;
    for (int i=0;i<s_board_inputs->input_count();++i)
        if (s_board_inputs->input_info(i,out) && out->role==role) return true;
    return false;
}
static bool board_select_input(int role,const char* path,PsxBoardInputInfo* out) {
    if (!board_input_role(role,out)) return false;
    if (path && path[0] && std::strcmp(path,out->path)) {
        s_board_inputs->set_input(out->id,path);
        board_input_role(role,out);
    }
    return out->verified!=0;
}

static std::filesystem::path exe_specific_game_config(const char* argv0) {
    namespace fs = std::filesystem;
    std::string name;
#ifdef _WIN32
    {
        wchar_t buf[MAX_PATH * 4];
        DWORD n = GetModuleFileNameW(NULL, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
        if (n > 0 && n < (DWORD)(sizeof(buf) / sizeof(buf[0])))
            name = fs::path(std::wstring(buf, buf + n)).stem().string();
    }
#endif
    if (name.empty() && argv0 && argv0[0]) {
        const fs::path p(argv0);
        /* Only Windows executables carry an extension to drop. */
        name = (p.extension() == ".exe" ? p.stem() : p.filename()).string();
    }
    if (name.empty()) return {};
    std::error_code ec;
    const fs::path candidate = exe_dir_from_argv(argv0) / (name + ".game.toml");
    return fs::is_regular_file(candidate, ec) ? candidate : fs::path{};
}

static std::filesystem::path resolve_existing_runtime_path(const char* requested,
                                                           const char* argv0) {
    namespace fs = std::filesystem;
    if (!requested || !requested[0]) return {};

    std::error_code ec;
    fs::path p(requested);
    if (PSXRecompV4::host_path_is_absolute(p))
        return fs::exists(p, ec) ? PSXRecompV4::host_absolute(p, ec) : fs::path{};

    // Anchor exclusively on the exe directory — never cwd (see exe_dir_from_argv).
    const fs::path root = exe_dir_from_argv(argv0);
    fs::path direct = root / p;
    if (fs::exists(direct, ec)) return PSXRecompV4::host_absolute(direct, ec);
    fs::path found = find_upward(root, p);
    if (!found.empty()) return PSXRecompV4::host_absolute(found / p, ec);
    return {};
}

static std::filesystem::path sidecar_cfg_path(const char* argv0, const char* filename) {
    return exe_dir_from_argv(argv0) / filename;
}

/* Relative paths in settings.toml and the bios.cfg / disc.cfg sidecars are
 * relative to the game folder. Resolve them against the exe directory, never
 * the working directory: a shortcut or frontend that starts the game from
 * elsewhere must still find its own memory cards and BIOS. Absolute paths are
 * returned unchanged; empty stays empty. */
static std::filesystem::path anchor_on_exe_dir(const char* argv0,
                                               const std::filesystem::path& p) {
    if (p.empty()) return p;
    return PSXRecompV4::host_resolve(exe_dir_from_argv(argv0), p);
}

/* The same for a [memcard] value. A setup install keeps its cards one level
 * above the exe folder and stores them as "../saves", so a relative value can
 * hold a climb: fold it, and the card folder reads as <root>/saves everywhere
 * it is shown or compared. An absolute value is returned unchanged. */
static std::filesystem::path anchor_card_path(const char* argv0,
                                              const std::filesystem::path& p) {
    if (p.empty() || PSXRecompV4::host_path_is_absolute(p)) return p;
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
        f << PSXRecompV4::host_path_forward_slashes(
                 PSXRecompV4::relative_to_folder(path, exe_dir_from_argv(argv0))) << "\n";
}

/* Nobody is at the screen: never block on a modal dialog or a file picker. */
static bool frontend_unattended() { return g_headless || g_hidden_window; }

/* The last warning shown to the player, and how many there have been. A
 * refused start reports the box its own check has just shown. */
static unsigned    s_player_message_seq = 0;
static std::string s_player_message_title;
static std::string s_player_message_text;

static void launcher_warning(const char* title, const std::string& msg) {
    ++s_player_message_seq;
    s_player_message_title = title ? title : "";
    s_player_message_text  = msg;
    std::fprintf(stderr, "%s: %s\n", title, msg.c_str());
    // Unattended (--headless / PSX_HEADLESS / --hidden-window): NEVER pop a blocking modal — it would
    // hang an unattended/CI/scripted run forever waiting for a click.
    // SDL_ShowSimpleMessageBox is cross-platform; the Win32-only MessageBoxA left
    // macOS and Linux users with a silent exit (v0.4.0 macOS report, 2026-09-15).
    if (!frontend_unattended()) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, title, msg.c_str(), NULL);
}

static void launcher_info(const char* title, const std::string& msg) {
    std::fprintf(stderr, "%s: %s\n", title, msg.c_str());
    if (!frontend_unattended()) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, title, msg.c_str(), NULL);
}

/* True when a person started this program. A refusal that used to print only
 * to stderr may then open a box: a Windows product has no console, so the
 * program was simply gone. A scripted start keeps the line and gets no modal,
 * which would wait for a click that never comes. Scripted means every way of
 * skipping the launcher: --headless, PSX_HEADLESS, --no-launcher, a replay
 * launch, PSX_NO_LAUNCHER, and `[launcher] skip_launcher = true` in
 * settings.toml. Set when the command line is read, and again when the
 * settings are (start_is_interactive). */
static bool s_start_interactive = false;

static bool start_is_interactive(bool force_launcher, bool force_no_launcher,
                                 bool skip_launcher_setting) {
    if (frontend_unattended()) return false;
    if (force_launcher) return true;
    return !force_no_launcher && !std::getenv("PSX_NO_LAUNCHER") &&
           !skip_launcher_setting;
}

/* A start that is refused before the first frame. The run report
 * gets the kind and the sentence; until now every refusal, a closed launcher
 * and a setup program's exit all read "atexit / unknown / frame 0".
 *
 * `seq_before` is s_player_message_seq read before the check ran. When the
 * check has shown its own warning since, that warning is the reason and no
 * second box opens. Otherwise `title` and `sentence` are the reason.
 * Returns the exit code for main(). */
static int refuse_start(const char* kind, const char* title,
                        const std::string& sentence, unsigned seq_before,
                        int code = 1) {
    if (s_player_message_seq != seq_before) {
        psx_start_refusal_set(kind, s_player_message_title.c_str(),
                              s_player_message_text.c_str());
    } else {
        psx_start_refusal_set(kind, title, sentence.c_str());
        if (s_start_interactive && !frontend_unattended())
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, title,
                                     sentence.c_str(), NULL);
    }
    std::fprintf(stderr, "psxrecomp: start refused (%s)\n", kind);
    psx_crash_trace_set_exit_origin("start_refused");
    return code;
}

/* The same for a refusal with no check before it that could have shown a box. */
static int refuse_start(const char* kind, const char* title,
                        const std::string& sentence) {
    return refuse_start(kind, title, sentence, s_player_message_seq);
}

/* Game display name for picker dialogs ("Tomba!"); set after the game
 * config loads, before any interactive file resolution. */
static std::string s_picker_game_name = "PSXRecomp";

static bool pick_runtime_file(const char* title, const char* filter,
                              std::filesystem::path& out, const char* cli_flag) {
    // Headless: never open an interactive file dialog (it blocks). Fail the
    // resolve so boot aborts cleanly with the stderr message the caller printed.
    // Also when unattended in a hidden window (--hidden-window).
    if (frontend_unattended()) {
        std::fprintf(stderr,
            "psxrecomp: headless — cannot prompt for '%s'.\n"
            "  Supply it on the command line:  %s <path>   (or set it in game.toml).\n",
            title, cli_flag);
        return false;
    }
#ifdef _WIN32
    // Wide API on purpose: `title` is UTF-8 ("... — Step 2 of 2 ..."), and the
    // ANSI entry point decodes it in the process code page. The manifest makes
    // that UTF-8 on Windows 10 1903+, but older Windows keeps the legacy code
    // page and the em dash renders as kanji on CP932 (issue #371).
    const std::wstring wtitle = psx_win_utf8::from_utf8(title);
    const std::wstring wfilter = psx_win_utf8::multi_sz_from_utf8(filter);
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
        "psxrecomp: no graphical file picker on this platform — '%s'\n"
        "  must be supplied on the command line:  %s <path>\n"
        "  Example:  ./<game-exe> --game game.toml "
        "--bios /path/to/SCPH1001.BIN --disc /path/to/game.cue\n"
        "  (or set the path in game.toml). See the game's README, \"Building From Source\".\n",
        title, cli_flag);
    return false;
#endif
}

/* Per-disc metadata follows the roster order. Paths with equal basenames in
 * different directories are distinct discs. The shared resolver preserves
 * same-directory CUE/BIN alternatives and unambiguous relocated names. */
static std::vector<std::filesystem::path> g_disc_metadata_roster;
static std::vector<std::string> g_disc_serials;
static std::vector<std::string> g_disc_netplay_fps;
/* [game] program_discs: the 1-based positions of the set roster above that
 * THIS build boots. Empty for every title except a program of a set whose
 * discs boot different programs (see disc_roster.h). The three vectors above
 * always describe the whole set. */
static std::vector<int> g_program_discs;

static std::string uppercase_ascii(std::string s);

/* The serial THIS image is expected to carry: the set's per-disc value when
 * the game declared one, the game's own id otherwise. An image that belongs
 * to a declared set but has no serial listed is returned ungated (""), never
 * gated against another disc's number. A disc that another program of the set
 * boots is gated against this program's own id, so it reads as the wrong disc
 * here, which it is. */
static std::string expected_serial_for_disc(const std::filesystem::path& disc,
                                            const std::string& fallback) {
    return PSXRecompV4::disc_roster_expected_serial(
        g_disc_metadata_roster, g_disc_serials, g_program_discs, disc, fallback);
}

/* True when `disc` is an image that another program of the set boots: a set
 * roster entry this build does not own, or a relocated image whose serial is
 * one of the other programs' serials. The programs of a set share
 * settings.toml and disc.cfg, so the disc one program remembered reaches the
 * other; it must not be mounted there. */
static bool disc_belongs_to_other_program(const std::filesystem::path& disc) {
    if (g_program_discs.empty() || disc.empty()) return false;
    if (PSXRecompV4::disc_roster_index(g_disc_metadata_roster, disc) >= 0)
        return PSXRecompV4::disc_roster_program_foreign(
            g_disc_metadata_roster, g_program_discs, disc);
    for (size_t i = 0; i < g_disc_serials.size(); ++i) {
        if (g_disc_serials[i].empty() ||
            PSXRecompV4::disc_roster_program_owns(g_program_discs, (int)i + 1))
            continue;
        const PSXRecompV4::DiscIdentity id = PSXRecompV4::identify_disc(
            disc, g_disc_serials[i], /*expected_crc*/0,
            /*has_expected_crc*/false, /*compute_crc*/false);
        if (id.opened && id.has_header && id.serial_matches) return true;
    }
    return false;
}

static std::string uppercase_ascii(std::string s) {
    for (char& c : s) {
        c = (char)std::toupper((unsigned char)c);
    }
    return s;
}

// Region display label for the launcher, derived from the game-id serial
// prefix (e.g. "SCUS-94423" -> "(USA)"). Used only when game.toml [game]
// leaves `region` unset. Unknown/empty serials yield "" (no badge) rather
// than guessing.
static std::string region_label_from_serial(const std::string& serial) {
    if (serial.size() < 3) return std::string();
    const std::string up  = uppercase_ascii(serial);
    const std::string p4  = up.substr(0, std::min<size_t>(4, up.size()));
    const std::string p3  = up.substr(0, 3);
    if (p4 == "SCUS" || p4 == "SLUS" || p3 == "LSP") return "(USA)";
    if (p4 == "SCES" || p4 == "SLES")                return "(Europe)";
    if (p4 == "SCPS" || p4 == "SLPS" || p4 == "SLPM") return "(Japan)";
    return std::string();
}

static bool read_at(std::ifstream& f, uint64_t offset, uint8_t* out, size_t len) {
    f.clear();
    f.seekg((std::streamoff)offset, std::ios::beg);
    if (!f.good()) return false;
    f.read(reinterpret_cast<char*>(out), (std::streamsize)len);
    return f.gcount() == (std::streamsize)len;
}

/* The missing-SBI warning of the disc in the drive, for the run report and
 * stderr. Empty when the disc needs no SBI or its SBI was loaded. */
static void note_mounted_disc_warning(const std::filesystem::path& image,
                                      const std::string& serial) {
    const auto warning = PSXRecompV4::missing_sbi_warning(
        image, serial, cdrom_has_sbi() != 0);
    psx_disc_warning_set(warning.c_str());
    if (!warning.empty())
        std::fprintf(stderr, "psxrecomp: %s\n", warning.c_str());
}

struct DiscValidation {
    std::string sbi_warning;   // missing-SBI warning; empty when none applies
    bool opened = false;
    bool has_header = false;
    bool id_matches = false;
    std::string detail;
    std::string wrong_disc;   // the sentence, when the disc is refused for its serial
};

static DiscValidation validate_disc_image(const std::filesystem::path& selected_path,
                                          const std::string& game_id) {
    // Delegate to the shared disc-identity module so the launch-time check and
    // the launcher badge can never drift apart. No CRC here — the launch check
    // only cares about openability / header / serial; the launcher does the
    // (slower) CRC pass when an expected CRC is configured.
    /* A multi-disc set is checked against the SELECTED disc's serial, not the
     * boot disc's -- see expected_serial_for_disc(). */
    const std::string expect = expected_serial_for_disc(selected_path, game_id);
    const PSXRecompV4::DiscIdentity id =
        PSXRecompV4::identify_disc(selected_path, expect, /*expected_crc*/0,
                                   /*has_expected_crc*/false, /*compute_crc*/false);
    /* A build with a serial list expects nothing of an image its disc list
     * does not know, so `expect` is empty for it and nothing was compared:
     * another game's disc started with no warning, where a build with no
     * list warns. Such an image is
     * judged as the launcher's panel judges it, by the serial read against
     * every serial of the list, and gets the same warning. Whether the start
     * should be refused is not decided here: it is not. */
    const PSXRecompV4::DiscSetSerial outside = PSXRecompV4::disc_roster_outside_list(
        g_disc_metadata_roster, g_disc_serials, selected_path,
        id.expected_serial_given, id.opened && id.has_header, id.detected_serial);
    const bool outside_wrong = PSXRecompV4::disc_roster_wrong_disc(outside);
    DiscValidation v;
    v.opened     = id.opened;
    v.sbi_warning = id.sbi_warning;
    v.has_header = id.has_header;
    v.id_matches = expect.empty() ? !outside_wrong : id.serial_matches;
    v.detail     = id.detail;
    /* A readable disc whose serial is not the one this build needs is the
     * wrong disc, and a start with it is refused:
     * another game's disc cannot run on this game's code. The sentence is the
     * panel's. */
    if (id.opened && id.has_header && !v.id_matches)
        v.wrong_disc = PSXRecompV4::disc_roster_wrong_disc_sentence(
            id.detected_serial,
            expect.empty() ? PSXRecompV4::disc_roster_serial_list(g_disc_serials)
                           : PSXRecompV4::disc_roster_serial_list({uppercase_ascii(expect)}));
    return v;
}

/* The sentence of the last disc this start checked and refused for its
 * serial; empty when the last disc checked was not refused for that. The
 * start's refusal reads it for the run report (kind `wrong_disc`). */
static std::string s_wrong_disc_sentence;

/* The box for a disc that is refused for its serial. As every refusal's box
 * it opens only when a person started the program: a scripted start gets the
 * line on stderr and the run report. */
static void wrong_disc_notice(const std::string& sentence) {
    ++s_player_message_seq;
    s_player_message_title = "Disc verification failed";
    s_player_message_text  = sentence;
    std::fprintf(stderr, "Disc verification failed: %s\n", sentence.c_str());
    if (s_start_interactive && !frontend_unattended())
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Disc verification failed",
                                 sentence.c_str(), NULL);
}

static bool validate_disc_for_launch(const std::filesystem::path& path,
                                     const std::string& game_id) {
    s_wrong_disc_sentence.clear();
    std::string identity_error;
    if (!PSXRecompV4::required_original_disc_matches(path, &identity_error)) {
        std::fprintf(stderr, "psxrecomp: %s\n", identity_error.c_str());
        return false;
    }
    const DiscValidation v = validate_disc_image(path, game_id);
    if (!v.opened) {
        launcher_warning("Disc Image Not Found", v.detail + "\n\nSelected path:\n" + path.string());
        return false;
    }
    /* The wrong disc is refused, as the launcher's PLAY refuses it.
     * Until then a start from the command line warned and
     * ran another game's disc on this game's code. */
    if (!v.wrong_disc.empty()) {
        s_wrong_disc_sentence = v.wrong_disc;
        wrong_disc_notice(v.wrong_disc);
        return false;
    }
    /* What the warning still covers: an image that opens and has no ISO 9660
     * header where a PlayStation disc has one. Its serial cannot be read, so
     * it cannot be called another game's disc. */
    if (!v.has_header) {
        launcher_warning("Disc Image Warning",
            v.detail + "\n\nThis may be the wrong game or a corrupt image. The runtime will try to run it anyway.");
    }
    const auto resolved = PSXRecompV4::resolve_disc_path(path);
    const auto companion = PSXRecompV4::check_sbi_setup(resolved.data, resolved.mount);
    if (!companion.ready) {
        launcher_warning("SBI file required", companion.message);
        return false;
    }
    if (!v.sbi_warning.empty())
        launcher_warning("Missing SBI", v.sbi_warning);
    return true;
}

/* compiler.txt relative paths belong to the installed overlay toolchain,
 * never the caller's working directory or PATH. */
static std::filesystem::path resolve_overlay_compiler_path(
    const std::filesystem::path& toolchain, const std::string& configured) {
    const auto marker = toolchain / "compiler-store.sha256";
    if (std::filesystem::exists(marker)) {
        const auto reject = [](const std::filesystem::path& bad) {
            throw std::runtime_error("shared overlay compiler unavailable or corrupt: " + bad.string() +
                "; repair or reinstall the shared compiler store, or rebuild as portable");
        };
        const auto valid_hash = [](const std::string& value) {
            return value.size() == 64 && value.find_first_not_of("0123456789abcdef") == std::string::npos;
        };
        std::ifstream marker_file(marker, std::ios::binary);
        std::string expected, extra;
        std::error_code marker_error;
        if (std::filesystem::file_size(marker, marker_error) != 65 || marker_error ||
            !std::getline(marker_file, expected) || !valid_hash(expected) || std::getline(marker_file, extra))
            reject(marker);
        const std::filesystem::path compiler(configured);
        if (!PSXRecompV4::host_path_is_absolute(compiler) || compiler.filename() != "clang.exe" ||
            compiler.parent_path().filename() != "bin") reject(toolchain / "compiler.txt");
        const auto store = compiler.parent_path().parent_path();
        if (store.filename() != "overlay-clang-" + expected) reject(store);
#ifdef _WIN32
        struct StoreGuard {
            HANDLE handle = INVALID_HANDLE_VALUE;
            ~StoreGuard() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
        };
        static StoreGuard guard;
        if (guard.handle == INVALID_HANDLE_VALUE) {
            const auto lock = std::filesystem::path(store.wstring() + L".lock");
            guard.handle = CreateFileW(lock.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                      OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (guard.handle == INVALID_HANDLE_VALUE) reject(lock);
        }
#else
        reject(store); // The managed Clang store is currently Windows-only.
#endif
        const auto manifest = store / "SHA256SUMS.txt";
        char actual[65];
        if (!source_stateio_file_sha256(manifest.string().c_str(), actual) || expected != actual)
            reject(manifest);
        std::ifstream entries(manifest, std::ios::binary);
        std::string line, previous;
        bool compiler_listed = false;
        while (std::getline(entries, line)) {
            if (line.size() < 67 || line.substr(64, 2) != "  " || !valid_hash(line.substr(0, 64)))
                reject(manifest);
            const std::string relative = line.substr(66);
            const std::filesystem::path member(relative);
            if (relative <= previous || member.is_absolute() || relative.find('\\') != std::string::npos ||
                relative.find(':') != std::string::npos || member.lexically_normal().generic_string() != relative)
                reject(manifest);
            for (const auto& component : member) if (component == "..") reject(manifest);
            previous = relative;
            const auto file = store / member;
            if (!std::filesystem::is_regular_file(file) ||
                !source_stateio_file_sha256(file.string().c_str(), actual) || line.substr(0, 64) != actual)
                reject(file);
            if (relative == "bin/clang.exe") compiler_listed = true;
        }
        if (entries.bad() || !compiler_listed) reject(manifest);
        return compiler;
    }
    if (configured.empty()) return {};
    std::filesystem::path path(configured);
    if (path.is_relative()) path = toolchain / path;
    std::error_code error;
    path = std::filesystem::absolute(path, error).lexically_normal();
    if (error || !std::filesystem::is_regular_file(path, error)) return {};
    return path;
}

static std::filesystem::path normalize_disc_path_for_launch(const std::filesystem::path& path) {
    // Keep the resolver's mount path so a usable CUE retains its track map.
    return PSXRecompV4::resolve_disc_path(path).mount;
}

static std::filesystem::path resolve_persisted_disc_path(
    const std::filesystem::path& path, const std::filesystem::path& exe_dir) {
    if (path.empty()) return {};
    return normalize_disc_path_for_launch(PSXRecompV4::host_resolve(exe_dir, path));
}

/* Which image of a MULTI-DISC set to mount, given the roster this build was
 * made from (game.toml [game] discs), the player's persisted [disc] selected
 * index, and the [disc] path the launcher last wrote.
 *
 * The index names the disc; the path only survives when it IS that disc.
 * That ordering is the whole point of storing the index: an external launcher
 * (or a hand edit) changes discs by writing one integer, and it takes effect
 * even though settings.toml still carries the previous disc's path. A player
 * who browsed for their own copy of the selected disc is still honoured
 * when the shared resolver identifies it as that disc (disc_roster.h): its
 * directory-qualified path matches a roster entry (".. (Disc 2).cue" and a
 * same-directory ".. (Disc 2).bin" are one disc), or it was relocated and its
 * stem names exactly one roster entry. Equal file names in different
 * directories are different discs; an ambiguous relocated name is no disc.
 *
 * Single-disc titles (roster of 0 or 1) are returned unchanged: the persisted
 * path wins, exactly as it did before any of this existed. */
/* Roster position of `disc`, or -1. The same resolver keys per-disc serials
 * and netplay fingerprints, so every per-disc lookup agrees on identity. */
static int roster_index_for_disc(
    const std::vector<std::filesystem::path>& roster,
    const std::filesystem::path& disc) {
    return PSXRecompV4::disc_roster_index(roster, disc);
}

static std::filesystem::path resolve_selected_disc(
    const std::vector<std::filesystem::path>& roster, int selected_1based,
    const std::filesystem::path& persisted) {
    return PSXRecompV4::disc_roster_selected(roster, selected_1based, persisted);
}

/* BIOS selection state (docs/BIOS_SELECTION.md). s_openbios_allowed is the
 * game's [runtime] openbios; s_bundled_bios_rel is where the shipped
 * redistributable image lives relative to the executable. */
static bool        s_openbios_allowed  = true;
static std::string s_bundled_bios_rel  = PSX_BUNDLED_BIOS_PATH;

/* Identity-match a file against a linked backend. Size+CRC must agree —
 * bytes is a guaranteed wild jump. Identity therefore decides WHICH backend
 * may run, not merely whether to warn. Null = no linked image matches.
 */
static const PsxBiosBackend* bios_backend_for_file(const std::filesystem::path& path,
                                                   uint32_t* out_crc,
                                                   uint64_t* out_size) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f.is_open()) return nullptr;
    const std::streamoff size = f.tellg();
    if (out_size) *out_size = (uint64_t)size;
    if (size <= 0) return nullptr;
    std::vector<uint8_t> data((size_t)size);
    if (!read_at(f, 0, data.data(), data.size())) return nullptr;
    const uint32_t crc = crc32_compute(data.data(), data.size());
    if (out_crc) *out_crc = crc;
    for (uint32_t i = 0; i < psx_bios_registry_count; i++) {
        const PsxBiosBackend* b = psx_bios_registry[i];
        if (!b || !b->image) continue;
        if ((uint64_t)size == (uint64_t)b->image->image_size &&
            crc == b->image->image_crc32)
            return b;
    }
    return nullptr;
}

/* What a player may supply, for mismatch and picker copy. The bundled image is
 * excluded: it is never something to go and find. */
static std::string bios_accepted_images() {
    std::string s;
    for (uint32_t i = 0; i < psx_bios_registry_count; i++) {
        const PsxBiosBackend* b = psx_bios_registry[i];
        if (!b || !b->image || b->image->image_bundled) continue;
        if (!s.empty()) s += ", ";
        s += b->image->image_id;
        s += " (" + std::to_string(b->image->image_size / 1024u) + " KB)";
    }
    return s.empty() ? std::string("(this build ships its own BIOS)") : s;
}

/* sfex2p-port: a title with its own kernel (image_size 0) has no BIOS file. */
static const PsxBiosBackend* own_kernel_backend() {
    const PsxBiosBackend* b = psx_bios_bundled();
    return b && b->image->image_size == 0 ? b : nullptr;
}

/* Identity-gate a player-chosen BIOS and activate its backend on success. */
static bool validate_bios_for_launch(const std::filesystem::path& path) {
    if (const PsxBiosBackend* own = own_kernel_backend()) return psx_bios_activate(own) != 0;
    uint32_t crc = 0; uint64_t size = 0;
    const PsxBiosBackend* b = bios_backend_for_file(path, &crc, &size);
    if (b) {
        if (!s_openbios_allowed && b->image->image_bundled) {
            launcher_warning("Retail BIOS required",
                "This title requires a retail BIOS. Select your matching retail BIOS image in Settings.");
            return false;
        }
        return psx_bios_activate(b) != 0;
    }

    char buf[512];
    std::snprintf(buf, sizeof(buf),
        "That BIOS (%llu bytes, CRC32 %08X) is not an image this build was "
        "compiled from.\n\nThis build accepts: %s\n\nThe compiled-in code "
        "would execute against mismatched data and crash.",
        (unsigned long long)size, crc, bios_accepted_images().c_str());
    launcher_warning("BIOS Mismatch", buf);
    return false;
}

static std::filesystem::path resolve_bios_path(const char* requested, const char* argv0);

/* Resolve which BIOS image file to load, and activate its backend.
 *
 * Policy (docs/BIOS_SELECTION.md):
 *   no explicit player choice  -> bundled OpenBIOS, silently
 *   explicit choice, matching  -> that image
 *   explicit choice, mismatched-> explained; falls back to OpenBIOS if allowed
 *   openbios disabled for this title -> a retail image is required
 *
 * "Explicit" means --bios or a remembered launcher/settings/`bios.cfg` pick.
 * First-run setup may seed bios.cfg from a validated SCPH1001 beside the
 * install; after that, Play never invents a BIOS from random on-disk files.
 */
static std::filesystem::path resolve_bios_for_runtime(const char* requested,
                                                      const char* argv0,
                                                      bool requested_is_explicit) {
    if (const PsxBiosBackend* own = own_kernel_backend()) {
        psx_bios_activate(own);
        return own->image->image_id;
    }
    const bool openbios_allowed = s_openbios_allowed;
    const PsxBiosBackend* bundled = psx_bios_bundled();
    const bool player_bios_selectable =
        psx_bios_has_selectable() != 0;
    const bool bundled_only =
        openbios_allowed && bundled && !player_bios_selectable;

    if (psx_bios_registry_count == 0) {
        launcher_warning("Missing compiled BIOS code",
            "This installation is incomplete. Install the compiled application again.");
        return {};
    }

    /* 1. An explicit choice: --bios, else a remembered pick. A product build
     * with only its bundled backend has no meaningful player choice: ignore
     * stale settings/bios.cfg paths instead of validating an image the hidden
     * launcher row cannot clear. Setup hosts (registry_count == 0) already
     * returned above. */
    std::filesystem::path chosen;
    if (!bundled_only) {
        if (requested_is_explicit && requested && requested[0]) {
            chosen = resolve_bios_path(requested, argv0);
        } else {
            std::filesystem::path cached = read_cached_path(argv0, "bios.cfg");
            if (!cached.empty() && std::filesystem::exists(cached)) chosen = cached;
        }
    }
    if (!chosen.empty() && std::filesystem::exists(chosen)) {
        if (validate_bios_for_launch(chosen)) return chosen;   /* activates it */
        if (!(openbios_allowed && bundled)) return {};
    }

    /* 2. No usable explicit choice -> bundled OpenBIOS, if this title allows it. */
    if (openbios_allowed && bundled) {
        std::filesystem::path img = resolve_bios_path(
            s_bundled_bios_rel.empty() ? nullptr : s_bundled_bios_rel.c_str(), argv0);
        if (!img.empty() && std::filesystem::exists(img) &&
            bios_backend_for_file(img, nullptr, nullptr) == bundled &&
            psx_bios_activate(bundled)) {
            return img;
        }
        launcher_warning("Bundled BIOS Missing",
            std::string("This build ships its own BIOS (") +
            bundled->image->image_id + "), but the bundled image is missing "
            "or does not match.\n\nExpected next to the executable:\n" +
            (s_bundled_bios_rel.empty() ? "(default path)" : s_bundled_bios_rel) +
            "\n\nReinstall the application.");
        return {};
    }

    launcher_warning("Retail BIOS required",
        "Select your matching retail BIOS image in Settings before pressing Play. "
        "This build accepts: " + bios_accepted_images() + ".");
    return {};

}

static std::filesystem::path resolve_disc_for_runtime(const std::filesystem::path& config_disc,
                                                      const char* disc_override,
                                                      const std::string& game_id,
                                                      const char* argv0) {
    if (disc_override && disc_override[0]) {
        std::filesystem::path p = normalize_disc_path_for_launch(disc_override);
        return validate_disc_for_launch(p, game_id) ? p : std::filesystem::path{};
    }

    // A relative disc path in game.toml resolves against the exe dir (never cwd);
    // resolve_existing_runtime_path also walks up from there (build/ -> game dir),
    // so an out-of-tree build layout still finds the bundled disc.
    if (!config_disc.empty()) {
        std::filesystem::path cd = config_disc;
        if (cd.is_relative()) {
            std::filesystem::path r = resolve_existing_runtime_path(config_disc.string().c_str(), argv0);
            if (!r.empty()) cd = r;
        }
        cd = normalize_disc_path_for_launch(cd);
        if (std::filesystem::exists(cd) && validate_disc_for_launch(cd, game_id)) {
            return cd;
        }
    }

    std::filesystem::path cached = read_cached_path(argv0, "disc.cfg");
    if (!cached.empty()) {
        cached = resolve_persisted_disc_path(cached, exe_dir_from_argv(argv0));
    }
    /* disc.cfg is shared by the programs of a set; the other program's disc
     * is not this build's. */
    if (!cached.empty() && std::filesystem::exists(cached) &&
        !disc_belongs_to_other_program(cached) &&
        validate_disc_for_launch(cached, game_id)) {
        return cached;
    }

    // Go straight to the native picker. A preliminary modal was redundant,
    // visually inconsistent with the picker, and was easy to encounter on
    // ordinary direct launches with no remembered disc path.
    std::string disc_title =
        "Select " + s_picker_game_name +
        " disc image (.cue / .bin / .img / .iso / .car / .chd)";
    for (;;) {
        std::filesystem::path picked;
        if (!pick_runtime_file(
                disc_title.c_str(),
                "PS1 Disc Images (*.cue;*.bin;*.img;*.iso;*.car;*.chd)\0*.cue;*.bin;*.img;*.iso;*.car;*.chd\0All Files (*.*)\0*.*\0",
                picked, "--disc")) {
            return {};
        }
        picked = normalize_disc_path_for_launch(picked);
        if (validate_disc_for_launch(picked, game_id)) {
            write_cached_path(argv0, "disc.cfg", picked);
            return picked;
        }
    }
}

static std::filesystem::path resolve_bios_path(const char* requested, const char* argv0) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!requested || !requested[0]) return {};
    fs::path p(requested);
    if (fs::exists(p, ec)) {
        fs::path abs = PSXRecompV4::host_absolute(p, ec);
        return ec ? p : abs;
    }
    // Either BIOS filename convention is acceptable: a dump folder holding
    // "US-PSX-SCPH1001.BIN" satisfies a request for "SCPH1001.BIN" and vice
    // versa (see recompiler/include/bios_rom_alias.h).
    if (fs::path aliased = PSXRecompV4::resolve_bios_rom(p); aliased != p) {
        fs::path abs = PSXRecompV4::host_absolute(aliased, ec);
        return ec ? aliased : abs;
    }
    if (PSXRecompV4::host_path_is_absolute(p)) return p;

    // Anchor on the exe directory — never cwd (see exe_dir_from_argv).
    fs::path found = find_upward(exe_dir_from_argv(argv0), p);
    if (!found.empty()) return found / p;
    // Same walk, accepting the other naming convention at each rung: the
    // literal name is absent but a region-qualified sibling may be present.
    for (fs::path dir = PSXRecompV4::host_absolute(exe_dir_from_argv(argv0), ec);
         !dir.empty(); dir = dir.parent_path()) {
        const fs::path aliased = PSXRecompV4::resolve_bios_rom(dir / p);
        if (aliased != dir / p && fs::exists(aliased, ec)) return aliased;
        if (!dir.has_parent_path() || dir.parent_path() == dir) break;
    }

    // Dev-checkout rung: game projects keep the framework at
    // <game root>/psxrecomp-v4 (junction/worktree), so a relative default like
    // "bios/SCPH1001.BIN" lives under that prefix rather than at the game root.
    // A user install has no psxrecomp-v4 directory, so this rung cannot
    // resolve a build-machine BIOS there — it falls through to bios.cfg or the
    // interactive picker.
    const fs::path dev_marker = fs::path("psxrecomp-v4") / p;
    found = find_upward(exe_dir_from_argv(argv0), dev_marker);
    if (!found.empty()) return found / dev_marker;
    return p;
}

/* First-run / setup discovery of a retail BIOS the player already dumped next
 * to the game (docs/BIOS_SELECTION.md). Only size+CRC identity counts — wrong
 * dumps are skipped silently. Empty result → keep OpenBIOS (no prompt). */
static bool retail_bios_file_ok(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return false;
    const PsxBiosBackend* b = bios_backend_for_file(path, nullptr, nullptr);
    return b && b->image && !b->image->image_bundled;
}

static std::filesystem::path discover_retail_bios_near(const char* argv0) {
    namespace fs = std::filesystem;
    char name_buf[8][32];
    const int name_count =
        psx_known_bios_filenames(psx_expected_bios(), name_buf, 8);
    if (name_count <= 0) return {};
    static const char* kSubdirs[] = {
        "bios", "", "system", "firmware", "psxrecomp/bios", "psxrecomp-v4/bios",
    };
    const fs::path exe_dir = exe_dir_from_argv(argv0);
    std::error_code ec;
    for (fs::path root = exe_dir; !root.empty(); root = root.parent_path()) {
        for (const char* sub : kSubdirs) {
            const fs::path dir = (sub && sub[0]) ? (root / sub) : root;
            for (int ni = 0; ni < name_count; ++ni) {
                const fs::path cand = dir / name_buf[ni];
                if (retail_bios_file_ok(cand)) {
                    auto abs = fs::weakly_canonical(cand, ec);
                    if (ec) abs = PSXRecompV4::host_absolute(cand, ec);
                    return abs;
                }
            }
        }
        if (!root.has_parent_path() || root == root.root_path()) break;
    }
    return {};
}

/* Match-only BIOS from lobby `session_bios`. Never writes bios.cfg / settings.
 * Returns true when session_bios is a known settle token.
 * *out_path empty ⇒ OpenBIOS for this match; otherwise a validated retail dump.
 * A retail match boots only the image named by retail_crc, so every
 * peer runs the same BIOS; retail_crc 0 (an older host) accepts any retail
 * dump, as before. *out_image_id, when given, names the image found. */
static bool resolve_match_session_bios_path(
    const char* session_bios,
    uint32_t retail_crc,
    const std::filesystem::path& preferred_hint,
    const char* launcher_bios_path,
    const char* argv0,
    std::filesystem::path* out_path,
    const char** out_image_id = nullptr) {
    if (out_image_id) *out_image_id = nullptr;
    if (!out_path || !session_bios || !session_bios[0])
        return false;
    if (std::strcmp(session_bios, "openbios") == 0) {
        out_path->clear();
        return true;
    }
    if (std::strcmp(session_bios, "scph1001") != 0)
        return false;

    std::filesystem::path retail;
    std::error_code ec;
    auto try_retail = [&](const std::filesystem::path& p) {
        if (p.empty() || !std::filesystem::exists(p, ec))
            return;
        const PsxBiosBackend* b = bios_backend_for_file(p, nullptr, nullptr);
        if (b && b->image && !b->image->image_bundled &&
            (!retail_crc || b->image->image_crc32 == retail_crc)) {
            retail = p;
            if (out_image_id) *out_image_id = b->image->image_id;
        }
    };
    try_retail(preferred_hint);
    if (retail.empty() && launcher_bios_path && launcher_bios_path[0])
        try_retail(resolve_bios_path(launcher_bios_path, argv0));
    if (retail.empty())
        try_retail(read_cached_path(argv0, "bios.cfg"));
    if (retail.empty())
        try_retail(discover_retail_bios_near(argv0));
    *out_path = std::move(retail); /* empty ⇒ caller falls back to OpenBIOS */
    return true;
}

// Fallback memcard directory used when no game config (or its [runtime]
// block) specifies one: the executable's directory (authoritative, never cwd —
// see exe_dir_from_argv), so saves always live next to the binary.
static std::filesystem::path default_memcard_dir(const char* argv0) {
    return exe_dir_from_argv(argv0);
}

static void close_controller(void);
static void shutdown_runtime(void);
/* The in-game menu's lobby started a match while a local game ran: the game
 * session ends but the pending launch (and its seats/signals) must survive
 * into the launcher loop that starts it. */
static int g_ovl_launch_to_start = 0;
static void recomp_overlay_detach(void);  /* in-game menu host, below */

/* Set when this process started netplay from the lobby room — soft-exit returns
 * there instead of killing the process. */
static int g_netplay_from_lobby = 0;
static int g_netplay_vsync_forced_off = 0;

static void apply_netplay_local_viewport_aspect(bool netplay_enabled) {
    if (!netplay_enabled ||
        g_netplay_local_viewport != 1 ||
        g_netplay_local_viewport_aspect == 0) {
        gpu_ws_set_netplay_local_viewport(0, 0);
        return;
    }

    gpu_ws_set_netplay_local_viewport(1, psx_netplay_local_port());
    switch (g_netplay_local_viewport_aspect) {
        case 1:
            (void)psx_mod_set_fixed_display_aspect(16u, 9u);
            break;
        case 2:
            (void)psx_mod_set_fixed_display_aspect(21u, 9u);
            break;
        case 3:
            (void)psx_mod_set_fixed_display_aspect(16u, 9u);
            (void)psx_mod_set_adaptive_display_aspect(21u, 9u);
            break;
        case 4:
            // The admitted mod plan selects a fixed ratio before play. Window
            // resizing cannot change it; other offline choices default to 16:9.
            (void)psx_mod_set_fixed_display_aspect(
                g_video_aspect_num * 9 == g_video_aspect_den * 21 ? 21u : 16u, 9u);
            break;
        default:
            break;
    }
}

/* Host-only: lockstep already couples peers. Driver vsync on top of the
 * wall-clock pacer double-blocks the vblank callback (present is before the
 * guest resumes), which shows up as MotK FMV ~30–40 FPS in netplay vs ~50+
 * offline. Force immediate swaps for the session; restore on soft-exit. */
static int host_refresh_matches_guest_cadence(void) {
    if (g_host_refresh_hz <= 0.0 || g_guest_frame_period_ms <= 0.0)
        return 0;
    const double guest_hz = 1000.0 / g_guest_frame_period_ms;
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
    /* Simulated displays (headless tests): PSX_HOST_REFRESH_HZ and
     * PSX_HOST_REFRESH_MAX_HZ override what SDL reports. */
    if (const char* e = std::getenv("PSX_HOST_REFRESH_HZ")) {
        const double v = std::atof(e);
        if (v > 0.0) host_hz = v;
    }
    if (const char* e = std::getenv("PSX_HOST_REFRESH_MAX_HZ")) {
        const double v = std::atof(e);
        if (v > 0.0) max_hz = v;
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
    if (display_changed || refresh_changed)
        gl_renderer_invalidate_display_rate();
    g_frame_period_ms = g_guest_frame_period_ms;
    if (host_refresh_matches_guest_cadence()) {
        g_frame_period_ms = 1000.0 / host_hz;
        std::printf("psxrecomp: sync-to-host-refresh: pacing to %.1f Hz panel "
                    "(%.4f ms/frame)\n", host_hz, g_frame_period_ms);
    } else if (host_hz > 0.0) {
        std::printf("psxrecomp: host panel %.1f Hz does not match guest "
                    "cadence; keeping %.2f Hz pacing\n",
                    host_hz,
                    g_frame_period_ms > 0.0 ? 1000.0 / g_frame_period_ms : 0.0);
    } else {
        std::printf("psxrecomp: host refresh unknown; keeping %.2f Hz pacing\n",
                    g_frame_period_ms > 0.0 ? 1000.0 / g_frame_period_ms : 0.0);
    }
    apply_present_cadence();

}

/* Host pacing follows the guest's live video standard (GP1(08h) bit 3,
 * psx_video_timing.h). A PAL disc that switches to NTSC, or the reverse,
 * changes the guest VBlank rate; the wall-clock cadence, the host-refresh
 * vsync match and the frame-blend source rate must change with it or the
 * game runs at the wrong speed. A mod that owns native VBlank pacing keeps
 * its own rate. Called once per guest VBlank; acts only on a change. */
static uint32_t g_video_timing_generation_seen = 0;

static double guest_video_standard_hz(void) {
    return psx_video_timing_is_pal() ? 50.0 : 1000.0 / PSX_FRAME_PERIOD_MS;
}

static void sync_guest_cadence_to_video_standard(void) {
    const uint32_t gen = psx_video_timing_generation();
    if (gen == g_video_timing_generation_seen)
        return;
    g_video_timing_generation_seen = gen;
    if (g_mod_native_vblank_rate)
        return;
    const double period_ms = psx_video_timing_is_pal()
        ? 1000.0 / 50.0
        : PSX_FRAME_PERIOD_MS;
    if (period_ms == g_guest_frame_period_ms)
        return;
    g_guest_frame_period_ms = period_ms;
    g_frame_period_ms = period_ms;
    std::printf("psxrecomp: guest video standard %s: pacing %.2f Hz\n",
                psx_video_timing_is_pal() ? "PAL" : "NTSC",
                1000.0 / period_ms);

    /* Force the probe too: the once-a-second probe throttle returns before
     * force_log is looked at, so a standard switch inside that second (PAL
     * boot -> NTSC title) kept the boot decision -- driver vsync off with a
     * matching 60 Hz panel, an unsynchronised present for the whole session. */
    if (sdl_window) {
        refresh_host_display_cadence(1, 1);
        log_present_cadence();
    }
    if (g_frame_interpolation && g_gl_active)
        gl_renderer_set_interpolation(g_frame_interpolation, g_host_refresh_hz,
                                      (double)g_frame_interpolation_fps,
                                      1000.0 / g_frame_period_ms,
                                      g_frame_interpolation_blend);

}

static int host_driver_vsync_unreliable(void) {
#ifdef _WIN32
    /* Windows OpenGL, windowed or borderless: DWM composes the window and
     * owns the display's vsync, so a driver swap interval adds nothing but a
     * stall. On NVIDIA (R4 0.8, RTX 4080, 610.88) a vsync'd SwapBuffers holds
     * the GPU queue the render thread submits to: the render thread's frame
     * then costs a whole refresh (16.7 ms "GPU" at any internal scale,
     * render_busy 100 %), back-pressure slows the guest to 52-57 Hz, and
     * dynamic resolution drops for nothing. Swap interval 0 under the
     * wall-clock pacer: 60.0 Hz, 4.4 ms.
     *
     * Scope is the measured case only: GL renderer active, the render thread
     * running, GL_VENDOR NVIDIA, and not exclusive fullscreen (2). Other
     * driver families, the unthreaded path and exclusive fullscreen keep
     * driver vsync. Re-evaluated per call, so runtime fullscreen/renderer
     * changes take effect. PSX_TRUST_DRIVER_VSYNC=1 keeps driver vsync. */
    if (const char *e = std::getenv("PSX_TRUST_DRIVER_VSYNC"); e && e[0] && e[0] != '0')
        return 0;
    return (g_video_renderer == 1 && g_gl_active && s_window_fullscreen.mode != 2 &&
            gl_renderer_render_thread_active() &&
            gl_renderer_vendor_is_nvidia()) ? 1 : 0;
#else
    static int cached = -1;
    if (cached >= 0)
        return cached;
    if (const char *e = std::getenv("PSX_TRUST_DRIVER_VSYNC");
        e && e[0] && e[0] != '0') {
        cached = 0;
        return cached;
    }
    if (std::getenv("WSL_INTEROP") || std::getenv("WSL_DISTRO_NAME")) {
        cached = 1;
        return cached;
    }
    cached = 0;
    if (FILE *f = std::fopen("/proc/version", "rb")) {
        char buf[512];
        size_t n = std::fread(buf, 1, sizeof(buf) - 1, f);
        std::fclose(f);
        buf[n] = '\0';
        if (std::strstr(buf, "Microsoft") || std::strstr(buf, "microsoft") ||
            std::strstr(buf, "WSL") || std::strstr(buf, "wsl"))
            cached = 1;
    }
    return cached;
#endif
}

static int present_vsync_owns_cadence(void) {
    if (g_video_vsync == 0 || g_video_vsync == 2 || psx_present_vsync_disabled())
        return 0;
    if (host_driver_vsync_unreliable())
        return 0;
    if (g_frame_period_ms <= 0.0)
        return 0;
    if (g_frame_interpolation)
        return 0;
    if (g_netplay_vsync_forced_off || psx_netplay_active())
        return 0;
    return host_refresh_matches_guest_cadence();
}

/* C accessor for the renderers (frame_pacing.h). The GL present-skip
 * optimisation must consult this before eliding a swap. */
extern "C" int psx_present_vsync_owns_cadence(void) {
    return present_vsync_owns_cadence();
}

static int present_effective_swap_interval(void) {
    if (psx_capture_requested()) return 0;   /* unattended capture: never wait on a display */
    const int blocked = g_netplay_vsync_forced_off || psx_netplay_active() ||
        g_frame_interpolation || psx_present_vsync_disabled() ||
        host_driver_vsync_unreliable();
    return psx_present_sync_interval(g_video_vsync, blocked,
        g_frame_period_ms > 0.0 ? 1000.0 / g_frame_period_ms : 0.0,
        g_host_refresh_hz);
}

/* Vblank lock (OpenGL with the present thread, compositor timing from
 * host_vblank.h): when the display refresh is a whole multiple of the guest
 * rate (120 Hz for NTSC 59.94), pace the guest at exactly that multiple of
 * the measured refresh period, and nudge the pacer's deadline so each native
 * image is swapped at a fixed phase of the refresh (40 % in), clear of the
 * boundary. Paced at 59.94 Hz on its own clock, the swaps drifted through
 * the 120 Hz refresh grid; near the boundary scheduling jitter put two swaps
 * in one refresh or none in another (measured: about 2.7 per second, each a
 * visible hitch). The guest runs 0.1 % fast (60.00 Hz), as the existing
 * matching-panel sync already does. Measured in Tomba at 120 Hz: 3.1 % of
 * swaps in the wrong refresh with frame interpolation (3.3 % without),
 * 0.3 % locked. On by default; PSX_VBLANK_LOCK=0 turns it off;
 * {"cmd":"vblank_lock","mode":0|1} switches it live. Not a multiple, no
 * compositor timing (Vulkan, SDL renderer, exclusive fullscreen without
 * DWM) or no present thread: the pacer runs exactly as before. */
static int g_vblank_lock = -1;   /* -1: not read yet (default on; PSX_VBLANK_LOCK=0 off) */
static double s_vbl_saved_period_ms = 0.0;
static double s_vbl_applied_period_ms = 0.0;
static uint64_t s_vbl_seq = 0;
static int64_t s_vbl_last_err_us = 0;
static uint64_t s_vbl_nudges = 0;
static int s_vbl_engaged = 0;

static void vblank_lock_step(void) {
    /* A guest video-standard switch or an explicit pacing change owns its
     * new period. Do not restore a cached period from before that change. */
    if (s_vbl_engaged && g_frame_period_ms != s_vbl_applied_period_ms)
        s_vbl_engaged = 0;
    if (g_vblank_lock < 0) {
        const char *e = std::getenv("PSX_VBLANK_LOCK");
        g_vblank_lock = !(e && e[0] == '0');
    }
    uint64_t phase = 0, period = 0, seq = 0;
    const int usable = g_vblank_lock > 0 && g_gl_active && g_present_thread &&
        g_guest_frame_period_ms > 0.0 &&
        gl_renderer_native_present_phase(&phase, &period, &seq) && period > 0;
    int k = 0;
    double per_ms = 0.0;
    if (usable) {
        per_ms = (double)period / 1e6;
        k = (int)(g_guest_frame_period_ms / per_ms + 0.5);
        if (k < 1 || std::fabs(k * per_ms - g_guest_frame_period_ms) > g_guest_frame_period_ms * 0.01)
            k = 0;
    }
    if (!k) {
        if (s_vbl_engaged) {
            g_frame_period_ms = s_vbl_saved_period_ms;
            s_vbl_engaged = 0;
        }
        return;
    }
    if (!s_vbl_engaged) {
        s_vbl_saved_period_ms = g_frame_period_ms;
        s_vbl_engaged = 1;
    }
    g_frame_period_ms = s_vbl_applied_period_ms = k * per_ms;
    if (seq == s_vbl_seq) return;
    s_vbl_seq = seq;
    int64_t err = (int64_t)phase - (int64_t)((double)period * 0.4);
    if (err > (int64_t)period / 2) err -= (int64_t)period;
    else if (err < -(int64_t)period / 2) err += (int64_t)period;
    s_vbl_last_err_us = err / 1000;
    int64_t adj = -err / 8;
    if (adj > 250000) adj = 250000;
    if (adj < -250000) adj = -250000;
    frame_pacer_nudge(&s_frame_pacer, adj);
    ++s_vbl_nudges;
}

static int present_should_wall_pace(void) {
    if (psx_capture_requested()) return 0;   /* unpaced: as fast as the host can step */
    /* The single-context temporal-blend path subdivides this same stock frame
     * interval. Do not run the outer pacer as well or guest timing doubles. */
    if (g_frame_interpolation && g_gl_active &&
        gl_renderer_interpolation_owns_cadence())
        return 0;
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
    if (g_vk_active) {
        vk_renderer_set_present_mode(interval);
        vk_renderer_set_refresh_hz(g_host_refresh_hz);
    }
    if (sdl_renderer)
        (void)SDL_RenderSetVSync(sdl_renderer, interval != 0 ? 1 : 0);
    latency_ring_set_present_mode(interval);

}

static void log_present_cadence(void) {
    if (present_vsync_owns_cadence()) {
        /* The pacer still runs underneath as a deadline cap (see
         * present_should_wall_pace) -- a no-op whenever the swap actually
         * blocks, and the only speed limit when it does not. Say so: this
         * line is how a bring-up session decides whether pacing is accounted
         * for, and "skipped" sent this one hunting a phantom stuck
         * fast-forward instead of an unpaced present. */
        std::printf("psxrecomp: present cadence: driver vsync (%.1f Hz panel; "
                    "wall-clock cap %.4f ms/frame)\n",
                    g_host_refresh_hz, g_frame_period_ms);
    } else if (g_frame_period_ms > 0.0) {
        if (g_video_vsync != 0 && !g_frame_interpolation &&
            !g_netplay_vsync_forced_off) {
            if (host_driver_vsync_unreliable()) {
                std::printf("psxrecomp: present cadence: wall-clock pacer "
                            "(%.4f ms/frame); driver vsync off (%s)\n",
                            g_frame_period_ms,
#ifdef _WIN32
                            "Windows GL, NVIDIA render thread: DWM composes"
#else
                            "under WSL"
#endif
                            );
            } else if (present_effective_swap_interval() != 0) {
                std::printf("psxrecomp: present cadence: wall-clock pacer "
                            "(%.4f ms/frame); synchronized swaps on %.0f Hz panel\n",
                            g_frame_period_ms, g_host_refresh_hz);
            } else if (g_host_refresh_hz > 0.0) {
                std::printf("psxrecomp: present cadence: wall-clock pacer "
                            "(%.4f ms/frame); driver vsync off on %.0f Hz panel\n",
                            g_frame_period_ms, g_host_refresh_hz);
            } else {
                std::printf("psxrecomp: present cadence: wall-clock pacer "
                            "(%.4f ms/frame); driver vsync off "
                            "(host refresh unknown)\n",
                            g_frame_period_ms);
            }
        } else {
            std::printf("psxrecomp: present cadence: wall-clock pacer "
                        "(%.4f ms/frame)\n",
                        g_frame_period_ms);
        }
    } else {
        std::printf("psxrecomp: present cadence: uncapped "
                    "(no pacer, no vsync)\n");
    }
}

static void netplay_host_present_uncap(void) {
    g_netplay_vsync_forced_off = 1;
    apply_present_cadence();
}

static void netplay_host_present_restore(void) {
    if (!g_netplay_vsync_forced_off) return;
    g_netplay_vsync_forced_off = 0;
    apply_present_cadence();
}

/* Why the last match ended, for the launcher's status line once the lobby is
 * back. Set by netplay_soft_exit; NULL when the player ended it. */
static const char *g_netplay_exit_reason_text = nullptr;

static void netplay_soft_exit(const char *origin) {
    /* A peer that gave up on a boot-digest mismatch sends BYE, which reaches
     * this side as a disconnect. This side saw the same mismatch: say that,
     * not "the other player left". Read it before shutdown clears the latch. */
    if (origin && std::strcmp(origin, "netplay_peer_disconnect") == 0 &&
        psx_netplay_rb_boot_dig0_mismatch_since_ms() != 0u)
        origin = "netplay_boot_mismatch";
    g_netplay_exit_reason_text = netplay_exit_reason_text(origin);
    psx_crash_trace_set_exit_origin(origin);
    netplay_host_present_restore();
    psx_netplay_shutdown(); /* sends BYE so the peer soft-exits too */
    if (g_netplay_from_lobby) {
        std::printf("psxrecomp: netplay ended (%s) — returning to lobby\n",
                    origin ? origin : "?");
        std::fflush(stdout);
        psx_request_return_to_lobby();
        return;
    }
    if (g_netplay_exit_reason_text)
        std::fprintf(stderr, "psxrecomp: %s\n", g_netplay_exit_reason_text);
    shutdown_runtime();
    std::exit(0);
}

/* "address:port" as the netplay library reads it: the port follows
 * the last colon and must be a number up to 65535, an empty address means
 * every address of this computer, and a name is looked up (IPv4). Returns 0
 * and the address, or -1 for a text the library refuses too. */
static int netplay_hostport_addr(const char* hostport, sockaddr_in* out) {
    const char* colon = hostport ? std::strrchr(hostport, ':') : nullptr;
    char host[128];
    if (!colon || (size_t)(colon - hostport) >= sizeof(host) || colon[1] == '\0')
        return -1;
    std::memcpy(host, hostport, (size_t)(colon - hostport));
    host[colon - hostport] = '\0';
    char* end = nullptr;
    const unsigned long port = std::strtoul(colon + 1, &end, 10);
    if (*end != '\0' || port > 65535ul)
        return -1;
    *out = sockaddr_in{};
    out->sin_family = AF_INET;
    out->sin_port = htons((uint16_t)port);
    if (!host[0] || std::strcmp(host, "0.0.0.0") == 0) {
        out->sin_addr.s_addr = htonl(INADDR_ANY);
        return 0;
    }
    if (inet_pton(AF_INET, host, &out->sin_addr) == 1)
        return 0;
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;
    addrinfo* found = nullptr;
    if (getaddrinfo(host, nullptr, &hints, &found) != 0)
        return -1;
    int rc = -1;
    for (const addrinfo* r = found; r; r = r->ai_next) {
        if (r->ai_family == AF_INET && r->ai_addr &&
            (size_t)r->ai_addrlen >= sizeof(*out)) {
            out->sin_addr = ((const sockaddr_in*)r->ai_addr)->sin_addr;
            rc = 0;
            break;
        }
    }
    if (found) freeaddrinfo(found);
    return rc;
}

/* Why a LAN netplay start failed. The netplay library answers a
 * refused bind, a listen address it cannot read and a peer address it cannot
 * use with the same -1 and no error code, so do its steps again here and keep
 * the system's answer: the error number and its text. The listen address is
 * read and a name looked up as the library does, then bound. No SO_REUSEADDR,
 * so a port another program holds is reported; the library's own socket is
 * closed by now. Only when the listen address could be opened is the peer
 * address read, so the peer is named as the cause only when it is one.
 * `tried` receives the address that was bound, as numbers. */
static int netplay_bind_probe(const char* bind_hostport, const char* peer_hostport,
                              char* tried, size_t tried_cap, int* sys_error,
                              char* sys_text, size_t sys_cap) {
    if (sys_error) *sys_error = 0;
    if (sys_text && sys_cap) sys_text[0] = '\0';
    if (tried && tried_cap) tried[0] = '\0';
#ifdef _WIN32
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    sockaddr_in addr{};
    if (netplay_hostport_addr(bind_hostport, &addr) != 0)
        return NETPLAY_BIND_BAD_ADDRESS;
    if (tried && tried_cap) {
        char ip[INET_ADDRSTRLEN] = "";
        inet_ntop(AF_INET, &addr.sin_addr, ip, sizeof(ip));
        std::snprintf(tried, tried_cap, "%s:%u", ip, (unsigned)ntohs(addr.sin_port));
    }
    int err = 0;
    int result = NETPLAY_BIND_OK;
#ifdef _WIN32
    const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        err = WSAGetLastError();
        result = NETPLAY_BIND_NO_SOCKET;
    } else {
        if (bind(s, (const sockaddr*)&addr, sizeof(addr)) != 0) {
            err = WSAGetLastError();
            result = NETPLAY_BIND_FAILED;
        }
        closesocket(s);
    }
    if (err && sys_text && sys_cap) {
        FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                       nullptr, (DWORD)err, 0, sys_text, (DWORD)sys_cap, nullptr);
        for (size_t n = std::strlen(sys_text);
             n && (sys_text[n - 1] == '\n' || sys_text[n - 1] == '\r' ||
                   sys_text[n - 1] == ' ' || sys_text[n - 1] == '.'); --n)
            sys_text[n - 1] = '\0';
    }
#else
    const int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s < 0) {
        err = errno;
        result = NETPLAY_BIND_NO_SOCKET;
    } else {
        if (bind(s, (const sockaddr*)&addr, sizeof(addr)) != 0) {
            err = errno;
            result = NETPLAY_BIND_FAILED;
        }
        close(s);
    }
    if (err && sys_text && sys_cap)
        std::snprintf(sys_text, sys_cap, "%s", std::strerror(err));
#endif
    if (sys_error) *sys_error = err;
    if (result != NETPLAY_BIND_OK)
        return result;
    /* The library refuses a peer address it cannot read, one with port 0 and
     * a name it cannot look up. */
    if (peer_hostport && peer_hostport[0]) {
        sockaddr_in peer{};
        if (netplay_hostport_addr(peer_hostport, &peer) != 0 || peer.sin_port == 0)
            return NETPLAY_BIND_PEER_BAD;
    }
    return NETPLAY_BIND_OK;
}

/* A netplay start failed: print what failed and return the sentence for the
 * player. The old line named the build first ("built without
 * recomp-net, or bind/peer invalid") for every failure; a player whose system
 * held the port read that the build had no netplay. For a LAN start the
 * library's steps are done again here and the system's answer is reported. */
static const char* netplay_start_failure(int nrc, const PsxNetplayConfig& cfg) {

    const int netplay_built = 0;

    static char why[NETPLAY_START_FAILURE_CAP];
    char sys_text[160] = "";
    char tried[32] = "";
    int sys_error = 0;
    const int bind_probe = (netplay_built && nrc == -3)
        ? netplay_bind_probe(cfg.bind_hostport, cfg.peer_hostport, tried, sizeof(tried),
                             &sys_error, sys_text, sizeof(sys_text))
        : NETPLAY_BIND_NOT_TRIED;
    /* The sentence names the address that was bound: a name is shown as the
     * address it stands for. */
    netplay_start_failure_text(nrc, netplay_built,
                               tried[0] ? tried : cfg.bind_hostport,
                               cfg.peer_hostport, bind_probe, sys_error, sys_text,
                               why, sizeof(why));
    std::fprintf(stderr,
        "psxrecomp: netplay start failed (%d) — %s%s%s%s (slot=%d bind=%s peer=%s)\n",
        nrc, why, sys_text[0] ? " [system: " : "", sys_text,
        sys_text[0] ? "]" : "", cfg.local_slot, cfg.bind_hostport,
        cfg.peer_hostport);
    return why;
}

static void (*s_mod_closing)(void) = nullptr;   /* sfex2p-port */
extern "C" int sfex_restart_in_place(void);
extern "C" void psx_mod_set_closing_callback(void (*callback)(void)) { s_mod_closing = callback; }

static void shutdown_runtime(void) {
    input_replay_shutdown();

    psx_capture_finish();
    if (s_replay_terminal_boundary)
        replay_session_checkpoint_at_boundary();
    replay_frontend_shutdown();   /* puts the player's settings and cards back */
    if (s_mod_closing) s_mod_closing();   /* sfex2p-port */
    psx_local_mouse_clear();
    /* (sljit removed 2026-07-15: overlay_compile_worker_stop joined the
     * off-thread JIT worker here; the worker no longer exists.) */
    psx_netplay_shutdown();
    psx_rewind_shutdown();
    memcard_flush_all();
    /* Stop and join the active external compiler before capture/debug teardown.
     * Otherwise closing the window can leave cmd/python/gcc running against
     * cache and capture files while the main thread performs synchronous
     * shutdown work, making the window appear frozen until that tree exits. */
    autocompile_shutdown();
    (void)code_provider_session_end_interpreted();
    overlay_autocapture_shutdown();
    overlay_capture_wait_pending();
    overlay_capture_write_json();
    if (sdl_audio_device) {
        audio_clear_tracked(sdl_audio_device);
        audio_close_tracked(sdl_audio_device);   /* stops the pull callback */
        sdl_audio_device = 0;
    }
    if (s_drc_ready) { rab_free(&s_drc); s_drc_ready = false; }
    close_controller();
    debug_server_shutdown();
    if (g_vk_active) {
        vk_renderer_shutdown();
        g_vk_active = false;
    }
}

/* Tear down the game window/GL/audio after a lobby soft-return. Leaves SDL
 * subsystems and the lobby WebSocket intact for the next launcher session. */
static void teardown_game_session_keep_lobby(void) {

    autocompile_shutdown();
    (void)code_provider_session_end_interpreted();
    netplay_host_present_restore();
    if (s_mod_closing) s_mod_closing();   /* sfex2p-port */
    psx_netplay_shutdown();
    psx_rewind_shutdown();
    memcard_flush_all();
    if (sdl_audio_device) {
        audio_clear_tracked(sdl_audio_device);
        audio_close_tracked(sdl_audio_device);
        sdl_audio_device = 0;
    }
    if (s_drc_ready) { rab_free(&s_drc); s_drc_ready = false; }
    close_controller();
    if (g_vk_active) {
        vk_renderer_shutdown();
        g_vk_active = false;
    }
    if (g_gl_active) {
        /* The in-game menu's GL objects belong to this context: stop the
         * render thread (the context comes back here), let the provider free
         * them, then shut the renderer down. The next session attaches again. */
        gl_renderer_render_thread_stop();
        recomp_overlay_detach();
        gl_renderer_shutdown();
        g_gl_active = false;
    }
    if (sdl_texture) { SDL_DestroyTexture(sdl_texture); sdl_texture = nullptr; }
    sdl_texture_width = sdl_texture_height = 0;
    if (sdl_renderer) { SDL_DestroyRenderer(sdl_renderer); sdl_renderer = nullptr; }
    if (sdl_window) { SDL_DestroyWindow(sdl_window); sdl_window = nullptr; }
    if (s_headless_gl_window) { SDL_DestroyWindow(s_headless_gl_window); s_headless_gl_window = nullptr; }
    if (sdl_pixel_buf) { std::free(sdl_pixel_buf); sdl_pixel_buf = nullptr; }
    sdl_pixel_buf_capacity = 0;
    /* Rematch must re-run force_sw (and prefer CPU-auth GL present again). */
    s_netplay_sw_gpu_locked = 0;
    s_netplay_gl_present = 0;
    s_netplay_sim_native_scale = 0;
    gl_renderer_set_cpu_auth_dual(0);
    sw_set_faithful_authority(0);
    if (!g_ovl_launch_to_start) {
        psx_lobby_set_ready(0);
        psx_lobby_clear_launch_pending();

    }
    psx_clear_return_to_lobby();
}

/* Linear gain ramp g0 -> g1 across a block of interleaved stereo frames. */
static void sdl_audio_gain_ramp(int16_t* buf, int frames, float g0, float g1) {
    if (frames <= 0) return;
    const float step = (g1 - g0) / (float)frames;
    float g = g0;
    for (int f = 0; f < frames; f++, g += step) {
        buf[f * 2 + 0] = (int16_t)((float)buf[f * 2 + 0] * g);
        buf[f * 2 + 1] = (int16_t)((float)buf[f * 2 + 1] * g);
    }
}

/* Fade-in state: samples of rising ramp still to apply after an unmute.
 * Consumed by sdl_audio_pump across however many pump calls it spans.
 * MUST fit sdl_audio_buf (2048 frames): the fade-out tail renders this many
 * frames in one spu_render call. 1764 frames = 40 ms.
 * sdl_audio_fadein_left is declared with present_session_reset. */
static const int sdl_audio_fade_samples = 44100 * 40 / 1000;  /* 40 ms */

static void sdl_audio_pump(bool discard_output = false) {
    /* Guest-cycle SPU advance must not depend on host audio device/backpressure.
     * Win↔Linux rollback forked on aux/spu when one peer skipped spu_render
     * (queue full / !drc / no device) while the other kept advancing. */
    const uint32_t bytes_per_frame = sizeof(int16_t) * 2u;
    const bool legacy = audio_legacy_mode();
    static int had_audio = 0;
    uint32_t queued = 0;   /* RENDER event b: bytes (legacy) / fill ms (bridge) */
    int host_queue_ok = 0;

    if (discard_output) {
        /* Host-only sink: skip all queue/bridge interaction, but continue to
         * the guest-cycle sample budget and spu_render below. */
    } else if (sdl_audio_device && legacy) {
        /* Historical push model + baseline measurement: a drained (==0) queue
         * means the device was silence-filling since the last pump = a gap.
         * Only meaningful after the first audio has been queued. */
        const uint32_t max_queue_bytes = 44100u * bytes_per_frame / 5u;
        queued = psx_sdl_audio_queued_size(sdl_audio_device);
        if (queued == 0 && had_audio) {
            g_legacy_underruns++;
            audio_trace_event(AUDIO_EV_UNDERRUN, 0, 0);
        }
        if (queued > max_queue_bytes) {
            audio_trace_event(AUDIO_EV_PUMP_SKIP, queued, 0);
            /* Still advance SPU below; only skip host enqueue. */
        } else {
            host_queue_ok = 1;
        }
    } else if (sdl_audio_device && !legacy && s_drc_ready) {
        /* Surface bridge underruns (counted on the SDL audio thread) into the
         * event ring from this thread — the event ring is single-writer.
         * Across a turbo mute the ring intentionally runs dry (the pump stops
         * while the callback keeps pulling); those dry pulls are the mute,
         * not gaps — resync past them instead of reporting them. */
        rab_stats st;
        rab_get_stats(&s_drc, &st);
        static uint64_t prev_underruns = 0;
        extern int g_audio_unmute_resync;
        if (g_audio_unmute_resync) {
            prev_underruns = st.underrun_events;
            g_audio_unmute_resync = 0;
        } else if (st.underrun_events > prev_underruns) {
            audio_trace_event(AUDIO_EV_UNDERRUN,
                              (uint32_t)(st.underrun_events - prev_underruns), 1);
            prev_underruns = st.underrun_events;
        }
        queued = (uint32_t)st.last_fill_ms;
        host_queue_ok = 1;
    }

    /* The SPU is clocked by the GUEST (spu.c spu_catch_up: 768 cycles per
     * 44.1 kHz sample), and every SPU access already advanced it to the
     * instruction that made it. The pump only brings it to "now" and drains
     * the samples it produced; nothing here changes SPU state, so host
     * backpressure, a missing device or a dropped burst cannot fork peers. */
    spu_catch_up();
    if (g_audio_cycle_resync) {
        /* Savestate/rewind load: queued output belongs to the old timeline. */
        spu_output_flush();
        g_audio_cycle_resync = 0;
        if (legacy && sdl_audio_device)
            audio_clear_tracked(sdl_audio_device);
        else
            g_audio_unmute_resync = 1; /* skip mute-drain underrun reports */
        return;
    }
    int frames = (int)spu_output_available();
    if (frames <= 0) return;
    const int buf_frames = (int)(sizeof(sdl_audio_buf) / (2 * sizeof(int16_t)));
    if (frames > buf_frames) {
        /* A burst beyond one buffer (after an unmute or a long stall) hands the
         * newest buffer to the host and drops the older output, never the
         * SPU time it represents. */
        if (discard_output) g_turbo_audio_sink_frames += (uint64_t)(frames - buf_frames);
        spu_output_drop((uint32_t)(frames - buf_frames));
        frames = buf_frames;
    }

    audio_trace_event(AUDIO_EV_RENDER, (uint32_t)frames, queued);

    const int host_frames = (int)spu_output_pop(sdl_audio_buf, (uint32_t)frames);
    psx_capture_audio(sdl_audio_buf, (uint32_t)host_frames);
    if (discard_output) {
        g_turbo_audio_sink_frames += (uint64_t)host_frames;
        audio_trace_event(AUDIO_EV_SINK_DROP, (uint32_t)host_frames, 0);
    }
    if (discard_output)
        return;
    if (!host_queue_ok || !sdl_audio_device)
        return;

    frames = host_frames;
    if (sdl_audio_fadein_left > 0) {
        const float g0 = 1.0f - (float)sdl_audio_fadein_left
                                / (float)sdl_audio_fade_samples;
        int ramp = sdl_audio_fadein_left < frames ? sdl_audio_fadein_left : frames;
        const float g1 = 1.0f - (float)(sdl_audio_fadein_left - ramp)
                                / (float)sdl_audio_fade_samples;
        sdl_audio_gain_ramp(sdl_audio_buf, ramp, g0, g1);
        sdl_audio_fadein_left -= ramp;
    }
    /* Host master volume (launcher / numpad +/-). Applied after fade so mute
     * edges stay continuous and volume steps take effect immediately. */
    {
        const int vol = host_volume_get();
        if (vol < 100) {
            const float g = (float)vol / 100.0f;
            sdl_audio_gain_ramp(sdl_audio_buf, frames, g, g);
        }
    }
    if (legacy) {
        /* T3 tap: the exact post-fade bytes handed to the host audio queue. */
        audio_trace_pcm(AUDIO_TAP_HOST, sdl_audio_buf, frames);
        psx_sdl_audio_queue(sdl_audio_device, sdl_audio_buf, (uint32_t)frames * bytes_per_frame);
        had_audio = 1;
    } else {
        /* Hand to the bridge (band-limited resample + DRC) instead of
         * SDL_QueueAudio. Lock guards the SPSC ring against the pull callback.
         * The T3 tap moves to sdl_drc_callback: what the device actually
         * receives is the bridge's device-rate output, not this buffer. */
        psx_sdl_audio_lock(sdl_audio_device);
        rab_push(&s_drc, sdl_audio_buf, frames);
        psx_sdl_audio_unlock(sdl_audio_device);
    }
}

/* Audio gating across turbo-loads transitions.
 *
 * The mute model stays: during turbo the guest runs at host speed, so
 * rendered SPU audio is time-compressed garble — we stop pumping, the queue
 * drains, voice positions freeze, and music resumes in place afterward.
 * What changes is the EDGES:
 *   - entering turbo: render one short tail of the current voice state,
 *     ramp it to silence, and queue it — the drain ends in a fade instead
 *     of a hard cut;
 *   - leaving turbo: hold the mute for a short hangover first (loads often
 *     re-trigger within a few frames; without the debounce the mute would
 *     flicker audibly), then resume pumping with a rising ramp applied
 *     across the first ~50 ms of samples (sdl_audio_pump above). */
/* Bridge/legacy output health, surfaced through the audio_stats TCP command
 * (debug_server.c) — no stderr probe; rule 3. */
extern "C" int psx_audio_out_stats(double *fill_ms, double *target_ms,
                                   uint64_t *underruns,
                                   uint64_t *overflow_drops, double *correction,
                                   int *legacy, int *host_rate)
{
    *legacy = audio_legacy_mode() ? 1 : 0;
    *host_rate = g_audio_host_rate;
    if (*legacy || !s_drc_ready) {
        *fill_ms = sdl_audio_device
                   ? (double)psx_sdl_audio_queued_size(sdl_audio_device)
                     / (44100.0 * 4.0) * 1000.0
                   : 0.0;
        *target_ms = 0.0; /* push queue — no DRC fill target */
        *underruns = g_legacy_underruns;
        *overflow_drops = 0;
        *correction = 0.0;
        return sdl_audio_device != 0;
    }
    rab_stats st;
    rab_get_stats(&s_drc, &st);
    *fill_ms = st.last_fill_ms;
    *target_ms = s_drc.cfg.target_ms;
    *underruns = st.underrun_events;
    *overflow_drops = st.overflow_drops;
    *correction = st.last_correction;
    return 1;
}

/* Lightweight production-safe cadence probe. Unlike the TCP debug build this
 * adds no per-block or per-instruction recording. All counter/timer work below
 * is opt-in via PSX_RUNTIME_PERF_DIAG; the normal Release path pays only the
 * existing once-per-vblank disabled checks. */
struct RuntimePerfSnapshot {
    uint64_t counter = 0;
    uint64_t frame = 0;
    uint64_t guest_work_ticks = 0;
    uint64_t pacer_ticks = 0;
    uint64_t canonical_ticks = 0;
    uint64_t autocapture_ticks = 0;
    uint64_t provider_poll_ticks = 0;
    uint64_t dirty_insns = 0;
    uint64_t dirty_dispatches = 0;
    uint32_t overlay_loads = 0;
    uint32_t overlay_invalidations = 0;
    uint32_t overlay_unregistered = 0;
    uint64_t overlay_native = 0;
    uint64_t overlay_interp = 0;
    uint64_t overlay_stale = 0;
    uint32_t overlay_revalidations = 0;
    uint32_t overlay_hot_native_pc = 0;
    uint64_t overlay_hot_native_calls = 0;
    uint64_t overlay_shadow_calls = 0;
    uint64_t overlay_shadow_divergences = 0;
    uint32_t overlay_first_divergence_pc = 0;
    uint32_t capture_triggers = 0;
    uint64_t capture_last_dispatch_delta = 0;
    int capture_overlays = 0;
};

struct RuntimePerfState {
    bool initialized = false;
    bool enabled = false;
    uint32_t interval_ms = 5000;
    uint64_t frequency = 0;
    uint64_t last_frame_exit_counter = 0;
    uint64_t guest_work_ticks = 0;
    uint64_t pacer_ticks = 0;
    uint64_t canonical_ticks = 0;
    uint64_t autocapture_ticks = 0;
    uint64_t provider_poll_ticks = 0;
    bool bench_configured = false;
    bool bench_started = false;
    bool bench_reported = false;
    uint64_t bench_start_frame = 0;
    uint64_t bench_end_frame = 0;
    RuntimePerfSnapshot bench_start;
};

static RuntimePerfState g_runtime_perf;

static bool runtime_perf_parse_window(const char *text, uint64_t *start,
                                      uint64_t *end) {
    if (!text || !text[0]) return false;
    char *middle = nullptr;
    unsigned long long first = std::strtoull(text, &middle, 10);
    if (middle == text || *middle != ':') return false;
    char *tail = nullptr;
    unsigned long long last = std::strtoull(middle + 1, &tail, 10);
    if (tail == middle + 1 || *tail != '\0' || first == 0 || last <= first)
        return false;
    *start = (uint64_t)first;
    *end = (uint64_t)last;
    return true;
}

/* ---- PSX_LIVE_FILE live commands (live_commands.h); OFF unless the env var is set ---- */
extern "C" int gpu_vk_semi_batch_live_set(int on, char *msg, size_t cap);

static int live_set_semi_batch(const char *value, char *msg, size_t cap) {
    int on = psx_live_parse_bool(value);
    if (on < 0) return -1;
    return gpu_vk_semi_batch_live_set(on, msg, cap);
}

/* PSX_X_AUDIO_FAST_RESUME (experimental, OFF by default): after an audio
 * underrun the bridge normally stays silent until its ring is back at the full
 * target (180 ms), so a short producer stall costs >= ~200 ms of silence. ON =
 * resume (with the bridge's usual 3 ms fade-in) once a small reserve exists and
 * refill toward target while playing. Value: 0/off, 1/on (= 30 ms), or a
 * reserve in ms (10..1000; >= target means no effect). Live-switchable (only
 * changes the re-prime threshold the audio callback reads under the lock). */
static const double kAudioFastResumeDefaultMs = 30.0;

static int audio_fast_resume_parse(const char *value, double *ms) {
    if (!value || !*value) { *ms = 0.0; return 0; }
    const int b = psx_live_parse_bool(value);
    if (b == 0) { *ms = 0.0; return 0; }
    if (b == 1) { *ms = kAudioFastResumeDefaultMs; return 0; }
    char *end = nullptr;
    const double v = std::strtod(value, &end);
    if (end == value || *end || v < 10.0 || v > 1000.0) return -1;
    *ms = v;
    return 0;
}

static void audio_fast_resume_describe(double ms, double target, char *msg, size_t cap) {
    if (ms > 0.0 && ms < target)
        std::snprintf(msg, cap, "ON (after an underrun resume at %.0f ms fill; normal re-prime %.0f ms)", ms, target);
    else if (ms > 0.0)
        std::snprintf(msg, cap, "ON but inactive (%.0f ms >= target %.0f ms)", ms, target);
    else
        std::snprintf(msg, cap, "OFF (after an underrun re-prime at target %.0f ms)", target);
}

static int live_set_audio_fast_resume(const char *value, char *msg, size_t cap) {
    double ms = 0.0;
    if (audio_fast_resume_parse(value, &ms) != 0) return -1;
    if (!sdl_audio_device || !s_drc_ready) {
        std::snprintf(msg, cap, "ignored (no audio bridge)");
        return 0;
    }
    psx_sdl_audio_lock(sdl_audio_device);
    const double was = s_drc.cfg.fast_resume_ms;
    s_drc.cfg.fast_resume_ms = ms;
    const double target = s_drc.cfg.target_ms;
    psx_sdl_audio_unlock(sdl_audio_device);
    char now_s[160];
    audio_fast_resume_describe(ms, target, now_s, sizeof now_s);
    std::snprintf(msg, cap, "%s (was %.0f ms)", now_s, was);
    return 0;
}

extern "C" int gpu_vk_texmix_live_set(int on, char *msg, size_t cap);

static int live_set_present_thread(const char *value, char *msg, size_t cap) {
    int on = psx_live_parse_bool(value);
    if (on < 0) return -1;
    return vk_renderer_present_thread_live_set(on, msg, cap);
}

static int live_set_texmix_batch(const char *value, char *msg, size_t cap) {
    int on = psx_live_parse_bool(value);
    if (on < 0) return -1;
    return gpu_vk_texmix_live_set(on, msg, cap);
}

extern "C" int gpu_vk_onepass_live_set(int on, char *msg, size_t cap);

static int live_set_onepass_blend(const char *value, char *msg, size_t cap) {
    int on = psx_live_parse_bool(value);
    if (on < 0) return -1;
    return gpu_vk_onepass_live_set(on, msg, cap);
}

static void live_request_quit() {
    /* Same path as closing the window: drain_host_events() sees SDL_QUIT and
     * runs shutdown_runtime() before exit. */
    SDL_Event ev;
    std::memset(&ev, 0, sizeof ev);
    ev.type = SDL_QUIT;
    SDL_PushEvent(&ev);
}

static int live_set_unlocked(const char *value, char *msg, size_t cap);
static void unlocked_read_env();
static int live_ut_dump(const char *value, char *msg, size_t cap) {
    if (!value || !value[0]) return -1;
    char *end = nullptr;
    const long n = std::strtol(value, &end, 10);
    if (!end || *end || n < 0) return -1;
    return vk_renderer_ut_dump_request((int)n, msg, cap);
}
static void live_commands_tick() {
    static bool registered = false;
    if (!registered) {
        registered = true;
        psx_live_register("PSX_VK_SEMI_BATCH", live_set_semi_batch);
        psx_live_register("PSX_X_AUDIO_FAST_RESUME", live_set_audio_fast_resume);
        psx_live_register("PSX_X_VK_UNLOCKED", live_set_unlocked);
        unlocked_read_env();
        psx_live_register("PSX_X_VK_TEXMIX_BATCH", live_set_texmix_batch);
        psx_live_register("PSX_X_VK_ONEPASS_BLEND", live_set_onepass_blend);
        psx_live_register("PSX_X_VK_PRESENT_THREAD", live_set_present_thread);
        psx_live_register("PSX_X_VK_UT_DUMP", live_ut_dump);   /* diag */
        psx_live_set_quit_handler(live_request_quit);
    }
    psx_live_poll((uint64_t)SDL_GetTicks());
}

static void runtime_perf_init() {
    if (g_runtime_perf.initialized) return;
    g_runtime_perf.initialized = true;
    const char *enabled = std::getenv("PSX_RUNTIME_PERF_DIAG");
    g_runtime_perf.enabled = enabled && enabled[0] && enabled[0] != '0';
    if (!g_runtime_perf.enabled) return;

    g_runtime_perf.frequency = SDL_GetPerformanceFrequency();
    if (!g_runtime_perf.frequency) g_runtime_perf.frequency = 1;
    if (const char *interval = std::getenv("PSX_RUNTIME_PERF_DIAG_MS")) {
        char *tail = nullptr;
        long requested = std::strtol(interval, &tail, 10);
        if (tail != interval && *tail == '\0') {
            if (requested < 250) requested = 250;
            if (requested > 600000) requested = 600000;
            g_runtime_perf.interval_ms = (uint32_t)requested;
        } else {
            std::fprintf(stderr,
                "psxrecomp: ignoring invalid PSX_RUNTIME_PERF_DIAG_MS='%s'\n",
                interval);
        }
    }
    if (const char *window = std::getenv("PSX_BENCH_WINDOW")) {
        if (runtime_perf_parse_window(window,
                                      &g_runtime_perf.bench_start_frame,
                                      &g_runtime_perf.bench_end_frame)) {
            g_runtime_perf.bench_configured = true;
        } else {
            std::fprintf(stderr,
                "psxrecomp: ignoring invalid PSX_BENCH_WINDOW='%s' "
                "(expected start:end, start >= 1, end > start)\n", window);
        }
    }
    std::fprintf(stdout, "psxrecomp: runtime perf diagnostics enabled: interval=%u ms",
                 g_runtime_perf.interval_ms);
    if (g_runtime_perf.bench_configured)
        std::fprintf(stdout, ", bench=%llu:%llu",
                     (unsigned long long)g_runtime_perf.bench_start_frame,
                     (unsigned long long)g_runtime_perf.bench_end_frame);
    std::fprintf(stdout, "\n");
    std::fflush(stdout);
}

static RuntimePerfSnapshot runtime_perf_snapshot(uint64_t now) {
    RuntimePerfSnapshot s;
    s.counter = now;
    s.frame = s_frame_count;
    s.guest_work_ticks = g_runtime_perf.guest_work_ticks;
    s.pacer_ticks = g_runtime_perf.pacer_ticks;
    s.canonical_ticks = g_runtime_perf.canonical_ticks;
    s.autocapture_ticks = g_runtime_perf.autocapture_ticks;
    s.provider_poll_ticks = g_runtime_perf.provider_poll_ticks;
    s.dirty_insns = g_dirty_ram_insns_run;
    s.dirty_dispatches = g_dirty_window_dispatches;
    overlay_loader_get_counters(&s.overlay_loads, &s.overlay_invalidations,
                                &s.overlay_unregistered, &s.overlay_native,
                                &s.overlay_interp, &s.overlay_stale,
                                nullptr, nullptr, nullptr, nullptr,
                                &s.overlay_revalidations);
    overlay_loader_take_hot_native(&s.overlay_hot_native_pc,
                                   &s.overlay_hot_native_calls);
    overlay_loader_get_shadow_summary(&s.overlay_shadow_calls,
                                      &s.overlay_shadow_divergences,
                                      &s.overlay_first_divergence_pc);
    int capture_enabled = 0;
    overlay_autocapture_get_status(&capture_enabled, &s.capture_triggers,
                                   &s.capture_last_dispatch_delta);
    s.capture_overlays = overlay_capture_count();
    return s;
}

static double runtime_perf_ticks_ms(uint64_t ticks) {
    return (double)ticks * 1000.0 / (double)g_runtime_perf.frequency;
}

static void runtime_perf_bench_tick(uint64_t now) {
    if (!g_runtime_perf.bench_configured || g_runtime_perf.bench_reported) return;
    if (!g_runtime_perf.bench_started) {
        if (s_frame_count == g_runtime_perf.bench_start_frame) {
            g_runtime_perf.bench_start = runtime_perf_snapshot(now);
            g_runtime_perf.bench_started = true;
        }
        return;
    }
    if (s_frame_count != g_runtime_perf.bench_end_frame) return;

    RuntimePerfSnapshot end = runtime_perf_snapshot(now);
    const RuntimePerfSnapshot &start = g_runtime_perf.bench_start;
    const double bench_work =
        runtime_perf_ticks_ms(end.guest_work_ticks - start.guest_work_ticks);
    const double bench_pacer =
        runtime_perf_ticks_ms(end.pacer_ticks - start.pacer_ticks);
    const double bench_canonical =
        runtime_perf_ticks_ms(end.canonical_ticks - start.canonical_ticks);
    /* guest_work is the guest-quantum interval; pacer/canonical are outside it. */
    const double bench_sim = bench_work;
    std::fprintf(stdout,
        "[BENCH] window=%llu:%llu frames=%llu wall_ms=%.3f "
        "guest_work_ms=%.3f pacer_ms=%.3f canonical_ms=%.3f sim_ms=%.3f "
        "autocapture_main_ms=%.3f provider_poll_ms=%.3f "
        "dirty_insns=+%llu dirty_dispatches=+%llu "
        "overlay_native=+%llu overlay_interp=+%llu overlay_loads=+%u "
        "overlay_invalidations=+%u overlay_unregistered=+%u "
        "overlay_stale=+%llu overlay_revalidations=+%u "
        "capture_triggers=+%u capture_overlays=+%d "
        "capture_last_dispatch_delta=%llu\n",
        (unsigned long long)start.frame, (unsigned long long)end.frame,
        (unsigned long long)(end.frame - start.frame),
        runtime_perf_ticks_ms(end.counter - start.counter),
        bench_work, bench_pacer, bench_canonical, bench_sim,
        runtime_perf_ticks_ms(end.autocapture_ticks - start.autocapture_ticks),
        runtime_perf_ticks_ms(end.provider_poll_ticks - start.provider_poll_ticks),
        (unsigned long long)(end.dirty_insns - start.dirty_insns),
        (unsigned long long)(end.dirty_dispatches - start.dirty_dispatches),
        (unsigned long long)(end.overlay_native - start.overlay_native),
        (unsigned long long)(end.overlay_interp - start.overlay_interp),
        end.overlay_loads - start.overlay_loads,
        end.overlay_invalidations - start.overlay_invalidations,
        end.overlay_unregistered - start.overlay_unregistered,
        (unsigned long long)(end.overlay_stale - start.overlay_stale),
        end.overlay_revalidations - start.overlay_revalidations,
        end.capture_triggers - start.capture_triggers,
        end.capture_overlays - start.capture_overlays,
        (unsigned long long)end.capture_last_dispatch_delta);
    std::fflush(stdout);
    g_runtime_perf.bench_reported = true;
    /* Build-stage profiling may select this existing finite guest-frame work
     * instead of imposing a wall-clock boot cutoff. Use the normal runtime
     * shutdown path: compiler workers and the sampler drain before CRT/gcov. */
    const char *exit_after = std::getenv("PSX_BENCH_EXIT");
    if (exit_after && std::strcmp(exit_after, "1") == 0) {
        std::fprintf(stdout, "[BENCH] self_exit=normal frame=%llu\n",
                     (unsigned long long)end.frame);
        std::fflush(stdout);
        psx_crash_trace_set_exit_origin("finite_guest_frame_complete");
        shutdown_runtime();
        std::exit(0);
    }
}

/* ---- Test-build [frameslow] diagnostics (log only) -------------------------
 * Tracks how far the host has fallen behind real time ("behind" = sum of
 * (frame interval - frame period), floored at 0: while the pacer can wait,
 * frames stay on period and it stays ~0). Once behind > 50 ms, prints at most
 * one line per second breaking the frames since the previous line into:
 * interval, guest work (everything except present span + pacer wait), the
 * Geometry Interpolation part of guest work (snapshot + preparation, reported
 * by the plugin), Vulkan queue waits, present span, pacer wait, texture
 * flushes. An "end" line closes the episode. Nothing here changes timing. */
extern "C" {
extern uint64_t g_diag_vk_wait_us_total;
extern uint64_t g_diag_vk_tex_flushes_total;
static std::atomic<uint64_t> g_diag_interp_ns_total{0};
}

static void frameslow_tick(double t, double c, double p, uint64_t now_ticks) {
    struct Rec { float t, work, interp, vkw, canon, pacer; uint32_t tex; };
    static std::vector<Rec> recs;
    static uint64_t prev_interp = 0, prev_wait = 0, prev_tex = 0;
    static double behind = 0.0, ep_max = 0.0, ep_start_s = 0.0;
    static bool in_episode = false;
    static uint64_t last_print = 0;
    const uint64_t interp_ns = g_diag_interp_ns_total.load(), wait_us = g_diag_vk_wait_us_total,
                   tex = g_diag_vk_tex_flushes_total;
    Rec r;
    r.t = (float)t; r.canon = (float)c; r.pacer = (float)p; r.work = (float)(t - c - p);
    r.interp = (float)((interp_ns - prev_interp) / 1.0e6);
    r.vkw = (float)((wait_us - prev_wait) / 1000.0);
    r.tex = (uint32_t)(tex - prev_tex);
    prev_interp = interp_ns; prev_wait = wait_us; prev_tex = tex;

    const double period = g_frame_period_ms > 0.0 ? g_frame_period_ms : PSX_FRAME_PERIOD_MS;
    behind += t - period;
    /* The pacer only waits when it is on schedule (after catching up, or after
     * it forgave a long stall): then the host is not behind. Without this the
     * sum stayed at the forgiven amount for the rest of the session (user log
     * 20261207_070442: one "SLOW behind=860ms" line per second for 16 min). */
    if (p > 0.5) behind = 0.0;
    if (behind < 0.0) behind = 0.0;
    if (behind > 1000.0) behind = 1000.0;   /* the pacer forgives beyond ~200 ms anyway */
    recs.push_back(r);
    if (recs.size() > 240) recs.erase(recs.begin(), recs.begin() + 120);

    const double now_s = SDL_GetTicks() / 1000.0;
    const double freq_ms = (double)g_runtime_perf.frequency / 1000.0;
    if (!in_episode && behind > 50.0) {
        in_episode = true; ep_max = behind; ep_start_s = now_s; last_print = 0;
    }
    if (!in_episode) { if (recs.size() > 120) recs.erase(recs.begin(), recs.end() - 120); return; }
    if (behind > ep_max) ep_max = behind;
    const bool ending = behind < 5.0;
    if (!ending && last_print && (now_ticks - last_print) / freq_ms < 1000.0) return;

    /* summarize the frames since the previous line (up to the last 120) */
    const size_t n = recs.size() > 120 ? 120 : recs.size();
    double s_t = 0, s_w = 0, s_i = 0, s_v = 0, s_c = 0, s_p = 0, m_t = 0, m_w = 0, m_i = 0, m_v = 0;
    uint64_t s_x = 0; uint32_t m_x = 0; size_t over = 0;
    for (size_t k = recs.size() - n; k < recs.size(); ++k) {
        const Rec &q = recs[k];
        s_t += q.t; s_w += q.work; s_i += q.interp; s_v += q.vkw; s_c += q.canon; s_p += q.pacer; s_x += q.tex;
        if (q.t > m_t) m_t = q.t;
        if (q.work > m_w) m_w = q.work;
        if (q.interp > m_i) m_i = q.interp;
        if (q.vkw > m_v) m_v = q.vkw;
        if (q.tex > m_x) m_x = q.tex;
        over += q.t > period + 0.5;
    }
    const double dn = (double)(n ? n : 1);
    std::fprintf(stderr,
        "[frameslow] t=%.3fs %s behind=%.1fms (episode max %.1f, since t=%.1fs) | %zu frames: interval avg %.2f max %.1f "
        "(over period %zu) | guest_work avg %.2f max %.1f [of which interp avg %.2f max %.1f -> emu+other %.2f] "
        "| vk_wait avg %.2f max %.1f | present_span avg %.2f | pacer_wait avg %.2f | tex_flushes avg %.0f max %u\n",
        now_s, ending ? "END" : "SLOW", behind, ep_max, ep_start_s, n, s_t / dn, m_t, over,
        s_w / dn, m_w, s_i / dn, m_i, (s_w - s_i) / dn, s_v / dn, m_v, s_c / dn, s_p / dn, (double)s_x / dn, m_x);
    std::fflush(stderr);
    recs.clear();
    last_print = now_ticks;
    if (ending) in_episode = false;
}

/* Test-build per-frame split (PSX_RUNTIME_PERF_DIAG=1): the 5 s averages hide
 * alternating long/short frames, so keep per-frame guest work, present span
 * and pacer wait and print p50/p90/max per window on stderr ([frametime]). */
static void frametime_window_tick(uint64_t now) {
    static uint64_t prev_begin = 0, prev_canon = 0, prev_pacer = 0, win_start = 0;
    static std::vector<float> work, canon, pacer, total;
    const double f = (double)g_runtime_perf.frequency / 1000.0;
    if (prev_begin) {
        const double t = (now - prev_begin) / f;
        const double c = (g_runtime_perf.canonical_ticks - prev_canon) / f;
        const double p = (g_runtime_perf.pacer_ticks - prev_pacer) / f;
        total.push_back((float)t); canon.push_back((float)c); pacer.push_back((float)p);
        work.push_back((float)(t - c - p));
        frameslow_tick(t, c, p, now);   /* [frameslow] diagnostics, log only */
    }
    prev_begin = now; prev_canon = g_runtime_perf.canonical_ticks; prev_pacer = g_runtime_perf.pacer_ticks;
    if (!win_start) win_start = now;
    if ((now - win_start) / f < 5000.0 || total.empty()) return;
    auto stat = [](std::vector<float> &v, double out[3]) {
        std::sort(v.begin(), v.end());
        out[0] = v[v.size() / 2]; out[1] = v[v.size() * 9 / 10]; out[2] = v.back();
    };
    size_t over20 = 0, over25 = 0, over34 = 0;
    for (float t : total) { over20 += t > 20.f; over25 += t > 25.f; over34 += t > 34.f; }
    double a[3], b[3], c[3], d[3];
    const size_t n = total.size();
    stat(total, a); stat(work, b); stat(canon, c); stat(pacer, d);
    std::fprintf(stderr, "[frametime] t=%.1fs frames=%zu interval p50/p90/max=%.1f/%.1f/%.1f >20ms=%zu >25ms=%zu >34ms=%zu | "
        "guest_work %.1f/%.1f/%.1f | present_span %.1f/%.1f/%.1f | pacer_wait %.1f/%.1f/%.1f\n",
        SDL_GetTicks() / 1000.0, n, a[0], a[1], a[2], over20, over25, over34,
        b[0], b[1], b[2], c[0], c[1], c[2], d[0], d[1], d[2]);
    std::fflush(stderr);
    total.clear(); work.clear(); canon.clear(); pacer.clear(); win_start = now;
}

/* ---- PSX_X_VK_UNLOCKED: unlocked presentation rate on Vulkan ---------------
 * OFF by default. Env PSX_X_VK_UNLOCKED=1 (or live key PSX_X_VK_UNLOCKED=0|1);
 * PSX_X_VK_UNLOCKED_DIV=N forces the divisor (1 = every refresh) instead of the
 * automatic choice (pace_pick_divisor). Logged ON/OFF at boot and on change.
 *
 * Geometry interpolation presents one in-between frame per 30 Hz game frame
 * at the repeated guest vblank (60 FPS). On OpenGL extra samples come from the
 * render thread (PSX_GEOMETRY_DISPLAY_RATE); on Vulkan the display-rate
 * callback was never driven. Here the emulation thread's pacer wait (time left
 * before the next guest vblank present) presents extra samples at evenly
 * spaced slots: k = (refreshes per guest frame) / divisor presents per guest
 * frame, sample alpha = position of the slot in the 2-vblank interpolation
 * window (0..0.5 before the midpoint vblank, 0.5..1 after it). Slots that the
 * emulation thread cannot reach (guest work still running) are skipped; the
 * divisor follows the measured busy time so the rate settles on a steady
 * 240/120/60 instead of mixing. */
extern "C" uint64_t psx_presentation_vk_prepare(double alpha);
extern "C" int psx_presentation_vk_available(void);

static struct {
    int env_read, on, forced_div, div;
    double cost[64]; int cost_n, cost_head;
    double est_render_ms, est_present_ms;
    uint64_t extras, missed, refused, rerender, periods, active_periods;
    uint64_t win_start_ms;
    int div_changes;
    uint64_t last_own;
} s_ul = { 0, 0, 0, 0, {0}, 0, 0, 3.0, 0.5, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

/* PSX_X_VK_UNLOCKED_HOLD=1: divisor via pace_hold_step (frame_pacing.h); the
 * cost of EVERY guest period is recorded, also those whose guest work overran
 * the deadline (the original path returned before recording them, so the p90
 * saw only light periods and picked 120 Hz that the heavy period cannot hold).
 * PSX_X_VK_UNLOCKED_FENCE=1: before each unlocked sample render wait (bounded)
 * for the previous geometry render's fence; vk_geometry_render refuses while it
 * is pending ("GPU render"), which made every alpha-0.5 re-render after a
 * first-half extra fail and the midpoint vblank show the extra again. If the
 * re-render still fails, the midpoint is NOT aliased to the extra (the vblank
 * falls back to its native frame instead of showing a wrong-time sample).
 * Both OFF by default; env only; logged at boot. */
static struct {
    int env_read, hold, fence;
    PaceHold ph;
    double lin[PACE_HOLD_WINDOW]; int lin_n;
    uint64_t overrun_periods, fence_waited, fence_timeouts, rerender_fail, alias_skipped;
    double fence_wait_max_ms;
} s_ul2;

static void unlocked2_read_env() {
    if (s_ul2.env_read) return;
    s_ul2.env_read = 1;
    const char *h = std::getenv("PSX_X_VK_UNLOCKED_HOLD");
    const char *f = std::getenv("PSX_X_VK_UNLOCKED_FENCE");
    s_ul2.hold = h && h[0] && std::strcmp(h, "0") != 0;
    s_ul2.fence = f && f[0] && std::strcmp(f, "0") != 0;
    pace_hold_reset(&s_ul2.ph);
    std::fprintf(stderr, "[x] PSX_X_VK_UNLOCKED_HOLD=%s (divisor hold: every period costed, up after %d fits, back-off %d..%d)\n",
                 s_ul2.hold ? "ON" : "OFF", (int)PACE_HOLD_STREAK, (int)PACE_HOLD_BACKOFF_MIN, (int)PACE_HOLD_BACKOFF_MAX);
    std::fprintf(stderr, "[x] PSX_X_VK_UNLOCKED_FENCE=%s (wait for geometry fence before unlocked samples)\n",
                 s_ul2.fence ? "ON" : "OFF");
    std::fflush(stderr);
}

static void unlocked2_cost(double ms) {
    if (s_ul2.lin_n < PACE_HOLD_WINDOW) { s_ul2.lin[s_ul2.lin_n++] = ms; return; }
    std::memmove(s_ul2.lin, s_ul2.lin + 1, sizeof(double) * (PACE_HOLD_WINDOW - 1));
    s_ul2.lin[PACE_HOLD_WINDOW - 1] = ms;
}

/* HOLD/FENCE: render/present estimates were only updated by a render or a
 * present, so one slow present (e.g. 6 ms during a load) made every later slot
 * "missed" and the estimate never came back (forced div 2 run: 0 extras for
 * 60 s). Age them back toward small floors on every missed slot. */
static void unlocked2_age(void) {
    if (!s_ul2.hold && !s_ul2.fence) return;
    s_ul.est_render_ms = std::max(0.5, s_ul.est_render_ms * 7.0 / 8.0);
    s_ul.est_present_ms = std::max(0.2, s_ul.est_present_ms * 7.0 / 8.0);
}

/* 1 = render may go ahead (fence done or switch OFF). */
static int unlocked2_fence(void) {
    if (!s_ul2.fence) return 1;
    const uint64_t f = SDL_GetPerformanceFrequency(), t0 = SDL_GetPerformanceCounter();
    const int r = vk_renderer_geometry_wait(8000000ull);   /* 8 ms bound */
    if (r == 2) {
        s_ul2.fence_waited++;
        const double ms = (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / (double)f;
        if (ms > s_ul2.fence_wait_max_ms) s_ul2.fence_wait_max_ms = ms;
    }
    if (!r) s_ul2.fence_timeouts++;
    return r != 0;
}

static void unlocked_read_env() {
    if (s_ul.env_read) return;
    s_ul.env_read = 1;
    const char *e = std::getenv("PSX_X_VK_UNLOCKED");
    s_ul.on = e && e[0] && std::strcmp(e, "0") != 0;
    const char *d = std::getenv("PSX_X_VK_UNLOCKED_DIV");
    s_ul.forced_div = d ? std::atoi(d) : 0;
    if (s_ul.forced_div < 0) s_ul.forced_div = 0;
    std::fprintf(stderr, "[x] PSX_X_VK_UNLOCKED=%s (divisor %s%d)\n", s_ul.on ? "ON" : "OFF",
                 s_ul.forced_div ? "forced " : "auto", s_ul.forced_div);
    std::fflush(stderr);
}

static int live_set_unlocked(const char *value, char *msg, size_t cap) {
    const int on = psx_live_parse_bool(value);
    if (on < 0) return -1;
    unlocked_read_env();
    const int was = s_ul.on;
    s_ul.on = on;
    s_ul.div = 0; s_ul.cost_n = 0; s_ul.cost_head = 0;
    pace_hold_reset(&s_ul2.ph); s_ul2.lin_n = 0;
    std::snprintf(msg, cap, "PSX_X_VK_UNLOCKED %s (was %s)", on ? "ON" : "OFF", was ? "ON" : "OFF");
    std::fprintf(stderr, "[x] PSX_X_VK_UNLOCKED=%s (live)\n", on ? "ON" : "OFF");
    return 0;
}

static double ul_ms(uint64_t ticks, uint64_t freq) { return freq ? (double)ticks * 1000.0 / (double)freq : 0.0; }

static void unlocked_report(void) {
    if (!g_runtime_perf.enabled) return;
    const uint64_t now_ms = SDL_GetTicks();
    if (!s_ul.win_start_ms) s_ul.win_start_ms = now_ms;
    if (now_ms - s_ul.win_start_ms < 5000) return;
    double c[64]; int n = s_ul.cost_n;
    for (int i = 0; i < n; i++) c[i] = s_ul.cost[i];
    std::sort(c, c + n);
    std::fprintf(stderr, "[unlocked] t=%.1fs div=%d periods=%llu active=%llu extras=%llu missed=%llu refused=%llu "
        "rerender=%llu div_changes=%d cost p50/p90=%.2f/%.2fms est render/present=%.2f/%.2fms\n",
        now_ms / 1000.0, s_ul.div, (unsigned long long)s_ul.periods, (unsigned long long)s_ul.active_periods,
        (unsigned long long)s_ul.extras, (unsigned long long)s_ul.missed, (unsigned long long)s_ul.refused,
        (unsigned long long)s_ul.rerender, s_ul.div_changes, n ? c[n / 2] : 0.0, n ? c[(n * 9) / 10 < n ? (n * 9) / 10 : n - 1] : 0.0,
        s_ul.est_render_ms, s_ul.est_present_ms);
    if (s_ul2.hold || s_ul2.fence) {
        std::fprintf(stderr, "[unlocked2] t=%.1fs hold=%d fence=%d overrun_periods=%llu downs=%d ups=%d cooldown=%u "
            "fence_waited=%llu wait_max=%.2fms timeouts=%llu rerender_fail=%llu alias_skipped=%llu\n",
            now_ms / 1000.0, s_ul2.hold, s_ul2.fence, (unsigned long long)s_ul2.overrun_periods,
            s_ul2.ph.downs, s_ul2.ph.ups, s_ul2.ph.cooldown, (unsigned long long)s_ul2.fence_waited,
            s_ul2.fence_wait_max_ms, (unsigned long long)s_ul2.fence_timeouts,
            (unsigned long long)s_ul2.rerender_fail, (unsigned long long)s_ul2.alias_skipped);
        s_ul2.overrun_periods = s_ul2.fence_waited = s_ul2.fence_timeouts = 0;
        s_ul2.rerender_fail = s_ul2.alias_skipped = 0;
        s_ul2.fence_wait_max_ms = 0.0;
    }
    std::fflush(stderr);
    s_ul.extras = s_ul.missed = s_ul.refused = s_ul.rerender = s_ul.periods = s_ul.active_periods = 0;
    s_ul.div_changes = 0;
    s_ul.win_start_ms = now_ms;
}

/* Called instead of frame_pacer_wait() in the offline pacing branch. */
static void unlocked_pacer_wait(void) {
    unlocked_read_env();
    unlocked2_read_env();
    if (g_vk_active) vk_renderer_set_refresh_hz(g_host_refresh_hz);   /* [vkcadence]; cheap store */
    /* PSX_X_VK_UNLOCKED_THREAD: the sampler thread presents in-between frames;
     * no emulation-thread extras. */
    if (g_vk_active && vk_renderer_ut_active()) {
        frame_pacer_wait(&s_frame_pacer, g_frame_period_ms);
        return;
    }
    const uint64_t freq = SDL_GetPerformanceFrequency();
    const uint64_t D = s_frame_pacer.next_deadline;
    const uint64_t P = (uint64_t)((double)freq * (g_frame_period_ms / 1000.0));
    uint64_t now = SDL_GetPerformanceCounter();
    /* HOLD: an overrun period (guest work past the deadline) is a period the
     * current/faster rate could not serve: record it before the early return. */
    if (s_ul2.hold && s_ul.on && g_vk_active && D && P && now >= D && g_host_refresh_hz > 0.0 &&
        psx_presentation_vk_available()) {
        s_ul2.overrun_periods++;
        unlocked2_cost(ul_ms(now - (D - P), freq) + s_ul.est_render_ms + s_ul.est_present_ms);
        const double ghz = 1000.0 / g_frame_period_ms;
        const int d = s_ul.forced_div ? std::min(s_ul.forced_div, pace_max_divisor(g_host_refresh_hz, ghz))
                                      : pace_hold_step(&s_ul2.ph, g_host_refresh_hz, ghz, s_ul2.lin, s_ul2.lin_n);
        if (d != s_ul.div) { s_ul.div_changes++; s_ul.div = d; }
    }
    if (!s_ul.on || !g_vk_active || !D || !P || now >= D || g_host_refresh_hz <= 0.0 ||
        !psx_presentation_vk_available()) {
        frame_pacer_wait(&s_frame_pacer, g_frame_period_ms);
        return;
    }
    s_ul.periods++;
    const uint64_t prev = D - P;   /* the last guest vblank present's deadline */
    const double guest_hz = 1000.0 / g_frame_period_ms;
    const double busy = now > prev ? ul_ms(now - prev, freq) : 0.0;
    s_ul.cost[s_ul.cost_head] = busy + s_ul.est_render_ms + s_ul.est_present_ms;
    s_ul.cost_head = (s_ul.cost_head + 1) % 64;
    if (s_ul.cost_n < 64) s_ul.cost_n++;
    /* ring -> oldest-first order is not needed: p90 is order-free */
    const int m = pace_max_divisor(g_host_refresh_hz, guest_hz);
    if (s_ul2.hold) unlocked2_cost(busy + s_ul.est_render_ms + s_ul.est_present_ms);
    int div = s_ul.forced_div ? std::min(s_ul.forced_div, m)
            : s_ul2.hold ? pace_hold_step(&s_ul2.ph, g_host_refresh_hz, guest_hz, s_ul2.lin, s_ul2.lin_n)
                         : pace_pick_divisor(g_host_refresh_hz, guest_hz, s_ul.cost, s_ul.cost_n, s_ul.div);
    if (div != s_ul.div) { s_ul.div_changes++; s_ul.div = div; }
    const int k = std::max(1, m / std::max(1, div));
    if (k >= 2) {
        const int last_generated = vk_renderer_last_present_generated();
        const double base = last_generated ? 0.5 : 0.0;
        const uint64_t tol = freq / 2000;   /* 0.5 ms late is still on time */
        /* Before the midpoint vblank: the title's prepared midpoint output (to be
         * re-rendered after the extras, then aliased). After it: the output that
         * vblank showed; a different current output means the title prepared a
         * new pair meanwhile, so the window is over. */
        uint64_t mid = last_generated ? 0 : vk_renderer_geometry_output();
        /* fresh only: a pair whose midpoint was already shown (output = that
         * vblank's or one of our samples) must not be replayed from alpha 0 */
        if (mid && (mid == vk_renderer_last_generated_version() || mid == s_ul.last_own)) mid = 0;
        uint64_t mine = last_generated ? vk_renderer_last_generated_version() : 0;
        int any = 0;
        s_ul.active_periods++;
        if (last_generated || mid) for (int j = 1; j < k; j++) {
            const uint64_t t = prev + (P * (uint64_t)j) / (uint64_t)k;
            const uint64_t lead = (uint64_t)(s_ul.est_render_ms * (double)freq / 1000.0);
            const uint64_t pres = (uint64_t)(s_ul.est_present_ms * (double)freq / 1000.0);
            now = SDL_GetPerformanceCounter();
            if (now + lead > t + tol) { s_ul.missed++; unlocked2_age(); continue; }
            /* first half: leave time to re-render the midpoint before D */
            if (!last_generated && t + pres + lead + tol >= D) { s_ul.missed++; unlocked2_age(); break; }
            if (last_generated && vk_renderer_geometry_output() != mine) { s_ul.refused++; break; }
            frame_pacer_wait_until(t - lead, g_frame_period_ms);
            if (!unlocked2_fence()) { s_ul.refused++; break; }
            const uint64_t r0 = SDL_GetPerformanceCounter();
            const uint64_t v = psx_presentation_vk_prepare(base + 0.5 * (double)j / (double)k);
            const uint64_t r1 = SDL_GetPerformanceCounter();
            const double rms = ul_ms(r1 - r0, freq);
            /* follow spikes at once, age back slowly */
            s_ul.est_render_ms = rms > s_ul.est_render_ms ? rms : (s_ul.est_render_ms * 7.0 + rms) / 8.0;
            if (!v) { s_ul.refused++; break; }
            mine = v; s_ul.last_own = v;
            frame_pacer_wait_until(t, g_frame_period_ms);
            const uint64_t p0 = SDL_GetPerformanceCounter();
            vk_renderer_set_present_target(t);   /* PSX_X_VK_PRESENT_THREAD */
            if (vk_renderer_present_geometry_extra(v)) { s_ul.extras++; any = 1; }
            const double pms = ul_ms(SDL_GetPerformanceCounter() - p0, freq);
            s_ul.est_present_ms = pms > s_ul.est_present_ms ? pms : (s_ul.est_present_ms * 7.0 + pms) / 8.0;
        }
        /* The extras replaced the prepared midpoint: render alpha 0.5 again and
         * let the title's prepared version resolve to it (or, if that fails, to
         * the last extra, so the midpoint vblank never steps back to native). */
        if (mid && mine) {
            const uint64_t v = unlocked2_fence() ? psx_presentation_vk_prepare(0.5) : 0;
            if (v) { s_ul.rerender++; mine = v; s_ul.last_own = v; }
            else s_ul2.rerender_fail++;
            /* FENCE: never let the midpoint vblank show a wrong-time extra. */
            if (v || !s_ul2.fence) vk_renderer_geometry_alias(mid, mine);
            else s_ul2.alias_skipped++;
        }
        /* FENCE: the title's next prepare_live render must not meet our
         * sample's pending fence (it would fail with "GPU render"): wait now,
         * in the idle time before the guest vblank deadline. */
        if (s_ul2.fence && (mine || any)) (void)unlocked2_fence();
        (void)any;
    }
    unlocked_report();
    frame_pacer_wait(&s_frame_pacer, g_frame_period_ms);
}

static void runtime_perf_frame_begin() {
    if (g_psx_netbench && g_psx_netbench->frame_begin) g_psx_netbench->frame_begin();
    runtime_perf_init();
    if (!g_runtime_perf.enabled) return;
    uint64_t now = SDL_GetPerformanceCounter();
    frametime_window_tick(now);
    if (g_runtime_perf.last_frame_exit_counter &&
        now >= g_runtime_perf.last_frame_exit_counter) {
        g_runtime_perf.guest_work_ticks +=
            now - g_runtime_perf.last_frame_exit_counter;
    }
    runtime_perf_bench_tick(now);
}

static void runtime_perf_frame_end() {
    if (g_psx_netbench && g_psx_netbench->frame_end) g_psx_netbench->frame_end();
    if (!g_runtime_perf.enabled) return;
    g_runtime_perf.last_frame_exit_counter = SDL_GetPerformanceCounter();
}

class RuntimePerfFrameScope {
public:
    ~RuntimePerfFrameScope() { runtime_perf_frame_end(); }
};

static uint64_t runtime_perf_section_begin() {
    return g_runtime_perf.enabled ? SDL_GetPerformanceCounter() : 0;
}

static void runtime_perf_section_end(uint64_t start, uint64_t *total) {
    if (!start) return;
    uint64_t end = SDL_GetPerformanceCounter();
    if (end >= start) *total += end - start;
}

/* Scope helper: accumulates a section even when the surrounding function
 * returns early (e.g. a skipped present). */
struct RuntimePerfSectionScope {
    uint64_t start;
    uint64_t *total;
    explicit RuntimePerfSectionScope(uint64_t *t)
        : start(runtime_perf_section_begin()), total(t) {}
    ~RuntimePerfSectionScope() { runtime_perf_section_end(start, total); }
};

/* Frame-rate readout available in EVERY product, release included.
 *
 * The debug server and the freeze heartbeat are compiled out under
 * PSX_NO_DEBUG_TOOLS, which left shipped binaries unable to report their own
 * speed: a throughput regression could only be measured on the diagnostic
 * build, which carries instrumentation of its own. s_frame_count is already
 * maintained in production, so this only needs to expose it.
 *
 * Opt-in via PSX_FRAME_REPORT_MS (milliseconds between lines). When unset this
 * is one branch on a cached int per vblank. Each line also carries the
 * emulation thread's busy share (the window less its pacer waits and its
 * waits on the render queue), the render thread's busy share, the dynamic
 * resolution level and Smooth motion's generated / real presents per second. */
static uint64_t g_frame_report_wait_ticks = 0;   /* offline pacer waits */
static uint64_t g_openxr_ready_execution_generation = 0;
static PSXOpenXRReadyLoadRequest g_openxr_ready_load_request{};

static void openxr_ready_record_load_request(int slot, const char *error) {
    PSXSavestateStatus status{};
    savestate_get_status(&status);
    g_openxr_ready_load_request.sequence++;
    if (g_openxr_ready_load_request.sequence == 0)
        g_openxr_ready_load_request.sequence = 1;
    g_openxr_ready_load_request.execution_generation =
        g_openxr_ready_execution_generation;
    g_openxr_ready_load_request.status_generation_before = status.generation;
    g_openxr_ready_load_request.slot = slot;
    g_openxr_ready_load_request.error = error;
}

/* One opt-in startup receipt per XR session, including production builds without
 * debug TCP. The destination must not exist at process start. */
static void openxr_ready_report_tick(uint64_t frames) {
    static bool initialized = false;
    static bool requested = false;
    static PSXOpenXRReadyLoadState load_state{};
    static uint64_t observed_execution = 0;
    static uint64_t observed_session = 0, submission_floor = 0;
    static bool published_for_session = false;
    static uint64_t retry_at_ms = 0;
    static std::filesystem::path path;

    if (!initialized) {
        initialized = true;
        const char *env_path = std::getenv("PSX_OPENXR_READY_FILE");
        if (!env_path || !*env_path) return;
        path = env_path;
        std::error_code ec;
        const bool present = std::filesystem::exists(path, ec);
        if (ec || present) {
            std::fprintf(stderr,
                "psxrecomp: refusing %s OpenXR readiness path '%s'\n",
                ec ? "unreadable" : "existing", path.string().c_str());
            return;
        }
        requested = true;
        const char *load = std::getenv("PSX_LOAD_SLOT");
        const bool load_expected = load && *load;
        int load_slot = -1;
        if (load_expected) {
            char *end = nullptr;
            const long parsed = std::strtol(load, &end, 10);
            if (end && *end == '\0' && parsed >= 0 && parsed < SAVESTATE_SLOTS)
                load_slot = static_cast<int>(parsed);
        }
        psx_openxr_ready_load_begin_execution(
            &load_state, g_openxr_ready_execution_generation,
            load_expected, load_slot);
        if (load_expected && load_slot < 0)
            openxr_ready_record_load_request(
                -1, "state_load_request_invalid");
        observed_execution = g_openxr_ready_execution_generation;
    }
    if (!requested) return;

    bool execution_changed =
        observed_execution != g_openxr_ready_execution_generation;
    if (execution_changed) {
        psx_openxr_ready_load_begin_execution(
            &load_state, g_openxr_ready_execution_generation,
            load_state.expected, load_state.slot);
        observed_execution = g_openxr_ready_execution_generation;
    }
    psx_openxr_ready_load_observe_request(
        &load_state, &g_openxr_ready_load_request);

    PSXOpenXRStats xr{};
    psx_openxr_stats(&xr);
    if (execution_changed) {
        submission_floor = xr.submitted;
        published_for_session = false;
    }
    if (xr.session_generation && xr.session_generation != observed_session) {
        if (observed_session != 0) {
            psx_openxr_ready_load_begin_execution(
                &load_state, g_openxr_ready_execution_generation,
                load_state.expected, load_state.slot);
            psx_openxr_ready_load_observe_request(
                &load_state, &g_openxr_ready_load_request);
        }
        observed_session = xr.session_generation;
        submission_floor = xr.submitted;
        published_for_session = false;
    }

    PSXSavestateStatus current_state{};
    savestate_get_status(&current_state);
    PSXOpenXRReadyLoadStatus load_status = {
        current_state.generation, current_state.pending, current_state.last_ok,
        current_state.last_load, current_state.last_slot};
    if (psx_openxr_ready_load_observe_status(&load_state, &load_status))
        submission_floor = xr.submitted;

    const uint64_t now = SDL_GetTicks();
    if (now < retry_at_ms || published_for_session) return;

    const bool load_ok = psx_openxr_ready_load_ok(&load_state);
    const bool fresh_submission =
        xr.session_generation != 0 &&
        xr.submitted_session_generation == xr.session_generation &&
        xr.submitted > submission_floor;
    const bool load_failed = psx_openxr_ready_load_failed(&load_state);
    if (!load_failed && (!load_ok || !xr.enabled || !xr.running || !fresh_submission))
        return;

    char state[512];
    savestate_status_json(state, sizeof state);
    char receipt[2048];
    std::snprintf(receipt, sizeof receipt,
        "{\"schema\":2,\"ready\":%d,\"error\":\"%s\",\"frame\":%llu,"
        "\"openxr\":{\"session_generation\":%llu,\"submitted_session_generation\":%llu,"
        "\"running\":%u,\"tracking\":%u,\"submitted\":%llu,"
        "\"empty\":%llu,\"failures\":%llu},\"savestate\":{%s}}\n",
        load_failed ? 0 : 1,
        load_failed
            ? (load_state.error ? load_state.error : "state_load_failed")
            : "",
        (unsigned long long)frames,
        (unsigned long long)xr.session_generation,
        (unsigned long long)xr.submitted_session_generation,
        xr.running, xr.tracking, (unsigned long long)xr.submitted,
        (unsigned long long)xr.empty, (unsigned long long)xr.failures, state);
    std::string error;
    if (psx::atomic_write_file(path, receipt, &error)) {
        published_for_session = true;
    } else {
        retry_at_ms = now + 1000;
        std::fprintf(stderr,
            "psxrecomp: cannot publish OpenXR startup receipt '%s': %s\n",
            path.string().c_str(), error.c_str());
    }
}

static void frame_report_tick(uint64_t frames) {
    static int interval_ms = -1;
    static uint64_t first_ticks = 0, last_ticks = 0, last_frames = 0;
    static uint64_t last_pc = 0, last_wait = 0, last_q_ns = 0, last_busy_ns = 0;
    static uint64_t last_gen = 0, last_real = 0;
    if (interval_ms < 0) {
        const char *e = std::getenv("PSX_FRAME_REPORT_MS");
        interval_ms = (e && e[0]) ? std::atoi(e) : 0;
        if (interval_ms < 0) interval_ms = 0;
        first_ticks = last_ticks = SDL_GetTicks();
        last_frames = frames;
        last_pc = SDL_GetPerformanceCounter();
        if (interval_ms)
            std::fprintf(stdout, "psxrecomp: frame report every %d ms\n", interval_ms);
    }
    if (!interval_ms) return;
    const uint64_t now = SDL_GetTicks();
    if (now - last_ticks < (uint64_t)interval_ms) return;
    const double win_s = (double)(now - last_ticks) / 1000.0;
    const double all_s = (double)(now - first_ticks) / 1000.0;
    const uint64_t pc = SDL_GetPerformanceCounter();
    const double pc_s = (double)(pc - last_pc) / (double)SDL_GetPerformanceFrequency();
    RtStats rs;
    rt_get_stats(&rs);
    const uint64_t q_ns = rs.backpressure_ns + rs.ring_full_ns + rs.acquire_ns;
    const double wait_s = (double)(g_frame_report_wait_ticks - last_wait) /
                              (double)SDL_GetPerformanceFrequency() +
                          (double)(q_ns - last_q_ns) * 1e-9;
    const double emu_busy = pc_s > 0.0 ? 100.0 * (1.0 - wait_s / pc_s) : 0.0;
    const double rt_busy = (pc_s > 0.0 && rs.running)
        ? 100.0 * (double)(rs.render_busy_ns - last_busy_ns) * 1e-9 / pc_s : 0.0;
    uint64_t gen = 0, real = 0;
    gl_renderer_frame_gen_counts(&gen, &real);
    GlDynresStats ds;
    gl_renderer_dynres_stats(&ds);
    std::fprintf(stdout,
                 "psxrecomp: frames=%llu elapsed_ms=%llu fps=%.1f avg_fps=%.1f "
                 "emu_busy=%.1f%% render_busy=%.1f%% dynres=%d load=%.2f gen_fps=%.1f real_fps=%.1f\n",
                 (unsigned long long)frames,
                 (unsigned long long)(now - first_ticks),
                 win_s > 0.0 ? (double)(frames - last_frames) / win_s : 0.0,
                 all_s > 0.0 ? (double)frames / all_s : 0.0,
                 emu_busy, rt_busy, ds.level, g_dynres.rt.last_load,
                 pc_s > 0.0 ? (double)(gen - last_gen) / pc_s : 0.0,
                 pc_s > 0.0 ? (double)(real - last_real) / pc_s : 0.0);
    std::fflush(stdout);
    last_ticks = now;
    last_frames = frames;
    last_pc = pc;
    last_wait = g_frame_report_wait_ticks;
    last_q_ns = q_ns;
    last_busy_ns = rs.render_busy_ns;
    last_gen = gen;
    last_real = real;
}

static void runtime_perf_diag_tick() {
    static bool have_last = false;
    static RuntimePerfSnapshot last;
    static uint64_t last_spu = 0, last_underruns = 0, last_overflows = 0;
    static uint64_t last_up[6] = {0};
    static uint64_t last_overlay_load_us = 0;
    if (!g_runtime_perf.enabled) return;

    uint64_t now = SDL_GetPerformanceCounter();
    const uint64_t interval_ticks =
        g_runtime_perf.frequency * (uint64_t)g_runtime_perf.interval_ms / 1000u;
    if (have_last && now - last.counter < interval_ticks) return;

    RuntimePerfSnapshot current = runtime_perf_snapshot(now);
    AudioTraceStats audio;
    audio_trace_get_stats(&audio);
    double fill_ms = 0.0, target_ms = 0.0, correction = 0.0;
    uint64_t underruns = 0, overflows = 0;
    int legacy = 0, host_rate = 0;
    psx_audio_out_stats(&fill_ms, &target_ms, &underruns, &overflows, &correction,
                        &legacy, &host_rate);
    (void)target_ms;
    uint64_t up[6] = {0};
    gl_renderer_runtime_diag(up);
    uint64_t overlay_load_us = 0, overlay_load_max_us = 0, overlay_load_last_us = 0;
    overlay_loader_get_load_timing(&overlay_load_us, &overlay_load_max_us,
                                   &overlay_load_last_us);
    if (!have_last) {
        last = current;
        last_spu = audio.tap_frames[AUDIO_TAP_SPU_OUT];
        last_underruns = underruns;
        last_overflows = overflows;
        last_overlay_load_us = overlay_load_us;
        for (int i = 0; i < 6; i++) last_up[i] = up[i];
        have_last = true;
        return;
    }

    const double dt = (double)(current.counter - last.counter) /
                      (double)g_runtime_perf.frequency;
    const double work_ms =
        runtime_perf_ticks_ms(current.guest_work_ticks - last.guest_work_ticks) / dt;
    const double pacer_ms =
        runtime_perf_ticks_ms(current.pacer_ticks - last.pacer_ticks) / dt;
    const double canonical_ms =
        runtime_perf_ticks_ms(current.canonical_ticks - last.canonical_ticks) / dt;
    /* guest_work is the interval from the previous present's exit to this
     * present's entry: the guest quantum. Pacer and canonical present happen
     * inside the present body afterwards, so they are NOT subtracted here.
     * This is still an interval, not exclusive guest CPU time. */
    const double sim_ms = work_ms;
    std::fprintf(stdout,
        "psxrecomp: runtime cadence: guest=%.2f Hz, spu=%.1f Hz, "
        "audio_fill=%.1f ms, underruns=+%llu, overflows=+%llu, corr=%+.5f; "
        "GL upload=%.1f calls/s %.1f rect/s %.2f Mpix/s, "
        "cpu=%.1f tex=%.1f draw=%.1f ms/s; "
        "work guest=%.1f pacer=%.1f canonical=%.1f sim=%.1f "
        "autocapture=%.1f provider_poll=%.1f ms/s, "
        "dirty=%.0f insn/s %.0f dispatch/s; "
        "overlay native=+%llu interp=+%llu hot_native_owner=0x%08X/activations>=+%llu "
        "shadow=+%llu div=+%llu first_div=0x%08X "
        "loads=+%u revalidations=+%u "
        "load_wall=%.1f ms max=%.1f last=%.1f ms; "
        "capture triggers=+%u overlays=+%d last_dispatch_delta=%llu\n",
        (double)(current.frame - last.frame) / dt,
        (double)(audio.tap_frames[AUDIO_TAP_SPU_OUT] - last_spu) / dt,
        fill_ms, (unsigned long long)(underruns - last_underruns),
        (unsigned long long)(overflows - last_overflows), correction,
        (double)(up[0] - last_up[0]) / dt,
        (double)(up[1] - last_up[1]) / dt,
        (double)(up[2] - last_up[2]) / dt / 1.0e6,
        (double)(up[3] - last_up[3]) * 1000.0 /
            (double)g_runtime_perf.frequency / dt,
        (double)(up[4] - last_up[4]) * 1000.0 /
            (double)g_runtime_perf.frequency / dt,
        (double)(up[5] - last_up[5]) * 1000.0 /
            (double)g_runtime_perf.frequency / dt,
        work_ms, pacer_ms, canonical_ms, sim_ms,
        runtime_perf_ticks_ms(current.autocapture_ticks - last.autocapture_ticks) / dt,
        runtime_perf_ticks_ms(current.provider_poll_ticks - last.provider_poll_ticks) / dt,
        (double)(current.dirty_insns - last.dirty_insns) / dt,
        (double)(current.dirty_dispatches - last.dirty_dispatches) / dt,
        (unsigned long long)(current.overlay_native - last.overlay_native),
        (unsigned long long)(current.overlay_interp - last.overlay_interp),
        current.overlay_hot_native_pc,
        (unsigned long long)current.overlay_hot_native_calls,
        (unsigned long long)(current.overlay_shadow_calls - last.overlay_shadow_calls),
        (unsigned long long)(current.overlay_shadow_divergences -
                             last.overlay_shadow_divergences),
        current.overlay_first_divergence_pc,
        current.overlay_loads - last.overlay_loads,
        current.overlay_revalidations - last.overlay_revalidations,
        (double)(overlay_load_us - last_overlay_load_us) / 1000.0,
        (double)overlay_load_max_us / 1000.0,
        (double)overlay_load_last_us / 1000.0,
        current.capture_triggers - last.capture_triggers,
        current.capture_overlays - last.capture_overlays,
        (unsigned long long)current.capture_last_dispatch_delta);
    PSXOpenXRStats xr{};
    psx_openxr_stats(&xr);
    if (xr.enabled) {
        RenderStereoStats stereo{};
        RenderPassStats passes{};
        render_stereo_get_stats(&stereo);
        render_pass_get_stats(&passes);
        std::fprintf(stdout,
            "psxrecomp: VR pairs=%llu shed=%llu empty=%llu failures=%llu "
            "avg_pair_ms=%.3f last_pair_ms=%.3f verify=%llu mismatch=%llu\n",
            (unsigned long long)stereo.pairs, (unsigned long long)stereo.shed,
            (unsigned long long)xr.empty, (unsigned long long)xr.failures,
            stereo.avg_pair_ms, stereo.last_pair_ms,
            (unsigned long long)passes.verify_checks,
            (unsigned long long)passes.verify_mismatch);
    }
    std::fflush(stdout);
    last = current;
    last_spu = audio.tap_frames[AUDIO_TAP_SPU_OUT];
    last_underruns = underruns;
    last_overflows = overflows;
    last_overlay_load_us = overlay_load_us;
    for (int i = 0; i < 6; i++) last_up[i] = up[i];
}

/* Audio gate state, shared with the mid-frame (VBlank-edge) pump.
 *
 * sdl_audio_update() below is the sole authority on whether a pump should emit
 * audio, discard it, or not run at all. The mid-frame pump exists to keep SPU
 * time flowing across guest busy-waits that never present a frame, but it must
 * NOT bypass that authority: pumping unconditionally would push real audio
 * during a turbo-load hard mute, defeating the mute model (the queue is
 * supposed to drain and voice positions freeze in place, so music resumes where
 * it left off rather than replaying time-compressed garble), and would emit to
 * the device during the discard-only turbo sink.
 *
 * So the mid-frame pump mirrors whatever the last frame decided. */
enum AudioGate { AUDIO_GATE_NORMAL = 0, AUDIO_GATE_MUTED = 1, AUDIO_GATE_SINK = 2 };
static AudioGate s_audio_gate = AUDIO_GATE_NORMAL;

/* spu.c output gate: samples rendered during rollback resimulation (already
 * heard once) and during the FMV-skip mute advance the SPU but are not
 * queued for the host. */
static int spu_output_suppressed(void) {
    return psx_netplay_is_resimulating() || psx_selfcheck_resim_active() ||
           s_audio_gate == AUDIO_GATE_MUTED;
}

/* Invoked from the guest-derived VBlank edge (interrupts.c). */
static void sdl_audio_pump_midframe(void) {
    /* Device optional: SPU still advances from guest cycles (netplay-safe). */
    switch (s_audio_gate) {
    case AUDIO_GATE_MUTED:
        /* Deliberately nothing. This preserves the existing, user-validated
         * freeze-in-place mute semantics exactly. NOTE a real tension here: the
         * SPU is autonomous on hardware and never freezes, so a game that
         * busy-waits on an SPU-generated condition *during* a turbo load would
         * still stall. No title in our suite is known to do that; recording it
         * rather than guessing a fix that would change validated mute audio. */
        return;
    case AUDIO_GATE_SINK:
        sdl_audio_pump(true);   /* advance SPU time, discard output */
        return;
    case AUDIO_GATE_NORMAL:
    default:
        sdl_audio_pump(false);
        return;
    }
}

static int sdl_audio_catchup_sink(int other_sink) {
    static PsxAudioCatchup state{};
    rab_stats stats{};
    if (!sdl_audio_device || !s_drc_ready) {
        state = PsxAudioCatchup{};
        return 0;
    }
    psx_sdl_audio_lock(sdl_audio_device);
    rab_get_stats(&s_drc, &stats);
    const double fill_ms = rab_fill_ms(&s_drc);
    const double target_ms = s_drc.cfg.target_ms;
    psx_sdl_audio_unlock(sdl_audio_device);
    const int active = psx_audio_catchup_update(&state,
        psx_audio_sync_enabled() && !psx_netplay_active() && present_should_wall_pace(),
        other_sink || (g_turbo_audio_sink_active && !state.active),
        stats.underrun_events, SDL_GetPerformanceCounter(),
        s_frame_pacer.next_deadline,
        (uint64_t)((double)SDL_GetPerformanceFrequency() * g_frame_period_ms / 1000.0));
    return psx_audio_catchup_discard(active, fill_ms, target_ms);
}

static void sdl_audio_update(int hard_mute_active, int turbo_sink_active) {
    {   /* Tag audio events with the vblank frame counter. */
        extern uint64_t s_frame_count;
        audio_trace_note_frame((uint32_t)s_frame_count);
    }
    const int HANGOVER_FRAMES = 8;  /* ~133 ms at 60 fps */
    static int muted = 0;
    static int hangover = 0;
    static int sink_was_active = 0;

    if (hard_mute_active) {
        if (!muted) {
            int tail = sdl_audio_fade_samples;
            const int buf_cap = (int)(sizeof(sdl_audio_buf) / (2 * sizeof(int16_t)));
            if (tail > buf_cap) tail = buf_cap;
            /* An unmute ramp may still be in progress; start the down-ramp
             * from its current gain so the edge stays continuous. */
            const float vol = (float)host_volume_get() / 100.0f;
            const float g0 = (1.0f - (float)sdl_audio_fadein_left
                                     / (float)sdl_audio_fade_samples) * vol;
            sdl_audio_fadein_left = 0;
            /* Fade out what the SPU has already produced; rendering ahead of
             * the guest clock would advance SPU state out of guest time. */
            spu_catch_up();
            tail = (int)spu_output_pop(sdl_audio_buf, (uint32_t)tail);
            sdl_audio_gain_ramp(sdl_audio_buf, tail, g0, 0.0f);
            audio_trace_event(AUDIO_EV_MUTE, (uint32_t)tail, 0);
            if (sdl_audio_device && audio_legacy_mode()) {
                audio_trace_pcm(AUDIO_TAP_HOST, sdl_audio_buf, tail);
                psx_sdl_audio_queue(sdl_audio_device, sdl_audio_buf, (uint32_t)tail * sizeof(int16_t) * 2u);
            } else if (sdl_audio_device && s_drc_ready) {
                psx_sdl_audio_lock(sdl_audio_device);
                rab_push(&s_drc, sdl_audio_buf, tail);
                psx_sdl_audio_unlock(sdl_audio_device);
            }
            muted = 1;
        }
        s_audio_gate = AUDIO_GATE_MUTED;
        hangover = HANGOVER_FRAMES;
        return;
    }
    if (muted) {
        /* Still inside the post-mute hangover: the gate stays MUTED so the
         * mid-frame pump does not sneak audio out ahead of the unmute ramp. */
        if (hangover > 0) { hangover--; return; }
        muted = 0;
        sdl_audio_fadein_left = sdl_audio_fade_samples;
        audio_trace_event(AUDIO_EV_UNMUTE, (uint32_t)sdl_audio_fadein_left, 0);
        extern int g_audio_unmute_resync;
        g_audio_unmute_resync = 1;
    }
    if (turbo_sink_active) {
        if (!sink_was_active) {
            sink_was_active = 1;
            audio_trace_event(AUDIO_EV_MUTE, 0, 2); /* b=2: discard-only sink */
        }
        g_turbo_audio_sink_active = 1;
        s_audio_gate = AUDIO_GATE_SINK;
        sdl_audio_pump(true);
        return;
    }
    g_turbo_audio_sink_active = 0;
    if (sink_was_active) {
        sink_was_active = 0;
        /* Preserve queued PCM; re-prime only when the sink depleted the ring. */
        const bool bridge_resume = psx_audio_sync_enabled() && sdl_audio_device && s_drc_ready && !audio_legacy_mode();
        if (bridge_resume) {
            psx_sdl_audio_lock(sdl_audio_device);
            rab_resume_after_sink(&s_drc);
            psx_sdl_audio_unlock(sdl_audio_device);
        }
        /* The bridge joins retained/resumed PCM and ramps its consumer gain.
         * A second zero-start producer ramp would create a queued seam. */
        sdl_audio_fadein_left = bridge_resume ? 0 : sdl_audio_fade_samples;
        audio_trace_event(AUDIO_EV_UNMUTE,
                          (uint32_t)sdl_audio_fadein_left, 2);
        g_audio_unmute_resync = 1;
    }
    s_audio_gate = AUDIO_GATE_NORMAL;
    sdl_audio_pump(false);
}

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
/* [controller] anti_deadzone (game.toml). 0 = off, the historical behaviour. */
static int controller_anti_deadzone = 0;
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
    /* Stick directions (analog axes by default; fold onto d-pad digitally). */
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

/* Resolve the durable additive overlay-capture store. Explicit process env is
 * authoritative. For local development, parse only the two known capture keys
 * from a gitignored root .psxrecomp.env (or .env); do not import unrelated
 * variables/secrets into the game process. Relative paths are root-relative. */
static std::filesystem::path resolve_overlay_capture_path(
        const std::filesystem::path& project_root,
        const std::filesystem::path& exe_dir,
        const std::string& game_id) {
    std::string direct;
    std::string store_root;
    std::filesystem::path value_base = project_root;
    if (const char* e = std::getenv("PSX_OVERLAY_CAPTURES")) direct = e;
    if (const char* e = std::getenv("PSX_OVERLAY_CAPTURE_ROOT")) store_root = e;

    if (direct.empty() && store_root.empty()) {
        std::vector<std::filesystem::path> configs = {
            project_root / ".psxrecomp.env", project_root / ".env"
        };
        /* Framework developers commonly build a game whose config root is a
         * sibling repository. Walk upward from the executable as well so the
         * framework worktree's private config remains the durable authority. */
        std::filesystem::path cur = exe_dir;
        for (int i = 0; i < 8; ++i) {
            configs.push_back(cur / ".psxrecomp.env");
            const auto parent = cur.parent_path();
            if (parent == cur) break;
            cur = parent;
        }
        for (const auto& config : configs) {
            std::ifstream in(config);
            if (!in) continue;
            std::string line;
            while (std::getline(in, line)) {
                line = trim_copy(line);
                if (line.empty() || line[0] == '#') continue;
                const size_t eq = line.find('=');
                if (eq == std::string::npos) continue;
                std::string key = trim_copy(line.substr(0, eq));
                std::string value = trim_copy(line.substr(eq + 1));
                if (value.size() >= 2 &&
                    ((value.front() == '"' && value.back() == '"') ||
                     (value.front() == '\'' && value.back() == '\'')))
                    value = value.substr(1, value.size() - 2);
                if (key == "PSX_OVERLAY_CAPTURES") {
                    direct = value;
                    value_base = config.parent_path();
                } else if (key == "PSX_OVERLAY_CAPTURE_ROOT") {
                    store_root = value;
                    value_base = config.parent_path();
                }
            }
            if (!direct.empty() || !store_root.empty()) break;
        }
    }

    auto root_relative = [&](const std::string& raw) {
        std::filesystem::path p(raw);
        return PSXRecompV4::host_path_is_absolute(p) ? p : value_base / p;
    };
    std::filesystem::path result;
    if (!direct.empty()) result = root_relative(direct);
    else if (!store_root.empty())
        result = root_relative(store_root) / game_id / "overlay_captures.json";
    else result = exe_dir / "overlay_captures.json";

    std::error_code ec;
    std::filesystem::create_directories(result.parent_path(), ec);
    if (ec) {
        std::fprintf(stderr, "psxrecomp: cannot create overlay capture store %s: %s\n",
                     result.parent_path().string().c_str(), ec.message().c_str());
        return exe_dir / "overlay_captures.json";
    }
    return result.lexically_normal();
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
    /* D-pad and sticks are separate (launcher Gamepad Bindings layout). Digital
     * mode still folds ls_* onto d-pad bits via fold_bit. */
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
        "; PSXRecomp input mapping. PSX buttons are active when any listed source is pressed.\n"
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

    /* Configurable KEYBOARD keybinds (keybinds.ini, next to the exe) — separate
     * from input.ini's gamepad map. Loads the user's map (or writes defaults on
     * first run). The launcher may have just edited+saved this file; we re-read
     * it here so the runtime always reflects the current bindings. */
    psx_keybinds_init(argv0);
}

static PsxJogconFfbBackend player_ffb_backend(PlayerInput& p) {
    return psx_jogcon_haptic_backend(&p.ffb_haptic);
}

/* Pause / disconnect / session end: the wheel goes neutral now. */
static void jogcon_ffb_neutral_all(void) {
    for (int s = 0; s < PSX_MAX_PLAYERS; s++) {
        PsxJogconFfbBackend b = player_ffb_backend(g_players[s]);
        psx_jogcon_ffb_neutral(&g_players[s].ffb, &b);
    }
}

/* The player's EXPERIMENTAL wheel force-feedback setting, live: takes effect
 * on the next VBlank; turning it off makes every wheel neutral now. Callers
 * (launcher exits, the in-game menu's settings apply) also persist it to
 * settings.toml [controller] jogcon_force_feedback. */
extern "C" void psx_jogcon_ffb_set_player_enabled(int on) {
    const bool was = g_jogcon_ffb;
    g_jogcon_ffb = on != 0;
    if (was && !g_jogcon_ffb) jogcon_ffb_neutral_all();
    if (was != g_jogcon_ffb)
        std::fprintf(stdout, "psxrecomp: EXPERIMENTAL JogCon wheel force "
                     "feedback %s (player setting)\n", g_jogcon_ffb ? "on" : "off");
}
extern "C" int psx_jogcon_ffb_player_enabled(void) { return g_jogcon_ffb ? 1 : 0; }

static void close_player_haptic(PlayerInput& p) {
    PsxJogconFfbBackend b = player_ffb_backend(p);
    psx_jogcon_ffb_neutral(&p.ffb, &b);
    psx_jogcon_haptic_close(&p.ffb_haptic);
    p.ffb_probed = false;
}

static void emit_controller_rumble(void*, uint32_t device, uint16_t low,
                                   uint16_t high, uint32_t duration) {
    for (int s = 0; s < PSX_MAX_PLAYERS; ++s) {
        PlayerInput& p = g_players[s];
        if (!p.handle || (uint32_t)p.instance + 1u != device) continue;

        const int rc = SDL_GameControllerRumble(p.handle, low, high, duration) ? 0 : -1;

        if (rc != 0 && !p.rumble_warned) {
            std::fprintf(stderr, "psxrecomp runtime: controller for slot %d rejected rumble: %s\n", s + 1, SDL_GetError());
            p.rumble_warned = true;
        }
        return;
    }
}

static void close_player(PlayerInput& p) {
    close_player_haptic(p);
    if (p.handle) {
        ri_haptics_release_device(controller_haptics(), (uint32_t)p.instance + 1u,
                                   emit_controller_rumble, nullptr);
        SDL_GameControllerClose(p.handle);
        p.handle = nullptr;
        p.instance = -1;
    }
    p.rumble_small = 0;
    p.rumble_large = 0;
    p.rumble_known = false;
    p.rumble_warned = false;
    p.steering_wheel = false;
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
        bool shared = false;

        if (device_claimed_by_other(self_slot, inst) && !shared) continue;
        /* Do not let an earlier seat's fallback steal a later seat's explicit
         * selection. Two pads of the same model have the same GUID. */
        bool reserved = false;
        for (int o = 0; o < PSX_MAX_PLAYERS; ++o) {
            if (o != self_slot && g_players[o].kind == 2 &&
                g_players[o].preferred_instance == inst) reserved = true;
        }
        if (reserved && p.preferred_instance != inst && !shared) continue;
        if (p.preferred_instance == inst &&
            (!p.guid[0] || std::strcmp(buf, p.guid) == 0)) {
            chosen = i;
            break;
        }
        if (chosen < 0 && p.guid[0] && std::strcmp(buf, p.guid) == 0) chosen = i;
        /* A physical Valve pad (Steam Controller, Deck) read through HIDAPI
         * while the Steam client owns it delivers no input; Steam Input's
         * virtual pad (or any other pad) carries the player's input then.
         * Take the physical one only when nothing else is connected. */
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
        p.steering_wheel = psx_controller_name_is_wheel(name);
        std::fprintf(stdout, "psxrecomp runtime: opened controller for slot %d (instance %d): %s\n",
                     self_slot + 1, (int)p.instance,
                     name ? name : "(unnamed)");
        if (p.steering_wheel)
            std::fprintf(stdout,
                "psxrecomp runtime: steering wheel detected for slot %d; using JogCon SIO input\n",
                self_slot + 1);
        p.rumble_known = false;
        p.rumble_warned = false;
    }
}

/* Forward the emulated DualShock's two motors to the SDL controller assigned
 * to the same PSX port. The large motor is variable-strength/low-frequency;
 * the small motor is fixed-strength/high-frequency. Active effects are renewed
 * every VBlank with a short lifetime so a crash or unplug cannot leave a host
 * controller vibrating indefinitely. */
/* EXPERIMENTAL JogCon force feedback: the guest's motor command and
 * strength drive a host wheel's SDL haptics through psx_jogcon_ffb.h, which
 * renews a finite-lifetime force each VBlank and goes neutral otherwise.
 * Pads without constant / spring haptics (gamepads) are left alone. */
static void update_jogcon_ffb(int s, PlayerInput& p, bool trace) {
    uint8_t command = 0, strength = 0;
    const int enabled = g_jogcon_ffb && sio_get_pad_analog(s) == SIO_PAD_JOGCON;
    if (enabled) {
        sio_get_pad_jogcon_motor(s, &command, &strength);
        if (!p.ffb_probed && p.handle) {
            p.ffb_probed = true;
            if (psx_jogcon_haptic_open(&p.ffb_haptic,
                                       SDL_GameControllerGetJoystick(p.handle)))
                std::fprintf(stdout,
                    "psxrecomp runtime: EXPERIMENTAL JogCon force feedback on "
                    "slot %d (constant %s, spring %s)\n", s + 1,
                    p.ffb_haptic.constant >= 0 ? "yes" : "no",
                    p.ffb_haptic.spring >= 0 ? "yes" : "no");
        }
    }
    const PsxJogconFfb before = p.ffb.last;
    PsxJogconFfbBackend b = player_ffb_backend(p);
    psx_jogcon_ffb_tick(&p.ffb, &b, enabled, command, strength,
                        g_jogcon_ffb_invert ? 1 : 0);
    if (trace && (before.constant != p.ffb.last.constant ||
                  before.spring != p.ffb.last.spring))
        std::fprintf(stdout,
            "psxrecomp ffb: slot=%d jogcon cmd=%u strength=%u constant=%d "
            "spring=%u host=%s\n", s + 1, (unsigned)command, (unsigned)strength,
            (int)p.ffb.last.constant, (unsigned)p.ffb.last.spring,
            p.ffb_haptic.haptic ? "wheel" : "none");
}

static void update_controller_rumble(void) {
    static const bool trace = [] {
        const char* e = std::getenv("PSX_RUMBLE_TRACE");
        return e && e[0] && e[0] != '0';
    }();
    ++g_rumble_vblank;
    for (int s = 0; s < PSX_MAX_PLAYERS; s++) {
        PlayerInput& p = g_players[s];
        update_jogcon_ffb(s, p, trace);
        uint8_t small = 0, large = 0;
        sio_get_pad_rumble(s, &small, &large);
        ri_haptics_set(controller_haptics(), (unsigned)s, 0, (uint16_t)((unsigned)large * 257u),
                        small ? 0xFFFFu : 0u, RI_HAPTIC_HELD, 0, 0);
        uint16_t low = 0, high = 0;
        ri_haptics_values(controller_haptics(), (unsigned)s, g_rumble_vblank, 0, &low, &high);
        if (!small && high) small = 0xFFu;
        large = (uint8_t)(low / 257u);
        ri_haptics_route(controller_haptics(), (unsigned)s,
                         p.handle ? (uint32_t)p.instance + 1u : 0u);
        if (!p.handle) {
            if (trace && (!p.rumble_known || p.rumble_small != small ||
                          p.rumble_large != large))
                std::fprintf(stdout,
                    "psxrecomp rumble: slot=%d small=%u large=%u host=none\n",
                    s + 1, (unsigned)small, (unsigned)large);
            p.rumble_small = small;
            p.rumble_large = large;
            p.rumble_known = true;
            continue;
        }

        const bool changed = !p.rumble_known || p.rumble_small != small ||
                             p.rumble_large != large;
        if (trace && changed) {
            std::fprintf(stdout,
                "psxrecomp rumble: slot=%d small=%u large=%u\n",
                s + 1, (unsigned)small, (unsigned)large);
        }
        p.rumble_small = small;
        p.rumble_large = large;
        p.rumble_known = true;
    }
    ri_haptics_tick(controller_haptics(), g_rumble_vblank, 0, emit_controller_rumble, nullptr);
}

/* Initial wire mode at boot/hotplug. Configuration capability is selected
 * separately, so a DualShock can start digital without becoming a plain pad. */
static int pad_mode_boot_analog(int mode) {
    return (mode == PSXRecompV4::PAD_MODE_ANALOG ||
            mode == PSXRecompV4::PAD_MODE_ANALOG_HOLD) ? 1 : 0;
}

static int pad_type_boot(const PlayerInput& p, int mode) {
    return p.steering_wheel ? SIO_PAD_JOGCON
         : mode == PSXRecompV4::PAD_MODE_NEGCON ? SIO_PAD_NEGCON
         : (pad_mode_boot_analog(mode) ? SIO_PAD_DUALSHOCK : SIO_PAD_DIGITAL);
}

/* Boot/hotplug type for slot s: a registered title pad transform names the
 * type it presents before its first frame; otherwise the device/mode type. */
static int pad_type_boot_for_slot(int s, const PlayerInput& p, int mode) {
    const int initial = mod_pad_transform_initial_type((uint32_t)s);
    return initial >= 0 ? initial : pad_type_boot(p, mode);
}

/* Keyboard mappings can drive both DualShock sticks. Honor the configured
 * mode, including analog-only title locks; multitap policy belongs to the
 * SIO seat below and applies equally to keyboards and physical controllers. */
static int effective_player_mode(const PlayerInput& p) {
    /* A held-analog seat presents an analog DualShock like an analog-locked
     * title; live_pad_mode keeps the Analog button and auto mode off for it. */
    return p.mode == PSXRecompV4::PAD_MODE_ANALOG_HOLD
        ? (int)PSXRecompV4::PAD_MODE_ANALOG : p.mode;
}

/* Local DualShock mode changes are owned by the controller. Explicit title
 * presentation, special peripherals and synchronized input keep their own
 * existing contracts. */
static bool live_pad_mode(int s) {
    const PlayerInput& p = g_players[s];

    return !g_controller_mode_locked && p.mode != PSXRecompV4::PAD_MODE_NEGCON &&
        p.mode != PSXRecompV4::PAD_MODE_ANALOG_HOLD && !p.steering_wheel &&
        !g_mod_controller_policy[s].callback &&
        g_mod_controller_mode_override[s] < 0 &&
        !mod_controller_source_present((uint32_t)s) &&
        mod_pad_transform_initial_type((uint32_t)s) < 0 &&
        !sio_pad_on_multitap(s) && !psx_netplay_active() &&
        !psx_selfcheck_input_locked() && !psx_start_consumer_enabled();
}

static int sampled_pad_mode(int s) {
    /* Configuration packets carry axes too; do not fold those axes into
     * digital buttons while the game is configuring the controller. */
    return sio_get_pad_analog(s) == SIO_PAD_DUALSHOCK || sio_get_pad_config_mode(s)
        ? (int)PSXRecompV4::PAD_MODE_ANALOG
        : (int)PSXRecompV4::PAD_MODE_DIGITAL;
}

/* Pad mode for the SIO seat this sample will drive. Multitap taps stay digital
 * unless the DualShock-on-tap hack (sio_get_multitap_analog) is armed. */
static int effective_player_mode_for_sio(const PlayerInput& p, int sio_slot) {
    if (sio_pad_on_multitap(sio_slot) && !sio_get_multitap_analog())
        return (int)PSXRecompV4::PAD_MODE_DIGITAL;
    return effective_player_mode(p);
}

/* Assert one slot's real SIO profile (connection, config capability) from its
 * device/mode/policy and return the pad mode to present at boot. Used by
 * refresh_player_devices and to restore a port once a mod controller source
 * detaches. dev_here: dev-any-input keeps P1 connected without a device. */
static int assert_sio_pad_profile(int s, bool dev_here) {
    const PlayerInput& p = g_players[s];
    const int mode = effective_player_mode_for_sio(p, s);
    const ModControllerPresentationPolicy& policy = g_mod_controller_policy[s];
    const int boot_mode = live_pad_mode(s) ? (int)PSXRecompV4::PAD_MODE_DIGITAL
        : (policy.callback ? policy.initial_mode : mode);
    sio_set_port_device(s, p.kind == 3 ? SIO_DEVICE_MOUSE :
                           p.kind == 4 ? SIO_DEVICE_GUNCON : SIO_DEVICE_PAD);
    sio_set_pad_connected(s, (p.kind != 0 || dev_here) ? 1 : 0);
    /* A local DualShock stays config-capable while digital. Explicit title
     * locks and mod policies can still select a plain digital controller.
     * Multitap taps retain their separate capability policy. */
    sio_set_pad_config_capable(
        s, policy.callback ? policy.config_capable
                           : (live_pad_mode(s) || p.steering_wheel ||
                              mode != PSXRecompV4::PAD_MODE_DIGITAL));
    return boot_mode;
}

/* Open/close SDL handles so they match g_players, and (re)assert each slot's
 * PSX connection + pad type. Safe to call repeatedly (hotplug, boot).
 * While delay-sync netplay is active, SIO connection/type are owned by
 * psx_netplay (session slots stay plugged); only refresh host SDL handles. */
static void refresh_player_devices(void) {
    struct Presentation {
        int source = -1, device = -1;
        SDL_JoystickID instance = 0;
        bool automatic = false;
    };
    static Presentation presented[PSX_MAX_PLAYERS];
    psx_local_mouse_reset();
    const int netplay = psx_netplay_active();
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
        /* The launcher may change GUID while the old handle remains attached;
         * pure policy covers that and unplug paths with mockable inputs. */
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
        if (netplay || psx_selfcheck_input_locked()) continue;
        {
            bool other_pad = false;
            for (int o = 0; o < PSX_MAX_PLAYERS; ++o)
                if (o != s && g_players[o].kind == 2) other_pad = true;
            if (psx_keyboard_seat_should_adopt_pad(s, p.kind, other_pad,
                                                   netplay != 0)) {
                p.kind = 2;
                p.guid[0] = '\0';
                p.preferred_instance = -1;
                open_player(p, s);
                if (p.handle) {
                    p.adopted_pad = true;
                    std::fprintf(stdout, "psxrecomp runtime: keyboard seat %d "
                                 "adopted controller (instance %d); keyboard "
                                 "binds stay live\n", s + 1, (int)p.instance);
                } else {
                    p.kind = 1;
                }
            }
        }
        const bool automatic = live_pad_mode(s);
        const int device = p.steering_wheel ? SIO_PAD_JOGCON : SIO_PAD_DUALSHOCK;
        /* An unrelated hotplug must not reset another controller's mode. */
        if (automatic && presented[s].automatic && presented[s].source == p.kind &&
            presented[s].device == device && presented[s].instance == p.instance)
            continue;
        presented[s] = { p.kind, device, p.instance, automatic };
        const int boot_mode = assert_sio_pad_profile(s, false);
        if (automatic) { sio_reset_dualshock(s); continue; }
        const int boot_type = pad_type_boot_for_slot(s, p, boot_mode);
        if (boot_type == SIO_PAD_DUALSHOCK || boot_type == SIO_PAD_JOGCON)
            sio_set_pad_config_capable(s, 1);
        const uint8_t released = boot_type == SIO_PAD_NEGCON ? 0 : 0x80;
        sio_set_pad_type(s, boot_type, 0x80, released, released, released);
    }
}

/* Parse a [controller] device string into a player slot:
 *   "none" -> no pad; "keyboard" -> keyboard map; "mouse" -> a PS1 Mouse
 *   driven by the host pointer; otherwise an SDL GUID. */
static void set_player_device(PlayerInput& p, const std::string& dev, int mode) {
    p.mode = mode;
    p.guid[0] = '\0';
    p.adopted_pad = false;
    std::string d = lower_copy(trim_copy(dev));
    if (d.empty() || d == "none") { p.kind = 0; }
    else if (d == "keyboard")     { p.kind = 1; }
    else if (d == "mouse")        { p.kind = 3; }
    else if (d == "guncon")       { p.kind = 4; }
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

/* Stick→button (Digital D-Pad fold): per-axis deadzone. A strong left/right
 * push with a few units of Y drift must NOT fire Up/Down (jump/crouch). Pure
 * radial+sign did that — once mag cleared the circle, every non-zero axis
 * component became a D-Pad bit. Analog stick bytes still use radial rescale
 * in axes_to_pad_pair; this path is digital buttons only. Triggers share the
 * same per-axis threshold. */
static bool controller_source_pressed_h(SDL_GameController* h, const ControllerSource& source,
                                        int deadzone_raw) {
    if (!h) return false;
    const int dz = deadzone_raw > 0 ? deadzone_raw : controller_deadzone;

    uint32_t binding = 0;
    if (source.kind == ControllerSource::Kind::Button && (unsigned)source.id < 32) {
        binding = RI_BUTTON(source.id);
    } else if ((source.kind == ControllerSource::Kind::AxisPositive ||
                source.kind == ControllerSource::Kind::AxisNegative) &&
               (unsigned)source.id < RI_MAX_AXES) {
        binding = RI_AXIS(source.id, source.kind == ControllerSource::Kind::AxisPositive);
    }
    return psx_controller_binding_pressed(h, binding, dz);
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

/* A left/right ANALOG-STICK axis source (LEFTX/LEFTY/RIGHTX/RIGHTY), as opposed
 * to a trigger axis (L2/R2) or a button. The default map folds the left stick
 * onto the D-pad bits (up=dpup,lefty- … right=dpright,leftx+) so the stick works
 * as a D-pad for DIGITAL games. In ANALOG mode that fold is WRONG: the stick
 * already drives the analog axes, and on a real DualShock the stick and D-pad
 * are independent — so a dual-analog game that uses the D-pad as its own control
 * (e.g. Ape Escape's camera rotate) would see phantom D-pad presses from every
 * stick movement, and constant rotation from centre drift. controller_pad_buttons
 * suppresses these sources when the pad presents as analog. Trigger axes and
 * button sources are never suppressed. */
static bool source_is_stick_axis(const ControllerSource& s) {
    if (s.kind != ControllerSource::Kind::AxisPositive &&
        s.kind != ControllerSource::Kind::AxisNegative) return false;
    return s.id == SDL_CONTROLLER_AXIS_LEFTX  || s.id == SDL_CONTROLLER_AXIS_LEFTY ||
           s.id == SDL_CONTROLLER_AXIS_RIGHTX || s.id == SDL_CONTROLLER_AXIS_RIGHTY;
}

/* Build the active-low PSX button word from a controller's input.ini map. When
 * suppress_stick_axes is set (the pad is presenting as analog this frame), the
 * left/right analog-stick axes do NOT contribute button bits — see
 * source_is_stick_axis above. Digital mode passes false, so ls_* stick
 * directions still fold onto the D-pad via fold_bit. */
static uint16_t controller_pad_buttons(const ControllerMap& map,
                                       SDL_GameController* h,
                                       bool suppress_stick_axes,
                                       int deadzone_raw,
                                       uint32_t claimed_buttons = 0) {
    uint16_t buttons = 0xFFFF;  /* all released */
    if (!h) return buttons;
    for (const auto& entry : map) {
        for (const auto& source : entry.sources) {
            if (suppress_stick_axes && source_is_stick_axis(source)) continue;
            /* A host button claimed by a direct shortcut never reaches the
             * guest (psx_hotkey_pad.h). */
            if (claimed_buttons &&
                source.kind == ControllerSource::Kind::Button &&
                source.id >= 0 && source.id < 32 &&
                (claimed_buttons & (1u << source.id)))
                continue;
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

/* Radial deadzone: process a stick's X and Y together so the dead region is a
 * small CIRCLE, not a per-axis square. Travel within controller_deadzone reads
 * centred (0x80/0x80); beyond it the vector MAGNITUDE is rescaled to the full
 * range along the stick's true direction, so diagonals are preserved (a
 * per-axis deadzone snaps diagonals toward the cardinals and feels notchy —
 * bad for directional analog like Ape Escape's net swing). The magnitude is
 * capped at 32767 before rescale so a full-diagonal push (raw mag ~46341) maps
 * to ~0x9E/0x9E per axis — the circular gate a real DualShock stick reports,
 * not 0xFF/0xFF. At dz==0 it reduces to a plain magnitude-preserving map. */
/* Radial deadzone + anti-deadzone in ONE place: psx_stick_to_dualshock
 * (runtime/src/psx_stick.c), the shared implementation master calls. The
 * per-player deadzone is PR #110's; anti_deadzone is master's [controller]
 * setting, which an inlined copy of the maths here silently dropped. */
static void axes_to_pad_pair(int16_t vx, int16_t vy, uint8_t* obx, uint8_t* oby,
                             int deadzone_raw) {
    psx_stick_to_dualshock(vx, vy,
                           deadzone_raw > 0 ? deadzone_raw : controller_deadzone,
                           controller_anti_deadzone, obx, oby);
}

/* Buttons for a player's selected device (0xFFFF = none pressed). `player` is
 * 1..5 — selects which keybinds.ini section drives a keyboard port. */
static uint16_t pad_buttons_for(const PlayerInput& p, int player, bool suppress_stick_axes) {
    if (p.kind == 1) return pad_from_keyboard(player);
    if (p.kind == 2)
        return controller_pad_buttons(controller_map_for(p), p.handle,
                                      suppress_stick_axes, p.deadzone,
                                      player == 1 ? g_p1_claimed_buttons : 0u);
    return 0xFFFF;
}

/* Analog stick bytes (lx,ly,rx,ry) for a player; centred if no live source.
 *
 * The host left stick maps to the LEFT analog axes (variable). The physical
 * D-pad is deliberately NOT folded onto those axes: a real DualShock holds
 * both sticks at 0x80 while the D-pad is pressed, so presenting a direction
 * as a button bit AND a full stick deflection at once is a state no hardware
 * produces. An analog-aware game that reads both sources then acts on one
 * press twice — measured on Legend of Mana's land-placement cursor, which
 * stepped two entries per tap in pinned-ANALOG and exactly one in DIGITAL.
 *
 * A game whose movement reads only the stick magnitude (e.g. Tomba) can opt
 * into a game-owned presentation policy. That policy may flip the pad to
 * digital on D-pad input so the game runs its own D-pad path, without ever
 * presenting the impossible both-at-once state.
 *
 * The keyboard branch is unaffected: psx_keybinds_sticks maps that player's
 * bound stick-direction keys onto the axes, which is their only stick
 * source. */
static void pad_sticks_for(const PlayerInput& p, int player, uint8_t out[4]) {
    out[0] = out[1] = out[2] = out[3] = 0x80;
    if (p.kind == 1) {
        /* Keyboard analog: the configurable left/right stick-direction binds
         * (default = arrow keys on the LEFT stick; RIGHT stick unbound), so the
         * old keyboard analog behaviour is preserved unless the user rebinds.
         * Without input focus the sticks stay centred. */
        if (!host_hotkey_input_focused()) return;
        const Uint8* keys = SDL_GetKeyboardState(NULL);
        psx_keybinds_sticks(keys, player, out);
        return;
    }
    if (p.kind == 2 && p.handle) {
        const ControllerMap& map = controller_map_for(p);
        auto find_entry = [&](const char* name) -> const PsxButtonMap* {
            for (const auto& e : map)
                if (std::strcmp(e.ini_name, name) == 0) return &e;
            return nullptr;
        };
        /* Default left/right stick axis layout → smooth radial deadzone path.
         * Any remapped stick direction falls back to discrete full deflection. */
        auto sticks_default_axes = [&](const char* up, const char* down,
                                       const char* left, const char* right,
                                       SDL_GameControllerAxis ax,
                                       SDL_GameControllerAxis ay) -> bool {
            auto is_axis = [&](const char* n, int axis_id, ControllerSource::Kind k) {
                const PsxButtonMap* e = find_entry(n);
                if (!e || e->sources.size() != 1) return false;
                const auto& s = e->sources[0];
                return s.kind == k && s.id == axis_id;
            };
            return is_axis(up, ay, ControllerSource::Kind::AxisNegative) &&
                   is_axis(down, ay, ControllerSource::Kind::AxisPositive) &&
                   is_axis(left, ax, ControllerSource::Kind::AxisNegative) &&
                   is_axis(right, ax, ControllerSource::Kind::AxisPositive);
        };
        auto apply_discrete_stick = [&](const char* up, const char* down,
                                        const char* left, const char* right,
                                        uint8_t* bx, uint8_t* by) {
            *bx = *by = 0x80;
            auto pressed = [&](const char* n) {
                const PsxButtonMap* e = find_entry(n);
                if (!e) return false;
                for (const auto& s : e->sources)
                    if (controller_source_pressed_h(p.handle, s, p.deadzone))
                        return true;
                return false;
            };
            if (pressed(left))  *bx = 0x00;
            if (pressed(right)) *bx = 0xFF;
            if (pressed(up))    *by = 0x00;
            if (pressed(down))  *by = 0xFF;
        };

        if (sticks_default_axes("ls_up", "ls_down", "ls_left", "ls_right",
                                SDL_CONTROLLER_AXIS_LEFTX, SDL_CONTROLLER_AXIS_LEFTY)) {
            axes_to_pad_pair(SDL_GameControllerGetAxis(p.handle, SDL_CONTROLLER_AXIS_LEFTX),
                             SDL_GameControllerGetAxis(p.handle, SDL_CONTROLLER_AXIS_LEFTY),
                             &out[0], &out[1], p.deadzone);
        } else {
            apply_discrete_stick("ls_up", "ls_down", "ls_left", "ls_right",
                                 &out[0], &out[1]);
        }
        if (sticks_default_axes("rs_up", "rs_down", "rs_left", "rs_right",
                                SDL_CONTROLLER_AXIS_RIGHTX, SDL_CONTROLLER_AXIS_RIGHTY)) {
            axes_to_pad_pair(SDL_GameControllerGetAxis(p.handle, SDL_CONTROLLER_AXIS_RIGHTX),
                             SDL_GameControllerGetAxis(p.handle, SDL_CONTROLLER_AXIS_RIGHTY),
                             &out[2], &out[3], p.deadzone);
        } else {
            apply_discrete_stick("rs_up", "rs_down", "rs_left", "rs_right",
                                 &out[2], &out[3]);
        }
    }
}

/* Controller-policy facts exposed to trusted game-owned plugins. The runtime
 * samples host devices and SIO delivery; the plugin decides only whether that
 * sample should present as analog or digital. */
static bool controller_stick_active(SDL_GameController* handle, int deadzone) {
    if (!handle) return false;
    const double lx =
        SDL_GameControllerGetAxis(handle, SDL_CONTROLLER_AXIS_LEFTX);
    const double ly =
        SDL_GameControllerGetAxis(handle, SDL_CONTROLLER_AXIS_LEFTY);
    const double dz = (double)(deadzone > 0 ? deadzone : controller_deadzone);
    return std::sqrt(lx * lx + ly * ly) > dz;
}
static bool controller_mapped_dpad_active(const PlayerInput& p,
                                          SDL_GameController* handle,
                                          int deadzone) {
    if (!handle) return false;
    const uint16_t buttons =
        controller_pad_buttons(controller_map_for(p), handle,
                               true, deadzone);
    return ((uint16_t)~buttons & 0x00F0u) != 0;
}
/* Which input sources may drive ONE pad slot this frame.
 *
 * This exists because the answer is consumed in three places — the button
 * merge, the mod presentation policy, and the analog stick fold —
 * and those three used to compute it independently. Whenever they disagreed,
 * a source could assert a button without the policy detector seeing it,
 * leaving the pad reporting D-pad presses while still presenting ANALOG: the
 * exact failure a policy callback may exist to prevent, and silent when it
 * happens. Deriving all three from one predicate makes that desync
 * structurally impossible rather than merely fixed once.
 *
 * Changing input-routing POLICY is therefore a change to this function alone
 * (e.g. whether keybinds stay live alongside a routed gamepad), not a change
 * to three separate conditions that must be kept in step by hand. */
struct PadSources {
    bool device;    /* the slot's own assigned device (keyboard or controller) */
    bool keybinds;  /* keybinds.ini keyboard/mouse binds for this player       */
    bool all_pads;  /* every connected controller (dev-any-input)              */
};

/* Steam Desktop Configuration echo guard. Started outside Steam, a physical
 * Valve pad (Steam Controller, Deck) reaches SDL through HIDAPI as a normal
 * gamepad, while the Steam client keeps applying its Desktop layout to the
 * same press: B = Escape (menu), Back = Tab (turbo), A = Enter (Start),
 * D-pad = arrows, triggers = mouse clicks. While P1's own Valve pad has input
 * held (plus a short trailing window for the key-up), keyboard and mouse
 * input is that echo and is dropped. A keyboard-only player, any other pad
 * and Steam Input's virtual pad (a Steam launch) are unaffected. */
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
/* Event-level half of the guard: key and mouse-button presses that Steam
 * synthesizes never reach the in-game menu (Escape) or the overlay. Releases
 * pass so no consumer is left with a stuck key. */
static bool steam_desktop_echo_event(const SDL_Event& ev) {
    if (ev.type != SDL_KEYDOWN && ev.type != SDL_MOUSEBUTTONDOWN) return false;
    return steam_desktop_echo_guard();
}

static PadSources pad_sources_for(const PlayerInput& p, bool dev_here) {
    PadSources s;
    s.device   = (p.kind != 0);
    /* Keybinds are ALWAYS live, including alongside a routed gamepad: that is
     * the whole point of binding a mouse button for aiming while holding a
     * pad. Routing a player to a controller used to discard every
     * keybinds.ini/mouse bind silently.
     *
     * Widening this ONE line is safe precisely because every consumer reads
     * it — the button merge, mod policy detectors and the stick
     * fold all learn about the keyboard in the same instant. Widening the
     * button merge alone (the original shape of this change) let a keyboard
     * D-pad press assert the D-pad bits while policy detection never saw
     * them, leaving a policy-driven pad reporting D-pad input while still
     * presenting ANALOG.
     *
     * The PSX pad word is active-low and the merge is an AND, so an unpressed
     * source is a no-op: a pad-only player is unaffected. kind==1 already
     * consumes the binds through pad_buttons_for/pad_sticks_for, and applying
     * them twice is idempotent. */
    (void)dev_here;
    /* ...except Steam's desktop-layout echo of P1's own Valve pad. */
    s.keybinds = !(&p == &g_players[0] && steam_desktop_echo_guard());
    /* sfex2p-port: a seat set to a controller is that controller's alone.
     * Every seat defaults to the same keyboard map, so with P1 on a pad and
     * P2 on the keyboard each key drove both players. The keyboard stays
     * live for a keyboard seat that adopted a pad, and comes back when the
     * seat's controller is unplugged. */
    if (p.kind == 2 && !p.adopted_pad && p.handle) s.keybinds = false;
    s.all_pads = dev_here;
    return s;
}

static bool controller_policy_stick_active(const PlayerInput& p,
                                           const PadSources& src) {
    if (src.device && p.kind == 2 &&
        controller_stick_active(p.handle, p.deadzone)) return true;
    if (src.all_pads) {
        const int n = SDL_NumJoysticks();
        for (int i = 0; i < n; i++) {
            if (!SDL_IsGameController(i)) continue;
            const SDL_JoystickID inst = SDL_JoystickGetDeviceInstanceID(i);
            SDL_GameController* handle =
                SDL_GameControllerFromInstanceID(inst);
            if (!handle) handle = SDL_GameControllerOpen(i);
            if (controller_stick_active(handle, controller_deadzone)) return true;
        }
    }
    return false;
}
static bool controller_policy_dpad_active(const PlayerInput& p, int player,
                                          const PadSources& src) {
    if (src.device && p.kind == 2 &&
        controller_mapped_dpad_active(p, p.handle, p.deadzone)) return true;
    if (src.all_pads) {
        const int n = SDL_NumJoysticks();
        for (int i = 0; i < n; i++) {
            if (!SDL_IsGameController(i)) continue;
            const SDL_JoystickID inst = SDL_JoystickGetDeviceInstanceID(i);
            SDL_GameController* handle =
                SDL_GameControllerFromInstanceID(inst);
            if (!handle) handle = SDL_GameControllerOpen(i);
            if (!handle) continue;
            PlayerInput tmp;
            tmp.kind = 2;
            SDL_JoystickGUID g = SDL_JoystickGetDeviceGUID(i);
            SDL_JoystickGetGUIDString(g, tmp.guid, (int)sizeof(tmp.guid));
            if (controller_mapped_dpad_active(tmp, handle,
                                              controller_deadzone))
                return true;
        }
    }
    if (src.keybinds && host_hotkey_input_focused()) {
        const Uint8* keys = SDL_GetKeyboardState(NULL);
        if (psx_keybinds_dpad_active(keys, player)) return true;
    }
    return false;
}

static int controller_policy_resolve_mode(
    int slot, int player, int configured_mode, const PadSources& src,
    const PlayerInput& p, uint16_t buttons, const uint8_t st[4]) {
    ModControllerPresentationPolicy& policy = g_mod_controller_policy[slot];
    if (!policy.callback)
        return configured_mode;

    const uint32_t current_mode =
        configured_mode == PSXRecompV4::PAD_MODE_DIGITAL
            ? (uint32_t)PSX_MOD_CONTROLLER_DIGITAL
            : (uint32_t)PSX_MOD_CONTROLLER_ANALOG;
    PSXModControllerInput input{};
    input.struct_size = sizeof(input);
    input.player = (uint32_t)player;
    input.sio_slot = (uint32_t)slot;
    input.configured_mode = current_mode;
    input.current_mode = current_mode;
    input.stick_active = controller_policy_stick_active(p, src) ? 1u : 0u;
    input.dpad_active = controller_policy_dpad_active(p, player, src) ? 1u : 0u;
    input.buttons = buttons;
    input.lx = st[0];
    input.ly = st[1];
    input.rx = st[2];
    input.ry = st[3];

    const uint32_t requested = policy.callback(&input);
    if (requested == (uint32_t)PSX_MOD_CONTROLLER_ANALOG)
        return PSXRecompV4::PAD_MODE_ANALOG;
    if (requested == (uint32_t)PSX_MOD_CONTROLLER_DIGITAL)
        return PSXRecompV4::PAD_MODE_DIGITAL;
    std::fprintf(stderr,
        "psxrecomp: mod controller policy returned invalid mode %u "
        "(player %u)\n",
        (unsigned)requested, (unsigned)player);
    return configured_mode;
}

static int controller_policy_resolve_override_mode(
    int slot, int player, int configured_mode, uint16_t buttons,
    const uint8_t st[4], bool stick_live, bool dpad_live) {
    ModControllerPresentationPolicy& policy = g_mod_controller_policy[slot];
    if (!policy.callback)
        return configured_mode;

    const uint32_t current_mode =
        configured_mode == PSXRecompV4::PAD_MODE_DIGITAL
            ? (uint32_t)PSX_MOD_CONTROLLER_DIGITAL
            : (uint32_t)PSX_MOD_CONTROLLER_ANALOG;
    PSXModControllerInput input{};
    input.struct_size = sizeof(input);
    input.player = (uint32_t)player;
    input.sio_slot = (uint32_t)slot;
    input.configured_mode = current_mode;
    input.current_mode = current_mode;
    input.stick_active = stick_live ? 1u : 0u;
    input.dpad_active = dpad_live ? 1u : 0u;
    input.buttons = buttons;
    input.lx = st[0];
    input.ly = st[1];
    input.rx = st[2];
    input.ry = st[3];

    const uint32_t requested = policy.callback(&input);
    if (requested == (uint32_t)PSX_MOD_CONTROLLER_ANALOG)
        return PSXRecompV4::PAD_MODE_ANALOG;
    if (requested == (uint32_t)PSX_MOD_CONTROLLER_DIGITAL)
        return PSXRecompV4::PAD_MODE_DIGITAL;
    std::fprintf(stderr,
        "psxrecomp: mod controller policy returned invalid mode %u "
        "(player %u)\n",
        (unsigned)requested, (unsigned)player);
    return configured_mode;
}

/* Sample each player's live device state into the matching SIO pad slot.
 * override >= 0 forces port-1 buttons (debug-server input injection). Called
 * once at cycle start (covers the turbo/FMV-skip paths that present nothing)
 * and, when g_low_latency_input is set, AGAIN after the pacer wait so the next
 * CPU frame reads near-fresh input instead of input ~one frame stale.
 *
 * A game-owned presentation policy may auto-switch DualShock<->digital from
 * the most-recent input so the game runs its own analog or digital path. */
/* Dev input mode: while enabled, Player 1 is driven by the keyboard AND EVERY
 * connected game controller, all merged together (active-low AND) onto the P1 pad
 * word — so a tester can navigate P1 from whatever is plugged in (keyboard, the
 * launcher-assigned pad, or any other controller) with no reconfiguration. The P1
 * pad TYPE is left unchanged: a launcher-assigned analog DualShock still presents
 * as analog (so the game's analog input path / SIO handshake cadence is preserved
 * exactly), and merged sources only contribute button/stick STATE, never a type
 * downgrade. This diagnostic convenience must never alter normal player input:
 * strict single-device-per-port routing is the default, and PSX_DEV_INPUT must
 * be explicitly set to 1/true/yes/on to enable the merge. */
static bool dev_any_input_enabled() {
    static int cached = -1;
    if (cached < 0) {
        const char* e = std::getenv("PSX_DEV_INPUT");
        const std::string value = lower_copy(trim_copy(e ? e : ""));
        cached = (value == "1" || value == "true" ||
                  value == "yes" || value == "on") ? 1 : 0;
    }
    return cached != 0;
}

/* Merge (active-low AND) the button words of every connected game controller.
 * Handles are resolved from SDL's already-open set when possible and opened once
 * on first sight otherwise (kept open for the process lifetime; if a slot later
 * closes a shared device this self-heals by reopening next frame). This does NOT
 * disturb per-slot routing — SDL returns the same handle for an already-open
 * device, so reads are shared and harmless. */
static uint16_t dev_all_controllers_buttons(bool suppress_stick_axes) {
    uint16_t btn = 0xFFFF;
    const int n = SDL_NumJoysticks();
    for (int i = 0; i < n; i++) {
        if (!SDL_IsGameController(i)) continue;
        SDL_JoystickID inst = SDL_JoystickGetDeviceInstanceID(i);
        SDL_GameController* h = SDL_GameControllerFromInstanceID(inst);
        if (!h) h = SDL_GameControllerOpen(i);   /* open once; SDL keeps it */
        if (!h) continue;
        PlayerInput tmp;
        tmp.kind = 2;
        {
            SDL_JoystickGUID g = SDL_JoystickGetDeviceGUID(i);
            SDL_JoystickGetGUIDString(g, tmp.guid, (int)sizeof(tmp.guid));
        }
        btn &= controller_pad_buttons(controller_map_for(tmp), h,
                                      suppress_stick_axes, controller_deadzone);
    }
    return btn;
}

/* Fold the first live (non-neutral) left/right stick from ANY connected
 * controller into st[] (lx,ly,rx,ry). Lets an analog-mode P1 steer from
 * whatever pad is plugged in, not only the launcher-assigned one. Only axes
 * that read past the deadzone override; a neutral pad leaves st[] untouched. */
static void dev_any_controller_sticks(uint8_t st[4]) {
    const int n = SDL_NumJoysticks();
    for (int i = 0; i < n; i++) {
        if (!SDL_IsGameController(i)) continue;
        SDL_JoystickID inst = SDL_JoystickGetDeviceInstanceID(i);
        SDL_GameController* h = SDL_GameControllerFromInstanceID(inst);
        if (!h) h = SDL_GameControllerOpen(i);
        if (!h) continue;
        uint8_t lx, ly, rx, ry;
        axes_to_pad_pair(SDL_GameControllerGetAxis(h, SDL_CONTROLLER_AXIS_LEFTX),
                         SDL_GameControllerGetAxis(h, SDL_CONTROLLER_AXIS_LEFTY),
                         &lx, &ly, controller_deadzone);
        axes_to_pad_pair(SDL_GameControllerGetAxis(h, SDL_CONTROLLER_AXIS_RIGHTX),
                         SDL_GameControllerGetAxis(h, SDL_CONTROLLER_AXIS_RIGHTY),
                         &rx, &ry, controller_deadzone);
        if (lx != 0x80 || ly != 0x80) { st[0] = lx; st[1] = ly; }
        if (rx != 0x80 || ry != 0x80) { st[2] = rx; st[3] = ry; }
    }
}

static void savestate_input_guard_arm(void) {
    psx_local_mouse_reset();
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

/* Debug-server input injection: drive the SAME pad model as a physical
 * device. The old path set only the button word and returned, which left the
 * pad type/sticks at whatever the real device last was. A policy-driven P1
 * could stay analog, so injected D-pad bits never moved games that read the
 * stick in analog mode (menus reacted, walking didn't). Injected D-pad reads
 * as D-pad activity, an injected stick override reads as stick activity, and
 * the resolved type goes through the same coherent request channel as real
 * sampling — never slammed mid-
 * handshake (the v0.5.0 phantom-input lesson). */
/* Debug-server set_input stick axes, pad_type and connected: always on in
 * debug-tools builds. Lean (PSX_NO_DEBUG_TOOLS) builds keep only the button
 * word unless PSX_X_INPUT_INJECT_FULL=1 (one boot line says ON/OFF), so
 * scripted runs on a release-style build can drive the analog sticks and plug
 * port 1 on a copy with no host pad. */

static bool inject_full_enabled() {
    static int on = -1;
    if (on < 0) {
        const char* e = std::getenv("PSX_X_INPUT_INJECT_FULL");
        on = (e && e[0] == '1') ? 1 : 0;
        std::fprintf(stderr, "[inject] debug-server stick/type/connected injection %s (PSX_X_INPUT_INJECT_FULL)\n",
                     on ? "ON" : "OFF");
    }
    return on != 0;
}

static int inject_axis_override(uint8_t st[4]) {
    return inject_full_enabled() ? debug_server_get_axis_override(st) : 0;
}
static int inject_pad_type_override() {
    return inject_full_enabled() ? debug_server_get_pad_type_override() : -1;
}
static int inject_pad_connected_override(int slot) {
    return inject_full_enabled() ? debug_server_get_pad_connected_override(slot) : -1;
}
static bool s_debug_profile_injected[2]{};
static void restore_input_override_profile(int slot) {
    if (!s_debug_profile_injected[slot]) return;
    assert_sio_pad_profile(slot, slot == 0 && dev_any_input_enabled());
    s_debug_profile_injected[slot] = false;
}
static void apply_input_override_to_sio(int override_word) {
    if (inject_pad_type_override() < 0 &&
        inject_pad_connected_override(0) < 0)
        restore_input_override_profile(0);
    else
        s_debug_profile_injected[0] = true;
    PlayerInput& p = g_players[0];
    const uint16_t w = (uint16_t)override_word;
    sio_set_pad_state_slot(0, w);

    uint8_t st[4] = { 0x80, 0x80, 0x80, 0x80 };
    int axes = 0;
    axes = inject_axis_override(st);
    const bool stick_live = axes != 0 && (st[0] != 0x80 || st[1] != 0x80 ||
                                          st[2] != 0x80 || st[3] != 0x80);
    const bool dpad_live  = ((uint16_t)~w & 0x00F0u) != 0;   /* up/right/down/left */

    /* Prefer the configured seat mode (incl. game.toml lock_mode / settings
     * p1_mode). Falling back to DIGITAL when kind==0 made DualShock-locked
     * titles (Ape Escape) ignore debug-server injection in headless runs. */
    /* A local DualShock seat powers on digital and flips to analog only when
     * the game sends the config/set-mode command (real hardware). Injected
     * pads follow the live-controller contract: the SIO type stays game-owned,
     * so scripted input never presents ID 0x73 before the game asked for it
     * (the BIOS shell ignores such a pad). */
    bool game_owned_type = live_pad_mode(0);
    game_owned_type = game_owned_type && inject_pad_type_override() < 0;
    int mode;
    if (game_owned_type)              mode = sampled_pad_mode(0);
    else if (p.kind != 0)             mode = effective_player_mode(p);
    else if (dev_any_input_enabled()) mode = (int)PSXRecompV4::PAD_MODE_ANALOG;
    else                              mode = effective_player_mode(p);

    const int effective_mode = controller_policy_resolve_override_mode(
        0, 1, mode, w, st, stick_live, dpad_live);
    int eff_analog =
        effective_mode == (int)PSXRecompV4::PAD_MODE_ANALOG ? 1 : 0;
    const int debug_type = inject_pad_type_override();
    if (debug_type == SIO_PAD_DUALSHOCK || debug_type == SIO_PAD_JOGCON)
        eff_analog = 1;
    /* Injected input only (set_input / dev routing): fold the injected D-pad
     * word onto the left stick so stick-only menu/move paths respond to a
     * button-bit injection that has no physical stick behind it.
     *
     * This is NOT hardware behaviour -- a real DualShock keeps its sticks at
     * 0x80 while the D-pad is held -- and a game reading both sources will
     * act on one injected press twice. It is kept only because injection has
     * no other way to steer such a game; the equivalent fold for physical
     * controllers was removed (see pad_sticks_for) after it was measured
     * double-stepping Legend of Mana's land-placement cursor. */
    if (eff_analog &&
        effective_mode == (int)PSXRecompV4::PAD_MODE_ANALOG && !stick_live) {
        if ((uint16_t)(~w & 0x0010u)) st[1] = 0x00; /* Up */
        if ((uint16_t)(~w & 0x0040u)) st[1] = 0xFF; /* Down */
        if ((uint16_t)(~w & 0x0080u)) st[0] = 0x00; /* Left */
        if ((uint16_t)(~w & 0x0020u)) st[0] = 0xFF; /* Right */
    }
    if (!eff_analog) { st[0] = st[1] = st[2] = st[3] = 0x80; }
    sio_set_pad_sticks(0, st[0], st[1], st[2], st[3]);
    int injected_type = p.steering_wheel ? SIO_PAD_JOGCON
                                         : (eff_analog ? SIO_PAD_DUALSHOCK
                                                       : SIO_PAD_DIGITAL);
    if (debug_type >= SIO_PAD_DIGITAL && debug_type <= SIO_PAD_JOGCON) {
        injected_type = debug_type;
        sio_set_pad_config_capable(0, injected_type != SIO_PAD_DIGITAL);
    }
    if (!game_owned_type) sio_request_pad_type(0, injected_type);
    const int debug_connected = inject_pad_connected_override(0);
    if (debug_connected >= 0) sio_set_pad_connected(0, debug_connected);
    psx_selfcheck_note_pad(0, w, st[0], st[1], st[2], st[3],
                           (uint8_t)injected_type);
}

/* Capture one SIO slot's PHYSICAL host pad into a netplay/local blob. Returns
 * 1 if a device (or dev-any P1) is present; 0 leaves *out as released/
 * disconnected. `guarded` (savestate input guard) delivers neutral buttons and
 * sticks but still resolves presence/type. No mouse or source side effects:
 * those are layered on top by pad_ext_resolve(). */
/* Debug host-pad layer (set_input {"layer":"host"}): a virtual P1 gamepad. */
static int host_pad_layer(uint16_t* buttons, uint8_t st[4], uint8_t* lt,
                          uint8_t* rt) {

    /* Core TCP input remains available in explicitly opted-in release QA.
     * Headless shortcut/capture checks need the same virtual controller. */
    return g_headless ? debug_server_get_host_pad(buttons, st, lt, rt) : 0;

}

/* The host layer's PSX word expressed as the Xbox-layout SDL buttons a
 * default-mapped gamepad would press (L2/R2 are trigger axes). */
static const struct { int sdl; uint16_t psx; } kHostLayerButtons[] = {
    { SDL_CONTROLLER_BUTTON_A, PAD_CROSS },
    { SDL_CONTROLLER_BUTTON_B, PAD_CIRCLE },
    { SDL_CONTROLLER_BUTTON_X, PAD_SQUARE },
    { SDL_CONTROLLER_BUTTON_Y, PAD_TRIANGLE },
    { SDL_CONTROLLER_BUTTON_BACK, PAD_SELECT },
    { SDL_CONTROLLER_BUTTON_START, PAD_START },
    { SDL_CONTROLLER_BUTTON_LEFTSTICK, PAD_L3 },
    { SDL_CONTROLLER_BUTTON_RIGHTSTICK, PAD_R3 },
    { SDL_CONTROLLER_BUTTON_LEFTSHOULDER, PAD_L1 },
    { SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, PAD_R1 },
    { SDL_CONTROLLER_BUTTON_DPAD_UP, PAD_UP },
    { SDL_CONTROLLER_BUTTON_DPAD_DOWN, PAD_DOWN },
    { SDL_CONTROLLER_BUTTON_DPAD_LEFT, PAD_LEFT },
    { SDL_CONTROLLER_BUTTON_DPAD_RIGHT, PAD_RIGHT },
};

static uint32_t host_layer_sdl_held(uint16_t word) {
    uint32_t held = 0;
    for (const auto& b : kHostLayerButtons)
        if ((word & b.psx) == 0) held |= 1u << b.sdl;
    return held;
}

static uint16_t host_layer_release_claimed(uint16_t word, uint32_t claimed) {
    for (const auto& b : kHostLayerButtons)
        if (claimed & (1u << b.sdl)) word |= b.psx;
    return word;
}

/* Stage 1 for P1 while the host layer is armed: buttons less any claimed
 * shortcut button; DualShock with the layer's sticks unless P1 is digital
 * (host_view, the transform's host pad: the sticks in either mode). A digital
 * P1 folds the left stick onto the D-pad like a default-mapped controller
 * (psx_stick_fold.h), so a digital-only game moves from the stick here too. */
static int capture_host_layer_pad(PsxNetPad* out, uint16_t word,
                                  const uint8_t st[4], bool guarded,
                                  bool host_view, int present_sio_slot = 0) {
    const int present = present_sio_slot >= 0 && present_sio_slot < PSX_MAX_PLAYERS
        ? present_sio_slot : 0;
    const int mode = live_pad_mode(present) ? sampled_pad_mode(present)
        : effective_player_mode_for_sio(g_players[0], present);
    const bool analog = mode != PSXRecompV4::PAD_MODE_DIGITAL;
    const bool sticks = analog || host_view;
    out->buttons = host_layer_release_claimed(word, g_p1_claimed_buttons);
    if (!analog && !host_view)
        out->buttons = psx_fold_left_stick_to_dpad(out->buttons, st[0], st[1],
                                                   kDefaultDeadzoneRaw);
    out->lx = sticks ? st[0] : 0x80; out->ly = sticks ? st[1] : 0x80;
    out->rx = sticks ? st[2] : 0x80; out->ry = sticks ? st[3] : 0x80;
    out->analog = analog ? SIO_PAD_DUALSHOCK : SIO_PAD_DIGITAL;
    out->connected = 1;
    if (guarded) {
        out->buttons = 0xFFFFu;
        out->lx = out->ly = out->rx = out->ry = 0x80u;
    }
    return 1;
}

/* host_view: the port's host pad before presentation, for a title pad
 * transform (PadExtHooks.host_pad): real sticks and buttons without the
 * digital stick->D-pad fold, whatever the configured mode; type unchanged. */
static int capture_pad_slot_view(int s, PsxNetPad* out, bool guarded,
                                 bool host_view) {
    if (!out) return 0;
    /* An open overlay menu owns the controls: the game sees released pads. */
    if (psx_host_ui_capture_active()) guarded = true;
    out->buttons = 0xFFFFu;
    out->lx = out->ly = out->rx = out->ry = 0x80u;
    out->analog = 0;
    out->connected = 0;

    if (s == 0) {
        uint16_t host_word;
        uint8_t host_st[4], host_lt, host_rt;
        if (host_pad_layer(&host_word, host_st, &host_lt, &host_rt))
            return capture_host_layer_pad(out, host_word, host_st, guarded,
                                          host_view);
    }

    PlayerInput& p = g_players[s];
    const int  player  = s + 1;             /* keybinds.ini section (1..5) */
    /* Opt-in dev merge: P1 is driven by the keyboard AND every connected
     * controller (PSX_DEV_INPUT=1). Default is strict per-slot routing. */
    const bool dev_here = (dev_any_input_enabled() && s == 0);
    if ((p.kind == 0 && !dev_here) || p.kind == 3 || p.kind == 4) return 0;

    /* Mapping follows the live controller mode for ordinary local play. */
    /* One source set, consumed by the presentation policy, the button merge and the
     * stick fold below — see pad_sources_for(). */
    const PadSources src = pad_sources_for(p, dev_here);

    const int mode = live_pad_mode(s) ? sampled_pad_mode(s)
        : effective_player_mode_for_sio(p, s);
    uint8_t st[4] = { 0x80, 0x80, 0x80, 0x80 };
    if ((mode == PSXRecompV4::PAD_MODE_ANALOG || mode == PSXRecompV4::PAD_MODE_NEGCON) || p.steering_wheel ||
        g_mod_controller_policy[s].callback || host_view) {
        pad_sticks_for(p, player, st);
    }
    const uint16_t policy_buttons =
        src.device ? pad_buttons_for(p, player, true) : (uint16_t)0xFFFF;
    const int effective_mode = controller_policy_resolve_mode(
        s, player, mode, src, p, policy_buttons, st);
    const int eff_analog =
        (effective_mode == PSXRecompV4::PAD_MODE_ANALOG || effective_mode == PSXRecompV4::PAD_MODE_NEGCON) ? 1 : 0;
    int frame_type = p.steering_wheel ? SIO_PAD_JOGCON
                   : effective_mode == PSXRecompV4::PAD_MODE_NEGCON ? SIO_PAD_NEGCON
                   : (eff_analog ? SIO_PAD_DUALSHOCK : SIO_PAD_DIGITAL);

    if (guarded) {
        out->buttons = 0xFFFFu;
        out->lx = out->ly = out->rx = out->ry = 0x80u;
        if(frame_type==SIO_PAD_NEGCON) out->ly=out->rx=out->ry=0;
        out->analog = (uint8_t)frame_type;
        out->connected = 1;
        return 1;
    }

    /* Buttons: merge the assigned device with the keyboard (PSX pad word is
     * active-low, so AND combines "pressed on either source"). In dev mode P1
     * also folds in the keyboard binds and EVERY connected controller. When the
     * pad presents as ANALOG this frame (eff_analog), the left/right analog-
     * stick axes are suppressed as button sources so the stick drives ONLY the
     * analog axes — the D-pad bits then come solely from the physical D-pad,
     * exactly as on a real DualShock. This is what stops a dual-analog game's
     * D-pad control (Ape Escape's camera rotate) from being spun by stick
     * movement or centre drift. Digital mode keeps the stick->D-pad fold. */
    const bool suppress_stick = (eff_analog != 0) || p.steering_wheel ||
                                host_view;
    uint16_t btn = src.device ? pad_buttons_for(p, player, suppress_stick)
                              : (uint16_t)0xFFFF;
    /* kind==1 already consumed the binds inside pad_buttons_for — ANDing the
     * same word twice is idempotent, so this stays a plain source check. */
    if (src.keybinds)
        btn &= pad_from_keyboard(player);
    if (src.all_pads)
        btn &= dev_all_controllers_buttons(suppress_stick);

    /* Analog axes. ANALOG and plugin-selected analog feed the raw stick only;
     * the D-pad is never folded in, matching a real DualShock, which keeps
     * its sticks centred while the D-pad is held. DIGITAL leaves the axes
     * centred. */
    /* Stick fold, driven by the SAME source set as the buttons above: whatever
     * may press a button may also steer. kind==1 already folded its binds
     * inside pad_sticks_for; psx_keybinds_sticks only widens a deflection, so
     * applying it twice is idempotent. */
    if (eff_analog || host_view) {
        if (src.keybinds && host_hotkey_input_focused()) {
            const Uint8* keys = SDL_GetKeyboardState(NULL);
            psx_keybinds_sticks(keys, player, st);
        }
        if (src.all_pads)
            dev_any_controller_sticks(st);
    }
    if (!eff_analog && !p.steering_wheel && !host_view) {
        st[0] = st[1] = st[2] = st[3] = 0x80;
    }

    if(frame_type==SIO_PAD_NEGCON) {
        int r=0,l=0;
        if(p.kind==2 && p.handle) {
            r=SDL_GameControllerGetAxis(p.handle,SDL_CONTROLLER_AXIS_TRIGGERRIGHT);
            l=SDL_GameControllerGetAxis(p.handle,SDL_CONTROLLER_AXIS_TRIGGERLEFT);
        }
        st[1]=(btn&0x0400u)?0:255;
        st[2]=(btn&0x4000u)?(uint8_t)(r<=0?0:r>=32767?255:(r*255+16383)/32767):255;
        st[3]=(btn&0x8000u)?(uint8_t)(l<=0?0:l>=32767?255:(l*255+16383)/32767):255;
    }
    out->buttons = btn;
    out->lx = st[0]; out->ly = st[1]; out->rx = st[2]; out->ry = st[3];
    if (psx_host_ui_capture_active()) {
        /* Overlay open during netplay: publish "nothing pressed", which every
         * peer simulates identically. */
        out->buttons = 0xFFFFu;
        out->lx = out->ly = out->rx = out->ry = 0x80u;
        if (frame_type == SIO_PAD_NEGCON) out->ly = out->rx = out->ry = 0;
    }
    out->analog = (uint8_t)frame_type;
    out->connected = 1;
    return 1;
}

static int capture_pad_slot(int s, PsxNetPad* out, bool guarded) {
    return capture_pad_slot_view(s, out, guarded, false);
}

/* Netplay-only capture: assigned PlayerInput for this slot only. Never merges
 * keyboard-all / all-controllers (dev_any_input). Same pad-mode / stick rules
 * as capture_pad_slot otherwise. present_sio_slot is the delay-sync seat this
 * blob will publish to (may differ from host card `s` on guests). */
static int capture_pad_slot_exclusive(int s, PsxNetPad* out, int present_sio_slot) {
    if (!out) return 0;
    out->buttons = 0xFFFFu;
    out->lx = out->ly = out->rx = out->ry = 0x80u;
    out->analog = 0;
    out->connected = 0;

    /* An explicit virtual host device follows the same local-device -> session
     * seat route as a physical controller. It is not a simulation SIO override. */
    if (s == 0) {
        uint16_t word;
        uint8_t sticks[4], lt, rt;
        if (host_pad_layer(&word, sticks, &lt, &rt))
            return capture_host_layer_pad(out, word, sticks, false, false,
                                          present_sio_slot);
    }

    PlayerInput& p = g_players[s];
    const int  player  = s + 1;             /* keybinds.ini section (1..5) */
    const bool dev_here = false;
    if (p.kind == 0) return 0;  /* no device in this port */
    if (p.kind == 3 || p.kind == 4) return 0; /* netplay carries pads only */

    /* Same predicate as capture_pad_slot, with dev-any-input disabled:
     * netplay must stay exclusive so peers hash-agree. */
    const PadSources src = pad_sources_for(p, dev_here);
    const int sio_slot = (present_sio_slot >= 0) ? present_sio_slot : s;
    int mode = effective_player_mode_for_sio(p, sio_slot);
    uint8_t st[4] = { 0x80, 0x80, 0x80, 0x80 };
    if ((mode == PSXRecompV4::PAD_MODE_ANALOG || mode == PSXRecompV4::PAD_MODE_NEGCON) || p.steering_wheel ||
        g_mod_controller_policy[s].callback) {
        pad_sticks_for(p, player, st);
    }
    const uint16_t policy_buttons = pad_buttons_for(p, player, true);
    const int effective_mode = controller_policy_resolve_mode(
        s, player, mode, src, p, policy_buttons, st);
    const int eff_analog =
        (effective_mode == PSXRecompV4::PAD_MODE_ANALOG || effective_mode == PSXRecompV4::PAD_MODE_NEGCON) ? 1 : 0;
    const int frame_type = p.steering_wheel ? SIO_PAD_JOGCON
                   : effective_mode == PSXRecompV4::PAD_MODE_NEGCON ? SIO_PAD_NEGCON
                         : (eff_analog ? SIO_PAD_DUALSHOCK : SIO_PAD_DIGITAL);

    const bool suppress_stick = (eff_analog != 0) || p.steering_wheel;
    uint16_t btn = pad_buttons_for(p, player, suppress_stick);

    if (!eff_analog && !p.steering_wheel) {
        st[0] = st[1] = st[2] = st[3] = 0x80;
    }

    if(frame_type==SIO_PAD_NEGCON) {
        int r=0,l=0;
        if(p.kind==2 && p.handle) {
            r=SDL_GameControllerGetAxis(p.handle,SDL_CONTROLLER_AXIS_TRIGGERRIGHT);
            l=SDL_GameControllerGetAxis(p.handle,SDL_CONTROLLER_AXIS_TRIGGERLEFT);
        }
        st[1]=(btn&0x0400u)?0:255;
        st[2]=(btn&0x4000u)?(uint8_t)(r<=0?0:r>=32767?255:(r*255+16383)/32767):255;
        st[3]=(btn&0x8000u)?(uint8_t)(l<=0?0:l>=32767?255:(l*255+16383)/32767):255;
    }
    out->buttons = btn;
    out->lx = st[0]; out->ly = st[1]; out->rx = st[2]; out->ry = st[3];
    out->analog = (uint8_t)frame_type;
    out->connected = 1;
    return 1;
}

static void apply_pad_slot_to_sio(int s, const PsxNetPad& pad) {
    if (live_pad_mode(s)) psx_pad_update_input(s, &pad);
    else psx_pad_apply_to_sio(s, &pad);
    /* Solo resim self-check records exactly what was applied this boundary. */
    psx_selfcheck_note_pad(s, pad.buttons, pad.lx, pad.ly, pad.rx, pad.ry,
                           pad.analog);
}

/* Raw SDL Start face-button (ignores remaps) — pad-trace only. */
static int netplay_sdl_start_held(int card) {
    if (card < 0 || card >= PSX_MAX_PLAYERS) return 0;
    const PlayerInput& p = g_players[card];
    if (p.kind == 2 && p.handle)
        return SDL_GameControllerGetButton(p.handle, SDL_CONTROLLER_BUTTON_START) != 0;
    if (p.kind == 1) {
        /* Keyboard: Start bit in keybinds pad word (active-low clear = pressed). */
        return (pad_from_keyboard(card + 1) & 0x0008u) == 0;
    }
    return 0;
}

/* Local human pad for delay-sync: sample the host PlayerInput selected for
 * this peer (see --net-input-player / auto), then recomp-net maps that blob
 * onto local_slot (lobby seat → sim P1/P2/…). Never writes SIO. Exclusive
 * capture — no keyboard-all / all-controllers merge — so peers hash-agree. */
static void capture_local_human_pad(PsxNetPad* out) {
    int idx = psx_netplay_input_player();
    if (idx < 0 || idx >= PSX_MAX_PLAYERS) idx = 0;
    /* Present as the lobby seat (multitap taps → digital), not the host card. */
    const int seat = psx_netplay_local_slot();
    const int present = (seat >= 0) ? seat : idx;
    int card = idx;
    int fallback = 0;
    auto bisect_cap = [&](int c, int fb) {
        if (!psx_start_bisect_enabled()) return;
        const int sdl = netplay_sdl_start_held(c);
        const int cap = ((uint16_t)(~out->buttons) & 0x0008u) != 0;
        psx_start_bisect_log("cap", psx_netplay_sim_tick(), sdl, cap, -1, -1,
                             0, psx_netplay_rb_tip_holding(),
                             psx_netplay_is_resimulating());
        (void)fb;
    };
    if (capture_pad_slot_exclusive(idx, out, present)) {
        out->connected = 1;
        psx_netplay_normalize_pad(out);
        psx_netplay_pad_trace_dev(card, fallback, netplay_sdl_start_held(card),
                                  out->buttons);
        bisect_cap(card, fallback);
        return;
    }
    /* Fallbacks: NETPLAY/P1 card, lobby seat card, then any assigned device. */
    if (idx != 0 && capture_pad_slot_exclusive(0, out, present)) {
        out->connected = 1;
        psx_netplay_normalize_pad(out);
        card = 0;
        fallback = 1;
        psx_netplay_pad_trace_dev(card, fallback, netplay_sdl_start_held(card),
                                  out->buttons);
        bisect_cap(card, fallback);
        return;
    }
    if (seat >= 0 && seat < PSX_MAX_PLAYERS && seat != idx && seat != 0 &&
        capture_pad_slot_exclusive(seat, out, present)) {
        out->connected = 1;
        psx_netplay_normalize_pad(out);
        card = seat;
        fallback = 1;
        psx_netplay_pad_trace_dev(card, fallback, netplay_sdl_start_held(card),
                                  out->buttons);
        bisect_cap(card, fallback);
        return;
    }
    for (int s = 0; s < PSX_MAX_PLAYERS; ++s) {
        if (s == idx || s == 0 || s == seat) continue;
        if (capture_pad_slot_exclusive(s, out, present)) {
            out->connected = 1;
            psx_netplay_normalize_pad(out);
            card = s;
            fallback = 1;
            psx_netplay_pad_trace_dev(card, fallback, netplay_sdl_start_held(card),
                                      out->buttons);
            bisect_cap(card, fallback);
            return;
        }
    }
    out->buttons = 0xFFFFu;
    out->lx = out->ly = out->rx = out->ry = 0x80u;
    out->analog = 1;
    out->connected = 1;
    psx_netplay_normalize_pad(out);
    psx_netplay_pad_trace_dev(idx, 1, netplay_sdl_start_held(idx), out->buttons);
    bisect_cap(idx, 1);
}

/* QA-only input workload from Alexbeav's issue #475 reproduction. A word is
 * a function of the session sim tick, so repeated TipHold samples agree.
 * It uses the ordinary authoritative publisher and never writes guest SIO.
 * Unset/zero leaves player input and recording choices untouched. */
static bool netplay_test_input(PsxNetPad* out) {

    (void)out;
    return false;

}

/* Build a netplay pad blob from a debug-server override without writing SIO. */
static void capture_override_pad(int override_word, PsxNetPad* out) {
    PlayerInput& p = g_players[0];
    const uint16_t w = (uint16_t)override_word;
    uint8_t st[4] = { 0x80, 0x80, 0x80, 0x80 };
    int axes = 0;

    const bool stick_live = axes != 0 && (st[0] != 0x80 || st[1] != 0x80 ||
                                          st[2] != 0x80 || st[3] != 0x80);
    const bool dpad_live  = ((uint16_t)~w & 0x00F0u) != 0;

    int mode;
    if (p.kind != 0)                  mode = effective_player_mode(p);
    else if (dev_any_input_enabled()) mode = (int)PSXRecompV4::PAD_MODE_ANALOG;
    else                              mode = effective_player_mode(p);

    const int effective_mode = controller_policy_resolve_override_mode(
        0, 1, mode, w, st, stick_live, dpad_live);
    int eff_analog =
        effective_mode == (int)PSXRecompV4::PAD_MODE_ANALOG ? 1 : 0;

    int frame_type = p.steering_wheel ? SIO_PAD_JOGCON
                   : effective_mode == PSXRecompV4::PAD_MODE_NEGCON ? SIO_PAD_NEGCON
                   : (eff_analog ? SIO_PAD_DUALSHOCK : SIO_PAD_DIGITAL);

    /* Injected input only; see the note on the sibling fold above. Not
     * hardware behaviour, retained solely so injection can steer stick-only
     * games. */
    if (eff_analog &&
        effective_mode == (int)PSXRecompV4::PAD_MODE_ANALOG && !stick_live) {
        if ((uint16_t)(~w & 0x0010u)) st[1] = 0x00;
        if ((uint16_t)(~w & 0x0040u)) st[1] = 0xFF;
        if ((uint16_t)(~w & 0x0080u)) st[0] = 0x00;
        if ((uint16_t)(~w & 0x0020u)) st[0] = 0xFF;
    }
    if (!eff_analog) { st[0] = st[1] = st[2] = st[3] = 0x80; }

    out->buttons = w;
    out->lx = st[0]; out->ly = st[1]; out->rx = st[2]; out->ry = st[3];
    out->analog = (uint8_t)frame_type;
    out->connected = 1;
}

/* Opt-in netplay barrier split: guest quantum vs admit wait (PSX_NETPLAY_TIMING=1).
 * Printed on the existing [FPS] line — no separate log files. */
static int      s_np_timing_enabled = -1;
static uint64_t s_np_admit_ticks = 0;
static uint64_t s_np_guest_ticks = 0;
static uint64_t s_np_last_admit_end = 0;
static uint64_t s_np_timing_frames = 0;
/* §27: wall-clock gaps between successful presents (player-visible starvation). */
static uint64_t s_present_last_ms = 0;
static uint32_t s_present_gaps_ms[128];
static unsigned s_present_gaps_n = 0;
/* §74: highest sim tick ever shown on screen. Resim frames above it are new
 * forward progress (treadmill chain) and present live; at/below is a rewound
 * re-play and keeps §63 hold-last. Reset when a netplay session starts. */
static uint32_t s_netplay_present_sim_watermark = 0;
static int netplay_timing_on(void) {
    if (s_np_timing_enabled < 0) {
        const char *e = std::getenv("PSX_NETPLAY_TIMING");
        s_np_timing_enabled = (e && e[0] && e[0] != '0') ? 1 : 0;
    }
    return s_np_timing_enabled;
}

static void netplay_note_present(void);
static void netplay_hold_last_present_tick(void);

static void netplay_note_present(void) {
    uint64_t now;
    uint32_t gap;
    if (!psx_netplay_active() || !netplay_timing_on())
        return;
    now = SDL_GetTicks64();
    if (s_present_last_ms != 0ull && now >= s_present_last_ms) {
        gap = (uint32_t)(now - s_present_last_ms);
        if (s_present_gaps_n < (unsigned)(sizeof(s_present_gaps_ms) / sizeof(s_present_gaps_ms[0])))
            s_present_gaps_ms[s_present_gaps_n++] = gap;
    }
    s_present_last_ms = now ? now : 1ull;
}

static int netplay_local_viewport_slot(void) {
    if (g_netplay_local_viewport != 1 || !psx_netplay_active())
        return -1;
    if (!gpu_last_frame_vertical_split_screen())
        return -1;
    int slot = psx_netplay_local_port();
    return (slot == 0 || slot == 1) ? slot : -1;
}

static int crop_present_to_netplay_local_viewport(uint32_t* pixels,
                                                  int* width,
                                                  int height) {
    if (!pixels || !width || *width < 2 || height <= 0)
        return 0;
    const int slot = netplay_local_viewport_slot();
    if (slot < 0)
        return 0;

    const int src_w = *width;
    const int crop_w = src_w / 2;
    const int crop_x = slot == 0 ? 0 : (src_w - crop_w);
    for (int y = 0; y < height; ++y) {
        uint32_t* dst = pixels + (size_t)y * (size_t)crop_w;
        uint32_t* src = pixels + (size_t)y * (size_t)src_w + crop_x;
        memmove(dst, src, (size_t)crop_w * sizeof(uint32_t));
    }
    *width = crop_w;
    return 1;
}

/* Title-requested local view (psx_netplay_present_local_view): a seat
 * rectangle of the display this peer presents alone, at 4:3. Wins over the
 * game.toml vertical-split local viewport. */
static bool netplay_game_local_view(const GpuDisplayInfo& di, uint32_t* x,
                                    uint32_t* y, uint32_t* w, uint32_t* h) {
    if (di.disabled || di.depth24 || di.width == 0 || di.height == 0)
        return false;
    return psx_netplay_local_view(di.width, di.height, x, y, w, h) != 0;
}

/* Crop a staged ARGB frame (pitch src_w) to the scaled local-view rectangle
 * in place; the result has pitch w * scale. */
static void crop_present_to_game_local_view(uint32_t* pixels, int src_w,
                                            int scale, uint32_t x, uint32_t y,
                                            uint32_t w, uint32_t h) {
    const int cx = (int)x * scale, cy = (int)y * scale;
    const int cw = (int)w * scale, ch = (int)h * scale;
    for (int row = 0; row < ch; ++row)
        memmove(pixels + (size_t)row * (size_t)cw,
                pixels + (size_t)(cy + row) * (size_t)src_w + cx,
                (size_t)cw * sizeof(uint32_t));
}

static void netplay_present_gap_stats(uint32_t *p95_out, uint32_t *max_out) {
    unsigned n = s_present_gaps_n;
    unsigned idx;
    if (p95_out) *p95_out = 0;
    if (max_out) *max_out = 0;
    if (n == 0)
        return;
    std::sort(s_present_gaps_ms, s_present_gaps_ms + n);
    idx = (n > 1u) ? (unsigned)((95u * (n - 1u)) / 100u) : 0u;
    if (p95_out) *p95_out = s_present_gaps_ms[idx];
    if (max_out) *max_out = s_present_gaps_ms[n - 1u];
    s_present_gaps_n = 0;
}

/* Stage local pad + poll admit until published. Parks the guest fiber when
 * called from the vblank callback (or before scheduler entry). Latches one
 * sample per sim tick; stalls on INPUT_CONFIRM desync. */
static void pad_ext_host_extras(void*, int s, uint32_t* flags, uint32_t* lt,
                                uint32_t* rt);

/* Netplay input transform ([[plugin]] netplay = "input"): this player's own
 * title pad transform runs on its local pad before staging, so the
 * transformed pad (buttons, sticks, presented type, NeGcon I/II) is what every
 * peer receives and simulates. Each peer transforms only its own seat. */
static void netplay_transform_local_pad(PsxNetPad* pad, int override_active) {
    if (!PSXRecompV4::mod_runtime_netplay_input_active() ||
        psx_netplay_is_spectator())
        return;
    const int seat = psx_netplay_local_slot();
    if (seat < 0 || seat >= PSX_MAX_PLAYERS) return;
    PSXModPadFrame f{};
    f.struct_size = sizeof f;
    f.player = (uint32_t)seat;
    f.buttons = pad->buttons;
    f.lx = pad->lx; f.ly = pad->ly; f.rx = pad->rx; f.ry = pad->ry;
    f.type = pad->analog;
    if (override_active) {

    } else {
        const int card = psx_netplay_input_player();
        pad_ext_host_extras(nullptr, card >= 0 ? card : 0, &f.host_flags,
                            &f.host_lt, &f.host_rt);
    }
    PSXModPadOutput stock{}, o{};
    stock.struct_size = sizeof stock;
    stock.buttons = f.buttons; stock.type = f.type;
    stock.lx = f.lx; stock.ly = f.ly; stock.rx = f.rx; stock.ry = f.ry;
    if (!mod_pad_transform_run((uint32_t)seat, &f, &stock, &o)) return;
    pad->buttons = (uint16_t)o.buttons;
    pad->analog = (uint8_t)o.type;
    if (o.type == PSX_MOD_PAD_NEGCON) {
        pad->lx = (uint8_t)o.lx;
        pad->ly = (uint8_t)o.negcon_l;
        pad->rx = (uint8_t)o.negcon_i;
        pad->ry = (uint8_t)o.negcon_ii;
    } else if (o.type == PSX_MOD_PAD_DIGITAL) {
        pad->lx = pad->ly = pad->rx = pad->ry = 0x80;
    } else {
        pad->lx = (uint8_t)o.lx; pad->ly = (uint8_t)o.ly;
        pad->rx = (uint8_t)o.rx; pad->ry = (uint8_t)o.ry;
    }
}

/* Admit-stall watchdog budget: PSX_NET_ADMIT_STALL_MS (default 20 s, at
 * least 2 s). The clock measures time without ANY progress, not time spent
 * waiting: a peer that is merely slow still moves its input tip forward, and
 * every advance restarts the clock, so only a match where nobody advances is
 * ended. */
static uint32_t netplay_admit_stall_ms(void) {
    static uint32_t ms = 0;
    if (!ms) {
        const char *e = std::getenv("PSX_NET_ADMIT_STALL_MS");
        long v = e ? std::strtol(e, nullptr, 10) : 0;
        ms = v >= 2000 && v <= 600000 ? (uint32_t)v : 20000u;
    }
    return ms;
}

static void netplay_barrier_admit(int override) {
    if (!psx_netplay_active()) return;
    /* Launcher/game window teardown can leave a queued SDL_QUIT; draining it
     * prevents an instant soft-return before the first frame. */
    SDL_PumpEvents();
    SDL_FlushEvent(SDL_QUIT);
    static int desync_logged = 0;
    const Uint64 barrier_t0 = SDL_GetTicks64();
    /* Rematch session_reboot is asymmetric: the faster peer reaches admit
     * while the slower is still in BIOS/GL bring-up. Do not arm the 20s
     * admit-stall / 1.5s silence clocks until RUNNING (HELLO exchanged).
     * progress_t0 is set on the first RUNNING sample. */
    Uint64 progress_t0 = 0;
    Uint64 last_stall_log_ms = barrier_t0;
    const uint64_t admit_t0 =
        netplay_timing_on() ? SDL_GetPerformanceCounter() : 0;
    /* Guest quantum = time since previous admit returned (fiber ran). */
    if (admit_t0 && s_np_last_admit_end && admit_t0 >= s_np_last_admit_end) {
        s_np_guest_ticks += admit_t0 - s_np_last_admit_end;
        s_np_timing_frames++;
    }
    int liveness_rearamed = 0;
    int progress_lead = 0, progress_lead_valid = 0;
    freeze_heartbeat_set_paused(1);
    for (;;) {
        uint32_t dt = 0, lh = 0, rh = 0;
        const Uint64 now_ms = SDL_GetTicks64();
        const int running = psx_netplay_is_running();
        if (running && progress_t0 == 0)
            progress_t0 = now_ms;
        if (running) {
            /* A remote input tip that moved is progress: some peer is
             * simulating, however slowly (see netplay_admit_stall_ms). */
            char tag[8];
            uint32_t psim = 0;
            int plead = 0;
            psx_netplay_admit_wait_info(tag, sizeof(tag), &psim, &plead);
            if (progress_lead_valid && plead > progress_lead)
                progress_t0 = now_ms;
            if (!progress_lead_valid || plead > progress_lead)
                progress_lead = plead;
            progress_lead_valid = 1;
        }
        /* Pump before liveness: free-run between vblanks (and tick-0 dig CRCs)
         * does not call poll_admit, so last_peer_rx can age past 1.5s while
         * peer FRAME_COMMIT/INPUT sit in the UDP socket. Checking disconnect
         * first false-killed rematch right after enter-guest. */
        psx_netplay_pump();
        if (!liveness_rearamed) {
            psx_netplay_touch_peer_liveness();
            liveness_rearamed = 1;
        }
        /* Load apply/ready suppresses INPUT (and can sit silent for seconds on
         * a hash-match .pst). timeout=0 still honors BYE (peer_gone) but does
         * not treat rx silence as disconnect — that was kicking both peers to
         * the lobby mid-load. Same BYE-only policy while LINKING so a rematch
         * peer still booting cannot be false-disconnected at 15s. */
        if (psx_netplay_peer_disconnected(
                (psx_netplay_in_load_barrier() || !running)
                    ? 0u
                    : psx_netplay_running_liveness_timeout_ms())) {
            netplay_soft_exit("netplay_peer_disconnect");
            if (psx_return_to_lobby_requested()) goto done;
        }
        /* Both boot digests known and different: the peers booted differently
         * (BIOS image, boot settings) and the dig0 gate would hold until the
         * 20 s admit-stall watchdog. End it after a short grace, with its own
         * reason. */
        if (netplay_boot_mismatch_final(psx_netplay_rb_boot_dig0_mismatch_since_ms(),
                                        (uint32_t)psx_host_mono_ms(),
                                        NETPLAY_BOOT_MISMATCH_GRACE_MS)) {
            std::fprintf(stderr,
                         "psxrecomp: netplay boot digest mismatch held %u ms — "
                         "returning to lobby\n",
                         (unsigned)NETPLAY_BOOT_MISMATCH_GRACE_MS);
            netplay_soft_exit("netplay_boot_mismatch");
            if (psx_return_to_lobby_requested()) goto done;
        }
        /* Staged .pst rejected (stale codegen / BIOS / missing) — do not wait
         * out the 90s load barrier with stall=load_apply_done. */
        if (psx_netplay_consume_load_apply_failed()) {
            netplay_soft_exit("netplay_load_failed");
            if (psx_return_to_lobby_requested()) goto done;
        }
        /* Mutual INPUT/CONFIRM stall still refreshes last_peer_rx — detect
         * "no sim progress" separately (common rematch + TURN loss mode).
         * Save/load/memcard probe+chunk xfer uses a longer budget (TURN +
         * ~1.4MB .pst). The old 20s admit timeout killed SAVE mid-transfer.
         * Link phase (not RUNNING yet) uses its own 90s backstop so a dead
         * peer still returns to lobby without blaming admit progress. */
        if (psx_netplay_in_load_barrier() && now_ms - barrier_t0 >= 90000u) {
            char stall[96];
            uint32_t sim = 0;
            int lead = 0;
            psx_netplay_admit_wait_info(stall, sizeof(stall), &sim, &lead);
            std::fprintf(stderr,
                         "psxrecomp: netplay state barrier timeout sim=%u "
                         "stall=%s lead=%d — returning to lobby\n",
                         (unsigned)sim, stall[0] ? stall : "?", lead);
            netplay_soft_exit("netplay_load_stall");
            if (psx_return_to_lobby_requested()) goto done;
        } else if (!psx_netplay_in_load_barrier() && !running &&
                   now_ms - barrier_t0 >= 90000u) {
            char stall[64];
            uint32_t sim = 0;
            int lead = 0;
            psx_netplay_admit_wait_info(stall, sizeof(stall), &sim, &lead);
            std::fprintf(stderr,
                         "psxrecomp: netplay link stall timeout sim=%u "
                         "stall=%s lead=%d — returning to lobby\n",
                         (unsigned)sim, stall[0] ? stall : "?", lead);
            netplay_soft_exit("netplay_link_stall");
            if (psx_return_to_lobby_requested()) goto done;
        } else if (!psx_netplay_in_load_barrier() && running &&
                   progress_t0 != 0 &&
                   now_ms - progress_t0 >= netplay_admit_stall_ms()) {
            char stall[64];
            uint32_t sim = 0;
            int lead = 0;
            psx_netplay_admit_wait_info(stall, sizeof(stall), &sim, &lead);
            std::fprintf(stderr,
                         "psxrecomp: netplay admit stall timeout sim=%u "
                         "stall=%s lead=%d — returning to lobby\n",
                         (unsigned)sim, stall[0] ? stall : "?", lead);
            netplay_soft_exit("netplay_admit_stall");
            if (psx_return_to_lobby_requested()) goto done;
        } else if (now_ms - last_stall_log_ms >= 2000u) {
            char stall[96];
            uint32_t sim = 0;
            int lead = 0;
            const Uint64 clock0 = running && progress_t0 ? progress_t0 : barrier_t0;
            psx_netplay_admit_wait_info(stall, sizeof(stall), &sim, &lead);
            std::fprintf(stderr,
                         "psxrecomp: netplay admit waiting sim=%u stall=%s "
                         "lead=%d (%llums%s)\n",
                         (unsigned)sim, stall[0] ? stall : "?", lead,
                         (unsigned long long)(now_ms - clock0),
                         running ? "" : ", linking");
            last_stall_log_ms = now_ms;
            if (!running) {
                char link[320];
                psx_netplay_link_diag(link, sizeof(link));
                std::fprintf(stderr, "psxrecomp: netplay link not up: %s\n", link);
            }
        }
        psx_lobby_pump();
        if (psx_netplay_input_desync(&dt, &lh, &rh)) {
            if (!desync_logged) {
                std::printf("psxrecomp: netplay INPUT desync tick=%u local=%08x remote=%08x — stalled\n",
                            (unsigned)dt, (unsigned)lh, (unsigned)rh);
                std::fflush(stdout);
                desync_logged = 1;
            }
            SDL_Delay(16);

            continue;
        }
        /* §36: TipHold parks sim, so needs_local_sample stays 0 after latch.
         * Still capture every spin so live_pad_buttons can see a real release
         * (SAFETY deferred must not ride ABSOLUTE 2000ms on a frozen peek).
         * PSX_START_BISECT_NO_TIPHOLD_CAPTURE=1: only sample when latching a
         * new sim tip (Stage-3 isolate TipHold refresh). */
        const int tip_hold = psx_netplay_rb_tip_holding();
        const int need_sample =
            psx_netplay_needs_local_sample() ||
            (tip_hold && !psx_start_bisect_no_tiphold_capture());
        if (need_sample) {
            PsxNetPad local{};
            uint16_t host_word;
            uint8_t host_sticks[4], host_lt, host_rt;
            const bool virtual_host = g_headless &&
                host_pad_layer(&host_word, host_sticks, &host_lt, &host_rt);
            /* An explicit debug-server override is the local player's input
             * windowed or headless: headless LAN peers are how netplay is
             * exercised without windows. With no override, headless has no
             * human device and plays a neutral pad -- unless the title opted
             * into content negotiation, whose headless fixtures use the same
             * negotiated pad mode and local-to-session routing as windowed
             * injected input. */
            if (netplay_test_input(&local)) {
                /* Explicit QA workload; all ordinary routing stays below. */
            } else if (override >= 0 || (g_headless && g_netplay_content_negotiation && !virtual_host)) {
                capture_override_pad(override >= 0 ? override : 0xFFFF, &local);
            } else if (virtual_host) {
                capture_host_layer_pad(&local, host_word, host_sticks, false, false,
                                      psx_netplay_local_slot());
            } else if (g_headless) {
                local.buttons = 0xFFFFu;
                local.lx = local.ly = local.rx = local.ry = 0x80u;
                local.analog = 1;
                local.connected = 1;
            } else {
                capture_local_human_pad(&local);
            }
            netplay_transform_local_pad(&local, override >= 0);
            psx_netplay_stage_local(&local);
        } else if (psx_start_bisect_spin_log() && !g_headless) {
            /* Dense SDL-only samples while admit waits without capture. */
            const int card = psx_netplay_input_player();
            const int sdl = netplay_sdl_start_held(card >= 0 ? card : 0);
            psx_start_bisect_log("spin", psx_netplay_sim_tick(), sdl, -1, -1,
                                 -1, tip_hold ? 0 : 1, tip_hold,
                                 psx_netplay_is_resimulating());
        }
        if (psx_netplay_poll_admit()) {
            desync_logged = 0;
            if (admit_t0) {
                const uint64_t t1 = SDL_GetPerformanceCounter();
                if (t1 >= admit_t0) s_np_admit_ticks += t1 - admit_t0;
                s_np_last_admit_end = t1;
            }
            goto done;
        }
        /* Episode snap may have been applied during pump/try_admit without
         * longjmp — flush here (no present-body C++ RAII) before spinning.
         * try_admit refuses to arm needs_advance while resume is pending. */
        freeze_heartbeat_set_paused(0);
        psx_netplay_rb_flush_resume();
        freeze_heartbeat_set_paused(1);

        if (!g_headless) {
            SDL_Event ev;
            while (SDL_PollEvent(&ev)) {
                /* The in-game overlay sees events first here too: the netplay
                 * admit wait polls every frame, and an Esc meant for the menu
                 * must not end the match. */
                if (steam_desktop_echo_event(ev)) continue;
                if (psx_host_input_sink_dispatch(&ev)) continue;
                if (ev.type == SDL_QUIT) {
                    netplay_soft_exit("sdl_window_close");
                    if (psx_return_to_lobby_requested()) goto done;
                }
                if (ev.type == SDL_KEYDOWN) {

                    const SDL_Keycode key = ev.key.key;

                    if (key == SDLK_ESCAPE) {
                        netplay_soft_exit("netplay_barrier_escape");
                        if (psx_return_to_lobby_requested()) goto done;
                    }
                }
                if (ev.type == SDL_CONTROLLERDEVICEADDED ||
                    ev.type == SDL_CONTROLLERDEVICEREMOVED) {
                    refresh_player_devices();
                }
            }
            /* Stage-3: PSX_START_BISECT_NO_GC_UPDATE_IN_ADMIT skips the dense
             * Update that advances SDL pad state between sim publishes. */
            if (!psx_start_bisect_no_gc_update_in_admit())
                SDL_GameControllerUpdate();
        }
        if (psx_return_to_lobby_requested()) goto done;
        /* §35: TipHold invent-cap stall freezes guest (no vblank present).
         * Keep Swap alive on the last Live frame so SAFETY/held waits do not
         * open a ~250ms present gap.
         * §100: MEDIA-KF probe/xfer (~3.7 MB) also parks sim in admit — hold
         * last FMV frame so intro does not freeze for the transfer window. */
        if (psx_netplay_rb_tip_holding() ||
            psx_netplay_rb_media_kf_busy() ||
            (psx_netplay_rb_fmv_media_active() && psx_netplay_rb_active() &&
             !psx_netplay_rb_is_resimulating()))
            netplay_hold_last_present_tick();
        /* Wake on peer UDP (or 1ms timeout). SDL_Delay(1) under dual FMV load
         * often stretches multi-ms and cut MotK netplay intro ~59→~36; Delay(0)
         * busy-spins and can starve the peer (tick-0 hang). */
        psx_netplay_wait_recv(1);
        /* Admit barriers (save/load sync) can last seconds without guest cycles. */
        starvation_watchdog_heartbeat();
    }
done:
    freeze_heartbeat_set_paused(0);
}

/* Main-thread implementation of the PadExtHooks seams (see
 * pad_external_input.h for the resolution order and precedence rule). */
static int pad_ext_guard_active(void*) { return savestate_input_guard_active(); }
static int pad_ext_capture_local(void*, int s, PsxNetPad* out, int guarded) {
    return capture_pad_slot(s, out, guarded != 0);
}
static int pad_ext_source_sample(void*, int s, PSXModControllerState* st, int* released) {
    return mod_controller_source_sample((uint32_t)s, st, released);
}
static void pad_ext_source_release(void*, int s, PsxNetPad* pad) {
    /* Source detached/reset: deliver one neutral frame (even on a port with no
     * device) and give the port back its real SIO connection/config state; a
     * device resumes next frame. */
    const bool dev_here = (dev_any_input_enabled() && s == 0);
    const int boot_mode = assert_sio_pad_profile(s, dev_here);
    pad->buttons = 0xffff;
    pad->lx = pad->ly = pad->rx = pad->ry = 128;
    pad->analog = pad_mode_boot_analog(boot_mode) ? 1 : 0;
    pad->connected = 1;
}
static void pad_ext_source_resolve(void*, int s, const PSXModControllerState* source,
                                   int guarded, PsxNetPad* pad) {
    if (!mod_controller_source_connected((uint32_t)s)) {
        /* Preserve recorded latch bytes/type even when the serial endpoint is
         * absent. A real unplug can leave these at their last analog sample. */
        pad->buttons = (uint16_t)source->buttons;
        pad->lx = (uint8_t)source->lx; pad->ly = (uint8_t)source->ly;
        pad->rx = (uint8_t)source->rx; pad->ry = (uint8_t)source->ry;
        pad->analog = source->analog ? 1 : 0;
        pad->connected = 0;
        sio_set_pad_connected(s, 0);
        return;
    }
    const bool dev_here = (dev_any_input_enabled() && s == 0);
    pad->lx = (uint8_t)source->lx; pad->ly = (uint8_t)source->ly;
    pad->rx = (uint8_t)source->rx; pad->ry = (uint8_t)source->ry;
    pad->connected = 1;
    /* Presentation goes through the same resolution as a physical pad: the
     * source's `analog` is the device capability, then mod mode override,
     * multitap rule and presentation policy. */
    const PlayerInput& p = g_players[s];
    int mode = effective_player_mode_for_sio(p, s);
    if (g_mod_controller_mode_override[s] >= 0 &&
        !(sio_pad_on_multitap(s) && !sio_get_multitap_analog()))
        mode = g_mod_controller_mode_override[s];
    if (!source->analog) mode = PSXRecompV4::PAD_MODE_DIGITAL;
    uint8_t st[4] = { pad->lx, pad->ly, pad->rx, pad->ry };
    int eff_mode = controller_policy_resolve_mode(
        s, s + 1, mode, pad_sources_for(p, dev_here), p, pad->buttons, st);
    if (!source->analog ||
        (sio_pad_on_multitap(s) && !sio_get_multitap_analog()))
        eff_mode = PSXRecompV4::PAD_MODE_DIGITAL;
    pad->analog = eff_mode == PSXRecompV4::PAD_MODE_ANALOG ? 1 : 0;
    if (!pad->analog)
        pad->lx = pad->ly = pad->rx = pad->ry = 128;
    if (guarded) {
        pad->buttons = 0xffff;
        pad->lx = pad->ly = pad->rx = pad->ry = 128;
    }
    /* The source occupies the port; config capability follows the same rule
     * as a physical pad (apply_pad_slot_to_sio and the SIO layer keep multitap
     * taps digital). */
    const ModControllerPresentationPolicy& policy = g_mod_controller_policy[s];
    sio_set_pad_connected(s, 1);
    sio_set_pad_config_capable(
        s, policy.callback ? policy.config_capable
                           : mode != PSXRecompV4::PAD_MODE_DIGITAL);
}
static void pad_ext_mouse_reset(void*) { psx_local_mouse_reset(); }
/* Host extras of port s for the title transform: the assigned gamepad and its
 * analog triggers (SDL 0..32767 -> 0..255, unthresholded). */
static void pad_ext_host_extras(void*, int s, uint32_t* flags, uint32_t* lt,
                                uint32_t* rt) {
    *flags = *lt = *rt = 0;
    if (s < 0 || s >= PSX_MAX_PLAYERS) return;
    if (s == 0) {
        uint16_t word;
        uint8_t st[4], hl, hr;
        if (host_pad_layer(&word, st, &hl, &hr)) {
            *flags = PSX_MOD_PAD_HOST_GAMEPAD | PSX_MOD_PAD_HOST_LT |
                     PSX_MOD_PAD_HOST_RT;
            *lt = hl; *rt = hr;
            return;
        }
    }
    SDL_GameController* handle = g_players[s].handle;
    if (g_players[s].kind != 2 || !handle) return;
    *flags = PSX_MOD_PAD_HOST_GAMEPAD;
    if (SDL_GameControllerHasAxis(handle, SDL_CONTROLLER_AXIS_TRIGGERLEFT)) {
        *flags |= PSX_MOD_PAD_HOST_LT;
        *lt = psx_trigger_axis_to_u8(
            SDL_GameControllerGetAxis(handle, SDL_CONTROLLER_AXIS_TRIGGERLEFT));
    }
    if (SDL_GameControllerHasAxis(handle, SDL_CONTROLLER_AXIS_TRIGGERRIGHT)) {
        *flags |= PSX_MOD_PAD_HOST_RT;
        *rt = psx_trigger_axis_to_u8(
            SDL_GameControllerGetAxis(handle, SDL_CONTROLLER_AXIS_TRIGGERRIGHT));
    }
}
/* (1) Host pad of port s before presentation, for the transform frame. */
static int pad_ext_host_pad(void*, int s, uint16_t* buttons, uint8_t st[4]) {
    PsxNetPad pad;
    if (s < 0 || s >= PSX_MAX_PLAYERS) return 0;
    if (!capture_pad_slot_view(s, &pad, false, true)) return 0;
    *buttons = pad.buttons;
    st[0] = pad.lx; st[1] = pad.ly; st[2] = pad.rx; st[3] = pad.ry;
    return 1;
}
static int pad_ext_pad_transform(void*, int s, const PSXModPadFrame* frame,
                                 const PSXModPadOutput* stock,
                                 PSXModPadOutput* out) {
    return mod_pad_transform_run((uint32_t)s, frame, stock, out);
}
static void pad_ext_mouse_fold(void*, int connected, int analog, uint16_t buttons,
                               uint8_t* rx, uint8_t* ry) {
    psx_local_mouse_pad(connected != 0, analog != 0, buttons, *rx, *ry);
}
static PadExtHooks pad_ext_main_hooks(void) {
    PadExtHooks h{};
    h.guard_active = pad_ext_guard_active;
    h.capture_local = pad_ext_capture_local;
    h.source_sample = pad_ext_source_sample;
    h.source_release = pad_ext_source_release;
    h.source_resolve = pad_ext_source_resolve;
    h.mouse_reset = pad_ext_mouse_reset;
    h.mouse_fold = pad_ext_mouse_fold;
    h.host_extras = pad_ext_host_extras;
    h.pad_transform = pad_ext_pad_transform;
    h.host_pad = pad_ext_host_pad;
    return h;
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

/* TCP port-2 injection (set_input/press "port":2): a digital pad plugged
 * into port 2 for as long as a test drives it, so headless runs can reach and
 * play two-player modes. Applied after the normal sampling so it wins. */
static void apply_input_override_port2(int override_word) {
    static int s_was_driven;
    if (replay_session_owns_p1()) return;
    if (override_word < 0) {
        restore_input_override_profile(1);
        /* Ending an injection releases its buttons: with no device in the
         * port, nothing else would write the word again. A real device in
         * port 2 is resampled each frame anyway. */
        if (s_was_driven) sio_set_pad_state_slot(1, 0xFFFFu);
        s_was_driven = 0;
        return;
    }
    s_was_driven = 1;
    if (!sio_get_pad_connected(1)) {
        sio_set_pad_connected(1, 1);
        sio_set_pad_analog(1, 0, 0x80, 0x80, 0x80, 0x80);
    }
    sio_set_pad_state_slot(1, (uint16_t)override_word);
    const int debug_connected = inject_pad_connected_override(1);
    if (debug_connected >= 0) {
        s_debug_profile_injected[1] = true;
        sio_set_pad_connected(1, debug_connected);
    }
}

static void sample_mouse_ports(void);
static bool mouse_seat_configured(void);
static void sample_guncon_ports(void);

/* Live port swap (Ctrl+F6): the first pad answers on console Port 2 and the
 * second on Port 1 (sio_set_pads_swapped). Like moving the plugs, it is host
 * state and is not saved in a save state. It needs no second player: in a
 * one-player title the pad moves to Port 2 and Port 1 is empty. */
static bool g_controller_ports_swapped = false;

/* Not in netplay (every peer keeps the plain layout), not with a multitap,
 * not under the self-check input lock and not while a mod controller source
 * owns port 1 or 2. */
static bool controller_port_swap_available(void) {
    return !psx_netplay_active() && !sio_get_multitap() &&
           !psx_selfcheck_input_locked() &&
           !mod_controller_source_present(0u) && !mod_controller_source_present(1u);
}

static void controller_port_swap_sync(void) {
    sio_set_pads_swapped(g_controller_ports_swapped && controller_port_swap_available());
}

/* Input replay (input_replay.h) owns port 1: keep it a connected pad of the
 * recorded type even with no host device; sio.c substitutes the values the
 * game reads. Returns true when it handled port 1. */
static bool replay_pad_into_sio(void) {
    uint8_t type = 0;
    if (input_replay_recording()) {
        /* Recording: port 1 stays plugged as in the replay (no host pad on
         * test copies); host input still drives it. */
        sio_set_pad_connected(0, 1);
        return false;
    }
    if (!input_replay_playing(&type)) return false;
    sio_set_pad_connected(0, 1);
    if (type != SIO_PAD_DIGITAL) sio_set_pad_config_capable(0, 1);
    sio_request_pad_type(0, type);
    return true;
}

static void sample_pad_into_sio(int override) {
    controller_port_swap_sync();
    if (replay_session_owns_p1()) { apply_replay_p1_to_sio(); return; }
    if (replay_pad_into_sio()) {
        psx_local_mouse_reset();
        return;
    }
    /* Selfcheck fighter mash owns P1 when enabled (headless-safe). */
    if (override < 0) {
        uint16_t mash = 0xFFFFu;
        if (psx_selfcheck_mash_override(&mash))
            override = (int)mash;
    }
    if (override >= 0) {
        psx_local_mouse_reset();
        apply_input_override_to_sio(override);
        return;
    }
    restore_input_override_profile(0);
    int n = g_offline_pad_count;
    if(mouse_seat_configured() && n<2) n=2;
    if (n < 1) n = 1;
    if (n > PSX_MAX_PLAYERS) n = PSX_MAX_PLAYERS;
    const uint32_t consumer_sim =
        psx_start_consumer_enabled() ? psx_start_consumer_offline_frame() : 0u;
    PadExtHooks hooks = pad_ext_main_hooks();
    for (int s = 0; s < n; s++) {
        PsxNetPad pad;
        if (!pad_ext_resolve(&hooks, s, &pad)) continue;  /* no device in this port */
        /* Ordinary input updates leave mode and configuration to the pad. */
        apply_pad_slot_to_sio(s, pad);
        if (psx_start_consumer_enabled())
            psx_start_consumer_note(s, consumer_sim, pad.buttons);
        if (psx_start_bisect_enabled() && s == 0) {
            const int sdl = netplay_sdl_start_held(s);
            const int cap = ((uint16_t)(~pad.buttons) & 0x0008u) != 0;
            const int sio =
                ((uint16_t)(~sio_get_pad_buttons_slot(s)) & 0x0008u) != 0;
            psx_start_bisect_log("offline", consumer_sim, sdl, cap, cap, sio, 1,
                                 0, 0);
        }
    }
    sample_mouse_ports();
    sample_guncon_ports();
}

/* Measurement aid, release builds included: PSX_HOLD_PADS="p1[,p2]" holds
 * those raw pad words (active low, e.g. 0xBFFF = Cross) on ports 1 and 2
 * after every live sample, so a headless timing run can drive a race
 * without the debug server. Unset: one cached branch per sample. */
static void env_pad_hold_apply(void) {
    static int parsed = 0, n = 0;
    static uint16_t w[2] = {0xFFFFu, 0xFFFFu};
    if (!parsed) {
        parsed = 1;
        if (const char *e = std::getenv("PSX_HOLD_PADS")) {
            unsigned a = 0xFFFFu, b = 0xFFFFu;
            n = std::sscanf(e, "%x,%x", &a, &b);
            if (n < 0) n = 0;
            w[0] = (uint16_t)a; w[1] = (uint16_t)b;
            if (n) std::fprintf(stdout, "psxrecomp: PSX_HOLD_PADS %d port(s)\n", n);
        }
    }
    if (replay_session_owns_p1()) return;
    for (int i = 0; i < n && i < 2; i++) {
        if (i == 1) sio_set_pad_connected(1, 1);
        sio_set_pad_state_slot(i, w[i]);
    }
}

static void sample_headless_pad_into_sio(int override) {
    if (replay_session_owns_p1()) { apply_replay_p1_to_sio(); return; }
    if (replay_pad_into_sio()) return;
    if (override < 0) {
        uint16_t mash = 0xFFFFu;
        if (psx_selfcheck_mash_override(&mash))
            override = (int)mash;
    }
    if (override >= 0) {
        apply_input_override_to_sio(override);
        return;
    }
    restore_input_override_profile(0);
    if (host_pad_layer(nullptr, nullptr, nullptr, nullptr)) {
        /* Debug host layer: P1 goes through the full offline resolution
         * (source, title transform) exactly as a windowed gamepad would. */
        PadExtHooks hooks = pad_ext_main_hooks();
        PsxNetPad pad;
        if (pad_ext_resolve(&hooks, 0, &pad))
            apply_pad_slot_to_sio(0, pad);
        sio_set_pad_state_slot(1, 0xFFFFu);
        return;
    }

    sio_set_pad_state_slot(0, 0xFFFFu);
    sio_set_pad_state_slot(1, 0xFFFFu);
}

/* PSX native vblank cadence: NTSC ≈ 59.94 Hz. Wall-clock target keeps
 * audio sample generation (735 samples/vblank * 60 = 44100/sec) matched
 * to the SDL audio device drain rate, eliminating queue overflow drops
 * and underruns. Uncapped, the host runs the simulation at whatever
 * speed it can — typically several × realtime — and audio glitches.
 *
 * The wall-clock pacer target; nudged to the host display refresh at
 * window-creation time when the panel is ~60 Hz. Driver vsync and this pacer
 * are XOR (see present_vsync_owns_cadence): both at once double-blocks on
 * Linux compositors to 30 Hz. See g_frame_period_ms. */
/* Live pacer period (ms). Defaults to the PSX rate; set to the host refresh
 * period when the panel is within ~2% of 60 Hz. Left at the PSX rate on
 * non-~60Hz / unknown-refresh panels so vsync cannot run the sim fast.
 * Declared with the early video/mod globals. */

/* §33/§35/§47: re-present last Live frame on a wall-clock cadence while guest
 * sim is frozen (short resim) or TipHold invent-cap stall (admit spin). */
static void netplay_hold_last_present_tick(void) {
    static uint64_t s_hold_last_ms;
    uint64_t now = SDL_GetTicks64();
    uint32_t period = (uint32_t)(g_frame_period_ms + 0.5);
    int did = 0;
    if (period < 8u)
        period = 8u;
    if (period > 33u)
        period = 33u;

    if (g_gl_active)
        gl_renderer_set_interpolation_suspended(1);

    if (s_hold_last_ms != 0ull && now >= s_hold_last_ms &&
        (uint32_t)(now - s_hold_last_ms) < period)
        return;

    if (g_gl_active) {
        did = gl_renderer_present_hold_last();
    } else if (!g_vk_active && sdl_renderer && sdl_texture && s_sw_hold_valid) {
        SDL_SetRenderDrawColor(sdl_renderer, 0, 0, 0, 255);
        SDL_RenderClear(sdl_renderer);
        SDL_RenderCopy(sdl_renderer, sdl_texture, &s_sw_hold_src, &s_sw_hold_dst);
        host_osd_draw_sdl(sdl_renderer);
        software_present_with_telemetry(sdl_renderer);
        did = 1;
    }

    if (did) {
        netplay_note_present();
        s_hold_last_ms = now ? now : 1ull;
    }
}

/* §47/§51/§63 Layer 4: long Replay catch-up — wall-clock gate for a real VRAM
 * present. Independent of SPAN chunk boundaries (those are bookkeeping, not
 * present events). Returns 1 if this guest vblank should fall through.
 *
 * §63: tip episodes are ≤ tip_runway (24). Live-presenting those frames
 * re-showed edge-trigger menu inputs that Live had already displayed before
 * the rewind (pad-log DUP_SIO Start/dpad). Hold-last through a full SPAN;
 * only ownership-chain catch-up deeper than that shows live progress. */
static int netplay_replay_catchup_should_live_present(uint32_t remaining) {
    static uint64_t s_catchup_present_ms;
    uint64_t now = SDL_GetTicks64();
    /* ~6–7 Hz: enough to show progress without flashing every resim frame. */
    uint32_t period = 150u;
    if (remaining <= 24u)
        return 0;
    if (s_catchup_present_ms != 0ull && now >= s_catchup_present_ms &&
        (uint32_t)(now - s_catchup_present_ms) < period)
        return 0;
    s_catchup_present_ms = now ? now : 1ull;
    {
        static uint32_t s_log_sim;
        uint32_t sim = psx_netplay_sim_tick();
        if (s_log_sim != sim) {
            fprintf(stderr,
                    "psxrecomp: rb catchup frontier_rem=%u sim=%u target=%u "
                    "present=live\n",
                    (unsigned)remaining, (unsigned)sim,
                    (unsigned)psx_netplay_rb_episode_target());
            fflush(stderr);
            s_log_sim = sim;
        }
    }
    return 1;
}

/* ── Host-stack-usage profile (RECURSION_BUG.md §17) ──────────────────────────
 * The decisive instrument for the long-run freeze. The guest call graph mirrors
 * onto the 1MB guest fiber stack (traps.c), and the native-stack guard trips at
 * ~768KB used. The open question is the SHAPE of host-stack usage over frames:
 *   - LINEAR climb from gameplay start  => a per-frame interp<->compiled boundary
 *     leak: every game tick leaks one un-unwound host call chain (~13 frames),
 *     overflowing the fiber after ~50k frames. 50k is a CAPACITY limit, not a
 *     trigger. (Model A — predicted.)
 *   - FLAT, then a cliff at one frame   => a within-one-frame runaway re-entry at
 *     a real ~frame-50k trigger. (Model W — the old §15 premise.)
 * (TEB StackBase - rsp), sampled on the guest fiber each vblank, IS the leaked
 * depth. Sampled in sdl_vblank_present — a gpu_vblank_tick callback off
 * psx_check_interrupts, i.e. ON the guest fiber, every vblank, in both builds.
 * Decimated 1-per-STRIDE frames so the ring spans the whole run; "now" carries
 * the exact latest sample. ALWAYS-ON: read live via the `stack_profile` TCP
 * command while the game is still responsive (no need to reach the overflow),
 * and dumped in the crash report. Query the ring; never arm-and-capture. */
#if defined(_WIN32)
#include <intrin.h>   /* __readgsqword — fiber TEB StackBase */
static size_t host_stack_used(void) {
    char probe;
    uintptr_t base = (uintptr_t)__readgsqword(0x08);   /* TEB StackBase (high) */
    uintptr_t sp   = (uintptr_t)&probe;
    return (base > sp) ? (size_t)(base - sp) : 0;
}
#else
static size_t host_stack_used(void) { return 0; }
#endif

#define STACK_PROFILE_CAP    512u
#define STACK_PROFILE_STRIDE 128u   /* 512 * 128 = 65536 frames of coverage */
typedef struct { uint32_t frame; uint32_t used_kb; } StackSample;
static StackSample g_stack_prof[STACK_PROFILE_CAP];
static uint32_t    g_stack_prof_seq    = 0;
static uint32_t    g_stack_used_now_kb = 0;
static uint32_t    g_stack_frame_now   = 0;
static uint32_t    g_stack_used_max_kb = 0;

static void stack_profile_sample(void) {
    extern uint64_t s_frame_count;
    uint32_t f  = (uint32_t)s_frame_count;
    uint32_t kb = (uint32_t)(host_stack_used() >> 10);
    g_stack_frame_now   = f;
    g_stack_used_now_kb = kb;
    if (kb > g_stack_used_max_kb) g_stack_used_max_kb = kb;
    if ((f % STACK_PROFILE_STRIDE) == 0) {
        StackSample *e = &g_stack_prof[g_stack_prof_seq++ & (STACK_PROFILE_CAP - 1u)];
        e->frame = f; e->used_kb = kb;
    }
}

/* JSON dump of the profile (callable from C: crash report + TCP command). */
extern "C" int stack_profile_json(char *out, int cap) {
    uint32_t total = g_stack_prof_seq;
    uint32_t avail = total < STACK_PROFILE_CAP ? total : STACK_PROFILE_CAP;
    uint32_t start = total - avail;
    int n = snprintf(out, cap,
        "{\"now\":{\"f\":%u,\"kb\":%u},\"max_kb\":%u,\"stride\":%u,\"count\":%u,\"samples\":[",
        g_stack_frame_now, g_stack_used_now_kb, g_stack_used_max_kb,
        STACK_PROFILE_STRIDE, avail);
    for (uint32_t i = 0; i < avail && n < cap - 48; i++) {
        StackSample *e = &g_stack_prof[(start + i) & (STACK_PROFILE_CAP - 1u)];
        n += snprintf(out + n, cap - n, "%s{\"f\":%u,\"kb\":%u}",
                      i ? "," : "", e->frame, e->used_kb);
    }
    n += snprintf(out + n, cap - n, "]}");
    return n;
}

/* ---- Present-classification ring (see present_ring.h) -----------------
 * Always-on record of how each present was classified, for every backend.
 * A native-wide present that silently falls back to the canonical width is
 * indistinguishable on screen from a deliberate stretch, so the decision
 * has to live in a queryable ring rather than be re-derived after the fact. */
#define PRES_RING_CAP PSX_DIAGNOSTIC_RING_CAP(4096u)   /* power of two; ~68 s at 60 Hz */
static PresRingEntry s_pres_ring[PRES_RING_CAP];
static uint64_t      s_pres_ring_total = 0;

/* Commit this present's classification. Returns the stored entry so the
 * software wide-fallback (the only post-decision mutation) can amend it. */
static PresRingEntry* present_ring_commit(uint8_t path, uint16_t disp_w,
                                          uint16_t disp_h, uint16_t present_w) {
    /* Without rings the caller's amendment lands in the single inert slot. */
    if (!PSX_HAS_DIAGNOSTIC_RINGS) {
        (void)path; (void)disp_w; (void)disp_h; (void)present_w;
        return &s_pres_ring[0];
    }
    GpuWsDebug ws;
    gpu_ws_get_debug(&ws);
    PresRingEntry* e = &s_pres_ring[s_pres_ring_total & (PRES_RING_CAP - 1u)];
    s_pres_ring_total++;
    e->frame         = (uint32_t)ws.cur_frame;
    e->disp_w        = disp_w;
    e->disp_h        = disp_h;
    e->present_w     = present_w;
    e->nw_extra      = (uint16_t)(ws.nw_extra < 0 ? 0 : ws.nw_extra);
    e->path          = path;
    e->wide_fellback = 0;
    e->game_mode     = (uint8_t)ws.game_mode;
    e->native_43     = (uint8_t)ws.present_native_43;
    int64_t d = (int64_t)ws.cur_frame - (int64_t)ws.last_tag_frame;
    e->tag_delta     = (d > INT32_MAX || d < INT32_MIN) ? INT32_MAX : (int32_t)d;
    e->gte_verts     = (uint16_t)(ws.gte_verts > 0xFFFF ? 0xFFFF : ws.gte_verts);
    e->ovh_prims     = (uint16_t)(ws.ovh_prims > 0xFFFF ? 0xFFFF : ws.ovh_prims);
    e->bd_veto       = (uint8_t)(ws.bd_veto != 0);
    return e;
}

/* ---- Load-transition ring ---------------------------------------------
 * State edges only, rather than one record per frame. This makes the exact
 * CD-read -> bridged-load -> turbo -> paced transitions cheap and queryable
 * without changing any runtime behavior. */
#define LOAD_TRANSITION_CAP 512u
static LoadTransitionEntry s_load_transitions[LOAD_TRANSITION_CAP];
static uint64_t s_load_transition_total = 0;

static void load_transition_note(int read_active, int load_active,
                                 int turbo_active, int load_run) {
    static int prev_read = -1, prev_load = -1, prev_turbo = -1;
    if (read_active == prev_read && load_active == prev_load &&
        turbo_active == prev_turbo) return;
    extern uint64_t s_frame_count;
    LoadTransitionEntry *e =
        &s_load_transitions[s_load_transition_total & (LOAD_TRANSITION_CAP - 1u)];
    s_load_transition_total++;
    e->frame = (uint32_t)s_frame_count;
    e->host_ms = (uint32_t)SDL_GetTicks();
    e->load_run = (uint16_t)(load_run > 0xFFFF ? 0xFFFF : load_run);
    e->read_active = (uint8_t)(read_active != 0);
    e->load_active = (uint8_t)(load_active != 0);
    e->turbo_active = (uint8_t)(turbo_active != 0);
    prev_read = read_active;
    prev_load = load_active;
    prev_turbo = turbo_active;
}

/* Tick depth24 cutover state once per present. Arm a short full-frame blank
 * when MDEC returns after leaving depth24, or after a *long* intra-depth24
 * idle (real inter-movie gap) — not after every short gap between ~15fps
 * MDEC frames. With SIMD IDCT a movie frame often finishes in one vblank;
 * treating !mdec_recently_active(3) as a cutover re-armed a 2-present full
 * black blank on every decode burst (BPE FMV flicker). Do not regress to
 * short-gap arming for MotK merges — MotK cutovers still arm via depth24
 * exit and long idle. */
static void depth24_cutover_tick(int depth24) {
    const int mdec_on = depth24 && mdec_recently_active(3);
    /* ~0.5s @60Hz — longer than inter-frame MDEC idle in a live movie. */
    const int mdec_long_idle = depth24 && !mdec_recently_active(30);
    if (!depth24) {
        s_d24_prev_mdec = 0;
        s_d24_cutover_blank = 0;
        s_d24_saw_gap = 1; /* next depth24+MDEC is a fresh movie cutover */
        return;
    }
    if (mdec_long_idle)
        s_d24_saw_gap = 1;
    if (s_d24_saw_gap && mdec_on && !s_d24_prev_mdec) {
        /* Hide the transitional present(s) that still show stale RGB888 junk. */
        s_d24_cutover_blank = 2;
        s_d24_saw_gap = 0;
    }
    s_d24_prev_mdec = mdec_on;
}

/* Depth24 FMV: CRTC width stays full (e.g. MotK 512) while MDEC uploads may
 * not cover the right side yet — leftover VRAM read as RGB888 flashes junk.
 * Present width is never shrunk; black-fill only the trailing uncovered cols.
 *
 * Match origin/master's span policy: when upload span is unknown (lim==0),
 * only blank the last ~8 columns. Blanking [0..w) on lim==0 (an older tip
 * path) turned MotK FMV into a permanent black screen after GP1(07h) hold
 * reset the span — hold ticks skip Swap, then the next present saw lim=0
 * and wiped the whole frame every vblank.
 *
 * Optional short cutover blank: full-frame black for 1–2 presents on movie
 * start / long idle resume only (see depth24_cutover_tick). */
static void depth24_stage_scanout(const GpuDisplayInfo *di, uint32_t *buf,
                                  uint32_t w) {
    if (!di || !buf || w == 0u)
        return;
    /* gpu.c stages the visible rows and black-fills the uncovered trailing
     * columns (the same code depth24_present_hold_exec_test renders). */
    const uint32_t rows = gpu_depth24_stage_scanout(
        di, buf, w, (uint32_t)g_video_depth24_trailing_margin);
    if (rows == 0u || w < 8u || s_d24_cutover_blank <= 0)
        return;
    s_d24_cutover_blank--;
    const size_t count = (size_t)w * di->screen_height;
    for (size_t i = 0; i < count; i++)
        buf[i] = 0xFF000000u;
}

enum {
    PSX_ASSIST_BIND_REWIND = 0,
    PSX_ASSIST_BIND_SAVE_STATE_MENU,
    PSX_ASSIST_BIND_FAST_FORWARD,   /* hold-to-fast-forward; pad twin of [KeyMap] Turbo */
    PSX_ASSIST_BIND_FAST_FORWARD_TOGGLE, /* press-to-latch; pad twin of [KeyMap] TurboToggle */
    PSX_ASSIST_BIND_COUNT
};

#define PSX_HOTKEY_PAD_BUTTON(code) (1 + (int)(code))
#define PSX_HOTKEY_PAD_BUTTON_COMBO(mask) (1000 + (int)(mask))
#define PSX_HOTKEY_PAD_IS_BUTTON(value) ((value) > 0 && (value) < 100)
#define PSX_HOTKEY_PAD_IS_AXIS(value) ((value) >= 100 && (value) < 1000)
#define PSX_HOTKEY_PAD_IS_BUTTON_COMBO(value) ((value) >= 1000)
#define PSX_HOTKEY_PAD_BUTTON_CODE(value) ((value) - 1)
#define PSX_HOTKEY_PAD_AXIS_CODE(value) (((value) - 100) / 2)
#define PSX_HOTKEY_PAD_AXIS_POSITIVE(value) (((value) - 100) & 1)
#define PSX_HOTKEY_PAD_BUTTON_COMBO_MASK(value) ((value) - 1000)
#define PSX_HOTKEY_PAD_SELECT_R3 \
    PSX_HOTKEY_PAD_BUTTON_COMBO(((uint32_t)1u << SDL_CONTROLLER_BUTTON_BACK) | \
                                ((uint32_t)1u << SDL_CONTROLLER_BUTTON_RIGHTSTICK))
#define PSX_HOTKEY_PAD_SELECT_R1 \
    PSX_HOTKEY_PAD_BUTTON_COMBO(((uint32_t)1u << SDL_CONTROLLER_BUTTON_BACK) | \
                                ((uint32_t)1u << SDL_CONTROLLER_BUTTON_RIGHTSHOULDER))
#define PSX_HOTKEY_PAD_SELECT_L1 \
    PSX_HOTKEY_PAD_BUTTON_COMBO(((uint32_t)1u << SDL_CONTROLLER_BUTTON_BACK) | \
                                ((uint32_t)1u << SDL_CONTROLLER_BUTTON_LEFTSHOULDER))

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

/* P1 host controller state for shortcut polling: the debug host layer while
 * armed, else P1's assigned SDL gamepad. */
static int p1_host_button_down(void*, int code) {
    uint16_t word;
    uint8_t st[4], lt, rt;
    if (host_pad_layer(&word, st, &lt, &rt))
        return (host_layer_sdl_held(word) >> code) & 1u;
    SDL_GameController* h = g_players[0].handle;
    if (!h || code < 0 || code >= SDL_CONTROLLER_BUTTON_MAX) return 0;
    return SDL_GameControllerGetButton(h, (SDL_GameControllerButton)code) != 0;
}

static int p1_host_axis_value(void*, int axis) {
    uint16_t word;
    uint8_t st[4], lt, rt;
    if (host_pad_layer(&word, st, &lt, &rt)) {
        switch (axis) {
        case SDL_CONTROLLER_AXIS_LEFTX: return ((int)st[0] - 0x80) * 256;
        case SDL_CONTROLLER_AXIS_LEFTY: return ((int)st[1] - 0x80) * 256;
        case SDL_CONTROLLER_AXIS_RIGHTX: return ((int)st[2] - 0x80) * 256;
        case SDL_CONTROLLER_AXIS_RIGHTY: return ((int)st[3] - 0x80) * 256;
        case SDL_CONTROLLER_AXIS_TRIGGERLEFT: return (int)lt * 128;
        case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: return (int)rt * 128;
        default: return 0;
        }
    }
    SDL_GameController* h = g_players[0].handle;
    if (!h || axis < 0 || axis >= SDL_CONTROLLER_AXIS_MAX) return 0;
    return SDL_GameControllerGetAxis(h, (SDL_GameControllerAxis)axis);
}

static int p1_host_present(void) {
    uint16_t word;
    uint8_t st[4], lt, rt;
    return host_pad_layer(&word, st, &lt, &rt) || g_players[0].handle;
}

/* Whether the title's direct allowance for `shortcut` is in force. Rewind's
 * needs Rewind enabled and not blocked by the title; otherwise its button is
 * neither claimed nor a one-button shortcut and reaches the guest pad. */
static int direct_shortcut_active(int shortcut) {
    if (shortcut < 0 || shortcut >= 32) return 0;
    return psx_hotkey_direct_active(
        g_direct_shortcut_allowed, shortcut,
        shortcut == PSX_ASSIST_BIND_REWIND, g_rewind_enabled,
        psx_rewind_title_blocked());
}

/* Whether host shortcut `shortcut` (PSX_ASSIST_BIND_*) bound to `binding` is
 * held. A one-button combination is direct only while the title allows that
 * shortcut; otherwise it is Select + button, like the legacy encoding. */
static int hotkey_shortcut_down(int shortcut, int binding) {
    if (!p1_host_present() || binding == 0)
        return 0;
    const int direct = direct_shortcut_active(shortcut);
    return psx_hotkey_pad_down(binding, direct, SDL_CONTROLLER_BUTTON_BACK,
                               p1_host_button_down, p1_host_axis_value,
                               nullptr);
}

/* Per frame, before P1 is sampled: the SDL buttons claimed by allowed direct
 * shortcuts leave the guest pad (claimed, and through release once claimed
 * while held). Rewind claims its button only while Rewind is enabled and the
 * title has not blocked it. */
static void direct_shortcut_claim_update(void) {
    const int bindings[PSX_ASSIST_BIND_COUNT] = {
        g_hotkey_pad_rewind, g_hotkey_pad_save_state_menu,
        g_hotkey_pad_fast_forward, g_hotkey_pad_fast_forward_toggle,
    };
    uint32_t claimed = 0, held = 0;
    for (int i = 0; i < PSX_ASSIST_BIND_COUNT; ++i) {
        if (!direct_shortcut_active(i)) continue;
        const int b = psx_hotkey_pad_single_button(bindings[i]);
        if (b >= 0) claimed |= 1u << b;
    }
    for (int code = 0; code < SDL_CONTROLLER_BUTTON_MAX && code < 32; ++code)
        if (p1_host_button_down(nullptr, code)) held |= 1u << code;
    g_p1_claimed_buttons =
        psx_hotkey_claim_update(&g_p1_claim_latched, claimed, held);
}

static int* hotkey_pad_binding_slot(int shortcut) {
    switch (shortcut) {
    case PSX_ASSIST_BIND_REWIND: return &g_hotkey_pad_rewind;
    case PSX_ASSIST_BIND_SAVE_STATE_MENU: return &g_hotkey_pad_save_state_menu;
    case PSX_ASSIST_BIND_FAST_FORWARD: return &g_hotkey_pad_fast_forward;
    case PSX_ASSIST_BIND_FAST_FORWARD_TOGGLE: return &g_hotkey_pad_fast_forward_toggle;
    default: return nullptr;
    }
}

/* A shortcut's pad binding before the player picks one: the title's direct
 * button, else its Select combination unless the title turned those off. */
static int title_pad_default(int shortcut) {
    if (shortcut == g_title_direct_shortcut)
        return PSX_HOTKEY_PAD_BUTTON_COMBO((uint32_t)1u << g_title_direct_button);
    if (!g_title_select_shortcuts) return 0;
    switch (shortcut) {
    case PSX_ASSIST_BIND_REWIND: return PSX_HOTKEY_PAD_SELECT_R3;
    case PSX_ASSIST_BIND_SAVE_STATE_MENU: return PSX_HOTKEY_PAD_SELECT_R1;
    case PSX_ASSIST_BIND_FAST_FORWARD: return PSX_HOTKEY_PAD_SELECT_L1;
    default: return 0;
    }
}

/* game.toml [controller] direct_shortcut(_button): that shortcut's default
 * becomes the one-button combination (saved settings still win) and the
 * launcher captures it as one button. */
static void apply_title_direct_shortcut(const std::string& shortcut,
                                        const std::string& button) {
    static const char* const kNames[PSX_ASSIST_BIND_COUNT] = {
        "rewind", "save_state_menu", "fast_forward", "fast_forward_toggle",
    };
    int index = -1;
    for (int i = 0; i < PSX_ASSIST_BIND_COUNT; ++i)
        if (shortcut == kNames[i]) index = i;
    const int code = (int)SDL_GameControllerGetButtonFromString(button.c_str());
    if (index < 0 || code < 0 || code >= SDL_CONTROLLER_BUTTON_MAX || code >= 32) {
        std::fprintf(stderr,
            "psxrecomp: [controller] direct_shortcut '%s' / button '%s' "
            "not recognised; ignored\n", shortcut.c_str(), button.c_str());
        return;
    }
    g_title_direct_shortcut = index;
    g_title_direct_button = code;
    *hotkey_pad_binding_slot(index) =
        PSX_HOTKEY_PAD_BUTTON_COMBO((uint32_t)1u << code);
}

static int savestate_menu_open = 0;
static int savestate_menu_slot = 0;
static int savestate_menu_ignore_toggle_release = 0;
static SDL_Keycode savestate_menu_open_key = 0;
static int savestate_menu_key_direction = 0;

static void savestate_menu_sync_overlay(void) {
    const char* unavailable = nullptr;
    if (savestate_title_blocked() || !psx_mod_netplay_savestates_supported())
        unavailable = "SAVE STATES ARE UNAVAILABLE IN THIS GAME MODE";
    else if (psx_netplay_active() && !psx_netplay_is_host())
        unavailable = "ONLY THE NETPLAY HOST CAN SAVE OR LOAD";
    psx_savestate_menu_set_unavailable(unavailable);
    psx_savestate_menu_set_state(savestate_menu_open, savestate_menu_slot);
}

static void savestate_menu_close(void) {
    savestate_menu_open = 0;
    savestate_menu_key_direction = 0;
    savestate_menu_sync_overlay();
    host_osd_push("Save states closed", 800);
}

static void savestate_menu_toggle(SDL_Keycode opened_by_key) {
    psx_local_mouse_reset();
    if (psx_rewind_is_open())
        return;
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
    if (savestate_title_blocked() || !psx_mod_netplay_savestates_supported()) {
        host_osd_push("Save states are unavailable in this game mode", 1800);
        return 0;
    }
    if (slot == SAVESTATE_QUICK_SLOT && psx_netplay_active()) {
        host_osd_push("Use the Save states menu during netplay", 1800);
        return 0;
    }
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
    if (psx_netplay_active()) {
        if (!psx_netplay_is_host()) {
            host_osd_push("Save states are host-only in netplay", 1500);
            return 0;
        }
        if (save)
            return psx_netplay_request_save(slot);
        else
            return psx_netplay_request_load(slot);
    } else if (save) {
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

    /* Match the displayed PSX labels and the player's actual bindings. This
     * also includes keyboard-as-pad and the explicit TCP host input layer. */
    uint16_t buttons = pad_buttons_for(g_players[0], 1, true);
    uint16_t host_word;
    uint8_t sticks[4], lt, rt;
    if (host_pad_layer(&host_word, sticks, &lt, &rt)) buttons = host_word;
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

    const int toggle = hotkey_shortcut_down(PSX_ASSIST_BIND_SAVE_STATE_MENU, g_hotkey_pad_save_state_menu);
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

static int rewind_toggle_buttons_down(void) {
    return hotkey_shortcut_down(PSX_ASSIST_BIND_REWIND, g_hotkey_pad_rewind);
}

static void rewind_poll_toggle_buttons(void) {
    static int was_down;
    int down = rewind_toggle_buttons_down();
    if (down && !was_down && !psx_rewind_is_open()) {
        psx_local_mouse_reset();
        rewind_toggle();
    }
    was_down = down;
}

static void savestate_menu_poll_toggle_buttons(void) {
    static int was_down;
    int down = hotkey_shortcut_down(PSX_ASSIST_BIND_SAVE_STATE_MENU, g_hotkey_pad_save_state_menu);
    if (down && !was_down && !psx_rewind_is_open())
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
    const double mult = manual_fast_forward_multiplier();
    if (mult < 0)
        snprintf(msg, sizeof(msg), "Fast forward: max (locked)");
    else
        snprintf(msg, sizeof(msg), "Fast forward: %.1fx (locked)", mult);
    host_osd_push(msg, 900);
}

static void fast_forward_toggle_poll_buttons(void) {
    static int was_down;
    int down = hotkey_shortcut_down(PSX_ASSIST_BIND_FAST_FORWARD_TOGGLE, g_hotkey_pad_fast_forward_toggle);
    static int primary_was_down;
    uint8_t host_keys[SDL_NUM_SCANCODES];
    psx_keybinds_host_keys(SDL_GetKeyboardState(NULL), host_keys);
    int primary_down = (host_hotkey_input_focused() &&
        host_keymap_down(HOST_KEYMAP_TURBO, host_keys, (int)SDL_GetModState())) ||
        hotkey_shortcut_down(PSX_ASSIST_BIND_FAST_FORWARD, g_hotkey_pad_fast_forward);
    if (g_fast_forward_toggle_mode && primary_down && !primary_was_down && !down)
        fast_forward_toggle_flip();
    primary_was_down = primary_down;
    if (down && !was_down)
        fast_forward_toggle_flip();
    was_down = down;
}

static void rewind_poll_nav(uint32_t now_ms) {
    const Uint8 *keys = SDL_GetKeyboardState(NULL);
    /* Without input focus the direct keys read as released, so a key latched
     * across a focus change cannot keep the rewind cursor moving. */
    const int kb = host_hotkey_input_focused() ? 1 : 0;
    int left = (kb && keys[SDL_SCANCODE_LEFT]) ? 1 : 0;
    int right = (kb && keys[SDL_SCANCODE_RIGHT]) ? 1 : 0;
    /* Direct menu keys supplement the configured pad bindings below. Letter
     * aliases conflict with remaps: X is Cross by default, so treating X as
     * Cancel sets both edges and silently cancels every keyboard load. */
    int acc = (kb && (keys[SDL_SCANCODE_RETURN] || keys[SDL_SCANCODE_SPACE])) ? 1 : 0;
    int can = (kb && (keys[SDL_SCANCODE_ESCAPE] || keys[SDL_SCANCODE_BACKSPACE])) ? 1 : 0;
    /* Honor remapped Cross/Circle (and Select/R3) via the same pad path as
     * gameplay — GameController A/B alone miss keyboard-as-pad and remaps. */
    uint16_t btn = pad_buttons_for(g_players[0], 1, true);
    {
        uint16_t host_word;
        uint8_t host_st[4], host_lt, host_rt;
        if (host_pad_layer(&host_word, host_st, &host_lt, &host_rt))
            btn = host_word;
    }
    if ((btn & PAD_LEFT) == 0)
        left = 1;
    if ((btn & PAD_RIGHT) == 0)
        right = 1;
    if ((btn & PAD_CROSS) == 0)
        acc = 1;
    if ((btn & PAD_CIRCLE) == 0 || (btn & PAD_SELECT) == 0 ||
        (btn & PAD_R3) == 0)
        can = 1;
    /* Buttons above already honor the player's PSX bindings. A second raw
     * A/B poll would override those mappings while showing Cross/Circle. */
    const int lx = p1_host_axis_value(nullptr, SDL_CONTROLLER_AXIS_LEFTX);
    if (lx < -16000) left = 1;
    if (lx > 16000) right = 1;
    psx_rewind_nav_held(left, right, acc, can, now_ms);
}

static void rewind_pause_present(void) {
    psx_rewind_present_tick((uint32_t)SDL_GetTicks());

    if (g_gl_active) {
        gl_renderer_set_interpolation_suspended(1);
        /* A menu can pause before the first guest present. Give its draw
         * callback a blank host frame when no held frame exists, or input
         * handled during draw (including Resume) can never release pause. */
        if (!gl_renderer_present_hold_last()) gl_renderer_present_blank();
    } else if (g_vk_active) {
        vk_renderer_present_blank();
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

/* Menu actions execute at a VBlank boundary without resetting the guest. */
static int runtime_menu_chord_down(void) {
    return p1_host_button_down(nullptr, SDL_CONTROLLER_BUTTON_BACK) &&
           p1_host_button_down(nullptr, SDL_CONTROLLER_BUTTON_LEFTSTICK);
}
static int runtime_menu_chord_was;
static bool mouse_seat_configured(void) {
    for (int s = 0; s < PSX_MAX_PLAYERS; s++)
        if (g_players[s].kind == 3) return true;
    return false;
}

static void mouse_set_relative(bool on) {
    if (on == g_mouse_captured || !sdl_window) return;
    if (!on) {
        for (int s = 0; s < PSX_MAX_PLAYERS; ++s)
            if (g_players[s].kind == 3) sio_mouse_clear_input(s);
    }

    if (!SDL_SetWindowRelativeMouseMode(sdl_window, on)) return;

    g_mouse_captured = on;
}

/* Capture while the player wants it, the window has focus and no host menu
 * is open; release otherwise so the pointer is usable. */
static bool mouse_capture_requested(void) {
    return !g_headless && !psx_netplay_active() && mouse_seat_configured() &&
           g_mouse_capture_wanted && host_hotkey_input_focused() &&
           !savestate_menu_open && !psx_host_ui_capture_active() &&
           !psx_runtime_menu_is_open() && !psx_rewind_is_open();
}

static void mouse_capture_sync(void) {
    mouse_set_relative(mouse_capture_requested());
}

static void latch_mouse_button_down(const SDL_MouseButtonEvent& event) {
    const bool left = event.button == SDL_BUTTON_LEFT;
    const bool right = event.button == SDL_BUTTON_RIGHT;
    if ((!left && !right) || !g_mouse_captured || !sdl_window ||
        event.windowID != SDL_GetWindowID(sdl_window) || event.which == SDL_TOUCH_MOUSEID ||
        !mouse_capture_requested() || savestate_input_guard_active()) return;

    if (event.which == SDL_PEN_MOUSEID) return;

    for (int s = 0; s < PSX_MAX_PLAYERS; ++s)
        if (g_players[s].kind == 3) sio_mouse_latch_press(s, left, right);
}

static void mouse_capture_toggle(void) {
    if (!mouse_seat_configured()) return;
    g_mouse_capture_wanted = !g_mouse_capture_wanted;
    mouse_capture_sync();
    char key[32];
    char msg[80];
    host_keymap_label(HOST_KEYMAP_MOUSE_CAPTURE, key, sizeof(key));
    if (g_mouse_capture_wanted)
        std::snprintf(msg, sizeof(msg), "Mouse captured (%s releases)", key);
    else
        std::snprintf(msg, sizeof(msg), "Mouse released (%s captures)", key);
    host_osd_push(msg, 1500);
}

/* Feed host pointer motion and buttons into every mouse seat. Motion is
 * scaled by mouse_sensitivity; the sub-count remainder carries to the next
 * frame. Released capture or lost focus feeds nothing and drops unread
 * motion, and both buttons read released. */
static void sample_mouse_ports(void) {
    if (g_headless || !mouse_seat_configured()) return;
    mouse_capture_sync();
    float fx = 0.0f, fy = 0.0f;

    const SDL_MouseButtonFlags buttons = SDL_GetRelativeMouseState(&fx, &fy);

    const bool live = g_mouse_captured && mouse_capture_requested();
    int dx = 0, dy = 0;
    if (live) {
        const double x = (double)fx * g_mouse_sensitivity + g_mouse_frac[0];
        const double y = (double)fy * g_mouse_sensitivity + g_mouse_frac[1];
        dx = (int)x;
        dy = (int)y;
        g_mouse_frac[0] = x - dx;
        g_mouse_frac[1] = y - dy;
    } else {
        g_mouse_frac[0] = g_mouse_frac[1] = 0.0;
    }
    for (int s = 0; s < PSX_MAX_PLAYERS; s++) {
        if (g_players[s].kind != 3) continue;
        if (!live) {
            sio_mouse_clear_input(s);
            continue;
        }
        sio_mouse_add_motion(s, dx, dy);
        sio_set_mouse_buttons(s, (buttons & SDL_BUTTON_LMASK) != 0,
                              (buttons & SDL_BUTTON_RMASK) != 0);
    }
}

static bool guncon_seat_configured(void) {
    for (int s = 0; s < PSX_MAX_PLAYERS; s++)
        if (g_players[s].kind == 4) return true;
    return false;
}

static SDL_Cursor* g_guncon_cursor = nullptr;
static bool g_guncon_cursor_on = false;

static void guncon_cursor_sync(bool on) {
    if (on == g_guncon_cursor_on) return;
    if (on) {
        if (!g_guncon_cursor)
            g_guncon_cursor = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_CROSSHAIR);
        if (g_guncon_cursor) SDL_SetCursor(g_guncon_cursor);
    } else {
        SDL_SetCursor(SDL_GetDefaultCursor());
    }
    g_guncon_cursor_on = on;
}

/* Aim every GunCon seat at the host pointer. The pointer's place over the
 * letterboxed game image becomes X/Y through the game's GP1(06h)/(07h)
 * display range (guncon_map.h). Outside the image, with the side button held
 * (off-screen reload), without focus, in a host menu or while a PS1 Mouse
 * holds the pointer captured, the gun sees no light and its buttons read
 * released. Left button = trigger, right = A, middle = B. */
static void sample_guncon_ports(void) {
    if (g_headless || !guncon_seat_configured() || !sdl_window) return;
    const bool menu = savestate_menu_open || psx_host_ui_capture_active() ||
                      psx_rewind_is_open();
    const bool live = host_hotkey_input_focused() && !psx_netplay_active() && !menu && !g_mouse_captured;
    guncon_cursor_sync(live);
    uint16_t gx = (uint16_t)SIO_GUNCON_NO_LIGHT_X, gy = (uint16_t)SIO_GUNCON_NO_LIGHT_Y;
    uint16_t btn = 0xFFFFu;
    if (live) {

        float mx = 0.0f, my = 0.0f;
        (void)SDL_GetMouseState(&mx, &my);

        const Uint8* keys = SDL_GetKeyboardState(NULL);
        auto held = [&](int c) { return psx_keybinds_guncon_held(keys, c); };
        int no_light = 0;
        btn = guncon_host_buttons(held(PSX_GC_TRIGGER), held(PSX_GC_A), held(PSX_GC_B),
                                  held(PSX_GC_NO_LIGHT), held(PSX_GC_OFFSCREEN_SHOT),
                                  &no_light);
        int ww = 0, wh = 0;
        SDL_GetWindowSize(sdl_window, &ww, &wh);
        int rx = 0, ry = 0, rw = 0, rh = 0;
        guncon_letterbox(ww, wh, g_video_aspect_num, g_video_aspect_den,
                         &rx, &ry, &rw, &rh);
        if (rw > 0 && rh > 0 && !no_light) {
            uint32_t x1 = 0, x2 = 0, y1 = 0, y2 = 0, hr1 = 0, hr2 = 0;
            gpu_get_crtc_debug(&x1, &x2, &y1, &y2, &hr1, &hr2);
            guncon_map_pointer(((double)mx - rx) / (double)rw,
                               ((double)my - ry) / (double)rh,
                               x1, x2, y1, y2, psx_video_timing_is_pal(),
                               &gx, &gy);
        }
    }
    for (int s = 0; s < PSX_MAX_PLAYERS; s++) {
        if (g_players[s].kind != 4) continue;
        sio_set_guncon_state(s, btn, gx, gy);
    }
}

static void runtime_menu_poll_toggle(void) {
    const int down = runtime_menu_chord_down();
    if (down && !runtime_menu_chord_was && host_hotkey_input_focused() && !savestate_menu_open &&
        !psx_rewind_is_open()) psx_runtime_menu_open();
    runtime_menu_chord_was = down;
}
static void runtime_menu_host_loop(void) {
    if (!psx_runtime_menu_is_open()) return;
    psx_local_mouse_begin(sdl_window, false);
    psx_local_mouse_reset();
    freeze_heartbeat_set_paused(1);
    psx_sdl_audio_set_paused(sdl_audio_device, 1);
    const int buttons[] = { SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_DPAD_UP,
        SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_BUTTON_DPAD_LEFT,
        SDL_CONTROLLER_BUTTON_DPAD_RIGHT, SDL_CONTROLLER_BUTTON_A };
    int held[6];
    for (int i = 0; i < 6; ++i) held[i] = p1_host_button_down(nullptr, buttons[i]);
    int chord_was = runtime_menu_chord_down();
    while (psx_runtime_menu_is_open()) {

        SDL_Event ev;
        while (!g_headless && SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                psx_runtime_menu_close();
                psx_crash_trace_set_exit_origin("sdl_window_close");
                shutdown_runtime();
                std::exit(0);
            } else if (ev.type == SDL_CONTROLLERDEVICEADDED) {
                refresh_player_devices();
            } else if (ev.type == SDL_CONTROLLERDEVICEREMOVED) {
                close_controller();
                refresh_player_devices();
            } else if (ev.type == SDL_KEYDOWN) {

                const SDL_Keycode key = ev.key.key;
                const int mod = ev.key.mod, scan = ev.key.scancode, repeat = ev.key.repeat;

                if (!repeat && host_keymap_match_event(HOST_KEYMAP_OPEN_LAUNCHER, key, scan, mod))
                    psx_runtime_menu_close();
                else if (key == SDLK_ESCAPE || key == SDLK_BACKSPACE) psx_runtime_menu_input(PSX_MENU_BACK, repeat);
                else if (key == SDLK_UP) psx_runtime_menu_input(PSX_MENU_UP, repeat);
                else if (key == SDLK_DOWN) psx_runtime_menu_input(PSX_MENU_DOWN, repeat);
                else if (key == SDLK_LEFT) psx_runtime_menu_input(PSX_MENU_LEFT, repeat);
                else if (key == SDLK_RIGHT) psx_runtime_menu_input(PSX_MENU_RIGHT, repeat);
                else if (key == SDLK_RETURN || key == SDLK_SPACE) psx_runtime_menu_input(PSX_MENU_ACCEPT, repeat);
            }
        }
        const int chord = runtime_menu_chord_down();
        if (chord && !chord_was) psx_runtime_menu_close();
        chord_was = chord;
        for (int i = 0; i < 6; ++i) {
            const int down = p1_host_button_down(nullptr, buttons[i]);
            if (down && !held[i]) psx_runtime_menu_input(PSX_MENU_BACK + i, 0);
            held[i] = down;
        }
        if (!g_headless || g_headless_opengl) rewind_pause_present();
        starvation_watchdog_heartbeat();
        SDL_Delay(g_headless ? 1 : 8);
    }
    runtime_menu_chord_was = runtime_menu_chord_down();
    psx_sdl_audio_set_paused(sdl_audio_device, 0);
    freeze_heartbeat_set_paused(0);
    present_session_reset();
    g_audio_cycle_resync = 1;
    dynres_note_savestate_loaded();
    savestate_input_guard_arm();
}

/* Freeze guest in vblank present while the rewind filmstrip is open. */
static void rewind_host_pause_loop(void) {
    jogcon_ffb_neutral_all();   /* the wheel goes slack while paused */
    psx_local_mouse_begin(sdl_window, false);
    psx_local_mouse_reset();
    freeze_heartbeat_set_paused(1);
    while (psx_rewind_is_open()) {

        if (g_headless) debug_server_poll();

        if (g_headless) {
            rewind_poll_nav((uint32_t)SDL_GetTicks());
            starvation_watchdog_heartbeat();
            SDL_Delay(1);
            continue;
        }
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            (void)psx_local_mouse_event(ev);
            if (ev.type == SDL_QUIT) {
                psx_crash_trace_set_exit_origin("sdl_window_close");
                shutdown_runtime();
                std::exit(0);
            } else if (ev.type == SDL_CONTROLLERDEVICEADDED) {
                refresh_player_devices();
            } else if (ev.type == SDL_CONTROLLERDEVICEREMOVED) {
                close_controller();
                refresh_player_devices();
            } else if (ev.type == SDL_KEYDOWN) {

                const SDL_Keymod mod = ev.key.mod;
                const SDL_Keycode key = ev.key.key;
                const SDL_Scancode scancode = ev.key.scancode;
                const int repeat = ev.key.repeat ? 1 : 0;

                if (!repeat &&
                    host_keymap_match_event(HOST_KEYMAP_REWIND, (int)key,
                                            (int)scancode, (int)mod)) {
                    rewind_toggle();
                }
            }
        }
        rewind_poll_nav((uint32_t)SDL_GetTicks());
        rewind_pause_present();
        starvation_watchdog_heartbeat();
        SDL_Delay(8);
    }
    freeze_heartbeat_set_paused(0);
    /* Swallow the still-held close press so it doesn't bleed into the game. */
    savestate_input_guard_arm();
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
        log_present_cadence();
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
    psx_local_mouse_begin(sdl_window, false);
    psx_local_mouse_reset();
    freeze_heartbeat_set_paused(1);
    psx_sdl_audio_set_paused(sdl_audio_device, 1);
    while (psx_host_pause_depth() > 0) {
        /* Keep pause-pop and quit serviceable in shipping builds too.
         * The debug server remains opt-in; polling is a no-op without it. */
        debug_server_poll();
        SDL_Event ev;
        while (!g_headless && SDL_PollEvent(&ev)) {
            (void)psx_local_mouse_event(ev);
            if (host_pause_event(ev)) continue;
            if (ev.type == SDL_QUIT) {
                psx_crash_trace_set_exit_origin("sdl_window_close");
                shutdown_runtime();
                std::exit(0);
            } else if (ev.type == SDL_CONTROLLERDEVICEADDED) {
                refresh_player_devices();
            } else if (ev.type == SDL_CONTROLLERDEVICEREMOVED) {
                close_controller();
                refresh_player_devices();
            }
        }
        host_pause_service();
        if (psx_host_pause_take_step() && psx_host_pause_depth() > 0) {
            s_host_step_serial = s_host_vblank_serial;   /* sfex2p-port */
            break;
        }
        if (!g_headless) rewind_pause_present();
        starvation_watchdog_heartbeat();
        SDL_Delay(g_headless ? 1 : 8);
    }
    psx_sdl_audio_set_paused(sdl_audio_device, 0);
    freeze_heartbeat_set_paused(0);
    /* Resume the way a savestate load does: the pacer's deadline is now in
     * the past, and without a re-anchor it pays the pause back as up to ~12
     * unpaced frames (a visible catch-up burst). Re-anchor presentation and
     * the FPS baseline, resync guest-cycle audio budgeting, and hold dynamic
     * resolution so the pause's wall time is not read as an overrun. */
    present_session_reset();
    g_audio_cycle_resync = 1;
    dynres_note_savestate_loaded();
    /* Swallow the still-held resume press so it doesn't reach the game. */
    savestate_input_guard_arm();
}

static int host_pause_refuse_netplay(void) { return psx_netplay_active() ? 1 : 0; }

/* Freeze guest in vblank present while the save-state slot menu is open. */
static void savestate_menu_host_pause_loop(void) {
    jogcon_ffb_neutral_all();   /* the wheel goes slack while paused */
    psx_local_mouse_begin(sdl_window, false);
    psx_local_mouse_reset();
    freeze_heartbeat_set_paused(1);
    while (savestate_menu_open) {

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            (void)psx_local_mouse_event(ev);
            if (ev.type == SDL_QUIT) {
                psx_crash_trace_set_exit_origin("sdl_window_close");
                shutdown_runtime();
                std::exit(0);
            } else if (ev.type == SDL_CONTROLLERDEVICEADDED) {
                refresh_player_devices();
            } else if (ev.type == SDL_CONTROLLERDEVICEREMOVED) {
                close_controller();
                refresh_player_devices();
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
        rewind_pause_present();
        starvation_watchdog_heartbeat();
        SDL_Delay(8);
    }
    freeze_heartbeat_set_paused(0);
    /* Swallow the close press; a just-queued save must not snapshot it. */
    savestate_input_guard_arm();
}

/* Epilogue for netplay admit/pace AFTER all C++ RAII in the present body
 * is destroyed — episode snap load longjmps via psx_netplay_rb_flush_resume and
 * must not cross non-trivial destructors (UB / guest crash). */
struct NetplayVblankEpilogue {
    int do_epilogue = 0;
    int skip_pace = 0;
    int override = -1;
};

/* Ctrl+F6: move controller 1 to console Port 2, or back. Held buttons are
 * released, as after a pad reconnect. */
static void controller_port_swap_toggle(void) {
    if (!controller_port_swap_available()) {
        host_osd_push(psx_netplay_active() ? "Port swap is unavailable during netplay"
                                           : "Port swap is unavailable with this input setup",
                      1800);
        return;
    }
    g_controller_ports_swapped = !g_controller_ports_swapped;
    controller_port_swap_sync();
    savestate_input_guard_arm();
    host_osd_push(g_controller_ports_swapped ? "Controller 1 is in console port 2"
                                             : "Controller 1 is in console port 1",
                  1800);
}

/* Called from gpu_vblank_tick() at each simulated vblank. */

// Shared by early and post-pacer sampling: do not PumpEvents without draining
// ordered motion/control events and the existing hotkeys before folding binds.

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
            std::fprintf(stderr, "psxrecomp input: detached controller slot=%d instance=%d; recovering\n",
                         s + 1, (int)p.instance);
        last_retry_ms = now_ms;
        refresh_player_devices();
        break;
    }
}

static void toggle_live_pad_mode(int s) {
    if (s < 0 || s >= PSX_MAX_PLAYERS || !live_pad_mode(s) ||
        !sio_get_pad_connected(s) || savestate_menu_open || psx_rewind_is_open() ||
        psx_runtime_menu_is_open() || savestate_input_guard_active()) return;
    if (!sio_toggle_pad_mode(s))
        host_osd_push("Controller mode is locked by the game", 1500);
    else
        host_osd_push(sio_get_pad_analog(s) ? "Digital mode requested" :
                                               "Analog mode requested", 1500);
}

static bool drain_host_events() {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (steam_desktop_echo_event(ev)) continue;
        if (psx_local_mouse_event(ev)) continue;
        if (f11_fullscreen_event(ev)) continue;
        /* In-game overlay provider sees events first (host_overlay.h P3). */
        if (psx_host_input_sink_dispatch(&ev)) continue;
        if (ev.type == SDL_QUIT) {
            if (psx_netplay_active()) {
                netplay_soft_exit("sdl_window_close");
                return false;
            }
            psx_crash_trace_set_exit_origin("sdl_window_close");
            shutdown_runtime();
            std::exit(0);
        } else if (ev.type == SDL_CONTROLLERDEVICEADDED) {
            refresh_player_devices();
        } else if (ev.type == SDL_CONTROLLERDEVICEREMOVED) {
            bool ours = false;
            for (int s = 0; s < PSX_MAX_PLAYERS; s++) {

                if (ev.gdevice.which == g_players[s].instance) { ours = true; break; }

            }
            if (ours) {
                close_controller();
                refresh_player_devices();
            }
        } else if (ev.type == SDL_CONTROLLERBUTTONDOWN) {

            const auto button = ev.gbutton.button;
            const auto instance = ev.gbutton.which;

            if (button == SDL_CONTROLLER_BUTTON_MISC1 && host_hotkey_input_focused())
                for (int s = 0; s < PSX_MAX_PLAYERS; ++s)
                    if (g_players[s].kind == 2 && g_players[s].instance == instance)
                        toggle_live_pad_mode(s);
        } else if (ev.type == SDL_MOUSEBUTTONDOWN) {
            latch_mouse_button_down(ev.button);
        } else if (ev.type == SDL_KEYDOWN) {

            const SDL_Keymod mod = ev.key.mod;
            const SDL_Keycode key = ev.key.key;
            const SDL_Scancode scancode = ev.key.scancode;
            const int key_repeat = ev.key.repeat ? 1 : 0;

            if (!key_repeat && host_hotkey_input_focused() &&
                host_keymap_match_event(HOST_KEYMAP_ANALOG_MODE, key, scancode, mod)) {
                toggle_live_pad_mode(0);
                continue;
            }
            if (!key_repeat && host_keymap_match_event(HOST_KEYMAP_OPEN_LAUNCHER, key, scancode, mod) &&
                !savestate_menu_open && !psx_rewind_is_open() && psx_runtime_menu_open()) continue;
            if (!key_repeat && mouse_seat_configured() && !psx_netplay_active() &&
                host_keymap_match_event(HOST_KEYMAP_MOUSE_CAPTURE, key, scancode, mod)) {
                mouse_capture_toggle();
                continue;
            }
            if (key == SDLK_ESCAPE && psx_netplay_active()) {
                netplay_soft_exit("netplay_escape");
                return false;
            }

            if (!key_repeat &&
                host_keymap_match_event(HOST_KEYMAP_REWIND, (int)key,
                                        (int)scancode, (int)mod)) {
                psx_local_mouse_reset();
                rewind_toggle();
            }
            else if (!key_repeat &&
                     host_keymap_match_event(HOST_KEYMAP_SAVE_STATE_MENU,
                                             (int)key, (int)scancode,
                                             (int)mod)) {
                psx_local_mouse_reset();
                savestate_menu_toggle(key);
            }
            else if (!key_repeat &&
                     host_keymap_match_event(HOST_KEYMAP_SWAP_CONTROLLER_PORTS,
                                             (int)key, (int)scancode,
                                             (int)mod)) {
                controller_port_swap_toggle();
            }
            else if (key == SDLK_c && (mod & KMOD_CTRL)) {
                const int rc = psx_disc_tray_cycle(0, PSX_DISC_TRAY_ORIGIN_HOTKEY_REINSERT);
                host_osd_push(rc == PSX_DISC_TRAY_OK ? "CD reinsert" :
                              "Disc changes are unavailable in this game mode.", 1500);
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
                     host_keymap_match_event(HOST_KEYMAP_CAPTURE_MARK,
                                             (int)key, (int)scancode,
                                             (int)mod)) {

                host_osd_push("Capture mark needs a debug-tools build", 2000);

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
            /* Fullscreen toggle: Alt+Enter or Cmd/Ctrl+F. Toggles between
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

static bool local_mouse_live(int override_word) {
    PadExtGate g{};
    g.injected_input = override_word >= 0;

    g.headless = g_headless;
    g.netplay_active = psx_netplay_active();
    g.netplay_resim = psx_netplay_is_resimulating();
    g.selfcheck_locked = psx_selfcheck_input_locked();
    g.selfcheck_resim = psx_selfcheck_resim_active();
    g.render_pass = g_psx_render_pass_active;
    g.savestate_menu_open = savestate_menu_open;
    g.rewind_open = psx_rewind_is_open();
    g.input_guard = savestate_input_guard_active();
    g.ui_capture = psx_host_ui_capture_active();
    return pad_ext_live(&g) != 0;
}

/* Retain the sampled frame even after the final timed override is consumed. */
static bool s_digital_pad_injected_frame = false;

/* Opt-in host diagnostics: sampled at most once per second on the producer
 * thread. No callback I/O, guest timing changes or extra audio queue. Counts
 * are process-lifetime totals; underruns are depletion episodes, overflow is
 * dropped frames, and closes do not include driver-internal resets. */
static void audio_buffer_diagnostics_tick() {
    if (!psx_audio_sync_diagnostics() || !sdl_audio_device || !s_drc_ready) return;
    static uint64_t previous = 0;
    const uint64_t now = SDL_GetPerformanceCounter();
    const uint64_t freq = SDL_GetPerformanceFrequency();
    if (previous && now - previous < freq) return;
    previous = now;
    psx_sdl_audio_lock(sdl_audio_device);
    const double fill = rab_fill_ms(&s_drc), active = s_drc.cfg.target_ms;
    const rab_stats stats = s_drc.stats;
    psx_sdl_audio_unlock(sdl_audio_device);
    std::fprintf(stderr, "audio-buffer time_ms=%.1f configured_target_ms=%d active_target_ms=%.1f fill_ms=%.2f underruns=%llu overflow_frames=%llu device_closes=%llu stream_clears=%llu bridge_initializations=%llu\n",
        now * 1000.0 / freq, psx_audio_sync_target(180), active, fill,
        (unsigned long long)stats.underrun_events, (unsigned long long)stats.overflow_drops,
        (unsigned long long)audio_host_closes, (unsigned long long)audio_stream_clears,
        (unsigned long long)audio_bridge_inits);
}

/* ---- Player replays (replay_session.h): the host side of playback ----
 *
 * PSX_REPLAY_FILE=FILE (or --replay FILE) plays a replay from the first
 * vblank: a power-on replay at that boundary, an anchored one after its
 * save state loads. A launcher hands a replay over by setting
 * PSX_REPLAY_FILE before the game starts, as it does PSX_LOAD_SLOT.
 * PSX_REPLAY_VERDICT=FILE (--replay-verdict) writes the verdict JSON;
 * PSX_REPLAY_EXIT_AT_END=1 exits when playback ends: 0 in sync, 3 out of
 * sync, 4 failed, stopped or not played; PSX_REPLAY_FAST=1 (--replay-fast)
 * plays at fast-forward.
 *
 * Recording: PSX_REPLAY_RECORD_BOOT=1, or the launcher's "Record replay"
 * (RECOMP_LAUNCHER_HAS_RECORD_REPLAY), records from power-on into
 * PSX_REPLAY_RECORD_FILE, or into <save root>/replays/<serial>-boot-<UTC
 * time>.psxrpl. PSX_REPLAY_RECORD_FILE with PSX_REPLAY_RECORD_AT=N records
 * from an anchor state saved at vblank N. PSX_REPLAY_RECORD_FRAMES=N stops
 * after N frames; otherwise quitting the game ends and writes the replay.
 * With PSX_REPLAY_EXIT_AT_END=1 a recording exits 0 when written, 5 when
 * not. */
static const char *g_replay_cli_path = nullptr;
/* sfex2p-port: this start loads a replay or a save state of its own. */
extern "C" int psx_starts_from_file(void) {
    const char *replay = std::getenv("PSX_REPLAY_FILE"), *slot = std::getenv("PSX_LOAD_SLOT");
    return g_replay_cli_path || (replay && replay[0]) || (slot && slot[0]);
}
static const char *g_replay_cli_verdict = nullptr;
static bool g_replay_cli_fast = false;
static std::filesystem::path s_replay_bios_file;
static std::string s_replay_exe_sha256, s_replay_saved_settings;
static bool s_replay_bios_crc_ok = false, s_replay_product_hashed = false;
static const CPUState *s_replay_cpu = nullptr;
static std::string s_replay_serial;

extern "C" void replay_host_osd(const char *text, int ms) {
    std::fprintf(stdout, "replay_osd: %s\n", text);
    std::fflush(stdout);
    host_osd_push(text, ms);
}

extern "C" int replay_host_identity(ReplayIdentity *id, char *why, size_t cap) {
    return replay_identity_current(id, psx_bios_hle_enabled(), psx_bios_hle_boot_skip_enabled(), why, cap);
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
    for (char c : PSXRecompV4::mod_runtime_fingerprint())
        if (c >= 0x21 && c <= 0x7e && out.size() < 200) out.push_back(c);
    return out.empty() ? std::string("none") : out;
}

/* The settings that change guest timing but are not in a save state; a
 * power-on replay also needs the pad types and the post-BIOS CD speed. */
static std::string replay_settings_capture(void) {
    char text[1024];
    std::snprintf(text, sizeof(text),
                  "cd_speed=%d\ncd_instant_rate=%d\nturbo_loads=%d\nturbo_load_wall=%d\n"
                  "p1_connected=%d\np1_config_capable=%d\nmods=%s\n"
                  "cd_game_speed=%d\nauto_skip_fmv=%d\nidle_skip=%d\n"
                  "p1_analog=%d\np2_connected=%d\np2_config_capable=%d\np2_analog=%d\n",
                  cdrom_get_speed(), cdrom_get_instant_rate(), g_turbo_loads_enabled, g_turbo_load_wall_multiplier,
                  sio_get_pad_connected(0), sio_get_pad_config_capable(0), replay_mods_fingerprint().c_str(),
                  cdrom_get_game_speed(), g_auto_skip_fmv, psx_idle_skip_is_enabled(), sio_get_pad_analog(0),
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
        if (key == "cd_speed") cdrom_set_speed(v);
        else if (key == "cd_instant_rate") { if (v > 0) cdrom_set_instant_rate(v); }
        else if (key == "turbo_loads") g_turbo_loads_enabled = v ? 1 : 0;
        else if (key == "turbo_load_wall") g_turbo_load_wall_multiplier = v;
        else if (key == "p1_connected" || key == "p2_connected") sio_set_pad_connected(key[1] - '1', v ? 1 : 0);
        else if (key == "p1_config_capable" || key == "p2_config_capable")
            sio_set_pad_config_capable(key[1] - '1', v ? 1 : 0);
        else if (key == "p1_analog" || key == "p2_analog") {
            /* A type change resets the pad's config latch: apply only a change. */
            const int slot = key[1] - '1';
            if (sio_get_pad_analog(slot) != v) sio_set_pad_type(slot, v, 0x80, 0x80, 0x80, 0x80);
        }
        else if (key == "mods") ok = value == replay_mods_fingerprint();
        else if (key == "cd_game_speed") cdrom_set_game_speed(v);
        else if (key == "auto_skip_fmv") g_auto_skip_fmv = v ? 1 : 0;
        else if (key == "idle_skip") g_idle_skip_enabled = v ? 1 : 0;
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
    sio_cards_replaced();
    return 1;
}
extern "C" void replay_host_cards_restore(void) {
    sio_cards_replaced();
    memcard_replay_end();
}
/* An overlay compile publishes its code at the first frame after it finishes
 * on the host, so a recording and its playback would switch code at
 * different frames. The compiler keeps running; a recording logs the frame
 * each unit became runnable, and a playback runs it from that frame
 * (replay_session.h, REPLAY_TAG_CODE_LOG). */
static void (*s_replay_code_observer)(char op, const char *unit);

extern "C" const uint8_t *replay_host_ram(void) { return g_psx_ram; }
extern "C" uint64_t replay_host_cycle(void) { return psx_cycle_count; }
/* The rollback state digests, so a replay checks the same parts a rollback
 * resimulation is verified against. */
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
    if (psx_netplay_active()) { std::snprintf(why, cap, "netplay is active"); return 0; }
    if (sio_get_multitap() || g_offline_pad_count > 2) { std::snprintf(why, cap, "a multitap is attached"); return 0; }
    if (psx_selfcheck_input_locked()) { std::snprintf(why, cap, "a self-check owns input"); return 0; }
    if (!memcard_replay_supported()) {
        std::snprintf(why, cap, "these memory cards cannot be stored in a replay"); return 0;
    }
    if (!savestate_slot_path(0, slot0, sizeof(slot0))) {
        std::snprintf(why, cap, "save states are not available for this game"); return 0;
    }
    return 1;
}
extern "C" int replay_host_recording_input_contract(uint64_t *profile, char *why, size_t cap) {
    if (psx_netplay_active()) { std::snprintf(why, cap, "netplay is active"); return 0; }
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
static void replay_live_p1(int override, uint16_t *buttons, uint8_t sticks[4]) {
    sticks[0] = sticks[1] = sticks[2] = sticks[3] = 0x80u;
    *buttons = 0xFFFFu;
    if (override >= 0) { *buttons = (uint16_t)override; return; }
    if (g_headless && !host_pad_layer(nullptr, nullptr, nullptr, nullptr)) return;
    PsxNetPad pad;
    PadExtHooks hooks = pad_ext_main_hooks();
    if (!pad_ext_resolve(&hooks, 0, &pad)) return;
    *buttons = pad.buttons;
    sticks[0] = pad.lx; sticks[1] = pad.ly; sticks[2] = pad.rx; sticks[3] = pad.ry;
}

static void replay_exit(int status, const char *origin) {
    psx_capture_finish();
    if (!status && psx_capture_failed()) {
        status = 2;
        origin = "capture-output-failed";
    }
    std::fflush(stdout);
    psx_crash_trace_set_exit_origin(origin);
    std::exit(status);
}

extern "C" int replay_host_fast_forward(void) { return g_manual_turbo_latched; }
extern "C" void replay_host_set_fast_forward(int enabled) { g_manual_turbo_latched = enabled; }
extern "C" void replay_host_exit(int status, const char *origin) { replay_exit(status, origin); }

static void replay_frame_boundary(int override) {
    if (!replay_frontend_configured()) {
        ReplayFrontendConfig c{};
        c.record_boot_anchor = PSX_BOARD_EXTERNAL ? 1 : 0;
        c.play_path = g_replay_cli_path ? g_replay_cli_path : std::getenv("PSX_REPLAY_FILE");
        c.verdict_path = g_replay_cli_verdict ? g_replay_cli_verdict : std::getenv("PSX_REPLAY_VERDICT");
        c.record_path = std::getenv("PSX_REPLAY_RECORD_FILE");
        const char *boot = std::getenv("PSX_REPLAY_RECORD_BOOT");
        c.record_boot = boot && std::strcmp(boot, "0") == 0
            ? false : replay_recording_requested() || (boot && std::strcmp(boot, "1") == 0);
        const char *exit = std::getenv("PSX_REPLAY_EXIT_AT_END");
        c.exit_at_end = exit && std::strcmp(exit, "1") == 0;
        const char *fast = std::getenv("PSX_REPLAY_FAST");
        c.fast_play = g_replay_cli_fast || (fast && std::strcmp(fast, "1") == 0);
        const char *at = std::getenv("PSX_REPLAY_RECORD_AT");
        c.record_at = at ? std::atoll(at) : -1;
        const char *frames = std::getenv("PSX_REPLAY_RECORD_FRAMES");
        c.record_frames = frames ? std::atoll(frames) : 0;
        replay_frontend_configure(&c);
    }
    uint16_t live, b;
    uint8_t sticks[4], out[4];
    live = 0xFFFFu; std::memset(sticks, 0x80, sizeof sticks);
    if (replay_session_state() == REPLAY_LOADING || replay_session_state() == REPLAY_PLAYING)
        replay_live_p1(override, &live, sticks);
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

static bool s_capture_load_pending;

/* sfex2p-port: see host_overlay.h. */
static int s_host_hold_image = 0;
extern "C" void psx_host_hold_image(int vblanks) { s_host_hold_image = vblanks > 0 ? vblanks : 0; }

/* sfex2p-port: title speed below 100% (psx_host_set_speed_percent). Each
 * frame is held for the extra time, the window still serviced; the pacer is
 * re-anchored afterwards so it does not pay the hold back as a burst.
 * Returns false when the window was closed. */
static bool host_slow_hold(void) {
    const int pct = psx_host_speed_percent();
    if (pct >= 100 || psx_netplay_active() || psx_host_pause_depth() > 0 ||
        g_frame_period_ms <= 0.0)
        return true;
    const double hold_ms = g_frame_period_ms * (100.0 / (double)pct - 1.0);
    const uint64_t freq = SDL_GetPerformanceFrequency();
    const uint64_t until = SDL_GetPerformanceCounter() + (uint64_t)((double)freq * hold_ms / 1000.0);
    freeze_heartbeat_set_paused(1);
    while (SDL_GetPerformanceCounter() < until && psx_host_pause_depth() == 0 &&
           psx_host_speed_percent() < 100) {
        if (!drain_host_events()) { freeze_heartbeat_set_paused(0); return false; }
        host_pause_service();
        starvation_watchdog_heartbeat();
        SDL_Delay(1);
    }
    freeze_heartbeat_set_paused(0);
    present_session_reset();
    g_audio_cycle_resync = 1;
    return true;
}

static NetplayVblankEpilogue sdl_vblank_present_body(void) {
    NetplayVblankEpilogue ep{};
    ++s_host_vblank_serial;
    if (s_capture_load_pending) {
        if (savestate_take_load_failed())
            replay_exit(2, "capture-state-load-failed");
        if (savestate_take_load_completed()) {
            s_capture_load_pending = false;
            psx_capture_begin();
        }
    }
    if (psx_capture_vblank()) {
        /* Capture range finished (--capture-to / --exit-at-frame). */
        replay_exit(0, "capture-complete");
    }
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
    int probe_turbo = 0;
    int probe_reached = 0;
    struct PostLoadProbeScope {
        int *turbo;
        int *reached;
        ~PostLoadProbeScope() {
            post_load_probe_on_vblank(*turbo, *reached);
        }
    } probe_scope{&probe_turbo, &probe_reached};

    /* Passive history uses the same established FMV quiet window in both builds. */
    /* PSX_X_DEBUG_PAUSE=1 pause/step gate (no-op unless paused). */
    debug_server_pause_gate_vblank();
    debug_server_set_fmv_quiet(mdec_recently_active(2));

    /* Release keeps TCP commands available without per-frame trace recording.
     * An unrequested server has no mutex/thread and polling returns at once. */

    debug_server_poll();
    /* Retained display history is independent of the listener and full CPU
     * tracing. Keep it after the pause/poll boundary and before frame advances. */
    debug_server_record_display_frame();
    PSX_HEADROOM_RECORD_FRAME();

    extern uint64_t s_frame_count;
    s_frame_count++;

    debug_server_history_frame();
    /* TCP input commands are available in lean builds too. Consume each
     * port once per guest frame so acknowledged presses reach the pads. */
    const bool capture_input_only = psx_capture_requested();
    int override = 0xFFFF;
    int override_p2 = 0xFFFF;
    if (capture_input_only) {
        psx_capture_input(&override, &override_p2);
        if (override_p2 < 0) override_p2 = 0xFFFF;
    } else {
        override = debug_server_get_input_override();
        override_p2 = debug_server_get_input_override_port2();
    }
    s_digital_pad_injected_frame = override >= 0;
    /* Always-on wall-time stamp for this guest frame (host_span_ring.h). */
    extern uint64_t s_frame_count;
    uint32_t stamp_static_checks = 0;

    {
        uint64_t sc = 0, sh = 0, sv = 0, sa = 0;
        psx_overlay_static_get_stats(&sc, &sh, &sv, &sa);
        stamp_static_checks = (uint32_t)sc;
    }

    host_frame_stamp((uint32_t)s_frame_count, (uint32_t)g_dirty_ram_insns_run, stamp_static_checks);

    psx_local_mouse_begin(sdl_window, !capture_input_only &&
                         !mouse_seat_configured() && local_mouse_live(override));
    {
        /* Outside every debug guard on purpose: production must be measurable. */
        extern uint64_t s_frame_count;
        openxr_ready_report_tick(s_frame_count);
        frame_report_tick(s_frame_count);
    }
    live_commands_tick();
    runtime_perf_frame_begin();
    RuntimePerfFrameScope runtime_perf_frame_scope;
    runtime_perf_diag_tick();
    audio_buffer_diagnostics_tick();

    /* Lightweight frontend telemetry from PR #13. Count simulated vblanks rather
     * than presents so turbo and skipped-frame modes still report game speed.
     * Skip during netplay post-load barrier — admit is stalled and the window
     * is not updating, so a climbing FPS line is misleading. */
    if (fps_telemetry_enabled() && !psx_netplay_in_load_barrier()) {
        extern uint64_t s_frame_count;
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
            const double speed = fps / guest_video_standard_hz();
            double display_fps = 0.0;
            if (g_frame_interpolation && g_gl_active) {
                display_fps = g_frame_interpolation_fps > 0
                    ? (double)g_frame_interpolation_fps
                    : g_host_refresh_hz;
            }
            if (!g_headless && sdl_window) {
                char title[256];
                if (display_fps > 0.0) {
                    snprintf(title, sizeof(title),
                             "%s  [Game %.0f fps %.2fx | Display %.0f fps]",
                             s_fps_base_title.c_str(), fps, speed, display_fps);
                } else {
                    snprintf(title, sizeof(title), "%s  [Game %.0f fps %.2fx]",
                             s_fps_base_title.c_str(), fps, speed);
                }
                {
                    PsxPresentCadence cadence{};
                    psx_video_telemetry_cadence(1000, 0, &cadence);
                    const double sfps = cadence.fps;
                    const unsigned hitch = cadence.hitches, worst = cadence.max_us / 1000;
                    size_t l = strlen(title);
                    snprintf(title + l, sizeof(title) - l, " [Present %.1f fps, %u hitch, max %u ms]",
                             sfps, hitch, worst);
                }
                SDL_SetWindowTitle(sdl_window, title);
            }
            if (!g_headless) {
                char osd[96];
                if (display_fps > 0.0) {
                    snprintf(osd, sizeof(osd),
                             "Game %.0f FPS  %.2fx | Display %.0f FPS",
                             fps, speed, display_fps);
                } else {
                    snprintf(osd, sizeof(osd), "Game %.0f FPS  %.2fx",
                             fps, speed);
                }
                host_osd_set_status(osd);
            }
            if (netplay_timing_on() && s_np_timing_frames > 0) {
                const double invf = 1000.0 / (double)frequency;
                const double admit_ms =
                    (double)s_np_admit_ticks * invf / (double)s_np_timing_frames;
                const double guest_ms =
                    (double)s_np_guest_ticks * invf / (double)s_np_timing_frames;
                /* Fraction of this window's ticks spent resimulating (Replay)
                 * vs running forward normally (Live). Lets a soak confirm
                 * "the game was chain-episoding almost the whole time" (near
                 * 100%) instead of inferring it from raw episode density in
                 * the log — see docs/ROLLBACK_MOTK_HOOKUP.md 2026-08-01. */
                const uint64_t replay_ticks = psx_netplay_rb_take_replay_ticks();
                const double replay_pct =
                    100.0 * (double)replay_ticks / (double)s_np_timing_frames;
                uint32_t gap_p95 = 0, gap_max = 0;
                /* §27: presentation starvation — eye cares about gaps more
                 * than replay%. Pass: post-settle present_gap_p95 ≤ 33ms. */
                netplay_present_gap_stats(&gap_p95, &gap_max);
                std::fprintf(stderr,
                    "[FPS] game: %.1f fps (%.2fx) | frames: %llu | "
                    "guest=%.2f ms/f admit=%.2f ms/f replay=%.0f%% "
                    "present_gap_p95=%u ms max=%u ms (n=%llu)\n",
                    fps, speed, (unsigned long long)s_frame_count,
                    guest_ms, admit_ms, replay_pct,
                    (unsigned)gap_p95, (unsigned)gap_max,
                    (unsigned long long)s_np_timing_frames);
                s_np_admit_ticks = 0;
                s_np_guest_ticks = 0;
                s_np_timing_frames = 0;
            } else {
                std::fprintf(stderr, "[FPS] game: %.1f fps (%.2fx) | frames: %llu\n",
                             fps, speed, (unsigned long long)s_frame_count);
            }
            std::fflush(stderr);
            s_fps_last_time = now;
            s_fps_last_frame = s_frame_count;
        }
    }

    /* Host-stack-usage profile sample — frame counter is now current, and we are
     * on the guest fiber (see §17 block above). BEFORE the turbo/fast-boot early
     * returns so the curve is captured even when presents are skipped. */
    stack_profile_sample();

    /* Step 2.8 automation ticks — BEFORE the turbo/fast-boot early returns
     * below, so capture detection and compile pickup keep running while the
     * frontend is skipping presents. Both are cheap and emu-thread-only. */
    {
        uint64_t perf_start = runtime_perf_section_begin();
        const uint64_t span_t0 = host_span_begin();
        overlay_autocapture_tick();
        host_span_end(HSPAN_AUTOCAPTURE_TICK, span_t0, 0);
        runtime_perf_section_end(perf_start,
                                 &g_runtime_perf.autocapture_ticks);
    }
    {   /* Apply a finished batch compile via the active code provider (gcc:
         * cache rescan on done). */
        uint64_t perf_start = runtime_perf_section_begin();
        const CodeProvider *cp = code_provider_active();
        const uint64_t span_t0 = host_span_begin();
        if (cp->poll_main) cp->poll_main();
        host_span_end(HSPAN_PROVIDER_POLL, span_t0, 0);
        runtime_perf_section_end(perf_start,
                                 &g_runtime_perf.provider_poll_ticks);
    }

    {
        int ready = 0;
        const int requested = mod_runtime_disc_request(&ready);
        const int rc = psx_disc_tray_auto_poll(requested, ready);
        if (rc >= 0 && rc != PSX_DISC_TRAY_OK)
            host_osd_push("Disc unavailable. Open game menu to choose another.", 5000);
    }
    if (g_headless && psx_runtime_menu_is_open()) runtime_menu_host_loop();

    /* Direct-shortcut claims are settled before any shortcut poll or pad
     * sample this frame (no-op unless a title allowed a direct shortcut). */
    direct_shortcut_claim_update();
    if (!g_headless && !capture_input_only) {
        /* Pump SDL events to prevent window freeze. */
        psx_local_mouse_begin(sdl_window, !mouse_seat_configured() && local_mouse_live(override));
        if (!drain_host_events()) return ep;
        host_pause_service();
        runtime_menu_poll_toggle();
        recover_disconnected_controllers();
        savestate_menu_poll_toggle_buttons();
        rewind_poll_toggle_buttons();
        fast_forward_toggle_poll_buttons();
        psx_rewind_note_frame();
        psx_rewind_present_tick((uint32_t)SDL_GetTicks());
        mouse_capture_sync();
        if (psx_runtime_menu_is_open()) runtime_menu_host_loop();
        if (savestate_menu_open)
            savestate_menu_host_pause_loop();
        if (psx_rewind_is_open())
            rewind_host_pause_loop();
        if (psx_host_pause_depth() > 0)
            host_pause_loop();
        if (!host_slow_hold()) return ep;
    } else if (g_headless && host_pad_layer(nullptr, nullptr, nullptr, nullptr)) {
        /* Headless with the debug host layer: the host shortcuts that need no
         * window (Rewind capture/open, fast-forward latch) poll as they would
         * windowed, so scripted runs can drive them. */
        rewind_poll_toggle_buttons();
        fast_forward_toggle_poll_buttons();
        psx_rewind_note_frame();
        if (psx_rewind_is_open())
            rewind_host_pause_loop();
    }
    /* Headless: a host pause (debug host_pause, scripted overlay tests)
     * holds the guest exactly as it does windowed; the loop polls the debug
     * server and needs no window. */
    if (g_headless && psx_host_pause_depth() > 0)
        host_pause_loop();

    /* Sample each player's device and feed the matching SIO pad slot.
     * Debug server input override (when active) drives port 1 only. With
     * g_low_latency_input this early sample is re-done after the pacer wait
     * (below) for the interactive present path; it still covers the turbo /
     * FMV-skip paths that early-return before pacing.
     *
     * Delay-sync netplay host FPS (MotK FMV): finish → present → admit/pace.
     * Admit/pace run in sdl_vblank_present() AFTER this body returns so episode
     * resume longjmp does not cross C++ destructors. Early returns still set
     * ep.do_epilogue so admit runs every tick (including skip-present paths).
     * Offline keeps pace-before-present. Barrier wait stays UDP poll — do
     * not pair this order with SDL_Delay(0) busy-spin (tick-0 hang). */
    ep.do_epilogue = psx_netplay_active() != 0 ? 1 : 0;
    ep.override = override;

    /* Turbo-active / multitap arming share game-started detection. */

    if (psx_netplay_active()) {
        psx_netplay_finish_frame();
    } else {
        /* Offline N-pad: enable multitap only once the game EXE is running.
         * Port comes from game.toml [controller] multitap_port (default Port 1;
         * BPE uses Port 2). Empty tap slots are OK — P1 may be the standalone
         * pad on the other port. */
        if (g_offline_pad_count >= 3 && fntrace_is_game_started() &&
            !sio_get_multitap()) {
            sio_set_multitap(1);
            /* Tap seats drop to plain digital unless multitap_analog is on. */
            for (int s = 0; s < PSX_MAX_PLAYERS; ++s) {
                if (!sio_pad_on_multitap(s)) continue;
                if (sio_get_multitap_analog()) continue;
                sio_set_pad_config_capable(s, 0);
                sio_set_pad_analog(s, 0, 0x80, 0x80, 0x80, 0x80);
            }
        }
        /* Solo resim self-check replay republishes the recorded rows itself —
         * live sampling must not touch SIO during the replay window. */
        /* New frame: the low-latency re-sample later this frame reuses this
         * frame's mod controller source sample (callback runs once). */
        mod_controller_source_begin_frame();
        s_replay_terminal_boundary = false;
        if (!psx_selfcheck_input_locked()) replay_frame_boundary(override);
        if (!psx_selfcheck_replay_input()) {
            if (g_headless)
                sample_headless_pad_into_sio(override);
            else
                sample_pad_into_sio(override);
            apply_input_override_port2(override_p2);
            env_pad_hold_apply();
        }
        if (!psx_selfcheck_input_locked()) replay_record_sampled_input();
        /* Offline vblank boundary: record/replay/compare (PSX_RB_SELFCHECK).
         * Defer opening a window while multitap arming is still pending —
         * the arm writes SIO once, host-latched, and would not replay. */
        psx_selfcheck_finish_frame(
            (g_offline_pad_count >= 3 && !sio_get_multitap()) ? 1 : 0);
    }
    /* Headless has no pads; PSX_RUMBLE_TRACE still logs what would be sent. */
    if (!g_headless || std::getenv("PSX_RUMBLE_TRACE")) update_controller_rumble();

    /* Latency ring: open this present cycle's slot, stamping when input was
     * sampled into SIO.  Always-on; queried via the debug server "latency". */
    latency_ring_frame_begin();

    /* Post-savestate CD delay boost (ReadTOC/seek clamp window).
     * Skip during rollback resim — boost is host-local and not in the CD snap. */
    if (!psx_netplay_is_resimulating() && !psx_selfcheck_resim_active())
        cdrom_savestate_boost_vblank();

    memcard_service();   /* sfex2p-port: pending save files */

    /* Turbo-active test shared by the pacing/present gate below. */
    int turbo_loads_active = 0;
    int logical_load_active = fntrace_is_game_started() &&
        (cdrom_load_in_progress() || cdrom_savestate_cd_wait_active());
    int load_run_value = 0;
    static TurboLoadsGate s_turbo_gate;
    if (g_turbo_loads_enabled && !psx_netplay_active() &&
        !psx_selfcheck_resim_active()) {
        /* Engage only for sustained data loads (turbo_loads_gate.h). The old
         * rule engaged on any read held for 4 vblanks plus the burst tail, so
         * short reads while the player has control ran accelerated with few
         * presents. XA-ADPCM streaming, CD-DA and FMV (24-bit display) never
         * count. Netplay / selfcheck keep wall-pacing off via their own gates;
         * the gate state must not leak host ambient across resim passes. */
        const int started = fntrace_is_game_started();
        const int media = gpu_display_is_depth24();
        const int data_read = started && !media && cdrom_data_load_read_now();
        const int load_hold = started && !media && cdrom_load_in_progress() &&
                              !cdrom_xa_mode_enabled();
        if (started && cdrom_savestate_cd_wait_active())
            turbo_loads_active = 1;   /* post-load CD wait: unchanged */
        else
            turbo_loads_active = turbo_loads_gate_step(&s_turbo_gate, data_read, load_hold,
                                                       g_turbo_load_release_frames);
        load_run_value = turbo_loads_gate_window_reads(&s_turbo_gate);
        /* sfex2p-port: a memory card is as slow as the console's (seconds per
         * save). A run of sectors counts as a load; a lone card check, as the
         * games make while the player is in a menu, does not. */
        static uint32_t s_card_sectors;
        static int s_card_run, s_card_hold;
        const uint32_t card_sectors = sio_mc_sector_count();
        const uint32_t card_moved = card_sectors - s_card_sectors;
        s_card_sectors = card_sectors;
        if (card_moved) { s_card_run += (int)card_moved; s_card_hold = 12; }
        else if (s_card_hold && --s_card_hold == 0) s_card_run = 0;
        if (started && s_card_hold && s_card_run >= 4) turbo_loads_active = 1;
    } else {
        turbo_loads_gate_reset(&s_turbo_gate);
    }
    /* HLE boot-skip window: from reset until the game entry PC first
     * dispatches, run unpaced so the (shell-skipped) BIOS kernel init +
     * SYSTEM.CNF + game EXE load compress to host speed. This replaces the
     * old fast_boot snapshot restore; all guest timing is authentic. */
    if (psx_bios_hle_boot_turbo_active())
        turbo_loads_active = 1;
    probe_turbo = turbo_loads_active;
    turbo_loads_set_engaged(turbo_loads_active);

    load_transition_note(cdrom_data_read_active(), logical_load_active,
                         turbo_loads_active, load_run_value);

    /* FMV auto-skip ([video] auto_skip_fmv). A streaming FMV is XA audio + MDEC
     * video together. Detect "MDEC produced a frame since the last vblank AND XA
     * is streaming"; a short hold rides out brief inter-frame gaps. The present/
     * pacing safety-net + audio mute below hide the one or two transition frames.
     *
     * End the movie the GAME's own way, chosen per game:
     *  - fmv_skip_total_table set (Tomba): write the CURRENT movie's per-movie
     *    frame-total down to fmv_skip_end_total, so the player's MDEC loop
     *    (FUN_8001efe8: teardown when streamed frame# >= total - 3) terminates on
     *    its next frame — a NATURAL end that reaches EVERY movie, including ones
     *    whose caller never polls the skip button. Only the active movie's table
     *    entry is touched (via the movie-id byte), so nothing else is disturbed.
     *  - no table configured (generic): hold START so a movie whose handler polls
     *    the pad aborts itself (can't reach unskippable movies). */
    int fmv_skip_active = 0;
    /* Never inject START / poke movie totals under netplay — host-side skip
     * forks peers (and stomps SIO after sealed publish during resim). */
    if (g_auto_skip_fmv && !psx_netplay_active() &&
        !psx_selfcheck_resim_active()) {
        uint32_t mc = mdec_get_decode_count();
        int mdec_decoding = (mc != s_fmv_skip_last_mdec);
        s_fmv_skip_last_mdec = mc;
        int xa = cdrom_xa_stream_active();
        /* fmv_skip_no_xa: silent RAM-preloaded movies (no XA stream) never
         * satisfy the MDEC+XA detector; with the per-game opt-in, MDEC
         * activity alone qualifies. */
        int detected = mdec_decoding && (xa || g_fmv_skip_no_xa);
        if (detected) s_fmv_skip_hold = (!xa && g_fmv_skip_no_xa)
                                     ? g_fmv_skip_no_xa_hold : 4;
        else if (s_fmv_skip_hold > 0) s_fmv_skip_hold--;
        fmv_skip_active = (s_fmv_skip_hold > 0) && (xa || g_fmv_skip_no_xa);
        if (fmv_skip_active) {
            if (g_fmv_skip_total_table) {
                /* End the active movie via its own frame-count teardown. */
                uint8_t mid = psx_read_byte(g_fmv_skip_movie_id);
                psx_host_write_half(g_fmv_skip_total_table + (uint32_t)mid * 2u,
                                    (uint16_t)g_fmv_skip_end_total);
            } else {
                /* Generic fallback: hold START (PSX pad word is active-low; START
                 * is bit 3) so the game's FMV handler aborts the movie itself. */
                sio_set_pad_state_slot(0, (uint16_t)~(1u << 3));
            }
        }
    }

    bool manual_turbo_requested = false;
    /* sfex2p-port: title speed (replay viewer). */
    const int title_speed = psx_netplay_active() ? 100 : psx_host_speed_percent();
    {
        const Uint8* keys = SDL_GetKeyboardState(NULL);
        /* Keyboard ([KeyMap] Turbo, default Tab) or the controller host
         * shortcut ([hotkeys] fast_forward_pad, default select+L1). Both are
         * follow the persisted Hold/Toggle mode; the pad chord goes through the same combo matcher as
         * Rewind / Save states so the launcher's binding editor covers it.
         * g_manual_turbo_latched is the press-to-lock twin (TurboToggle /
         * fast_forward_toggle_pad) and drives the same path. */
        uint8_t host_keys[SDL_NUM_SCANCODES];
        psx_keybinds_host_keys(keys, host_keys);
        const bool kb_turbo = host_hotkey_input_focused() &&
            host_keymap_down(HOST_KEYMAP_TURBO, host_keys, (int)SDL_GetModState()) &&
            !steam_desktop_echo_guard();
        manual_turbo_requested = g_manual_turbo_latched || (!g_fast_forward_toggle_mode &&
            (kb_turbo || hotkey_shortcut_down(PSX_ASSIST_BIND_FAST_FORWARD,
                                             g_hotkey_pad_fast_forward)));
    }

    /* Optional turbo host sink advances the canonical SPU on the exact guest
     * sample budget but drops accelerated output before SDL. This is distinct
     * from the old mute/freeze model: voice and CD state never pause. FMV skip
     * retains the hard mute because it deliberately fast-forwards a movie.
     * Rollback resim: skip host audio pump (uncapped frames) so SPU/CD audio
     * paths cannot fork peers during the episode window. */
    if (!psx_netplay_is_resimulating() && !psx_selfcheck_resim_active()) {
        /* Drop host output only; the canonical SPU/CD simulation keeps running. */
        const int accelerated_audio_sink = (psx_audio_sync_enabled() &&
            (psx_bios_hle_boot_turbo_active() ||
             (manual_turbo_requested && manual_fast_forward_multiplier() != 1.0))) ||
            (turbo_loads_active && g_turbo_audio_sink_enabled) || title_speed != 100;
        const int catchup_audio_sink = sdl_audio_catchup_sink(
            accelerated_audio_sink || fmv_skip_active);
        sdl_audio_update(fmv_skip_active, accelerated_audio_sink || catchup_audio_sink);
    }

    /* Render passes (render_pass.c) stay off while presentation is sped up. */
    s_presentation_fast_forward =
        (turbo_loads_active || fmv_skip_active) ? 1 : 0;

    /* Guest-affecting per-frame services run on EVERY guest frame, before any
     * presentation early-out (headless, TCP turbo, load/FMV present skips).
     * Widescreen engagement changes GTE projection and cull margins, and mod
     * frame hooks may touch guest state, so neither may depend on whether this
     * frame is presented — otherwise headless validation runs a different game
     * than the windowed build. Hooks still run after all normal input sampling. */
    mod_call_frame_hooks();

    /* Resize-driven mode updates the pending aspect during BIOS boot too, but
     * the actual wide compositor remains disengaged until game entry. No-op
     * without a window. */
    update_adaptive_widescreen();

    /* Engage widescreen at game entry: BIOS boot stays authentic 4:3. */
    if (!g_ws_engaged) {
        if (fntrace_is_game_started()) {
            g_ws_engaged = true;
            g_ws_projection_mode = -1;
            refresh_widescreen_projection();
        }
    } else {
        refresh_widescreen_projection();
    }

    if (g_headless) {

        ep.skip_pace = 1;
        return ep;
    }

    refresh_host_display_cadence(0, 0);

    /* TCP turbo is for automated validation and trace capture. It keeps the
     * simulation advancing and the debug server polling, but removes frontend
     * presentation and wall-clock pacing. */

    bool manual_turbo_active = false;
    bool turbo_load_paced = false;

    /* Manual fast-forward: bounded by default so the game visibly advances and
     * audio is less hostile. PSX_FAST_FORWARD_SPEED=2..16 changes the cap;
     * PSX_FAST_FORWARD_SPEED=max restores the old unbounded simulation rate. */
    {
        static int turbo_skip = 0;
        static int turbo_was_down = 0;
        /* Keyboard ([KeyMap] Turbo, default Tab) or the controller host
         * shortcut ([hotkeys] fast_forward_pad, default select+L1). Both are
         * follow the persisted Hold/Toggle mode; the pad chord goes through the same combo matcher as
         * Rewind / Save states so the launcher's binding editor covers it.
         * g_manual_turbo_latched is the press-to-lock twin (TurboToggle /
         * fast_forward_toggle_pad) and drives the same path. */
        if (manual_turbo_requested || title_speed > 100) {
            const double mult = manual_turbo_requested ? manual_fast_forward_multiplier()
                                                       : (double)title_speed / 100.0;
            const int present_every = psx_fast_forward_present_every(mult);
            manual_turbo_active = true;
            s_presentation_fast_forward = 1;
            if (manual_turbo_requested && !turbo_was_down && !g_manual_turbo_latched) {
                char msg[40];
                if (mult < 0)
                    snprintf(msg, sizeof(msg), "Fast forward: max");
                else
                    snprintf(msg, sizeof(msg), "Fast forward: %.1fx", mult);
                host_osd_push(msg, 900);
            }
            turbo_was_down = 1;
            if (mult >= 1.0 && g_frame_period_ms > 0.0) {
                uint64_t perf_start = runtime_perf_section_begin();
                frame_pacer_wait(&s_frame_pacer,
                                 g_frame_period_ms / (double)mult);
                runtime_perf_section_end(perf_start,
                                         &g_runtime_perf.pacer_ticks);
                latency_ring_mark(LAT_PACED);
            }
            turbo_skip = (turbo_skip + 1) % present_every;
            if (turbo_skip != 0) {
                ep.skip_pace = 1;
                return ep;  /* skip render this frame */
            }
        } else {
            turbo_skip = 0;
            turbo_was_down = 0;
        }
    }

    /* Turbo-through-loads (step 4, OPT-IN via game.toml [runtime]
     * turbo_loads): while the game is loading — CD data stream active,
     * XA/FMV excluded, post-BIOS-handoff only — skip wall-clock pacing and
     * most presents so the guest runs at host speed. Step-3 measurement
     * showed loads are paced by the game's own per-sector processing at
     * real time (2.2-4.8 sectors/frame against a 32-256 IRQ budget), so
     * host-speed execution is the lever that compresses load wall-time.
     * Presents 1-in-30 so visual progress stays visible. */
    if (turbo_loads_active) {
        g_turbo_loads_frames++;
        /* A mod may request a bounded wall-clock multiplier instead of the
         * legacy unpaced host-speed path. Pace every simulated guest frame at
         * the divided period; the presentation skip below remains independent
         * so rendering cost does not distort the selected multiplier. */
        if (g_turbo_load_wall_multiplier >= 2 &&
            g_frame_period_ms > 0.0) {
            uint64_t perf_start = runtime_perf_section_begin();
            frame_pacer_wait(
                &s_frame_pacer,
                g_frame_period_ms / (double)g_turbo_load_wall_multiplier);
            runtime_perf_section_end(
                perf_start, &g_runtime_perf.pacer_ticks);
            latency_ring_mark(LAT_PACED);
            turbo_load_paced = true;
        }
        const int TL_PRESENT_EVERY = 30;
        s_turbo_present_skip = (s_turbo_present_skip + 1) % TL_PRESENT_EVERY;
        if (s_turbo_present_skip != 0) {
            ep.skip_pace = 1;
            return ep;
        }
    }

    /* FMV auto-skip: run uncapped (no wall-clock pacing) and suppress nearly all
     * presents so the fast-forwarded movie is invisible. Present 1-in-30 only so
     * the window keeps pumping and never looks hung during the brief skip. */
    if (fmv_skip_active) {
        const int FMV_PRESENT_EVERY = 30;
        s_fmv_skip_present_skip = (s_fmv_skip_present_skip + 1) % FMV_PRESENT_EVERY;
        if (s_fmv_skip_present_skip != 0) {
            ep.skip_pace = 1;
            return ep;
        }
    }

    /* Netplay FMV: present 1 of every N depth24 vblanks while MDEC is hot.
     * §98: default N=2 (was 4). 1/4 made present_gap_p95≈80–100 ms look like
     * hitches; SW scanout is batched so 1/2 is affordable. Admit + wall pace
     * still run every tick. During MDEC-idle cutover present every frame.
     * Override: PSX_NET_FMV_PRESENT_DIV (1=every frame, 2=default, 4=legacy). */
    if (psx_netplay_active() && gpu_display_is_depth24() &&
        mdec_recently_active(8)) {
        static int s_fmv_present_div = -1;
        int div;
        if (s_fmv_present_div < 0) {
            const char *e = getenv("PSX_NET_FMV_PRESENT_DIV");
            unsigned v = 2u;
            if (e && e[0] && sscanf(e, "%u", &v) == 1 && v >= 1u && v <= 8u)
                s_fmv_present_div = (int)v;
            else
                s_fmv_present_div = 2;
        }
        div = s_fmv_present_div;
        if (div <= 1) {
            s_netplay_depth24_present_skip = 0;
        } else if (s_netplay_depth24_present_skip > 0) {
            s_netplay_depth24_present_skip--;
            return ep;
        } else {
            s_netplay_depth24_present_skip = div - 1;
        }
    } else {
        s_netplay_depth24_present_skip = 0;
    }

    /* Offline wall-clock pacing before present. Skipped when driver vsync
     * owns cadence (~60 Hz panel) so the two waits cannot double-block.
     * Netplay paces in the epilogue AFTER present so Swap overlaps the
     * peer's guest quantum. Self-check replay runs uncapped like netplay
     * resim. */
    if (!psx_netplay_active() && !psx_selfcheck_resim_active()) {
        uint64_t perf_start = runtime_perf_section_begin();
        if (!manual_turbo_active && !turbo_load_paced && present_should_wall_pace()) {
            /* Publish and wake before sleeping to the deadline: the frame's
             * last records (fewer than the ring's wake batch) would otherwise
             * wait the whole sleep and be drawn at the deadline, in front of
             * this frame's present. */
            rt_kick();
            vblank_lock_step();
            const uint64_t dyn_t0 = SDL_GetPerformanceCounter();
            unlocked_pacer_wait();   /* = frame_pacer_wait unless PSX_X_VK_UNLOCKED */
            /* PSX_X_VK_PRESENT_THREAD: this vblank's present deadline (the pacer has
             * advanced past it; re-anchored = now). Ignored when the switch is OFF
             * except for the [vkpresent] lateness diag. */
            if (g_vk_active && s_frame_pacer.next_deadline && g_frame_period_ms > 0.0) {
                const uint64_t period_ticks =
                    (uint64_t)((double)SDL_GetPerformanceFrequency() * (g_frame_period_ms / 1000.0));
                vk_renderer_set_present_target(s_frame_pacer.next_deadline - period_ticks);
                /* PSX_X_VK_UNLOCKED_THREAD: the guest work that follows leads to the
                 * present at next_deadline; a pair it publishes starts there. */
                vk_renderer_ut_note_guest_deadline(s_frame_pacer.next_deadline, period_ticks);
            }
            const uint64_t waited = SDL_GetPerformanceCounter() - dyn_t0;
            if (g_dynres.active) g_dynres.pacer_ticks += waited;
            g_frame_report_wait_ticks += waited;
        }
        runtime_perf_section_end(perf_start, &g_runtime_perf.pacer_ticks);
        latency_ring_mark(LAT_PACED);

        /* Low-latency input: the early sample above is now ~one pacer-wait old.
         * Refresh the device state and re-sample right before present so the next
         * CPU frame reads near-fresh input (the dominant input->photon cost on a
         * vsync-light box). Re-stamp the ring's input mark to measure from here.
         * Self-check record keeps pads boundary-latched (netplay tick
         * semantics) — the mid-frame re-sample would fork the resim. */
        if (g_low_latency_input && !psx_selfcheck_input_locked()) {
            SDL_GameControllerUpdate();  /* refresh pad state after the wait */
            if (psx_local_mouse_installed()) {
                psx_local_mouse_begin(sdl_window, !mouse_seat_configured() && local_mouse_live(override));
                if (!drain_host_events()) return ep;
                /* The overlay may have opened during the pacer wait (its
                 * Start+Select chord): settle ui_capture before the pad
                 * sample below, or the chord reaches the guest for a frame. */
                host_pause_service();
                // A hotkey acquired during pacing may open a host menu.
                if (savestate_menu_open) savestate_menu_host_pause_loop();
                if (psx_rewind_is_open()) rewind_host_pause_loop();
                if (psx_host_pause_depth() > 0) host_pause_loop();
                psx_local_mouse_begin(sdl_window, !mouse_seat_configured() && local_mouse_live(override));
            } else {
                SDL_PumpEvents(); // retain native timing when no policy exists
            }
            sample_pad_into_sio(override);
            apply_input_override_port2(override_p2);
            env_pad_hold_apply();
            /* sfex2p-port: the guest reads these words, not the early sample. */
            {
                uint8_t s1[4], s2[4];
                sio_get_pad_sticks(0, s1);
                sio_get_pad_sticks(1, s2);
                replay_session_amend_boundary(sio_get_pad_buttons_slot(0), s1,
                                              sio_get_pad_buttons_slot(1), s2);
            }
            latency_ring_restamp_input();
        }
    }

    /* Depth24 GP1(07h) retarget (MotK intro→crawl): keep the prior Swap for a
     * few vblanks so stale trailing VRAM never flashes on the right edge.
     * gpu.c counts the hold down at guest VBlank (it also freezes upload-span
     * tracking while > 0); this skips the Swap of each held VBlank. */
    if (gpu_depth24_present_hold_tick())
        return ep;
    /* sfex2p-port: the title asked to keep the image that is on screen. */
    if (s_host_hold_image > 0) {
        s_host_hold_image--;
        if (!psx_netplay_active()) return ep;
    }

    /* Rollback resim (§33/§47): short catch-up keeps hold-last; long catch-up
     * periodically presents live Replay VRAM so the display shows progress
     * while sim stays uncapped. TipHold invent-cap stall uses hold-last from
     * the admit spin (no guest vblank).
     *
     * §74: ownership-chain Replay treadmills at wire pace during fights
     * (target extends per wire arrival, remaining ≤ 24 forever), so the
     * blanket hold-last froze the display 135–212 ms per ~12-tick episode
     * and then skipped ahead ("delay-sync burst" feel). Split by a display
     * watermark: frames the user has NEVER seen (resim sim beyond the
     * highest sim ever presented) are new forward progress — present them
     * live every vblank. Frames at/below the watermark are a rewound
     * re-play; hold-last exactly as before so §63 edge-input re-show
     * (pad-log DUP_SIO) stays impossible. */
    if (psx_netplay_is_resimulating()) {
        uint32_t rem = psx_netplay_rb_confirmed_remaining();
        uint32_t sim = psx_netplay_sim_tick();
        int beyond_shown = sim != 0u && sim != 0xffffffffu &&
                           sim > s_netplay_present_sim_watermark;
        /* §99: FMV media Replay is CD/MDEC-bound — skip dual-raster present
         * entirely (hold-last). Live FMV present + catchup gate still apply
         * once media ends; near-tip media loads are short enough that a frozen
         * frame for a few resim ticks is preferable to 1–3s GL hitch. */
        if (psx_netplay_rb_fmv_media_active()) {
            netplay_hold_last_present_tick();
            return ep;
        }
        if (!beyond_shown && !netplay_replay_catchup_should_live_present(rem)) {
            netplay_hold_last_present_tick();
            return ep;
        }
        /* Fall through to real VRAM present (new frame, or wall-clock gate). */
    }
    {
        /* Raise the display watermark for any frame that falls through to a
         * real present (live or Replay). Hold-last paths return above and
         * never raise it. */
        uint32_t sim = psx_netplay_sim_tick();
        if (sim != 0u && sim != 0xffffffffu &&
            sim > s_netplay_present_sim_watermark)
            s_netplay_present_sim_watermark = sim;
    }

    /* ---- Display from our VRAM ---- */
    /* Canonical presentation/present span. It starts here and ends at function
     * exit, so skipped presents still contribute; pacer is measured above. */
    RuntimePerfSectionScope canonical_scope(&g_runtime_perf.canonical_ticks);
    probe_reached = 1;
    uint32_t w = 0, h = 0, present_h = 0;
    uint32_t present_w = 0;  /* display width actually presented (w + native-wide EXTRA) */
    int active_scale = 1;   /* hi-res mirror used only for 15-bit display */
    bool fmv_frame = false;  /* FMV/boot — present pillarboxed 4:3 in widescreen */
    bool pin_43    = false;  /* pillarbox this present (FMV, or a native-wide
                                game frame that could not present wide) */
    bool depth24_frame = false;
    bool local_viewport_crop_applied = false;
    bool game_view_applied = false;
    uint32_t gv_x = 0, gv_y = 0, gv_w = 0, gv_h = 0;
    if (s_force_present_after_load && g_gl_active)
        gl_renderer_flush_cpu_uploads();
    {
        GpuDisplayInfo di;
        gpu_get_display_info(&di);
        depth24_frame = di.depth24 != 0;
        depth24_cutover_tick(depth24_frame ? 1 : 0);
        if (di.disabled || di.width == 0 || di.height == 0) {
            present_ring_commit(PRES_PATH_BLANK, (uint16_t)di.width,
                                (uint16_t)di.height, 0);

            /* After savestate load, always restage once even if we blanked
             * earlier in the session — otherwise the window keeps a stale
             * pre-load frame while vblanks (and FPS) keep advancing. */
            if (!s_disabled_frame_presented || s_force_present_after_load) {
                s_disabled_frame_presented = true;
                s_force_present_after_load = false;
                if (g_gl_active) {
                    gl_renderer_present_blank();
                } else if (g_vk_active) {
                    vk_renderer_present_blank();
                } else {
                    if (!sdl_renderer && ensure_sw_sdl_present() != 0)
                        return ep;
                    if (sdl_renderer) {
                        SDL_SetRenderDrawColor(sdl_renderer, 0, 0, 0, 255);
                        SDL_RenderClear(sdl_renderer);
                        host_osd_draw_sdl(sdl_renderer);
                        software_present_with_telemetry(sdl_renderer);
                    }
                }
            }

            return ep;
        }
        s_disabled_frame_presented = false;
        s_force_present_after_load = false;
        w = di.width; h = di.height;
        present_h = psx_display_present_height(
            di.depth24, h, di.screen_height);
        /* 4:3-pinned frames: the pre-game BIOS boot, plus (once engaged) every
         * frame the widescreen layer presents native — FMV video and full-2D
         * menu/title screens. gpu_ws_present_native_43() is the single source
         * of truth, shared with the GTE/GPU squash so content and present stay
         * locked: we squash IFF we stretch. depth24 always classifies as FMV
         * even if the ws layer is not engaged yet (4:3 titles). */
        fmv_frame = di.depth24 || !g_ws_engaged || gpu_ws_present_native_43() != 0;
        /* MDEC movies are already decoded at their authored cadence and are
         * CPU/upload heavy. High-refresh crossfades only contend with decoding
         * and can starve audio, so present native-4:3/MDEC phases directly.
         * The classification catches the transition frame before the first
         * decode; the activity stamp also covers authentic 4:3 configurations. */
        if (g_gl_active)
            gl_renderer_set_interpolation_suspended(
                fmv_frame || mdec_recently_active(2));
        const bool game_view =
            netplay_game_local_view(di, &gv_x, &gv_y, &gv_w, &gv_h);
        const int local_viewport_slot =
            game_view ? -1 : netplay_local_viewport_slot();
        const bool local_viewport_crop = local_viewport_slot >= 0;
        bool local_viewport_wide =
            local_viewport_crop && g_ws_engaged && ws_native_wide_active() &&
            gr_wide_supported() && gpu_ws_netplay_local_viewport_width() > 0;

        /* Canonical present width. Native-wide does NOT widen the canonical read
         * (that bled across adjacent framebuffers); it composites into a separate
         * wide surface and presents from there instead (see gpu wide compositor). */
        present_w = w;

        /* Native-wide present: on a game frame, if the active backend has the
         * wide compositor, present the wider surface (canonical width + EXTRA)
         * from the displayed buffer's surface. FMV/menu frames stay 4:3. */
        bool wide_present = (!fmv_frame && !di.depth24 && g_ws_engaged &&
                             ws_native_wide_active() && gr_wide_supported() &&
                             !game_view &&
                             (!local_viewport_crop || local_viewport_wide));
        if (wide_present) {
            present_w = local_viewport_wide
                ? (uint32_t)gpu_ws_netplay_local_viewport_width()
                : (w + (uint32_t)ws_nw_extra());
        }

        /* The software wide readback can exceed the canonical 640px staging
         * width, especially on high-resolution and resized adaptive frames. */
        const int staging_scale = std::max(1, std::min(
            std::max(g_video_scale, gr_scale()), SW_MAX_INTERNAL_SCALE));
        const size_t staging_pixels = (size_t)present_w * std::max(h, present_h) *
                                      (size_t)staging_scale * staging_scale;
        if (!ensure_sdl_pixel_buf_capacity(staging_pixels)) return ep;

        /* Native-wide invariant: canonical (320-wide) content is NEVER
         * stretched across the wide window — a game frame that cannot present
         * wide (compositor unsupported, or the surface fallback below)
         * pillarboxes 4:3 like FMV/menus instead. Only squash mode (1) may
         * stretch: its canonical content is pre-squashed FOR the stretch. */
        const bool nw_pin = g_ws_engaged &&
            (netplay_local_viewport_native_wide() ? g_ws_projection_mode == 2
                                                  : g_ws_native_wide != 0);

        /* Ring the classification now that it's final (only the software/CPU
         * wide path below can still fall back — it amends this entry). A
         * CANONICAL game frame on a widescreen window IS the stretch. */
        PresRingEntry* pres_entry = present_ring_commit(
            fmv_frame ? PRES_PATH_NATIVE_43
                      : (wide_present ? PRES_PATH_WIDE : PRES_PATH_CANONICAL),
            (uint16_t)w, (uint16_t)present_h, (uint16_t)present_w);

        /* OpenGL: 15-bit frames ALWAYS present straight from the authoritative
         * VRAM FBO — one deterministic path (the old per-frame FBO-vs-CPU
         * alternation caused the menu seam/jitter). 24-bit (FMV) frames and
         * the PSX_GL_FORCE_CPU_PRESENT diagnostic use the CPU readout below.
         * depth24: do NOT sync_cpu (FBO readback can clobber packed RGB888) and
         * do NOT flush_cpu_uploads (MDEC already wrote the CPU mirror; forcing
         * FBO uploads every frame cut MotK intro from ~50 to ~30 FPS). */

        /* Netplay local viewport without native-wide columns (squash or 4:3):
         * present this peer's half straight from the high-resolution FBO.
         * The CPU crop below reads the 1x canonical frame, which throws away
         * internal resolution and smears the proportion-corrected HUD. */
        if (g_gl_active && g_gl_fbo_present && game_view) {
            gl_renderer_present_vram((int)(di.display_x + gv_x),
                                     (int)(di.display_y + gv_y),
                                     (int)gv_w, (int)gv_h,
                                     g_video_aa ? 1 : 0, 1);
            netplay_note_present();
            return ep;
        }
        if (g_gl_active && g_gl_fbo_present && !di.depth24 &&
            local_viewport_crop && !local_viewport_wide) {
            const int half = (int)w / 2;
            const int half_x = (int)di.display_x +
                (local_viewport_slot == 1 ? (int)w - half : 0);
            gl_renderer_present_vram(half_x, (int)di.display_y, half, (int)h,
                                     g_video_aa ? 1 : 0, 0);
            netplay_note_present();
            return ep;
        }
        if (g_gl_active && g_gl_fbo_present && !di.depth24 &&
            (!local_viewport_crop || local_viewport_wide) && !game_view) {
            if (wide_present) {
                /* GPU-direct native-wide present: blit the displayed buffer's
                 * wide FBO straight to the window (GPU-side, like the canonical
                 * present_vram). This avoids the glFinish + glReadPixels CPU
                 * round-trip the old path did EVERY frame — that readback was the
                 * GL-only slowdown (SW's wide path is pure CPU, no GPU sync, so
                 * SW stayed smooth). Falls through to the CPU readout path only if
                 * the wide surface for this buffer doesn't exist yet. */
                const int wide_base = local_viewport_wide
                    ? gpu_ws_netplay_local_viewport_base_x() : (int)di.display_x;
                if (gl_renderer_present_wide_fbo(wide_base, (int)di.display_y,
                                                 (int)h, g_video_aa ? 1 : 0)) {
                    netplay_note_present();
                    return ep;
                }
            } else {
                /* The guest deadline this frame was paced to: the render
                 * thread shows the native image on that schedule
                 * (gl_present_swap), not whenever its replay finishes. */
                if (g_render_thread && g_present_thread && !manual_turbo_active &&
                    !turbo_load_paced && !psx_netplay_active() &&
                    !psx_selfcheck_resim_active() && present_should_wall_pace() &&
                    g_frame_period_ms > 0.0) {
                    const uint64_t counter = SDL_GetPerformanceCounter();
                    const uint64_t frequency = SDL_GetPerformanceFrequency();
                    const uint64_t next = s_frame_pacer.next_deadline;
                    const auto period_ns = (uint64_t)(g_frame_period_ms * 1e6);
                    if (frequency && next > counter) {
                        const auto remaining = (uint64_t)((double)(next - counter) * 1e9 / frequency);
                        const uint64_t now = rt_now_ns();
                        if (remaining <= period_ns && now + remaining >= period_ns)
                            gl_renderer_set_present_deadline(now + remaining - period_ns);
                    }
                }
                static const bool display_rate = [] {
                    const char *value = std::getenv("PSX_GEOMETRY_DISPLAY_RATE");
                    return value && std::strcmp(value, "1") == 0;
                }();
                if ((display_rate || psx_presentation_gpu_display_rate_requested()) &&
                    g_render_thread && g_present_thread && !manual_turbo_active &&
                    !turbo_load_paced && !fmv_frame && !psx_netplay_active() &&
                    !psx_selfcheck_resim_active() && present_should_wall_pace() &&
                    g_frame_period_ms > 0.0 && g_host_refresh_hz > 0.0 &&
                    g_host_refresh_hz * g_frame_period_ms > 1000.0) {
                    const uint64_t counter = SDL_GetPerformanceCounter();
                    const uint64_t frequency = SDL_GetPerformanceFrequency();
                    const uint64_t next = s_frame_pacer.next_deadline;
                    const auto period_ns = (uint64_t)(g_frame_period_ms * 1e6);
                    if (frequency && next > counter) {
                        const auto remaining = (uint64_t)((double)(next - counter) * 1e9 / frequency);
                        const uint64_t now = rt_now_ns();
                        if (remaining <= period_ns && now >= period_ns)
                            gl_renderer_set_display_rate_timing(now + remaining - period_ns,
                                now + remaining, (uint64_t)(1e9 / g_host_refresh_hz));
                    }
                }
                gl_renderer_present_vram((int)di.display_x, (int)di.display_y,
                                         (int)present_w, (int)h, g_video_aa ? 1 : 0,
                                         (fmv_frame || nw_pin) ? 1 : 0);
                netplay_note_present();
                return ep;
            }
        }
        if (g_gl_active && !di.depth24) gl_renderer_sync_cpu();
        /* Vulkan owns every frame: 15-bit frames present straight from the GPU
         * VRAM image (deterministic blit, no readback), mirroring the GL path;
         * 24-bit (FMV) frames go through the CPU present (Phase 3). The Vulkan
         * window has no SDL_Renderer, so we must never fall through below. */
        if (g_vk_active && !local_viewport_crop) {
            if (di.depth24) {
                /* 24-bit (FMV): packed RGB lives in the CPU mirror — do NOT
                 * sync_cpu (FBO readback clobbers RGB888). Batch per-scanline
                 * (see gpu_depth24_present_row) instead of a per-pixel call
                 * chain — this loop was the FMV present-side cost. */
                depth24_stage_scanout(&di, sdl_pixel_buf, present_w);
                vk_renderer_present_cpu(sdl_pixel_buf, (int)present_w,
                                        (int)present_h,
                                        0 /* nearest */, fmv_frame ? 1 : 0);
            } else if (wide_present &&
                       vk_renderer_present_wide((int)di.display_x, (int)di.display_y,
                                                (int)h, g_video_aa ? 1 : 0)) {
                /* presented wide */
            } else {
                vk_renderer_present_vram((int)di.display_x, (int)di.display_y,
                                         (int)present_w, (int)h, g_video_aa ? 1 : 0,
                                         (fmv_frame || nw_pin) ? 1 : 0);
            }
            netplay_note_present();
            return ep;
        }

        /* The hi-res mirror is a 15-bit copy of VRAM; 24-bit display (FMV)
         * reads packed bytes the mirror can't represent, so fall back to the
         * native path for those frames (the present filter still upscales).
         * SW-only netplay present: native scanout. Dual-raster FBO present
         * already returned above at GL SSAA. */
        /* Under OpenGL the CPU-side display readout is native (the software
         * mirror stays 1x; the internal resolution lives in the GL FBO), so
         * this path presents at 1x. Treating that native image as S-scaled
         * showed a magnified top-left slice. */
        if (netplay_cpu_auth_gpu() && !netplay_gl_dual_quality())
            active_scale = 1;
        else if (g_gl_active)
            active_scale = 1;
        else
            active_scale = (g_video_scale > 1 && !di.depth24) ? g_video_scale : 1;

        if (wide_present) {
            /* The wide compositor surface is at the renderer's REAL internal
             * scale, which gr_render_wide_display uses for its readback pitch.
             * Use gr_scale() (== that internal scale) rather than g_video_scale:
             * on the GL backend g_video_scale can be stale (1) while the renderer
             * supersamples at 2, and a mismatch makes the present read the wide
             * buffer at the wrong width (a magnified top-left slice). gr_scale()
             * is guaranteed to match the readback. Falls back to the canonical
             * hires path if the displayed buffer has no surface yet. */
            int s = gr_scale();
            int sw = (int)present_w * s;
            int base_x = local_viewport_wide
                ? gpu_ws_netplay_local_viewport_base_x()
                : (int)di.display_x;
            /* The staging buffer is sized for at most SW_MAX_INTERNAL_SCALE;
             * a GL wide surface at a higher scale falls back to canonical. */
            int n = ((size_t)sw * (size_t)h * (size_t)s <= sdl_pixel_buf_capacity)
                ? gr_render_wide_display(sdl_pixel_buf, (int)(sw * sizeof(uint32_t)),
                                         base_x, (int)di.display_y, (int)h)
                : 0;
            if (n > 0) {
                active_scale = s;
            } else {
                wide_present = false;
                local_viewport_wide = false;
                present_w = w;
                pres_entry->path          = PRES_PATH_CANONICAL;
                pres_entry->wide_fellback = 1;
                pres_entry->present_w     = (uint16_t)present_w;
            }
        }
        /* depth24 (MotK crawl is 128 lines): pin short bands for letterbox even
         * when fmv_frame is false on a plain 4:3 window (ws layer not engaged). */
        pin_43 = fmv_frame || di.depth24 || (nw_pin && !wide_present);
        if (!wide_present) {
            /* Never hires-present under netplay CPU-auth (even if settings say
             * 4× — that preference is offline-only). */
            if (active_scale > 1 && !netplay_cpu_auth_gpu()) {
                int sw = (int)present_w * active_scale;
                gr_render_display_hires(sdl_pixel_buf, (int)(sw * sizeof(uint32_t)),
                                        (int)di.display_x, (int)di.display_y,
                                        (int)present_w, (int)h);
            } else if (di.depth24) {
                /* Batch per-scanline (see gpu_depth24_present_row) — the
                 * per-pixel call chain was the dominant FMV present cost
                 * (3x the VRAM touches of the 16-bit path below). */
                depth24_stage_scanout(&di, sdl_pixel_buf, present_w);
            } else {
                for (uint32_t y = 0; y < h; y++) {
                    for (uint32_t x = 0; x < present_w; x++) {
                        sdl_pixel_buf[y * present_w + x] = gpu_display_pixel_argb(&di, x, y);
                    }
                }
            }
        }

        int present_px_w = (int)present_w * active_scale;
        int present_px_h = (int)present_h * active_scale;
        if (game_view && !wide_present) {
            crop_present_to_game_local_view(sdl_pixel_buf, present_px_w,
                                            active_scale, gv_x, gv_y,
                                            gv_w, gv_h);
            present_px_w = (int)gv_w * active_scale;
            present_px_h = (int)gv_h * active_scale;
            pin_43 = true;
            game_view_applied = true;
        } else if (!local_viewport_wide &&
            crop_present_to_netplay_local_viewport(sdl_pixel_buf,
                                                   &present_px_w,
                                                   present_px_h)) {
            pin_43 = false;
            local_viewport_crop_applied = true;
        }

    }

    /* Update only the active display rectangle. The backing texture is sized
     * 640x512 (times the supersampling factor), while games can switch to
     * smaller modes such as 320x224 for FMV; presenting the full texture would
     * leave the active image stuck in the upper-left portion of the window. */

    int src_w = (int)present_w * active_scale;
    int src_h = (int)present_h * active_scale;
    if (local_viewport_crop_applied && src_w >= 2)
        src_w /= 2;
    if (game_view_applied) {
        src_w = (int)gv_w * active_scale;
        src_h = (int)gv_h * active_scale;
    }
    if (g_gl_active) {
        /* OpenGL present: upload the active display rect and draw a full-screen
         * quad. Either SwapWindow vsync OR the wall-clock pacer owns timing,
         * never both. 24-bit (FMV) frames pin to native 4:3. */
        /* FMV follows the same AA setting as everything else. It used to be
         * pinned to nearest because plain GL_LINEAR fringed the right edge of
         * low-res 24-bit scanouts into adjacent (often garbage) texels — but
         * gl_renderer_present now half-texel-insets its UV rect (and crops the
         * depth24 margin via content_w), which is exactly that bleed, and it
         * reconstructs a filtered low-res source when [video] fmv_filter opts
         * into it instead of smearing whole texels. Measured: the
         * right-edge jump the old comment describes is 0 with filtering on.
         * Set video AA off to get nearest back. */
        gl_renderer_set_fmv_filter(g_video_fmv_filter);
        gl_renderer_note_present_depth24(depth24_frame ? 1 : 0);
        gl_renderer_present(sdl_pixel_buf, src_w, src_h,
                            g_video_aa ? 1 : 0,
                            pin_43 ? 1 : 0, 0 /* full width */,
                            psx_cycle_count, s_frame_count, s_fmv_timeline_epoch,
                            cdrom_get_stream_generation(), cdrom_get_stream_start_lba(),
                            cdrom_get_delivered_lba(),
                            mdec_get_decode_count());
        netplay_note_present();
    } else {
    if ((!sdl_renderer || !sdl_texture) && ensure_sw_sdl_present() != 0)
        return ep;
    if (!sdl_renderer || !sdl_texture)
        return ep;
    if (ensure_sdl_present_texture(std::max(1, src_w), std::max(1, src_h)) != 0)
        return ep;
    SDL_Rect src = { 0, 0, src_w, src_h };
    SDL_UpdateTexture(sdl_texture, &src, sdl_pixel_buf,
                      (int)(src_w * sizeof(uint32_t)));

    {
        GpuDisplayInfo tdi;
        gpu_get_display_info(&tdi);
        gpu_timeline_note(GTL_PRESENT, GTL_PATH_CPU,
                          tdi.display_x | ((uint32_t)tdi.display_y << 16));
    }
    /* Short FMV bands only update [0..src_h). Linear sampling at the bottom
     * edge blends with uninitialized texels below (X11 SDL backends often
     * show that as a thin white strip; Wayland may not). Pad one black row
     * so any residual linear fringe is black, matching the letterbox. */
    const int tex_scale = netplay_cpu_auth_gpu() ? 1 : g_video_scale;
    const int tex_h = (int)PSX_DISPLAY_PRESENT_MAX_HEIGHT * tex_scale;
    if (src_w > 0 && src_h > 0 && src_h < tex_h) {
        static std::vector<uint32_t> black_pad;
        black_pad.assign((size_t)src_w, 0xFF000000u);
        SDL_Rect pad = { 0, src_h, src_w, 1 };
        SDL_UpdateTexture(sdl_texture, &pad, black_pad.data(),
                          (int)(src_w * sizeof(uint32_t)));
    }

    /* FMV (24-bit) frames are authored 4:3 with no GTE squash to compensate
     * the widescreen stretch — pillarbox them at native 4:3 instead. Same for
     * native-wide game frames that could not present wide (pin_43): canonical
     * content is never stretched across the wide window. */
    int dst_w = pin_43 ? 640 * tex_scale : g_logical_w;
    int dst_h = 480 * tex_scale;
    SDL_Rect dst = { (g_logical_w - dst_w) / 2, 0, dst_w, dst_h };
    /* Match GL: short display bands letterbox inside the 4:3 rect. */
    if (pin_43 && present_h > 0 && present_h < 240) {
        int content_h = (dst_h * (int)present_h) / 240;
        if (content_h < 1) content_h = 1;
        dst.y = (dst_h - content_h) / 2;
        dst.h = content_h;
    }
    /* Match GL depth24 nearest present — linear AA fringes short FMV bands
     * into the pad/unwritten row. Restore AA scale mode for 15-bit frames. */
    {
        static int s_sw_scale_nearest = -1;
        const int want_nearest = depth24_frame || !g_video_aa;
        if (s_sw_scale_nearest != want_nearest) {
            SDL_SetTextureScaleMode(sdl_texture,
                                    want_nearest ? SDL_ScaleModeNearest
                                                 : SDL_ScaleModeLinear);
            s_sw_scale_nearest = want_nearest;
        }
    }
    /* Always clear black: hot-path RenderClear used to inherit the backend
     * default draw color (often white), so letterbox margins under short FMV
     * bands flashed as a bright strip on some X11 SDL drivers. */
    SDL_SetRenderDrawColor(sdl_renderer, 0, 0, 0, 255);
    SDL_RenderClear(sdl_renderer);
    SDL_RenderCopy(sdl_renderer, sdl_texture, &src, &dst);
    host_osd_draw_sdl(sdl_renderer);
    /* §33: remember active rect for resim hold-last (not full 640x512). */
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
        latency_ring_mark(LAT_SWAP_BEGIN);
        const Uint64 t0 = SDL_GetPerformanceCounter();
        software_present_with_telemetry(sdl_renderer);
        const Uint64 t1 = SDL_GetPerformanceCounter();
        latency_ring_mark(LAT_SWAP_END);
        netplay_note_present();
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

    return ep;
}

/* Render thread: start once, then close every frame (after its present,
 * before pacing, so the render thread draws while the guest waits). */
static void render_thread_vblank(void) {

    if (!g_render_thread) return;
    if (!s_render_thread_tried) {
        s_render_thread_tried = 1;
        gl_renderer_set_present_thread(g_present_thread, g_present_thread_slots);
        if (g_gl_active && gr_backend() == GR_BACKEND_OPENGL &&
            gl_renderer_render_thread_start(g_render_thread_frames)) {
            /* The NVIDIA policy only becomes eligible once the worker owns
             * GL. Update the actual driver interval at that transition. */
            apply_present_cadence();
            log_present_cadence();
            std::fprintf(stdout, "psxrecomp: render thread on (OpenGL, %d frame(s) in flight)\n",
                         g_render_thread_frames);
            if (g_frame_generation) {
                gl_renderer_set_frame_generation_method(g_frame_generation_method);
                gl_renderer_set_frame_generation(1);
                std::fprintf(stdout, "psxrecomp: Smooth motion (frame generation) on (render thread, "
                             "from surplus only)\n");
            }
        } else {
            std::fprintf(stdout, "psxrecomp: render thread requested but not started "
                         "(needs the OpenGL backend without netplay, frame interpolation "
                         "or a 24-bit display)\n");
            if (g_frame_generation)
                std::fprintf(stdout, "psxrecomp: Smooth motion (frame generation) needs the render thread; off\n");
        }
        std::fflush(stdout);
    }
    if (g_frame_generation)
        gl_renderer_frame_gen_configure(g_video_vsync == 2 && g_host_refresh_max_hz > 0.0
                                            ? g_host_refresh_max_hz : g_host_refresh_hz,
                                        g_guest_frame_period_ms > 0.0
                                            ? 1000.0 / g_guest_frame_period_ms : 0.0);
    gl_renderer_render_thread_frame_boundary();

}

/* ---- Dynamic internal resolution: the host side ---------------------------
 * [video] dynamic_resolution (docs/ENHANCEMENTS.md, IR3). The controller
 * (dynamic_resolution.c) decides; this feeds it one sample per guest VBlank,
 * after the present, and applies its level through the GL backend. The
 * sample is the interval's wall time and its guest work: the wall time minus
 * the pacer's wait, the frame blend's waits, the swap's vsync block (counted
 * as work when the interval was late and no render pass ran: the driver then
 * waited on the GPU, not the display), render passes, the blend's extra
 * presents and the step itself. Holds discard samples: turbo, fast-forward
 * and turbo loads, FMV, a disabled display, overlay compiles, savestate loads,
 * rollback resim, window size changes, and the game's first seconds. */

static int dynres_requested(void) {
    return g_video_dynres_env >= 0 ? g_video_dynres_env : g_video_dynres;
}

static int dynres_min_value(void) {
    return g_video_dynres_min_env != PSX_IR_UNSET ? g_video_dynres_min_env
                                                  : g_video_dynres_min;
}

/* After GL context init: the ceiling is what the backend allocated, the
 * floor the configured minimum as a scale (never above the ceiling). */
static void dynres_setup(void) {
    if (g_dynres.trace) { std::fclose(g_dynres.trace); g_dynres.trace = nullptr; }
    g_dynres = DynresHost{};
    const int ceiling = g_gl_active ? gl_renderer_dynamic_resolution_ceiling() : 0;
    if (ceiling < 2) {
        if (dynres_requested() && g_gl_active)
            std::fprintf(stdout, "psxrecomp: dynamic resolution off: the internal "
                         "scale is fixed here (1x, the high-resolution window, or "
                         "dual raster)\n");
        return;
    }
    /* Floor "display": the output's own lines, i.e. the selected internal
     * resolution without the supersample factor (Match display = the
     * monitor's pixel height). Dynamic resolution then only gives back
     * supersampling and never renders below the output. */
    int floor_s = psx_dynres_floor_scale(dynres_min_value(),
                                         effective_internal_resolution(),
                                         g_video_ref_lines,
                                         match_display_px_h(nullptr),
                                         ceiling);
    if (floor_s > ceiling) floor_s = ceiling;
    DynresParams params;
    dynres_default_params(&params);
    dynres_init(&g_dynres.ctl, &params, floor_s, ceiling, ceiling);
    DynrtParams rtp;
    dynrt_default_params(&rtp);
    dynrt_init(&g_dynres.rt, &rtp, floor_s, ceiling, ceiling);
    g_dynres.active = floor_s < ceiling;
    if (const char* e = std::getenv("PSX_DYNRES_FORCE")) {
        const int n = std::atoi(e);
        if (n > 0) {
            g_dynres.active = true;
            const int l = dynres_force(&g_dynres.ctl, n);
            (void)dynrt_force(&g_dynres.rt, n);
            (void)gl_renderer_step_internal_scale_now(l);
        }
    }
    if (const char* e = std::getenv("PSX_DYNRES_TRACE"))
        if (*e) g_dynres.trace = std::fopen(e, "w");
    if (g_dynres.trace)
        std::fprintf(g_dynres.trace, "t_s,level,load,late,vblank_hz,decision\n");
    g_dynres.t0_s = (double)SDL_GetPerformanceCounter() /
                    (double)SDL_GetPerformanceFrequency();
    std::fprintf(stdout, "psxrecomp: dynamic resolution %s: %dx..%dx (%d..%d lines)\n",
                 g_dynres.active ? "on" : "inert (floor = ceiling)", floor_s, ceiling,
                 floor_s * g_video_ref_lines, ceiling * g_video_ref_lines);
}

/* ---- The session's look (host_enhancements.h) ---------------------------
 * The title's baseline (g_title_look) with the player's CRT filter, image
 * filtering, enhanced audio and post-processing settings (settings.toml),
 * resolved at the renderer setup after start_mod_session. The Rewind settings
 * are taken here as well and armed when the session's machine is configured
 * (psx_rewind_configure). */
static void session_host_look(void) {
    PsxHostEnhRequests req;
    psx_host_enh_requests(&req);
    const PsxHostLook look = psx_host_enh_resolve(&g_title_look, &req);
    g_video_screen = look.screen_kind;
    g_video_scanlines = look.scanlines != 0;
    g_video_scanline_strength = look.scanline_strength_pct / 100.0f;
    g_video_aa = look.present_linear != 0;
    g_video_texfilter = look.texture_filter;
    g_video_fmv_filter = look.fmv_filter;
    g_video_dithering = resolve_host_dithering(look.dithering);
    g_audio_spu_hq = look.spu_hq != 0;
    const PsxHostPostLook post = psx_host_enh_resolve_post(&g_title_post_look, &req);
    g_video_post_aa = g_video_post_aa_env >= 0 ? g_video_post_aa_env : post.antialiasing;
    g_video_bloom = post.bloom;
    g_video_post_shader = post.shader ? post.shader : "";
    g_rewind_enabled = kRewindBuilt && req.rewind ? 1 : 0;
    g_rewind_depth = req.rewind ? req.rewind_depth : PSX_HOST_ENH_REWIND_DEPTH_DEFAULT;
    g_rewind_interval = req.rewind ? req.rewind_interval
                                   : PSX_HOST_ENH_REWIND_INTERVAL_DEFAULT;
    if (req.crt || req.image || req.audio == 1 || req.rewind)
        std::fprintf(stdout, "psxrecomp: player settings:%s%s%s%s\n",
                     req.crt ? " CRT filter" : "", req.image ? " Image filtering" : "",
                     req.audio == 1 ? " Enhanced audio" : "", req.rewind ? " Rewind" : "");
}

/* ---- The session's internal resolution (host_enhancements.h) ------------
 * The title's baseline (g_title_resolution, its legacy factor and supersample)
 * restored at every session start, then the player's Internal resolution
 * setting (settings.toml, default 4x). Called at the renderer setup after
 * start_mod_session, before the PSX_INTERNAL_RESOLUTION / PSX_SUPERSAMPLE
 * env overrides and the scale resolution. */
static void session_internal_resolution(void) {
    PsxHostEnhRequests req;
    psx_host_enh_requests(&req);
    const PsxHostResolution r = psx_host_enh_resolve_resolution(&g_title_resolution, &req);
    g_video_mod_supersample_chosen = req.resolution && req.resolution_supersample > 0;
    g_video_internal_res = r.internal_resolution;
    g_video_dynres = r.dynamic_resolution;
    g_video_scale = g_title_scale;
    g_video_ss_milli = r.supersample_milli;
    g_video_dynres_min = r.dynamic_resolution_min;
    if (req.resolution && req.resolution_value != PSX_IR_UNSET) {
        const char* lbl = psx_ir_label_for(req.resolution_value);
        std::fprintf(stdout, "psxrecomp: player settings: Internal resolution %s\n",
                     lbl ? lbl : "?");
    }
}

/* ---- Live video apply (host_overlay.h P4) ------------------------------- */
static std::filesystem::path g_overlay_settings_path;  /* settings.toml */
static PsxHostVideoSettings g_video_boot;              /* as the session booted */
static bool g_video_boot_valid = false;
/* Live Internal resolution / Supersample. g_video_internal_res and
 * g_video_ss_milli are what the player requested (shown and saved); these are
 * what the backend last actually applied. g_video_res_live_failed holds a
 * relaunch requirement after a live change the backend refused, and
 * g_video_res_live_capable mirrors gl_renderer_internal_scale_live_capable()
 * for the menu thread. */
static int g_video_res_applied_ir = PSX_IR_UNSET;
static int g_video_res_applied_ss = 1000;
static std::mutex g_video_res_applied_mutex;
static std::atomic<bool> g_video_res_live_failed{false};
static std::atomic<bool> g_video_res_live_capable{false};

static void video_res_set_applied(int ir, int ss) {
    std::lock_guard<std::mutex> lock(g_video_res_applied_mutex);
    g_video_res_applied_ir = ir;
    g_video_res_applied_ss = ss;
}

static void video_res_refresh_capable(void) {
    g_video_res_live_capable.store(g_gl_active && g_video_scale_applies &&
                                   gl_renderer_internal_scale_live_capable() != 0);
}

/* Other restart-only settings still compare against boot. Resolution compares
 * against its last confirmed application, including after a live A -> B. */
static unsigned video_restart_bits(const PsxHostVideoSettings *boot,
                                   const PsxHostVideoSettings *next) {
    if (!boot || !next) return 0;
    PsxHostVideoSettings applied = *boot;
    {
        std::lock_guard<std::mutex> lock(g_video_res_applied_mutex);
        applied.internal_resolution = g_video_res_applied_ir;
        applied.supersample_milli = g_video_res_applied_ss;
    }
    return psx_host_video_restart_bits_backend(
        &applied, next, 0);
}

extern "C" void psx_video_current(PsxHostVideoSettings *v) {
    if (!v) return;
    std::memset(v, 0, sizeof *v);
    v->fullscreen = s_window_fullscreen.mode;
    v->frame_generation = g_frame_generation ? 1 : 0;
    v->renderer = g_video_renderer;
    v->vsync = launcher_vsync_preference();
    /* The player's choice: Auto while dynamic resolution is on. */
    v->internal_resolution = g_video_dynres ? PSX_IR_AUTO : g_video_internal_res;
    /* The legacy factor as booted: the live scale moves with the internal
     * resolution and supersample, which apply without a relaunch. */
    v->supersampling = g_video_boot_valid ? g_video_boot.supersampling : g_video_scale;
    v->render_thread = g_render_thread ? 1 : 0;
    v->present_thread = g_present_thread ? 1 : 0;
    v->supersample_milli = g_video_ss_milli;
    video_res_refresh_capable();
    if (!g_video_boot_valid) {
        g_video_boot = *v; g_video_boot_valid = true;
        video_res_set_applied(v->internal_resolution, v->supersample_milli);
    }
}

/* Move the session to an internal resolution while the game runs: the value
 * (PSX_IR_UNSET: the title's legacy supersampling factor), dynamic resolution
 * under it, and the supersample factor (out of range: unchanged). The GL
 * owner confirms allocation/application before this returns. The request is
 * kept either way; the session's scale only moves when the backend takes it,
 * otherwise the change waits for a relaunch and the restart bits say so.
 * Returns 1 when the new scale applied now. Main thread. */
static int video_resolution_apply_live(int ir, int dynres, int ss_milli) {
    const int was_dynres = g_video_dynres;
    g_video_internal_res = ir;
    g_video_dynres = dynres ? 1 : 0;
    if (ss_milli >= PSX_SS_MILLI_MIN && ss_milli <= PSX_SS_MILLI_MAX)
        g_video_ss_milli = ss_milli;
    const int shown = g_video_dynres ? PSX_IR_AUTO : g_video_internal_res;
    const int prev_scale = g_video_scale;
    video_res_refresh_capable();
    int applied = 0;
    if (g_video_res_live_capable.load()) {
        /* No value anywhere: the title's legacy factor is the scale. */
        if (effective_internal_resolution() == PSX_IR_UNSET) g_video_scale = g_title_scale;
        apply_internal_resolution(match_display_px_h(sdl_window));
        applied = gl_renderer_set_internal_scale_live(g_video_scale);
    }
    if (applied) {
        std::fprintf(stdout, "psxrecomp: internal scale %dx (live)\n", applied);
        g_video_scale = applied;
        video_res_set_applied(shown, g_video_ss_milli);
        g_video_res_live_failed.store(false);
        dynres_setup();   /* the new scale is the controller's ceiling */
    } else {
        g_video_scale = prev_scale;
        g_video_res_live_failed.store(true);
        std::fprintf(stdout, "psxrecomp: internal resolution change needs a "
                             "relaunch (live change unavailable)\n");
    }
    /* Into or out of Auto: the controller follows the choice. */
    if (!dynres_requested()) {
        g_dynres.active = false;
    } else if (!was_dynres || !g_dynres.active) {
        dynres_setup();
        if (!g_dynres.active && gl_renderer_dynamic_resolution_ceiling() >= 2)
            g_dynres.active = true;
    }
    return applied ? 1 : 0;
}

extern "C" unsigned psx_video_apply_live(const PsxHostVideoSettings *next) {
    if (!next) return 0;
    PsxHostVideoSettings cur;
    psx_video_current(&cur);
    unsigned m = psx_host_video_live_changes(&cur, next);
    unsigned deferred = 0;
    /* Netplay: the resolution and frame generation change how a peer renders
     * mid-match; only the presentation of the frame we already show may
     * change. The rest is saved for the next session. */
    if (psx_netplay_active()) {
        const unsigned present_only = PSX_VIDEO_LIVE_FULLSCREEN | PSX_VIDEO_LIVE_VSYNC;
        if (m & ~present_only) deferred = PSX_VIDEO_RESTART_NETPLAY;
        m &= present_only;
    }
    if ((m & PSX_VIDEO_LIVE_FULLSCREEN) &&
        psx_window_fullscreen_set(sdl_window, &s_window_fullscreen, next->fullscreen) == 0) {
        apply_present_cadence();
        log_present_cadence();
    }
    if ((m & PSX_VIDEO_LIVE_VSYNC) && next->vsync >= -1 && next->vsync <= 2) {
        g_video_vsync = next->vsync;
        g_mod_owned_baseline.values.video_vsync = g_video_vsync;
        apply_present_cadence();
        log_present_cadence();
    }
    if (m & PSX_VIDEO_LIVE_RESOLUTION) {
        /* Auto is Match display with dynamic resolution on; a fixed choice
         * turns it off. Unchanged, the session's own choice stands. */
        int ir = g_video_internal_res, dynres = g_video_dynres;
        if (next->internal_resolution != PSX_IR_UNSET &&
            next->internal_resolution != cur.internal_resolution) {
            ir = next->internal_resolution;
            dynres = psx_ir_is_auto(ir) ? 1 : 0;
        }
        (void)video_resolution_apply_live(ir, dynres, next->supersample_milli);
    }
    if ((m & PSX_VIDEO_LIVE_FRAME_GEN) && g_gl_active) {
        g_frame_generation = 0; /* retired legacy presentation */
        gl_renderer_set_frame_generation(g_frame_generation);
    }
    /* Persist the player settings the menu shows, live or not, like the
     * launcher. The internal resolution is a player setting
     * (video.internal_resolution); Automatic is saved as dynamic resolution
     * on. Supersample stays a launcher choice. */
    if (!g_overlay_settings_path.empty()) {
        try {
            PSXRecompV4::UserSettings us = PSXRecompV4::load_user_settings(g_overlay_settings_path);
            us.fullscreen = next->fullscreen;                  us.has_fullscreen = true;
            us.frame_generation = next->frame_generation != 0; us.has_frame_generation = true;
            us.vsync = next->vsync; us.has_vsync = true;
            us.renderer = next->renderer;                      us.has_renderer = true;
            us.render_thread = next->render_thread != 0;       us.has_render_thread = true;
            us.present_thread = next->present_thread != 0;     us.has_present_thread = true;
            if ((m & PSX_VIDEO_LIVE_RESOLUTION) &&
                next->internal_resolution != PSX_IR_UNSET &&
                next->internal_resolution != cur.internal_resolution) {
                if (psx_ir_is_auto(next->internal_resolution)) {
                    us.extra_player_settings["video.dynamic_resolution"] = "true";
                } else {
                    const char* id = psx_ir_id_for(next->internal_resolution);
                    if (id) {
                        us.extra_player_settings["video.internal_resolution"] = id;
                        us.extra_player_settings["video.dynamic_resolution"] = "false";
                    }
                }
            }
            (void)PSXRecompV4::save_user_settings(g_overlay_settings_path, us);
        } catch (...) {
        }
    }
    return video_restart_bits(&g_video_boot, next) | deferred;
}

static void dynres_apply_level(int level) {
    GlDynresStats st;
    gl_renderer_dynres_stats(&st);
    if (level == st.level) return;
    const int from = st.level;
    const uint64_t t0 = SDL_GetPerformanceCounter();
    const int ok = gl_renderer_step_internal_scale_now(level);
    const uint64_t t1 = SDL_GetPerformanceCounter();
    const double sec = (double)(t1 - t0) / (double)SDL_GetPerformanceFrequency();
    if (ok) {
        dynres_note_step_cost(&g_dynres.ctl, sec);
        g_dynres.step_ticks += t1 - t0;
        g_dynres.step_from = from;
        g_dynres.step_to = level;
        g_dynres.step_ms = sec * 1000.0;
        g_dynres.step_measure_next = true;
    }
}

/* Render-thread mode: one sample per guest VBlank from what the render
 * thread measured since the last one (its frames' costs arrive a few frames
 * late) and the time the emulation thread spent blocked on the queue. */
static void dynres_tick_rt(double now_s, double wall, double period, int held,
                           double tail, const char *why) {
    DynrtController &c = g_dynres.rt;
    if (tail > 0.0) dynrt_hold(&c, now_s, tail);
    if (why) g_dynres.hold_reason = why;
    else if (now_s >= c.hold_until) g_dynres.hold_reason = "";
    GlRthCosts co;
    gl_renderer_render_thread_costs(&co);
    RtStats rs;
    rt_get_stats(&rs);
    const GlRthCosts &c0 = g_dynres.last_costs;
    const int frames = (int)(co.frames - c0.frames);
    const double cost = (double)(co.cost_ns - c0.cost_ns) * 1e-9;
    const uint64_t bp_ns = rs.backpressure_ns + rs.ring_full_ns;
    const double bp = (double)(bp_ns - g_dynres.last_bp_ns) * 1e-9;
    g_dynres.rt_acc_cpu += (double)(co.cpu_ns - c0.cpu_ns) * 1e-6;
    g_dynres.rt_acc_gpu += (double)(co.gpu_ns - c0.gpu_ns) * 1e-6;
    g_dynres.rt_acc_frames += co.frames - c0.frames;
    g_dynres.rt_acc_gpu_frames += co.gpu_frames - c0.gpu_frames;
    g_dynres.last_costs = co;
    g_dynres.last_bp_ns = bp_ns;
    /* Smooth motion: the in-between frames it actually drew, at their
     * measured cost (timed ones' mean, applied to every one drawn), are
     * render work like the real frames'. Counted into the load instead of a
     * reserve that assumed a full panel rate of them at an estimated cost:
     * with room, dynamic resolution sees the room and steps up; when they
     * crowd the real frames, the load says so. A sample whose real costs have
     * not arrived carries its share forward to the next one that has. */
    {
        uint64_t gen = 0, meas = 0, gcost = 0;
        gl_renderer_frame_gen_costs(&gen, &meas, &gcost);
        if (meas > g_dynres.last_gen_meas)
            g_dynres.gen_mean_s = (double)(gcost - g_dynres.last_gen_cost_ns) * 1e-9 /
                                  (double)(meas - g_dynres.last_gen_meas);
        if (gen >= g_dynres.last_gen)
            g_dynres.gen_pending_s += (double)(gen - g_dynres.last_gen) * g_dynres.gen_mean_s;
        g_dynres.last_gen = gen;
        g_dynres.last_gen_meas = meas;
        g_dynres.last_gen_cost_ns = gcost;
    }
    double gen_s = 0.0;
    if (frames > 0 && !held) { gen_s = g_dynres.gen_pending_s; g_dynres.gen_pending_s = 0.0; }
    if (held) g_dynres.gen_pending_s = 0.0;
    DynrtSample smp{ period, wall, frames, cost + gen_s, bp, held, gen_s };
    const int prev_level = c.level;
    const int level = dynrt_sample(&c, now_s, &smp);
    /* Frame generation only spends surplus: not while the real frames are
     * over budget on their own (renewed every over-budget sample; the
     * in-between frames' part of the last window's load does not count, or
     * they would switch themselves off) and briefly after a step down, while
     * the new level's first frames settle. */
    if (level < prev_level)
        gl_renderer_frame_gen_hold(GL_FG_HOLD_STEP_DOWN, 0.25);
    else if (c.over_streak > 0 &&
             c.last_real_load >= 1.0 - c.p.margin)
        gl_renderer_frame_gen_hold(GL_FG_HOLD_OVER_BUDGET, 0.1);
    if (c.windows != g_dynres.rt_last_windows) {
        g_dynres.rt_last_windows = c.windows;
        g_dynres.rt_win_cpu_ms = g_dynres.rt_acc_frames
            ? g_dynres.rt_acc_cpu / (double)g_dynres.rt_acc_frames : 0.0;
        g_dynres.rt_win_gpu_ms = g_dynres.rt_acc_gpu_frames
            ? g_dynres.rt_acc_gpu / (double)g_dynres.rt_acc_gpu_frames : 0.0;
        g_dynres.rt_acc_cpu = g_dynres.rt_acc_gpu = 0.0;
        g_dynres.rt_acc_frames = g_dynres.rt_acc_gpu_frames = 0;
        if (g_dynres.trace) {
            if (!g_dynres.rt_trace_header) {
                g_dynres.rt_trace_header = true;
                std::fprintf(g_dynres.trace, "# render thread: t_s,level,load,bp_share,"
                             "guest_hz,cpu_ms,gpu_ms,guest_bound,decision\n");
            }
            std::fprintf(g_dynres.trace, "%.3f,%d,%.3f,%.3f,%.2f,%.2f,%.2f,%d,%s\n",
                         now_s - g_dynres.t0_s, c.level, c.last_load, c.last_bp_share,
                         c.last_hz, g_dynres.rt_win_cpu_ms, g_dynres.rt_win_gpu_ms,
                         c.last_guest_bound,
                         c.last_decision_t == now_s ? c.last_reason : "");
            std::fflush(g_dynres.trace);
        }
    }
    dynres_apply_level(level);
}

/* One guest VBlank, after its present. */
static void dynres_tick(void) {
    if (!g_dynres.active || !g_gl_active) return;
    const uint64_t now = SDL_GetPerformanceCounter();
    const double freq = (double)SDL_GetPerformanceFrequency();
    GlHostLedger led;
    gl_renderer_host_ledger(&led);
    const double now_s = (double)now / freq;
    if (!g_dynres.last_t) {
        g_dynres.last_t = now;
        g_dynres.last_ledger = led;
        g_dynres.last_pacer = g_dynres.pacer_ticks;
        return;
    }
    const GlHostLedger &p0 = g_dynres.last_ledger;
    const double wall = (double)(now - g_dynres.last_t) / freq;
    const double period = g_frame_period_ms / 1000.0;
    const double pacer = (double)(g_dynres.pacer_ticks - g_dynres.last_pacer) / freq;
    const double idle = (double)(led.idle_ticks - p0.idle_ticks) / freq;
    const double pass = (double)(led.pass_ticks - p0.pass_ticks) / freq;
    const double swap = (double)(led.swap_ticks - p0.swap_ticks) / freq;
    const uint64_t blends = led.interp_presents - p0.interp_presents;
    const double blend_work = (double)(led.interp_work_ticks - p0.interp_work_ticks) / freq;
    const double extra = blends > 1 ? blend_work * (double)(blends - 1) / (double)blends : 0.0;
    const double step = (double)g_dynres.step_ticks / freq;
    const bool late = wall > period * g_dynres.ctl.p.late_factor;
    const double swap_idle = (late && pass <= 0.0) ? 0.0 : swap;
    const double work = wall - pacer - idle - swap_idle - pass - extra - step;
    g_dynres.last_t = now;
    g_dynres.last_ledger = led;
    g_dynres.last_pacer = g_dynres.pacer_ticks;
    g_dynres.step_ticks = 0;
    if (g_dynres.step_measure_next) {
        g_dynres.step_measure_next = false;
        g_dynres.step_interval_ms = wall * 1000.0;
        if (g_dynres.trace)
            std::fprintf(g_dynres.trace, "%.3f,%d,,,,step %d->%d %.2f ms interval %.2f ms\n",
                         now_s - g_dynres.t0_s, g_dynres.step_to, g_dynres.step_from,
                         g_dynres.step_to, g_dynres.step_ms, g_dynres.step_interval_ms);
    }

    /* Holds. */
    double tail = 0.0;
    int held = 0;
    const char *why = nullptr;
    GpuDisplayInfo di;
    gpu_get_display_info(&di);
    const bool started = fntrace_is_game_started() != 0;
    if (!started) { held = 1; why = "boot"; }
    else if (!g_dynres.game_started) { tail = 5.0; why = "game entry"; }
    g_dynres.game_started = started;
    if (s_presentation_fast_forward) { held = 1; tail = 1.0; why = "fast-forward"; }
    if (di.disabled || di.depth24 || mdec_recently_active(2)) {
        held = 1; tail = 1.0; why = "FMV or no display";
    }
    if (autocompile_busy()) { held = 1; tail = 1.0; why = "overlay compile"; }
    if (psx_netplay_is_resimulating()) { held = 1; tail = 1.0; why = "resim"; }

    if (sdl_window) {
        int dw = 0, dh = 0;
        SDL_GL_GetDrawableSize(sdl_window, &dw, &dh);
        if (dw != g_dynres.drawable_w || dh != g_dynres.drawable_h) {
            if (g_dynres.drawable_w) { tail = 1.0; why = "window resize"; }
            g_dynres.drawable_w = dw;
            g_dynres.drawable_h = dh;
        }
    }

    /* Tails that only cover the wall-time model's settling (a savestate
     * load re-anchors pacing, the game's first seconds). */
    bool soft_tail = !held && tail > 0.0 && why && std::strcmp(why, "game entry") == 0;
    if (g_dynres.hold_request_s > 0.0) {
        if (g_dynres.hold_request_s > tail) { tail = g_dynres.hold_request_s; soft_tail = !held; }
        why = "savestate load";
        g_dynres.hold_request_s = 0.0;
    }
    /* The render thread on: its own model (dynres_tick_rt). The level carries
     * over when the mode changes (the render thread starts at the first
     * VBlank, after dynres_setup). */
    const bool rt = gl_renderer_render_thread_active() != 0;
    if (rt != g_dynres.rt_mode) {
        g_dynres.rt_mode = rt;
        gl_renderer_render_thread_measure(rt ? 1 : 0);
        GlDynresStats st;
        gl_renderer_dynres_stats(&st);
        if (rt) {
            const DynrtParams rp = g_dynres.rt.p;
            const int forced = g_dynres.rt.forced;
            dynrt_init(&g_dynres.rt, &rp, g_dynres.ctl.floor, g_dynres.ctl.ceiling, st.level);
            if (forced) (void)dynrt_force(&g_dynres.rt, forced);
            gl_renderer_render_thread_costs(&g_dynres.last_costs);
            RtStats rs;
            rt_get_stats(&rs);
            g_dynres.last_bp_ns = rs.backpressure_ns + rs.ring_full_ns;
        } else {
            const DynresParams cp = g_dynres.ctl.p;
            const int forced = g_dynres.ctl.forced;
            const int fl = g_dynres.ctl.floor, ce = g_dynres.ctl.ceiling;
            dynres_init(&g_dynres.ctl, &cp, fl, ce, st.level);
            if (forced) (void)dynres_force(&g_dynres.ctl, forced);
        }
        if (tail < 1.0) tail = 1.0;
        if (!why) why = rt ? "render thread started" : "render thread stopped";
    }
    if (rt) {
        /* The render thread's per-frame cost and the queue need no settling
         * beyond the frames in flight: a soft tail is cut to half a second,
         * so a scene that is too heavy right after a load is not left
         * running slow for seconds. */
        if (soft_tail && tail > 0.5) tail = 0.5;
        /* A new scene: let the first sustained overrun jump several levels
         * (fast descent, dynamic_resolution.h). Render-thread start and a
         * new resolution re-initialize, which arms too. */
        if (why && (std::strcmp(why, "savestate load") == 0 ||
                    std::strcmp(why, "game entry") == 0 ||
                    std::strcmp(why, "window resize") == 0))
            dynrt_arm_descent(&g_dynres.rt);
        dynres_tick_rt(now_s, wall, period, held, tail, why);
        return;
    }
    if (tail > 0.0) dynres_hold(&g_dynres.ctl, now_s, tail);
    if (why) g_dynres.hold_reason = why;
    else if (now_s >= g_dynres.ctl.hold_until) g_dynres.hold_reason = "";

    DynresSample smp{ period, wall, work, held };
    const int level = dynres_sample(&g_dynres.ctl, now_s, &smp);
    if (g_dynres.trace && g_dynres.ctl.windows != g_dynres.last_windows) {
        g_dynres.last_windows = g_dynres.ctl.windows;
        std::fprintf(g_dynres.trace, "%.3f,%d,%.3f,%d,%.2f,%s\n", now_s - g_dynres.t0_s,
                     g_dynres.ctl.level, g_dynres.ctl.last_load, g_dynres.ctl.last_late,
                     g_dynres.ctl.last_vblank_hz,
                     g_dynres.ctl.last_decision_t == now_s ? g_dynres.ctl.last_reason : "");
        std::fflush(g_dynres.trace);
    }
    dynres_apply_level(level);
}

static void sdl_vblank_present(void) {
    sync_guest_cadence_to_video_standard();
    NetplayVblankEpilogue ep = sdl_vblank_present_body();
    render_thread_vblank();
    /* Selfcheck span-end rewind: after present-body C++ RAII, before any
     * further guest progress. Longjmps on success — keeps every resim load
     * on the same VBlank boundary (BB fast-poll tails forked #2 vs #3). */
    psx_selfcheck_flush_load();
    dynres_tick();   /* after the present: a scale step lands between frames */
    if (!ep.do_epilogue)
        return;
    if (!psx_return_to_lobby_requested())
        netplay_barrier_admit(ep.override);
    /* Episode baseline applied during admit without longjmp — resume now that
     * present-body C++ destructors have run (mirrors savestate BB-edge path). */
    psx_netplay_rb_flush_resume();
    if (ep.skip_pace || psx_return_to_lobby_requested())
        return;
    if (psx_netplay_is_resimulating() || psx_netplay_rb_tip_holding())
        return;
    if (!gpu_display_is_depth24() && psx_netplay_catchup_budget() > 0) {
        psx_netplay_catchup_consume_frame();
        return;
    }
    uint64_t perf_start = runtime_perf_section_begin();
    if (present_should_wall_pace())
        frame_pacer_wait(&s_frame_pacer, g_frame_period_ms);
    runtime_perf_section_end(perf_start, &g_runtime_perf.pacer_ticks);
    latency_ring_mark(LAT_PACED);
}

/* game.toml [netplay] + last TOC fingerprint — shared by launcher verify and
 * the pre-psx_netplay_start gate (works with or without RECOMP_LAUNCHER). */
static PSXRecompV4::NetplayDiscExpect g_netplay_disc_expect{};

/* The netplay mount policy for ONE image. The policy is per-disc, not
 * per-build: the TOC fingerprint is the disc's own, and the same is true in
 * principle of required_tracks / required_leadout_lba (a set may mix a
 * CD-DA disc with a data-only one, and the lead-out LBA is literally the
 * disc's size). Resolving the whole struct per image -- rather than reaching
 * for the one global -- is what keeps those honest as soon as a title needs
 * them; today only the fingerprint has per-disc data to apply.
 *
 * A disc with no per-disc fingerprint keeps the flat [netplay]
 * required_disc_fp, so single-disc titles are unaffected. */
static PSXRecompV4::NetplayDiscExpect netplay_expect_for_disc(
    const std::filesystem::path& disc) {
    PSXRecompV4::NetplayDiscExpect e = g_netplay_disc_expect;
    if (!g_disc_netplay_fps.empty()) {
        e.required_disc_fp = PSXRecompV4::disc_roster_value(
            g_disc_metadata_roster, g_disc_netplay_fps, disc, e.required_disc_fp);
    }
    return e;
}
static std::string g_session_disc_fp;
static std::filesystem::path g_launcher_disc_path;
static bool        g_session_netplay_disc_ok = false;

namespace {
    /* El disco que espera el juego (game.toml). */
    std::string g_lnch_expected_serial;
    uint32_t    g_lnch_expected_crc  = 0;
    bool        g_lnch_has_crc       = false;
}
#include "launcher_player_settings.inc"

/* [timing] guest_cycle_scale_gate reader: main RAM only, side-effect free
 * (aligned little-endian word of the given size). */
extern "C" uint8_t* memory_get_ram_ptr(void);
static uint32_t gcs_gate_read_ram(uint32_t phys, uint32_t size) {
    const uint8_t* ram = (const uint8_t*)memory_get_ram_ptr();
    const uint32_t bytes = (uint32_t)memory_get_ram_bytes();
    if (!ram || !bytes) return 0;
    const uint32_t a = phys & (bytes - 1u);
    uint32_t v = 0;
    for (uint32_t i = 0; i < size; ++i) v |= (uint32_t)ram[a + i] << (8u * i);
    return v;
}

/* ---- In-game menu host (psx_menu_host.h) -----------------------------------
 * The runtime side of the provider-neutral in-game menu contract. A provider
 * (registered by the title with psx_menu_set_provider; none by default) draws
 * over the game (P2), takes input first (P3), and asks the host for pause (P1;
 * refused, so non-pausing, in netplay), live video (P4), mod changes (P5),
 * disc/tray actions, and session exits. Requests from the GL thread are posted
 * here and applied on the main thread in host_pause_service(). The same
 * policies apply to every provider. PSX_OVERLAY=0 turns the menu off. */
#include <mutex>
#if defined(__has_include)
#if __has_include("psx_jogcon_ffb_sdl.h")
#include "psx_jogcon_ffb_sdl.h"   /* psxrecomp#609: wheel FFB player setting */
#endif
#endif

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
PsxHostVideoSettings g_ovl_video_current{}, g_ovl_video_boot{};
bool g_ovl_netplay = false;

/* Only the main thread reads live runtime state. Provider draw callbacks
 * consume a coherent snapshot under the same mutex as their posted edits. */
void mh_refresh_snapshot() {
    PsxHostVideoSettings current;
    psx_video_current(&current);
    const bool netplay = psx_netplay_active() != 0;
    std::lock_guard<std::mutex> lk(g_ovl_mu);
    g_ovl_video_current = current;
    g_ovl_video_boot = g_video_boot;
    g_ovl_netplay = netplay;
}
int mh_netplay_active(void) {
    std::lock_guard<std::mutex> lk(g_ovl_mu);
    return g_ovl_netplay ? 1 : 0;
}

bool g_ovl_ls_pending = false;
RecompLauncherCSettings g_ovl_ls_post{};

std::string g_ovl_argv0, g_ovl_name, g_ovl_keybinds, g_ovl_config, g_ovl_assets;
std::string g_ovl_disc_path;
bool g_ovl_lock_mode = false, g_ovl_lock_device = false;
int g_ovl_locked_modes[PSX_MAX_PLAYERS]{};

bool ovl_open(void) { return g_ovl && g_ovl->is_open && g_ovl->is_open(g_ovl->ctx); }

int mh_set_paused(int paused) {
    if (paused && mh_netplay_active()) return 0;
    g_ovl_pause_wanted = paused ? 1 : 0;
    return 1;
}
void mh_video_get(PsxHostVideoSettings* out) {
    if (!out) return;
    std::lock_guard<std::mutex> lk(g_ovl_mu);
    *out = g_ovl_video_current;
}
unsigned mh_restart_bits(const PsxHostVideoSettings& next) {
    std::lock_guard<std::mutex> lk(g_ovl_mu);
    const PsxHostVideoSettings now = g_ovl_video_current;
    /* A restart group waits only when this edit touches it (next differs from
     * the live value) and the result differs from what the session booted
     * with. The live internal resolution moves under dynamic resolution, so
     * comparing with boot alone flagged edits that never touched it (an
     * in-game fullscreen change relaunched the game). */
    unsigned out = video_restart_bits(&g_ovl_video_boot, &next) &
                   psx_host_video_restart_bits(&now, &next);
    /* A resolution edit the backend cannot apply live waits for a relaunch
     * (the pure helper treats resolution as live). */
    if ((now.internal_resolution != next.internal_resolution ||
         now.supersample_milli != next.supersample_milli))
        out |= video_restart_bits(&g_ovl_video_boot, &next) & PSX_VIDEO_RESTART_RESOLUTION;
    /* In a netplay match only presentation applies live (psx_video_apply_live);
     * the rest waits for the next session. */
    if (g_ovl_netplay &&
        (psx_host_video_live_changes(&now, &next) & ~PSX_VIDEO_LIVE_FULLSCREEN))
        out |= PSX_MENU_RESTART_AFTER_MATCH;
    return out;
}
unsigned mh_video_apply(const PsxHostVideoSettings* next) {
    if (!next) return 0;
    {
        std::lock_guard<std::mutex> lk(g_ovl_mu);
        g_ovl_video_post = *next;
        g_ovl_video_pending = true;
    }
    return mh_restart_bits(*next);
}
struct OvlModSet { std::string p, f, o, v; };
std::vector<OvlModSet> g_ovl_mod_posts;
/* The provider never touches the mod catalogue itself (it may run on the GL
 * thread): every change is posted here, recorded in the catalogue and saved
 * to mods/state.toml on the main thread, and handed to a live-capable plugin.
 * option == NULL is the feature switch (value "true"/"false"): restart.
 * During netplay the plan is negotiated with the peers, so nothing changes --
 * except an option of a host-only feature, which is only this player's
 * presentation or audio and is never part of the plan
 * (psx_mod_option_live_host_only). */
int mh_mod_set(const char* p, const char* f, const char* o, const char* v) {
    if (!p || !f || !v) return 0;
    if (psx_netplay_active() && !(o && psx_mod_option_live_host_only(p, f))) return 0;
    std::lock_guard<std::mutex> lk(g_ovl_mu);
    g_ovl_mod_posts.push_back({p, f, o ? o : "", v});
    return o ? psx_mod_option_live_capable(p, f) : 0;
}
void mh_reload_bindings(void) { g_ovl_reload_binds = 1; }
void mh_request_exit(int how) {
    g_ovl_exit = (how < PSX_MENU_EXIT_QUIT || how > PSX_MENU_EXIT_RELAUNCH ? PSX_MENU_EXIT_QUIT : how) + 1;
}
/* Disc/tray: the runtime's production tray policy (psx_disc_tray.h, #652)
 * when the build has it -- the same lid cycle, netplay refusal, persistence
 * and event ring as the runtime's own disc menu and hotkeys -- else whatever
 * published itself through psx_menu_set_disc_ops. */
#if defined(__has_include)
#if __has_include("psx_disc_tray.h")
#include "psx_disc_tray.h"
#define PSX_MENU_HAS_DISC_TRAY 1
#endif
#endif

int mh_disc_count(void) { return psx_disc_tray_disc_count(); }
int mh_disc_mounted(void) { return psx_disc_tray_mounted_disc(); }
const char* mh_disc_path(int n) { return psx_disc_tray_disc_path(n); }
int disc_cycle_now(int n) { return psx_disc_tray_cycle(n, PSX_DISC_TRAY_ORIGIN_MENU); }

/* The provider may ask from its draw (GL) thread; the lid cycle runs on the
 * main/emulation thread at the next host_pause_service. Returns 0 when
 * queued, -1 when there is no disc to change to, or the policy's netplay
 * refusal up front. */
std::atomic<int> g_ovl_disc_req{0};
/* Save states from the menu: the hotkey menu's slots and rules
 * (savestate_submit_slot), applied on the main thread. */
int mh_state_slot_count(void) { return SAVESTATE_SLOTS; }
int mh_state_available(void) {
    return !mh_netplay_active() && !savestate_title_blocked() && psx_mod_netplay_savestates_supported() ? 1 : 0;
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
int mh_disc_insert(int n) {
    if (n < 1 || n > mh_disc_count()) return -1;
    if (psx_netplay_active()) return 3;  /* PSX_DISC_TRAY_ERR_NETPLAY */
    g_ovl_disc_req = n;
    return 0;
}

/* The launcher-Settings view of the in-game menu: the same rows as the
 * pre-game launcher's Settings page. */
const char* const kOvlRenderers[] = {"Software", "OpenGL", "Vulkan"};
PsxHostVideoSettings ovl_video_from(const RecompLauncherCSettings& ls) {
    PsxHostVideoSettings v;
    mh_video_get(&v);  /* keeps fields the menu does not show */
    v.fullscreen = ls.fullscreen ? (v.fullscreen ? v.fullscreen : 1) : 0;
    v.frame_generation = ls.frame_generation ? 1 : 0;
    v.renderer = ls.renderer;
    v.vsync = psx_vsync_from_launcher(ls.vsync, v.vsync);
    v.render_thread = ls.render_thread ? 1 : 0;
    v.present_thread = ls.present_thread ? 1 : 0;
    return v;
}
void mh_launcher_settings_get(RecompLauncherCSettings* out) {
    if (!out) return;
    PsxHostVideoSettings v;
    mh_video_get(&v);
    RecompLauncherCSettings& ls = *out;
    ls.fullscreen = v.fullscreen;
    ls.volume = host_volume_get();
    ls.frame_generation = v.frame_generation;
    ls.renderer = v.renderer;
    ls.vsync = psx_vsync_to_launcher(v.vsync);
    ls.render_thread = v.render_thread;
    ls.present_thread = v.present_thread;
#if defined(RECOMP_LAUNCHER_HAS_JOGCON_FORCE_FEEDBACK) && \
    defined(PSX_HAS_JOGCON_FFB_PLAYER_SETTING)
    ls.jogcon_force_feedback = psx_jogcon_ffb_player_enabled();
#endif
    for (int i = 0; i < PSX_MAX_PLAYERS && i < RECOMP_LAUNCHER_MAX_PLAYERS; ++i) {
        /* An adopted pad is not the seat's configured device: the launcher
         * keeps showing (and saving) Keyboard. */
        ls.player_src[i] = g_players[i].adopted_pad ? 1 : g_players[i].kind;
        ls.pad_mode[i] = g_players[i].mode;
        ls.deadzone[i] = (g_players[i].deadzone * 100 + 16383) / 32767;
        std::snprintf(ls.player_gamepad_guid[i], sizeof ls.player_gamepad_guid[i],
                      "%s", g_players[i].guid);
        ls.player_gamepad_instance[i] = g_players[i].preferred_instance;
    }
}
unsigned mh_launcher_settings_apply(const RecompLauncherCSettings* s) {
    if (!s) return 0;
    const PsxHostVideoSettings next = ovl_video_from(*s);
    {
        std::lock_guard<std::mutex> lk(g_ovl_mu);
        g_ovl_ls_post = *s;
        g_ovl_ls_pending = true;
    }
    return mh_restart_bits(next);
}
void mh_launcher_game_info(RecompLauncherCGameInfo* out) {
    if (!out) return;
    RecompLauncherCGameInfo& gi = *out;
    gi.has_vsync_vrr = 1;
    gi.name = g_ovl_name.c_str();
    gi.keybinds_path = g_ovl_keybinds.c_str();
    gi.config_path = g_ovl_config.c_str();
    gi.num_players = PSX_MAX_PLAYERS < 4 ? PSX_MAX_PLAYERS : 4;
    gi.pad_mode_selectable = !g_ovl_lock_mode;
    gi.lock_device = g_ovl_lock_device;
    gi.locked_pad_mode = g_ovl_lock_mode ? g_ovl_locked_modes[0] : 0;
    static RecompLauncherCDisc mounted{};
    mounted.number = 1;
    mounted.label = "Game disc";
    mounted.path = g_ovl_disc_path.c_str();
    gi.discs = &mounted;
    gi.num_discs = g_ovl_disc_path.empty() ? 0 : 1;
    gi.renderer_labels = kOvlRenderers;
    gi.num_renderers = g_launcher_vulkan_available ? 3 : 2;
    gi.has_render_pipeline = 1;
    gi.has_vsync = 1;
    gi.mods = player_settings_provider(PSXRecompV4::mod_runtime_launcher_provider());

}

/* Session rows of the in-game menu (PsxMenuHost session_*): window size,
 * volume, the controller 1 port and a same-disc reinsert. The provider may
 * call from its draw thread, so a change is posted here and applied on the
 * main thread at the next host_pause_service; until then get answers the
 * posted value, so the row does not jump back. */
std::atomic<int> g_ovl_sess_scale{0}, g_ovl_sess_volume{-1}, g_ovl_sess_port{-1},
    g_ovl_sess_reinsert{0};
/* Restart game: the next relaunch is a cold boot. */
std::atomic<int> g_ovl_restart_cold{0};
/* sfex2p-port: value 2 asks for it without a new process (same window). */
std::atomic<int> g_ovl_restart_warm{0};
/* The look rows. Each is one mod feature or option, or one runtime [video]
 * setting; every change is saved (mods/state.toml, settings.toml) as the
 * launcher would save it. A row answers its posted value until the session
 * ends, so a change that waits for the restart does not jump back. */
struct OvlLookRow { const char* p; const char* f; const char* o; const char* const* values; int n; };
const char* const kOvlIres[] = {"1x", "2x", "3x", "4x", "5x", "6x", "8x"};
const char* const kOvlOnOff[] = {"off", "on"};
const char* const kOvlSmooth[] = {"default", "smooth", "sharp"};
const char* const kOvlTexture[] = {"default", "nearest", "bilinear", "xbr"};
const char* const kOvlPgxp = "psx.enhancement.pgxp";
const char* const kOvlCrt = "psx.enhancement.crt-filter";
const char* const kOvlImage = "psx.enhancement.image-filtering";
const char* const kOvlIresPkg = "psx.enhancement.internal-resolution";
const OvlLookRow* ovl_look_row(int setting) {
    static const OvlLookRow rows[] = {
        {kOvlIresPkg, "internal-resolution", "resolution", kOvlIres, 7},
        {kOvlPgxp, "pgxp", nullptr, nullptr, 2},
        {kOvlCrt, "crt-filter", nullptr, nullptr, 2},
        {nullptr, nullptr, nullptr, nullptr, 3},  /* antialiasing: runtime */
        {kOvlCrt, "crt-filter", "scanlines", kOvlOnOff, 2},
        {kOvlImage, "image-filtering", "smoothing", kOvlSmooth, 3},
        {kOvlImage, "image-filtering", "texture_filtering", kOvlTexture, 4},
    };
    if (setting < PSX_MENU_SESSION_INTERNAL_RESOLUTION || setting > PSX_MENU_SESSION_TEXTURE_FILTERING)
        return nullptr;
    return &rows[setting - PSX_MENU_SESSION_INTERNAL_RESOLUTION];
}
// Catalog shape is fixed for a session. Publish capabilities on the main
// thread rather than traversing mutable mod state from the provider thread.
std::atomic<bool> g_ovl_look_available[PSX_MENU_SESSION_DITHERING + 1];
void ovl_look_catalog_snapshot(void) {
    for (auto& available : g_ovl_look_available) available = false;

    const auto* mods = PSXRecompV4::mod_runtime_launcher_provider();
    if (!mods || !mods->feature_count || !mods->feature_get) return;
    for (int setting=PSX_MENU_SESSION_INTERNAL_RESOLUTION;
         setting<=PSX_MENU_SESSION_TEXTURE_FILTERING; ++setting) {
        const OvlLookRow* row=ovl_look_row(setting);
        if (!row || !row->p) continue;
        for (int i=0; i<mods->feature_count(mods->ctx); ++i) {
            RecompLauncherCModFeature feature{};
            if (!mods->feature_get(mods->ctx,i,&feature) ||
                !feature.package_id || !feature.id ||
                std::strcmp(feature.package_id,row->p) || std::strcmp(feature.id,row->f)) continue;
            if (!row->o) { g_ovl_look_available[setting]=true; break; }
            if (!mods->feature_option_get) break;
            for (int j=0; j<feature.option_count; ++j) {
                RecompLauncherCModOption option{};
                if (mods->feature_option_get(mods->ctx,row->p,row->f,j,&option) &&
                    option.id && !std::strcmp(option.id,row->o)) {
                    g_ovl_look_available[setting]=true;
                    break;
                }
            }
            break;
        }
    }

}
bool ovl_look_catalog_available(int setting) {
    const OvlLookRow* row=ovl_look_row(setting);
    return !row || !row->p || g_ovl_look_available[setting].load();
}
std::atomic<int> g_ovl_look_posted[PSX_MENU_SESSION_DITHERING + 1];
std::atomic<bool> g_ovl_look_posted_init{false};
void ovl_look_posted_reset(void) {
    ovl_look_catalog_snapshot();
    for (auto& v : g_ovl_look_posted) v = -1;
    g_ovl_look_posted_init = true;
}
std::atomic<int> g_ovl_sess_aa{-1}, g_ovl_sess_dither{-1};
int ovl_look_get(int setting, int* out) {
    if (!g_ovl_look_posted_init || !ovl_look_catalog_available(setting)) return 0;
    const int posted = g_ovl_look_posted[setting].load();
    if (posted >= 0) { *out = posted; return 1; }
    switch (setting) {
    case PSX_MENU_SESSION_ANTIALIASING: *out = g_video_post_aa; return 1;
    case PSX_MENU_SESSION_DITHERING: *out = gl_renderer_dithering(); return 1;
    }
    const OvlLookRow* row = ovl_look_row(setting);
    if (!row) return 0;
    if (!row->o) { *out = psx_mod_feature_selected(row->p, row->f); return 1; }
    /* A feature that is off shows its first choice (1x, Off, Game default). */
    if (!psx_mod_feature_selected(row->p, row->f)) { *out = 0; return 1; }
    char value[64];
    if (!psx_mod_option_value(row->p, row->f, row->o, value, sizeof value)) { *out = 0; return 1; }
    for (int i = 0; i < row->n; ++i)
        if (!std::strcmp(value, row->values[i])) { *out = i; return 1; }
    *out = 0;
    return 1;
}
int ovl_look_set(int setting, int value) {
    if (!g_ovl_look_posted_init || !ovl_look_catalog_available(setting)) return 0;
    int rc = 1;
    switch (setting) {
    case PSX_MENU_SESSION_ANTIALIASING:
        if (value < 0 || value > 2) return 0;
        g_ovl_sess_aa = value;
        break;
    case PSX_MENU_SESSION_DITHERING:
        if (value < 0 || value > 2) return 0;
        g_ovl_sess_dither = value;
        break;
    default: {
        const OvlLookRow* row = ovl_look_row(setting);
        if (!row || value < 0 || value >= row->n) return 0;
        if (!row->o) {
            /* A feature switch runs from the next session. */
            if (!mh_mod_set(row->p, row->f, nullptr, value ? "true" : "false") &&
                psx_netplay_active())
                return 0;
            rc = (value != 0) == (psx_mod_feature_active(row->p, row->f) != 0)
                     ? 1 : PSX_MENU_SESSION_AT_RESTART;
            break;
        }
        /* An option of a feature that is off turns the feature on too (which
         * waits for the restart), except Off/1x/Game default, which leaves it. */
        const bool active = psx_mod_feature_active(row->p, row->f) != 0;
        if (!psx_mod_feature_selected(row->p, row->f)) {
            if (value == 0) break;
            if (psx_netplay_active()) return 0;
            (void)mh_mod_set(row->p, row->f, nullptr, "true");
        }
        const int live = mh_mod_set(row->p, row->f, row->o, row->values[value]);
        if (!live && psx_netplay_active()) return 0;
        rc = live && active ? 1 : PSX_MENU_SESSION_AT_RESTART;
        break;
    }
    }
    g_ovl_look_posted[setting] = value;
    return rc;
}
/* Main thread: the runtime [video] rows, applied live for this session (the
 * title's config.toml [video] keeps the default; settings.toml has no player
 * key for them). */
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
    if (!ovl_look_catalog_available(setting)) return 0;
    switch (setting) {
    case PSX_MENU_SESSION_WINDOW_SCALE: return sdl_window && s_window_fullscreen.mode == 0;
    case PSX_MENU_SESSION_VOLUME: return 1;
    case PSX_MENU_SESSION_CONTROLLER_PORT: return controller_port_swap_available() ? 1 : 0;
    case PSX_MENU_SESSION_REINSERT_DISC: return !psx_netplay_active() && cdrom_has_disc();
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
    case PSX_MENU_SESSION_REINSERT_DISC:
        if (value != 1) return 0;
        g_ovl_sess_reinsert = 1;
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
/* Main thread: apply what the menu posted. The launcher reads the window
 * width and volume back when the session returns to it, so they are kept the
 * way a launcher change is; the port swap is host state, as with Ctrl+F6. */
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
    if (g_ovl_sess_reinsert.exchange(0)) {
        const int rc = disc_cycle_now(0);
        host_osd_push(rc == 0 ? "Current disc reinserted"
                              : "Disc changes are unavailable in this game mode.", 1800);
    }
    ovl_look_service();
}
/* The disc this session booted (the launcher's choice included), for the
 * menu's restart straight back into the game. */
std::string g_ovl_session_disc;
/* Restart into the game: the original arguments, then --no-launcher and the
 * mounted disc (a later --disc wins), so a quick restart neither shows the
 * launcher nor falls back to disc 1 of a multi-disc game. */
void ovl_relaunch_into_game(void) {
    /* The relaunched process inherits this environment. A start from a save
     * state or a replay (PSX_LOAD_SLOT, PSX_REPLAY_FILE, set by the launcher's
     * Start from or by the player) would repeat at every restart; Restart game
     * is a cold boot, so it drops them. A settings restart keeps them. */
    if (g_ovl_restart_cold.exchange(0)) {
        for (const char* name : {"PSX_LOAD_SLOT", "PSX_REPLAY_FILE"}) {
#if defined(_WIN32)
            _putenv_s(name, "");
#else
            unsetenv(name);
#endif
        }
    }
    std::string disc;
    const int mounted = mh_disc_mounted();
    if (mounted > 0 && mh_disc_path(mounted)) disc = mh_disc_path(mounted);
    if (disc.empty()) disc = g_ovl_session_disc;
    const char* extra[3] = {"--no-launcher", "--disc", disc.c_str()};
    psx_relaunch_self_with(g_main_argc, g_main_argv, extra, disc.empty() ? 1 : 3);
}

PsxMenuHost g_menu_host = {
    PSX_MENU_ABI_VERSION, mh_set_paused, mh_netplay_active, mh_video_get, mh_video_apply,
    mh_mod_set, mh_reload_bindings, mh_request_exit,
    mh_disc_count, mh_disc_mounted, mh_disc_path, mh_disc_insert,

    reinterpret_cast<void (*)(struct RecompLauncherCGameInfo*)>(mh_launcher_game_info),
    reinterpret_cast<void (*)(struct RecompLauncherCSettings*)>(mh_launcher_settings_get),
    reinterpret_cast<unsigned (*)(const struct RecompLauncherCSettings*)>(mh_launcher_settings_apply),

    nullptr,
    0,
    mh_state_slot_count, mh_state_available, mh_state_info, mh_state_thumb, mh_state_save, mh_state_load,
    mh_session_get, mh_session_set, mh_session_enabled,
    psx_menu_replay_menu,
};

int ovl_sink(const void* ev, void*) { return g_ovl && g_ovl->event ? g_ovl->event(g_ovl->ctx, ev) : 0; }
void ovl_draw(int w, int h, void*) { if (g_ovl && g_ovl->draw) g_ovl->draw(g_ovl->ctx, w, h); }
}  // namespace

/* Main thread, once per GL context (windowed OpenGL only). */
#if defined(__has_include)
#if __has_include("recomp_ui_psx_menu.h")
#include "recomp_ui_psx_menu.h"   /* the maintained UI's provider: the default */
#define PSX_MENU_HAS_DEFAULT_PROVIDER 1
#endif
#endif

static void recomp_overlay_setup(const char* argv0, const std::string& title,
                                 const std::string& disc, bool lock_mode, bool lock_device,
                                 const int* locked_modes) {
    const char* e = std::getenv("PSX_OVERLAY");
    const PsxMenuProvider* p = psx_menu_provider();
    g_menu_host.default_selection = 0;

    /* No title choice: the UI the title is built with (recomp-ui) provides the
     * menu, and decides from default_selection what to offer by default. */
    if (!p) {

        p = recomp_ui_psx_menu_provider();
        g_menu_host.default_selection = 1;
    }

    if (!p || g_ovl_on || !g_gl_active || g_headless || (e && *e == '0')) return;
    const std::filesystem::path dir = exe_dir_from_argv(argv0);
    g_ovl_name = title;
    g_ovl_disc_path = disc;
    g_ovl_lock_mode = lock_mode;
    g_ovl_lock_device = lock_device;
    for (int i = 0; i < PSX_MAX_PLAYERS; ++i) g_ovl_locked_modes[i] = locked_modes[i];
    g_ovl_argv0 = argv0 ? argv0 : "";
    g_ovl_keybinds = (dir / "keybinds.ini").string();
    g_ovl_config = (dir / "config.ini").string();
    g_ovl_assets = (dir / "assets").string();
    g_menu_host.assets_dir = g_ovl_assets.c_str();
    mh_refresh_snapshot();
    if (!p->attach || !p->attach(p->ctx, sdl_window, SDL_GL_GetCurrentContext(), &g_menu_host)) return;
    g_ovl = p;
    psx_host_set_input_sink(ovl_sink, nullptr);
    psx_host_overlay_set_draw_cb(ovl_draw, nullptr);
    g_ovl_on = true;
    psx_runtime_menu_set_fallback_enabled(0);
    std::fprintf(stdout, "psxrecomp: in-game menu ready (%s)\n", p->name ? p->name : "provider");
}

/* Before the GL context goes away (session teardown), with it current: the
 * draw hook is removed first (it waits for an in-flight draw), then the
 * provider frees its GL objects. setup attaches again on the next context. */
static void recomp_overlay_detach(void) {
    if (!g_ovl_on) return;
    psx_host_overlay_set_draw_cb(nullptr, nullptr);
    psx_host_set_input_sink(nullptr, nullptr);
    psx_host_set_ui_capture(0);
    if (g_ovl_pause_held) { psx_host_pause_pop(); g_ovl_pause_held = false; }
    g_ovl_pause_wanted = 0;
    if (g_ovl->detach) g_ovl->detach(g_ovl->ctx);
    /* Both the runtime's lobby pump and the provider can request the same
     * transition. The render callback may post its request after the main
     * thread has consumed the first one. With draws stopped and the provider
     * detached, discard requests owned by this session before attaching the
     * next one; otherwise its first service call immediately exits again. */
    g_ovl_exit = 0;
    g_ovl = nullptr;
    g_ovl_on = false;
    psx_runtime_menu_set_fallback_enabled(1);
}

static void host_pause_service(void) {
    if (!g_ovl_on) return;
    mh_refresh_snapshot();
    ovl_session_service();
    if (psx_menu_take_open_request() && !ovl_open() && g_ovl->set_open)
        g_ovl->set_open(g_ovl->ctx, 1);      /* sfex2p-port: a replay ended */
    if (const int disc = g_ovl_disc_req.exchange(0)) {
        const int rc = disc_cycle_now(disc);
        if (rc != PSX_DISC_TRAY_OK) {
            host_osd_push("Disc unavailable. Check files and choose again.", 5000);
            if (g_ovl->set_open) g_ovl->set_open(g_ovl->ctx, 1);
        }
        std::fprintf(stdout, "psxrecomp: in-game menu disc %d -> %d\n", disc, rc);
    }
    psx_host_set_ui_capture(ovl_open());
    const bool want = g_ovl_pause_wanted != 0 && ovl_open();
    if (want && !g_ovl_pause_held) g_ovl_pause_held = psx_host_pause_push("overlay") != 0;
    else if (!want && g_ovl_pause_held) { psx_host_pause_pop(); g_ovl_pause_held = false; }
    PsxHostVideoSettings video{};
    bool have_video = false;

    RecompLauncherCSettings post{};
    bool have_ls = false;

    std::vector<OvlModSet> mods;
    {
        std::lock_guard<std::mutex> lk(g_ovl_mu);
        if (g_ovl_video_pending) { video = g_ovl_video_post; have_video = true; g_ovl_video_pending = false; }

        if (g_ovl_ls_pending) { post = g_ovl_ls_post; have_ls = true; g_ovl_ls_pending = false; }

        mods.swap(g_ovl_mod_posts);
    }
    if (have_video) (void)psx_video_apply_live(&video);

    if (have_ls) {
        const auto settings_path = exe_dir_from_argv(g_ovl_argv0.c_str()) / "settings.toml";
        auto settings = PSXRecompV4::load_user_settings(settings_path);
        bool controls_changed = false;
        for (int i = 0; i < PSX_MAX_PLAYERS && i < RECOMP_LAUNCHER_MAX_PLAYERS; ++i) {
            PlayerInput& p = g_players[i];
            const int kind = std::max(0, std::min(2, post.player_src[i]));
            const int configured_kind = p.kind;
            const std::string guid = kind == 2 ? post.player_gamepad_guid[i] : "";
            const int instance = kind == 2 ? post.player_gamepad_instance[i] : -1;
            const int mode = PSXRecompV4::resolve_player_mode_after_launcher(
                post.pad_mode[i], g_ovl_lock_mode, g_ovl_locked_modes[i],
                g_mod_controller_mode_override[i]);
            const int deadzone = std::max(0, std::min(100, post.deadzone[i])) * 32767 / 100;
            const bool device_changed = !g_ovl_lock_device &&
                (configured_kind != kind || (kind == 2 &&
                 (guid != p.guid || instance != p.preferred_instance)));
            // Netplay owns guest pad types; a local device change must not alter them.
            const bool mode_changed = !psx_netplay_active() && p.mode != mode;
            const bool deadzone_changed = (p.deadzone * 100 + 16383) / 32767 != post.deadzone[i];
            if (!device_changed && !mode_changed && !deadzone_changed) continue;
            const std::string device = kind == 0 ? "none" : kind == 1 ? "keyboard" :
                                       guid.empty() ? "gamepad" : guid;
            if (device_changed) {
                close_player(p);
                set_player_device(p, device, p.mode);
                p.preferred_instance = instance;
            }
            if (mode_changed) p.mode = mode;
            if (deadzone_changed) p.deadzone = deadzone;
            if (i < PSXRecompV4::UserSettings::kMaxControllerPlayers) {
                if (device_changed) { settings.p_device[i] = device; settings.has_p_device[i] = true; }
                settings.p_mode[i] = p.mode; settings.has_p_mode[i] = true;
                settings.p_deadzone[i] = p.deadzone; settings.has_p_deadzone[i] = true;
            }
            controls_changed = true;
        }
        if (controls_changed) {
            refresh_player_devices();
            controller_deadzone = g_players[0].deadzone;
        }
        const bool volume_changed = post.volume != host_volume_get();
        if (volume_changed) { settings.volume = post.volume; settings.has_volume = true; }
        if ((controls_changed || volume_changed) && !settings.parse_error)
            (void)PSXRecompV4::save_user_settings(settings_path, settings);
        host_volume_set(post.volume);
        const PsxHostVideoSettings v = ovl_video_from(post);
        (void)psx_video_apply_live(&v);
#if defined(RECOMP_LAUNCHER_HAS_JOGCON_FORCE_FEEDBACK) && \
    defined(PSX_HAS_JOGCON_FFB_PLAYER_SETTING)
        /* Controls > Wheel force feedback (experimental): live, and saved to
         * settings.toml [controller] jogcon_force_feedback when it changed. */
        if ((post.jogcon_force_feedback != 0) != (psx_jogcon_ffb_player_enabled() != 0)) {
            psx_jogcon_ffb_set_player_enabled(post.jogcon_force_feedback);
            const auto settings_path =
                exe_dir_from_argv(g_ovl_argv0.c_str()) / "settings.toml";
            PSXRecompV4::UserSettings us = PSXRecompV4::load_user_settings(settings_path);
            us.jogcon_force_feedback = post.jogcon_force_feedback != 0;
            us.has_jogcon_force_feedback = true;
            (void)PSXRecompV4::save_user_settings(settings_path, us);
        }
#endif
    }

    if (!mods.empty()) {
        for (const OvlModSet& m : mods) {
            if (m.o.empty()) {
                (void)psx_mod_feature_enable(m.p.c_str(), m.f.c_str(), m.v == "true");
            } else if (player_settings_own(m.p.c_str())) {
                /* sfex2p-port: a launcher Settings page row (General / Display /
                 * PGXP): saved to settings.toml as the launcher saves it. */
                if (!player_settings_set(nullptr, m.p.c_str(), m.f.c_str(), m.o.c_str(), m.v.c_str()))
                    host_osd_push(player_settings_error(nullptr), 2500);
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
            std::fprintf(stdout, "psxrecomp: in-game menu -> relaunch into the game\n");
            std::fflush(stdout);
            psx_crash_trace_set_exit_origin("menu_relaunch");
            shutdown_runtime();
            std::fprintf(stderr, "psxrecomp: relaunching\n");
            ovl_relaunch_into_game();
            std::fprintf(stderr, "psxrecomp: relaunch failed (%s)\n", std::strerror(errno));
            std::exit(0); /* relaunch failed: leave rather than run torn down */
        }
        if (psx_netplay_active()) {
            netplay_soft_exit("menu_quit");
        } else {
            psx_crash_trace_set_exit_origin("menu_quit");
            shutdown_runtime();
            std::exit(0);
        }
    }
}

static int g_player_title_select_allowed=1;
#include "legacy_player_settings.h"
#include "player_startup_settings.inc"

/* Live display and audio rows of the in-game menu (psx_runtime_menu.h). The
 * launcher reads the same globals back when the session returns to it, so a
 * change made here is kept the way a launcher change is. */
static int runtime_menu_window_width(void) {
    int w = g_video_win_w;
    if (w <= 0 && sdl_window) SDL_GetWindowSize(sdl_window, &w, nullptr);
    return w;
}
static int runtime_menu_setting_get(void*, int setting, int* value_out) {
    switch (setting) {
    case PSX_MENU_SETTING_FULLSCREEN:
        *value_out = s_window_fullscreen.mode;
        return 1;
    case PSX_MENU_SETTING_WINDOW_SCALE:
        *value_out = std::max(1, std::min(4, (runtime_menu_window_width() + 160) / 320));
        return 1;
    case PSX_MENU_SETTING_VOLUME:
        *value_out = host_volume_get();
        return 1;
    }
    return 0;
}
static int runtime_menu_setting_set(void*, int setting, int value) {
    switch (setting) {
    case PSX_MENU_SETTING_FULLSCREEN:
        if (!sdl_window || value < 0 || value > 2) return 0;
        if (psx_window_fullscreen_set(sdl_window, &s_window_fullscreen, value) != 0) return 0;
        g_fullscreen = value;
        apply_present_cadence();
        return 1;
    case PSX_MENU_SETTING_WINDOW_SCALE: {
        if (!sdl_window || s_window_fullscreen.mode != 0 || value < 1 || value > 4) return 0;
        const int w = value * 320;
        SDL_SetWindowSize(sdl_window, w, w * g_video_aspect_den / std::max(1, g_video_aspect_num));
        g_video_win_w = w;
        return 1;
    }
    case PSX_MENU_SETTING_VOLUME:
        if (value < 0 || value > 100) return 0;
        host_volume_set(value);
        return 1;
    }
    return 0;
}
static int runtime_menu_setting_enabled(void*, int setting) {
    /* Fullscreen owns the window size; leave windowed mode to resize. */
    if (setting == PSX_MENU_SETTING_WINDOW_SCALE) return s_window_fullscreen.mode == 0;
    return 1;
}
static const PsxRuntimeMenuHost kRuntimeMenuHost = {
    nullptr, runtime_menu_setting_get, runtime_menu_setting_set, runtime_menu_setting_enabled,
};

int main(int argc, char** argv) {
    psx_disc_warning_set("");
    g_main_argc = argc;
    g_main_argv = argv;
    /* Reject retired selections before starting a regional child, launcher,
     * renderer or guest. Do not quietly ignore an old launch environment. */
    try {
        PSXRecompV4::precision::validate_legacy_environment();
    } catch (const std::logic_error& error) {
        /* This rejection precedes normal argument parsing. Honor unattended
         * launches before using the existing native warning dialog. */
        for (int i = 1; i < argc; ++i) {
            if (std::strcmp(argv[i], "--headless") == 0 ||
                std::strcmp(argv[i], "--headless-opengl") == 0)
                g_headless = 1;
            if (std::strcmp(argv[i], "--hidden-window") == 0)
                g_hidden_window = 1;
        }
        if (const char* e = std::getenv("PSX_HEADLESS"))
            if (*e && *e != '0') g_headless = 1;
        if (const char* e = std::getenv("PSX_HIDDEN_WINDOW"))
            if (*e && *e != '0') g_hidden_window = 1;
        launcher_warning("Deprecated PGXP method", error.what());
        return EXIT_FAILURE;
    }
    const int regional_result = PSXRecompV4::regional::startup(argc, argv);
    if (regional_result >= 0) return regional_result;
    /* Force line-buffered output so messages appear even if killed. */
    std::setvbuf(stdout, nullptr, _IOLBF, BUFSIZ);
    std::setvbuf(stderr, nullptr, _IOLBF, BUFSIZ);
    std::fprintf(stderr, "psxrecomp: main() entered\n");
    psx_stderr_async_init();   /* PSX_X_LOG_ASYNC (OFF by default) */
#ifdef _WIN32
    /* The embedded manifest's UTF-8 code page needs Windows 10 1903+. Say so
     * when it is not in effect: narrow file calls then disagree with the
     * UTF-8 paths SDL, the launcher and std::filesystem use, so a non-ASCII
     * path may fail to open. First thing to know about a path bug. */
    if (!psx_win_utf8::utf8_code_page_active()) {
        std::fprintf(stderr,
            "psxrecomp: UTF-8 code page not active (ANSI code page %u, "
            "Windows 10 1903+ needed); non-ASCII file paths may fail\n",
            (unsigned)GetACP());
    }
#endif
    std::fprintf(stderr, "psxrecomp: execution=%s identity=%s\n",
                 PSX_EXECUTION_NAME, PSX_EXECUTION_ID);
    std::fflush(stderr);

    psx_host_pause_set_refuse_probe(host_pause_refuse_netplay);

    /* --audit-mod-plugins <manifest-root>...: build-time check, no emulation.
     * Every trusted implementation this executable registered must be named
     * by some authored manifest [[plugin]] id, or the plan can never activate
     * it. Exit 0 when all are declared, 1 otherwise (ctest per title). */
    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--audit-mod-plugins") != 0) continue;
        std::vector<std::filesystem::path> roots;
        for (int j = i + 1; j < argc && std::strncmp(argv[j], "--", 2) != 0; j++)
            roots.emplace_back(argv[j]);
        const PSXRecompV4::ModPluginAudit audit =
            PSXRecompV4::mod_audit_registered_plugins(roots);
        const std::vector<std::string> registered =
            PSXRecompV4::mod_registered_plugin_ids();
        std::fprintf(stdout, "mod plugin audit: %zu manifest(s), %zu declared id(s), "
                     "%zu registered id(s)\n", audit.manifests,
                     audit.declared.size(), registered.size());
        for (const std::string& e : audit.errors)
            std::fprintf(stdout, "  manifest error: %s\n", e.c_str());
        for (const std::string& id : audit.undeclared)
            std::fprintf(stdout, "  UNDECLARED (can never run): %s\n", id.c_str());
        const bool ok = roots.size() > 0 && audit.errors.empty() &&
                        audit.undeclared.empty();
        std::fprintf(stdout, "mod plugin audit: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 1;
    }

    /* Install crash handlers early so they catch issues during init too.
     * Writes psx_last_run_report.json on signal/SEH/atexit/fail-fast. */
    psx_crash_trace_install_handlers();
    bios_phase_report_install();
    g_fntrace_game_load_hook = dirty_ram_pc_table_game_load;

    const char* bios_path = PSX_DEFAULT_BIOS_PATH;
    const char* game_config_path = nullptr;
    std::vector<std::pair<std::string,std::string>> board_cli_inputs;
    std::string board_manifest_path;
    std::string board_bios_original;
    std::string board_bios_runtime;
    bool        bios_only = false;  /* Explicit firmware diagnostic; no title config. */
    const char* disc_override_path = nullptr;
    bool        bios_from_cli = false;  /* CLI --bios/positional wins over settings.toml */
    /* Did the PLAYER choose this BIOS (CLI or settings), as opposed to it
     * being the compile-time default? Only a real choice overrides the
     * bundled OpenBIOS — see docs/BIOS_SELECTION.md. */
    bool        bios_explicit = false;
    /* Launcher overrides (mirrors snesrecomp): --launcher forces the GUI back on
     * even when [launcher] skip_launcher = true is set; --no-launcher (and the
     * PSX_NO_LAUNCHER env) forces it off. --launcher wins if both are given. */
    bool        force_launcher    = false;
    bool        force_no_launcher = false;
    /* --game-mode / --no-game-mode (game_mode.h): -1 = detect. */
    int         cli_game_mode     = -1;
    bool        cli_launcher_disc_check = false;
    /* CLI overrides for running several instances side by side (soak fleet).
     * These win over any game-config value and, crucially, work for the BIOS
     * (which has no [game]-block config schema, so debug_port/renderer can't be
     * supplied via --game). -1 = "not set on the CLI". */
    int         cli_debug_port = -1;
    int         cli_renderer   = -1;   /* 0=software 1=opengl 2=vulkan */
    const char* cli_window_title = nullptr;  /* label windows in a fleet */
    const char* cli_netplay_query = nullptr; /* --netplay-query <request> */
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
    PsxNetplayConfig net_cfg;
    psx_netplay_config_defaults(&net_cfg);
    psx_netplay_apply_env(&net_cfg);  /* CLI flags below win over env */
    /* Parse args.
     *   --bios <path>       override the compile-time BIOS path
     *   --game <toml>       load a game config (single source of truth for
     *                       disc / memcard / window title / debug port)
     *   --disc <path>       override the game config disc path
     *   --debug-port <n>    override the TCP debug-server port (multi-instance)
     *   --memcard-dir <path> override card/save/options state (multi-instance)
     *   --renderer <name>   override the renderer: software|opengl|vulkan
     *   --launcher          force the GUI launcher (overrides skip_launcher)
     *   --no-launcher       skip the GUI launcher (boot straight in)
     *   --headless          skip SDL window/audio; use TCP screenshots/state
     *   --hidden-window     full presenter in a never-shown window (TCP-driven
     *                       tests of interpolation / render passes)
     *   --headless-opengl   hidden GL context, no audio/controllers; require actual GL
     *   --netplay           enable delay-sync LAN (also PSX_NETPLAY=1)
     *   --net-slot N        local player slot (0|1)
     *   --net-input-player N  host device to sample (0=P1, 1=P2; default auto)
     *   --net-bind H:P      local UDP bind (default 0.0.0.0:7777)
     *   --net-peer H:P      peer host:port
     *   --net-delay N       input delay in sim ticks (default 2)
     *   --net-session-id N  must match peer (default 1)
     *   <positional>        deprecated alias for --bios
     * No --game-root flag: that remains config-driven. */
    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--replay") == 0 && i + 1 < argc) {
            g_replay_cli_path = argv[++i];
        } else if (std::strcmp(argv[i], "--replay-verdict") == 0 && i + 1 < argc) {
            g_replay_cli_verdict = argv[++i];
        } else if (std::strcmp(argv[i], "--replay-fast") == 0) {
            g_replay_cli_fast = true;
        } else if (PSX_BOARD_EXTERNAL && std::strcmp(argv[i], "--board-input") == 0 && i+1<argc) {
            std::string value=argv[++i];const auto equals=value.find('=');
            if (equals==std::string::npos || !equals || equals+1==value.size()) {
                std::fprintf(stderr,"--board-input requires id=original-path\n");return 2;
            }
            board_cli_inputs.emplace_back(value.substr(0,equals),value.substr(equals+1));
        } else if (PSX_BOARD_EXTERNAL && std::strcmp(argv[i], "--bios-only") == 0) {
            bios_only = true;
            force_no_launcher = true;
        } else if (std::strcmp(argv[i], "--bios") == 0 && i + 1 < argc) {
            bios_path = consume_path_arg(i);
            bios_from_cli = true;
            bios_explicit = true;
        } else if (std::strcmp(argv[i], "--game") == 0 && i + 1 < argc) {
            game_config_path = consume_path_arg(i);
        } else if (std::strcmp(argv[i], "--disc") == 0 && i + 1 < argc) {
            disc_override_path = consume_path_arg(i);
        } else if (std::strcmp(argv[i], "--debug-port") == 0 && i + 1 < argc) {

            std::fprintf(stderr, "TCP debugging is unavailable in this player build. Use a development build.\n");
            return 2;

        } else if (std::strcmp(argv[i], "--memcard-dir") == 0 && i + 1 < argc) {
            cli_memcard_dir = consume_path_arg(i);
        } else if (std::strcmp(argv[i], "--renderer") == 0 && i + 1 < argc) {
            const char* r = argv[++i];
            if      (std::strcmp(r, "software") == 0) cli_renderer = 0;
            else if (std::strcmp(r, "opengl")   == 0) cli_renderer = 1;
            else if (std::strcmp(r, "vulkan")   == 0) cli_renderer = 2;
        } else if (std::strcmp(argv[i], "--window-title") == 0 && i + 1 < argc) {
            cli_window_title = argv[++i];
        } else if (std::strcmp(argv[i], "--netplay-query") == 0 && i + 1 < argc) {
            /* Answered where the launcher would open: everything it would be
             * seeded with is resolved by then. */
            cli_netplay_query = argv[++i];
            force_launcher = true;
        } else if (std::strcmp(argv[i], "--launcher-disc-check") == 0) {
            cli_launcher_disc_check = true;
        } else if (std::strcmp(argv[i], "--launcher") == 0) {
            force_launcher = true;
            /* Launchers that boot into the game (pages in the in-game menu)
             * show their pre-game window again when asked for explicitly. */
#if defined(_WIN32)
            _putenv_s("RECOMP_LAUNCHER_PREGAME", "1");
#else
            setenv("RECOMP_LAUNCHER_PREGAME", "1", 1);
#endif
        } else if (std::strcmp(argv[i], "--no-launcher") == 0) {
            force_no_launcher = true;
        } else if (std::strcmp(argv[i], "--game-mode") == 0) {
            cli_game_mode = 1;
        } else if (std::strcmp(argv[i], "--no-game-mode") == 0) {
            cli_game_mode = 0;
        } else if (std::strcmp(argv[i], "--headless-opengl") == 0) {
            g_headless = 1;
            g_headless_opengl = 1;
            force_no_launcher = true;
        } else if (std::strcmp(argv[i], "--headless") == 0) {
            g_headless = 1;
            force_no_launcher = true;
        } else if (std::strcmp(argv[i], "--hidden-window") == 0) {
            g_hidden_window = 1;
            force_no_launcher = true;
        } else if (psx_capture_parse_arg(argc, argv, &i)) {
            /* --capture-out/-size/-from/-to/-every/-format/-wav,
             * --input-script, --load-state, --exit-at-frame: unattended
             * presented-frame capture (psx_capture.h). */
        } else if (std::strcmp(argv[i], "--netplay") == 0) {
            net_cfg.enabled = 1;
        } else if (std::strcmp(argv[i], "--net-slot") == 0 && i + 1 < argc) {
            net_cfg.enabled = 1;
            net_cfg.local_slot = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--net-input-player") == 0 && i + 1 < argc) {
            net_cfg.enabled = 1;
            net_cfg.input_player = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--net-bind") == 0 && i + 1 < argc) {
            net_cfg.enabled = 1;
            std::snprintf(net_cfg.bind_hostport, sizeof(net_cfg.bind_hostport), "%s", argv[++i]);
        } else if (std::strcmp(argv[i], "--net-peer") == 0 && i + 1 < argc) {
            net_cfg.enabled = 1;
            std::snprintf(net_cfg.peer_hostport, sizeof(net_cfg.peer_hostport), "%s", argv[++i]);
        } else if (std::strcmp(argv[i], "--net-delay") == 0 && i + 1 < argc) {
            net_cfg.enabled = 1;
            net_cfg.input_delay = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--net-session-id") == 0 && i + 1 < argc) {
            net_cfg.enabled = 1;
            net_cfg.session_id = (uint32_t)std::strtoul(argv[++i], nullptr, 10);
        } else if (argv[i][0] != '-') {
            /* The positional BIOS alias predates the named CLI. Consume it at
             * most once. In particular, never let a stray split argument
             * replace an explicit --bios path (for example when a Windows
             * launcher fails to quote a multi-word --window-title value). */
            if (!bios_from_cli) {
                bios_path = argv[i];
                bios_from_cli = true;
                bios_explicit = true;
            } else {
                std::fprintf(stderr,
                    "psxrecomp: ignoring unexpected positional argument after BIOS selection: %s\n",
                    argv[i]);
            }
        }
    }
    if (const char *e = std::getenv("PSX_HEADLESS")) {
        if (e[0] && e[0] != '0') {
            g_headless = 1;
            force_no_launcher = true;
        }
    }
    /* Unattended capture: hidden presenter, no launcher (psx_capture.h). */
    if (psx_capture_requested()) {
        g_hidden_window = 1;
        force_no_launcher = true;
        if (cli_renderer < 0) cli_renderer = 1;
        if (cli_renderer == 2) {
            std::fprintf(stderr, "psxrecomp: unattended Vulkan capture is unavailable; select software or OpenGL\n");
            return 2;
        }
    }
    /* The settings file is not read yet; its skip_launcher is added below. */
    s_start_interactive =
        start_is_interactive(force_launcher, force_no_launcher, false);

    /* Test hook: a hidden game window that still runs the launcher (and its
     * in-game menu), unlike --hidden-window. */
    if (const char *e = std::getenv("PSX_HIDDEN_WINDOW")) {
        if (*e && *e != '0') g_hidden_window = 1;
    }

    std::string default_game_config_storage;
    if (bios_only && (game_config_path || disc_override_path)) {
        std::fprintf(stderr, "--bios-only cannot be combined with --game or --disc\n");
        return 2;
    }
    if (!bios_only) {
        if (!disc_override_path && !PSXRecompV4::regional::selected_disc.empty())
            disc_override_path = PSXRecompV4::regional::selected_disc.c_str();
        if (!game_config_path) {
            /* A catalog backend must own its config. Never inherit another
             * regional profile from cwd or a parent if its config is missing. */
            if (!PSXRecompV4::regional::profiles.empty()) {
                const auto own = PSXRecompV4::regional::self.parent_path() / "game.toml";
                if (!std::filesystem::is_regular_file(own)) {
                    std::fprintf(stderr, "Missing regional backend game.toml\n");
                    return 1;
                }
                default_game_config_storage = own.string();
                game_config_path = default_game_config_storage.c_str();
            }
        }
        if (!game_config_path) {
            /* This exe's own config wins over the build's default name. */
            std::filesystem::path default_game_config = exe_specific_game_config(argv[0]);
            if (default_game_config.empty())
                default_game_config =
                    resolve_existing_runtime_path(PSX_DEFAULT_GAME_CONFIG_PATH, argv[0]);
            if (!default_game_config.empty()) {
                default_game_config_storage = default_game_config.string();
                game_config_path = default_game_config_storage.c_str();
            }
        } else if (!PSXRecompV4::host_path_is_absolute(std::filesystem::path(game_config_path))) {
            // An explicit --game with a relative path must ALSO anchor on the exe
            // dir, never cwd — otherwise the disc / memcard_dir / game_options.toml
            // that resolve against this file's parent silently point at cwd. Resolve
            // it the same way the default path is resolved.
            std::filesystem::path resolved =
                resolve_existing_runtime_path(game_config_path, argv[0]);
            if (!resolved.empty()) {
                default_game_config_storage = resolved.string();
                game_config_path = default_game_config_storage.c_str();
            }
        }
    }
    /* Record the resolved config path for the TCP fmv_state report (observability:
     * proves which game.toml actually loaded — CLI --game vs the baked default). */
    g_active_config_path = game_config_path;

    std::filesystem::path memcard_dir;
    std::filesystem::path memcard1_path;   /* explicit slot-1 .mcd (empty => dir/card1.mcd) */
    std::filesystem::path memcard2_path;   /* explicit slot-2 .mcd (empty => dir/card2.mcd) */
    bool memcard1_enabled = true;
    bool memcard2_enabled = true;
    bool multitap_enabled = true; /* [controller] multitap; 3+ seats offline */
    bool multitap_analog = true;  /* DualShock-on-tap hack; game.toml/settings */
    /* [controller] device routing (defaults: P1 keyboard/digital, P2 none). */
    /* Dev builds default Player 1 to the first connected controller ("auto").
     * PSX_DEV_INPUT=1 additionally merges every other controller and the
     * keyboard for diagnostic convenience; normal routing stays exclusive.
     * Release keeps "keyboard" as its pre-launch default (the launcher assigns
     * the selected physical device). */
    std::string player_device[PSX_MAX_PLAYERS];
    uint32_t player_instance[PSX_MAX_PLAYERS] = {}; /* never persisted */
    int  player_mode[PSX_MAX_PLAYERS];
    int  player_deadzone[PSX_MAX_PLAYERS];
    int  ctrl_locked_mode[PSX_MAX_PLAYERS];
    for (int i = 0; i < PSX_MAX_PLAYERS; ++i) {

        player_device[i] = (i == 0) ? "keyboard" : "none";

        player_mode[i] = PSXRecompV4::PAD_MODE_ANALOG;
        player_deadzone[i] = kDefaultDeadzoneRaw;
        ctrl_locked_mode[i] = PSXRecompV4::PAD_MODE_ANALOG;
    }
    bool ctrl_lock_mode    = false; /* game.toml [controller] lock_mode; true hides the whole pad-mode selector */
    bool ctrl_lock_device  = false; /* game.toml [controller] lock_device; true hides the Player controller cards entirely */
    /* Widescreen/View mode and Skip FMVs are mod-owned on PSX. Their legacy
     * game.toml offer flags remain parseable for old projects but deliberately
     * cannot expose generic launcher controls or activate the features. Trusted
     * activation plugins apply them after launcher/settings resolution. */
    constexpr bool ws_offered = false;
    constexpr bool ws_ultrawide_offered = false;

    constexpr bool skip_fmv_offered = false;
    /* Load acceleration is likewise mod-owned (Fast Loading / CD Speed). The
     * former game.toml `offer_turbo_loads` opt-out is deprecated and ignored:
     * offering the generic switch is no longer possible for any title, so a
     * config that forgot to migrate can no longer force turbo on. */
    constexpr bool turbo_loads_offered = false;
    bool vulkan_offered = false; /* game.toml [video] offer_vulkan; developer opt-in for launcher visibility */
    /* Legacy single deadzone (<0 => keep per-slot / input.ini defaults). */
    int  resolved_deadzone = -1;
    int  resolved_audio_buffer_ms = 180;
    /* Localization: the effective language (game.toml default -> settings.toml ->
     * launcher choice), applied to the translation layer AFTER the launcher runs.
     * lang_menu_options drives the launcher's "Localization" dropdown (empty =>
     * no dropdown; only games that declare [localization].languages get one). */
    std::string resolved_language = "en";
    std::vector<PSXRecompV4::RuntimeConfig::LanguageOption> lang_menu_options;
    std::filesystem::path resolved_disc;
    /* game.toml [game] discs, in disc order -- the images this build was made
     * from. Single-disc titles leave one entry (or none). This is the roster
     * the launcher's Disc Selection dropdown offers and the list [disc]
     * selected indexes into; it is NOT a scan of the player's folder, so a
     * player who moved an image still browses for it. */
    std::vector<std::filesystem::path> game_discs;
    /* 1-based selected disc, from settings.toml [disc] selected. Kept at main
     * scope because it round-trips through both launcher entry points. */
    int selected_disc_index = 1;
    std::string window_title = PSX_WINDOW_TITLE;
    uint16_t   debug_port    = (uint16_t)DEFAULT_DEBUG_PORT;
    std::string game_name;
    std::string game_id;
    std::string game_region;          /* game.toml [game] region; empty => derive from game_id serial */
    int         game_players = 1;     /* game.toml [game] players; launcher hides the P2 row when 1 */
    bool        game_has_disc_crc = false;
    uint32_t    game_disc_crc     = 0;
    std::string disc_speed;   /* "1x" | "2x" | "4x" | "instant" */
    int        instant_rate  = 0;   /* 0 = cdrom.c built-in default */
    std::vector<PSXRecompV4::RuntimeConfig::WarmCdRoute> warm_cd_routes;
    uint32_t   game_entry_pc = 0;

    bool       fast_boot     = false;  /* DEPRECATED alias: HLE boot-skip only */
    bool       bios_hle      = false;  /* HLE kernel-service tier (bios_hle.c) */
    bool       bios_hle_keep_intro = false;
    /* The three above as the game's game.toml states them, before
     * settings.toml and the launcher change them: a netplay session boots
     * with these (netplay_boot_mode_settle). */
    bool       game_fast_boot = false;
    bool       game_bios_hle  = false;
    bool       game_bios_hle_keep_intro = false;
    /* Text-image guard source, captured at config load; armed after the disc
     * path is resolved (arm_text_image_guard). */
    std::string text_guard_exe_path;
    uint32_t    text_guard_load_addr = 0;
    /* Did the player's settings.toml set fast_boot / bios_hle? The launcher
     * has no control for either, so it writes them back only then. */
    bool       settings_chose_fast_boot = false;
    bool       settings_chose_bios_hle  = false;

    /* Overlay cache init is deferred until after the launcher window so ABI
     * preflight / resident DLL loads do not delay first paint. */
    bool deferred_overlay_cache = false;
    std::filesystem::path deferred_overlay_project_root;
    std::vector<uint32_t> deferred_overlay_native_block;
    uint32_t deferred_overlay_config_hash = 0;
    std::string deferred_overlay_backend;
    bool deferred_has_overlay_ac = false;
    std::string deferred_overlay_ac;
    bool deferred_has_overlay_ac_tcc = false;
    std::string deferred_overlay_ac_tcc;
    bool deferred_overlay_capture_history = false;
    std::string deferred_overlay_capture_persist_dir;

    if (game_config_path) {
        try {
            auto gc = PSXRecompV4::load_game_config(game_config_path);
            if (!gc.board_id.empty()) {
                if (!PSX_BOARD_EXTERNAL || gc.board_id!=PSX_BOARD_ID)
                    throw std::runtime_error("The game config requires a different compiled board");
                board_manifest_path=gc.board_manifest.string();
            } else if (PSX_BOARD_EXTERNAL) {
                throw std::runtime_error("This ROM-board build requires an explicit [board] manifest");
            }
            game_name = gc.name;
            game_id   = gc.id;
            game_region = gc.region;
            game_players = gc.players;
            if (gc.runtime.has_multitap_default)
                multitap_enabled = gc.runtime.multitap_default;
            apply_offline_pad_count(game_players, multitap_enabled);
            game_has_disc_crc = gc.has_disc_crc;
            game_disc_crc     = gc.disc_crc;
            PSXRecompV4::required_disc_sha256() = gc.required_disc_sha256;
            PSXRecompV4::required_disc_fps() = gc.required_disc_fps;
            resolved_audio_buffer_ms = gc.runtime.audio_buffer_ms;
            g_netplay_disc_expect.require_cue = gc.netplay_require_cue;
            g_netplay_disc_expect.required_tracks = gc.netplay_required_tracks;
            g_netplay_disc_expect.has_required_leadout =
                gc.has_netplay_required_leadout;
            g_netplay_disc_expect.required_leadout_lba =
                gc.netplay_required_leadout_lba;
            g_netplay_disc_expect.required_disc_fp = gc.netplay_required_disc_fp;
            g_netplay_local_viewport =
                (gc.netplay_local_viewport == "vertical_split") ? 1 : 0;
            g_netplay_local_viewport_aspect =
                (gc.netplay_local_viewport_aspect == "16:9") ? 1 :
                (gc.netplay_local_viewport_aspect == "21:9") ? 2 :
                (gc.netplay_local_viewport_aspect == "fixed") ? 4 :
                (gc.netplay_local_viewport_aspect == "adaptive") ? 3 : 0;
            gpu_ws_set_local_viewport_width_sites(gc.netplay_local_viewport_width_sites.data(), (int)gc.netplay_local_viewport_width_sites.size());
            g_netplay_local_viewport_projection =
                (gc.netplay_local_viewport_renderer == "projection") ? 1 : 0;
            gpu_ws_set_local_viewport_native_wide(
                g_netplay_local_viewport == 1 && !g_netplay_local_viewport_projection);
            gpu_ws_set_local_viewport_state_gate(
                gc.netplay_local_viewport_state_addr,
                gc.netplay_local_viewport_state_values.data(),
                (int)gc.netplay_local_viewport_state_values.size());
            const PSXModNetplayProfile* settings_profile = psx_mod_netplay_profile();
            g_netplay_content_negotiation = gc.netplay_content_negotiation ||
                (settings_profile && settings_profile->settings_package_id) ? 1 : 0;
            PSXRecompV4::mod_runtime_set_netplay_content_negotiation(
                g_netplay_content_negotiation != 0);
            /* The metadata vectors always describe the whole set. game_discs
             * is what this build may mount: every disc, or, for a program of
             * a multi-program set, its own discs ([game] program_discs). */
            g_disc_metadata_roster = gc.discs;
            g_disc_serials = gc.disc_serials;
            g_disc_netplay_fps = gc.netplay_required_disc_fps;
            g_program_discs = gc.program_discs;
            game_discs = PSXRecompV4::disc_roster_program_subset(
                gc.discs, g_program_discs);
            if (!g_program_discs.empty())
                std::fprintf(stdout,
                    "psxrecomp: program of a %zu-disc set; this build boots %zu "
                    "of them (first: set disc %d)\n",
                    gc.discs.size(), game_discs.size(), g_program_discs.front());
            if (!game_discs.empty()) resolved_disc = game_discs.front();
            if (gc.runtime.has_memcard_dir)  memcard_dir   = gc.runtime.memcard_dir;
            g_fast_loading_optout = gc.runtime.fast_loading_optout;
            /* settings.toml may name the cards of this install with one climb
             * ("../saves") when the exe folder is one level below this root:
             * the layout of a setup install. */
            PSXRecompV4::set_user_settings_install_root(gc.project_root);
            if (gc.runtime.has_window_title) window_title  = gc.runtime.window_title;
            if (gc.runtime.has_debug_port)   debug_port    = gc.runtime.debug_port;
            /* On-the-fly string translation / localization (framework feature —
             * text_xlate.cpp): load translations/ *.toml under the project root
             * and select the language. Capture inventory is always-on; APPLY is
             * gated by language + table presence. See docs/STRING_TRANSLATION.md. */
            text_xlate_init(gc.project_root.string().c_str(),
                            gc.runtime.language.c_str());
            resolved_language = gc.runtime.language;   /* launcher/settings may override */
            lang_menu_options = gc.runtime.languages;  /* launcher localization dropdown */
            if (gc.runtime.has_disc_speed)   disc_speed    = gc.runtime.disc_speed;
            if (gc.runtime.has_instant_max_per_frame)
                instant_rate = gc.runtime.instant_max_per_frame;
            warm_cd_routes = gc.runtime.warm_cd_routes;
            /* turbo_loads / offer_turbo_loads are deprecated and ignored. Load
             * acceleration is owned by the Mods catalog (Fast Loading / CD
             * Speed), which ships with every title and defaults off, so the
             * legacy config key no longer enables anything. Say so loudly:
             * MMX6 shipped `turbo_loads = true` in v1.0.4/v1.0.5 and players
             * had no UI to turn it back off. */
            if (gc.runtime.has_turbo_loads || gc.runtime.has_offer_turbo_loads) {
                std::fprintf(stdout,
                    "psxrecomp: game.toml [runtime] %s%s%s is DEPRECATED and "
                    "ignored; load acceleration is off unless the player "
                    "enables the \"Fast Loading (host pacing)\" mod. Remove "
                    "the key from game.toml.\n",
                    gc.runtime.has_turbo_loads ? "turbo_loads" : "",
                    (gc.runtime.has_turbo_loads &&
                     gc.runtime.has_offer_turbo_loads) ? " / " : "",
                    gc.runtime.has_offer_turbo_loads ? "offer_turbo_loads" : "");
            }
            if (gc.runtime.turbo_audio_sink) {
                g_turbo_audio_sink_config_enabled = 1;
                g_turbo_audio_sink_enabled = 1;
                std::fprintf(stdout,
                    "psxrecomp: turbo_audio_sink enabled (opt-in)\n");
            }
            {
                extern int g_idle_skip_enabled;
                const char *idle_env = std::getenv("PSX_IDLE_SKIP");
                g_idle_skip_enabled = idle_env
                    ? (idle_env[0] == '1' ? 1 : 0)
                    : (gc.runtime.idle_skip ? 1 : 0);
                {
                    psx_idle_skip_set_host_writer(psx_host_write_word);
                    psx_idle_skip_set_store_tracker(&g_psx_track_last_store,
                                                    &g_guest_last_store_addr,
                                                    &g_guest_last_store_val);
                }
                const char *ext_env = std::getenv("PSX_IDLE_SKIP_EXT");
                g_idle_skip_ext = ext_env ? (ext_env[0] == '1' ? 1 : 0)
                                          : (gc.runtime.idle_skip_store_counters ? 1 : 0);
                psx_idle_skip_set_store_counter_sites(
                    gc.runtime.idle_skip_store_counter_sites.data(),
                    (int)gc.runtime.idle_skip_store_counter_sites.size());
                const int build_wait_sites = psx_build_idle_wait_configure();
                std::fprintf(stdout, "psxrecomp: idle_skip %s%s\n",
                             g_idle_skip_enabled ? "enabled" : "disabled",
                             build_wait_sites >= 0 ? " (build-selected wait family)" :
                             (idle_env ? " (environment override)" : ""));
                if (g_idle_skip_enabled && g_idle_skip_ext)
                    std::fprintf(stdout, "psxrecomp: idle_skip store-counter loops on%s, "
                                 "%zu audited site(s)%s\n",
                                 ext_env ? " (environment override)" : "",
                                 build_wait_sites >= 0 ? (size_t)build_wait_sites :
                                     gc.runtime.idle_skip_store_counter_sites.size(),
                                 build_wait_sites == 0 || (build_wait_sites < 0 &&
                                     gc.runtime.idle_skip_store_counter_sites.empty())
                                     ? " -- none listed, so nothing is skipped" : "");
                psx_precise_slice_init_from_env();
            }
            for (uint32_t site : gc.vsync_event_horizon_sites)
                psx_vsync_query_hle_add_event_horizon_site(site);
            for (uint32_t site : gc.vsync_event_horizon_extra_sites)
                psx_vsync_query_hle_add_extra_event_horizon_site(site);
            g_video_scale      = gc.runtime.video_supersampling;
            g_video_depth24_trailing_margin =
                gc.runtime.video_depth24_trailing_margin;
            g_video_internal_res = gc.runtime.video_internal_resolution;
            g_video_ref_lines    = gc.runtime.video_resolution_reference_lines;
            g_video_match_max_lines = gc.runtime.video_match_display_max_lines;
            g_video_ss_disable_at_lines = gc.runtime.video_supersample_disable_at_lines;
            /* The title's dynamic resolution: its own switch, or Auto. */
            g_video_dynres       = (gc.runtime.video_dynamic_resolution ||
                                    psx_ir_is_auto(gc.runtime.video_internal_resolution)) ? 1 : 0;
            /* The baseline the player's Internal resolution resolves over. */
            g_title_resolution.internal_resolution = g_video_internal_res;
            g_title_resolution.dynamic_resolution = g_video_dynres;
            g_title_scale = g_video_scale;
            g_video_dynres_min   = gc.runtime.video_dynamic_resolution_min;
            g_title_resolution.dynamic_resolution_min = g_video_dynres_min;
            if (gc.runtime.video_window_width > 0) {
                g_video_win_w = gc.runtime.video_window_width;
            }
            g_video_aa         = gc.runtime.video_antialiasing;
            g_video_post_aa    = gc.runtime.video_antialiasing_mode;
            g_video_bloom      = gc.runtime.video_bloom;
            {   /* UTF-8 bytes on every host (C++17: string, C++20: u8string) */
                const auto u8 = gc.runtime.video_post_shader.u8string();
                g_video_post_shader.assign(u8.begin(), u8.end());
            }
            g_video_ss_milli   = gc.runtime.video_supersample_milli;
            g_title_ss_milli   = g_video_ss_milli;
            g_title_resolution.supersample_milli = g_video_ss_milli;
            g_video_texfilter  = gc.runtime.video_texture_filter;
            g_video_fmv_filter = gc.runtime.video_fmv_filter;
            g_video_geometry_correction   =
                gc.runtime.video_geometry_correction ? 1 : 0;
            g_video_perspective_texturing =
                gc.runtime.video_perspective_texturing ? 1 : 0;
            g_video_pgxp_cpu_mode = gc.runtime.video_pgxp_cpu_mode ? 1 : 0;
            g_video_pgxp_tolerance = (float)gc.runtime.video_pgxp_tolerance;
            g_video_pgxp_tolerance_set = gc.runtime.video_pgxp_tolerance_set;
            g_video_pgxp_position_fallback_set =
                gc.runtime.video_pgxp_position_fallback_set;
            g_video_pgxp_position_fallback =
                gc.runtime.video_pgxp_position_fallback ? 1 : 0;
            g_video_pgxp_preserve_projection =
                gc.runtime.video_pgxp_preserve_projection ? 1 : 0;
            g_video_pgxp_mod_only = gc.runtime.video_pgxp_mod_only ? 1 : 0;
            g_video_pgxp_depth_buffer = gc.runtime.video_pgxp_depth_buffer ? 1 : 0;
            g_video_fmv_chroma = gc.runtime.video_fmv_chroma_smoothing ? 1 : 0;
            g_video_texture_lod = gc.runtime.video_texture_lod;
            g_video_aniso = gc.runtime.video_anisotropic_filtering;
            g_video_accurate_blending = gc.runtime.video_accurate_blending ? 1 : 0;
            g_video_dithering = gc.runtime.video_dithering;
            g_video_pgxp_color_correction = gc.runtime.video_pgxp_color_correction ? 1 : 0;
            g_video_pgxp_seam = gc.runtime.video_pgxp_seam;
            g_video_pgxp_depth_threshold = (float)gc.runtime.video_pgxp_depth_threshold;
            g_video_renderer   = gc.runtime.video_renderer;
            g_video_screen     = gc.runtime.video_screen_kind;
            g_video_scanlines  = gc.runtime.video_scanlines;
            g_video_scanline_strength =
                (float)gc.runtime.video_scanline_strength;
            g_video_aspect_num = gc.runtime.video_aspect_num;
            g_video_aspect_den = gc.runtime.video_aspect_den;
            g_fov_scale = psx_projection_scale_load_config(game_config_path);
            g_low_latency_input = gc.runtime.video_low_latency_input ? 1 : 0;
            PSXRecompV4::set_hidden_player_settings(gc.runtime.hidden_settings);   /* sfex2p-port */
            g_player_texture_window_batching=gc.runtime.video_texture_window_batching ? 1 : 0;
            gl_renderer_set_texture_window_batching(g_player_texture_window_batching);
            gl_renderer_set_texture_window_batching(
                gc.runtime.video_texture_window_batching ? 1 : 0);
            g_render_thread = gc.runtime.video_render_thread ? 1 : 0;
            g_offer_render_pipeline = gc.runtime.video_offer_render_pipeline;
            g_offer_frame_interpolation=gc.runtime.video_offer_frame_interpolation;
            g_launcher_quick_controls = gc.runtime.launcher_quick_controls;
            g_frame_generation = 0; /* retired legacy presentation */
            g_frame_generation_method = gc.runtime.video_frame_generation_method;
            /* [timing] guest_cycle_scale is a title constant from game.toml
             * (no player setting). PSX_GUEST_CYCLE_SCALE overrides it for
             * testing only. */
            psx_guest_cycle_scale_set_gated(gc.runtime.guest_cycle_scale_gated ? 1 : 0);
            {
                extern int g_psx_gcs_batch;
                const char *gb = getenv("PSX_GCS_BATCH");
                g_psx_gcs_batch = gb ? (gb[0] == '1') : (gc.runtime.guest_cycle_scale_batch ? 1 : 0);
            }
            psx_guest_cycle_scale_ram_gate_clear();
            psx_guest_cycle_scale_set_ram_reader(gcs_gate_read_ram);
            for (const auto& gp : gc.runtime.guest_cycle_scale_gate)
                (void)psx_guest_cycle_scale_ram_gate_add(gp.addr, gp.size, gp.mask, gp.value);
            psx_guest_cycle_scale_set((uint32_t)gc.runtime.guest_cycle_scale);
            if (const char* gcs = getenv("PSX_GUEST_CYCLE_SCALE")) {
                const int v = atoi(gcs);
                if (v > 0) psx_guest_cycle_scale_set((uint32_t)v);
            }
            if (psx_guest_cycle_scale_config() != 1u)
                fprintf(stderr, "[timing] guest_cycle_scale %u%s%s (instructions charge 1/%u "
                        "of their guest cycles; VBlank/timers/CD/SPU/DMA unchanged)\n",
                        psx_guest_cycle_scale_config(),
                        gc.runtime.guest_cycle_scale_gate.empty() ? "" : ", RAM gate",
                        gc.runtime.guest_cycle_scale_gated ? ", mod gate" : "",
                        psx_guest_cycle_scale_config());
            g_present_thread = gc.runtime.video_present_thread ? 1 : 0;
            g_video_vsync       = gc.runtime.video_vsync;
            g_frame_interpolation = 0; /* retired legacy presentation */
            g_frame_interpolation_fps = gc.runtime.video_frame_interpolation_fps;
            g_fmv_skip_total_table = gc.runtime.video_fmv_skip_total_table;
            g_fmv_skip_movie_id    = gc.runtime.video_fmv_skip_movie_id;
            if (gc.runtime.video_fmv_skip_end_total)
                g_fmv_skip_end_total = gc.runtime.video_fmv_skip_end_total;
            g_fmv_skip_no_xa       = gc.runtime.video_fmv_skip_no_xa ? 1 : 0;
            g_fmv_skip_no_xa_hold  = gc.runtime.video_fmv_skip_no_xa_hold;
            g_ws_anchor_addr   = gc.ws_sprite_anchor_addr;
            g_ws_hud_sprt      = gc.ws_hud_sprt_squash;
            gpu_ws_set_auto_ui_squash(gc.ws_auto_ui_squash ? 1 : 0);
            gpu_ws_set_auto_ui_in_place(gc.ws_auto_ui_in_place ? 1 : 0);
            g_ws_auto_ui_proportional_cfg = gc.ws_auto_ui_proportional;
            gpu_ws_set_auto_ui_proportional(g_ws_auto_ui_proportional_cfg ? 1 : 0);
            /* [widescreen] full_2d — opt a pure-2D sprite game (MMX6) into the
             * widescreen present path. Applied to the GPU layer up front so the
             * ws engage at game entry classifies every frame as gameplay. */
            gpu_ws_set_full_2d(gc.ws_full_2d ? 1 : 0);
            /* [widescreen.bg2d] engine tile-ring layout for the freshness
             * refill shared by the MMX5/MMX6 2D background hook. */
            gpu_ws_bg2d_configure(gc.ws_bg2d_layer_base,
                                  gc.ws_bg2d_ring_base,
                                  gc.ws_bg2d_map_size_addr,
                                  gc.ws_bg2d_layer_stride_addr,
                                  gc.ws_bg2d_ring_cols,
                                  gc.ws_bg2d_layer_count,
                                  gc.ws_bg2d_layer_struct_stride,
                                  gc.ws_bg2d_packet_cap);
            /* [widescreen] gte_game_mode — 3D-title gameplay detector (Ape). */
            gpu_ws_set_gte_game_mode(gc.ws_gte_game_mode ? 1 : 0);
            gpu_ws_set_precise_nclip(gc.ws_precise_nclip ? 1 : 0);
            gpu_ws_set_gameplay_state_gate(
                gc.ws_gameplay_state_addr,
                gc.ws_gameplay_state_values.data(),
                (int)gc.ws_gameplay_state_values.size());
            /* Keep titles with known native-wide regressions on the original
             * projection-squash + stretched-present widescreen path. */
            g_ws_native_wide = gc.ws_native_wide ? 1 : 0;
            /* [widescreen] nw_hud_corners — push HUD to the true wide corners. */
            gpu_ws_set_nw_hud_corners(gc.ws_nw_hud_corners ? 1 : 0);
            /* Targeted left-HUD packet range — avoids shifting 2D scenery. */
            gpu_ws_set_nw_left_hud_packet_range(gc.ws_nw_left_hud_packet_lo,
                                                gc.ws_nw_left_hud_packet_hi);
            /* [widescreen] nw_backdrop — stretch full-frame 2D sky backdrop. */
            gpu_ws_set_nw_backdrop(gc.ws_nw_backdrop ? 1 : 0);
            /* [widescreen] nw_flat_backdrop — stretch flat sky/backdrop prims
             * in the native-wide mirror, preserving the canonical 4:3 image. */
            gpu_ws_set_nw_flat_backdrop(gc.ws_nw_flat_backdrop ? 1 : 0);
            /* [widescreen] nw_phase_backdrop — stretch only the textured
             * backdrop phase emitted before shaded 3D foreground geometry. */
            gpu_ws_set_nw_phase_backdrop(gc.ws_nw_phase_backdrop ? 1 : 0);
            gpu_ws_set_nw_textured_edges(gc.ws_nw_textured_edges ? 1 : 0,
                                         gc.ws_nw_textured_edge_scale);
            gl_renderer_set_wide_fast(gc.ws_nw_full_mirror ? 0 : 1);
            {
                std::vector<uint32_t> addresses, expected;
                addresses.reserve(gc.ws_signed_x_bound_sites.size());
                expected.reserve(gc.ws_signed_x_bound_sites.size());
                for (const auto& site : gc.ws_signed_x_bound_sites) {
                    addresses.push_back(site.address);
                    expected.push_back(site.expected);
                }
                gpu_ws_set_signed_x_bound_sites(addresses.data(), expected.data(),
                                                (int)addresses.size());
            }
            /* [widescreen] clear_reveal — enable opted-in scene/map-boundary
             * cleanup of synthetic native-wide margins. */
            gpu_ws_set_clear_reveal(gc.ws_clear_reveal ? 1 : 0);
            gpu_ws_set_cull_guard_pixels(gc.ws_cull_guard_pixels);
            gpu_ws_set_activation_guard_pixels(
                gc.ws_cull_activation_guard_pixels);
            gpu_ws_set_explicit_cull_sites(
                gc.ws_cull_bias_sites.data(), (int)gc.ws_cull_bias_sites.size(),
                gc.ws_cull_slti_sites.data(), (int)gc.ws_cull_slti_sites.size(),
                gc.ws_cull_range_sites.data(), (int)gc.ws_cull_range_sites.size());
            gpu_ws_set_slti_lower_cull_sites(
                gc.ws_cull_slti_lower_sites.data(),
                (int)gc.ws_cull_slti_lower_sites.size());
            gpu_ws_set_bias_lower_cull_sites(
                gc.ws_cull_bias_lower_sites.data(),
                (int)gc.ws_cull_bias_lower_sites.size());
            gpu_ws_set_negsub_cull_sites(
                gc.ws_cull_negsub_sites.data(), (int)gc.ws_cull_negsub_sites.size());
            gpu_ws_set_vxrange_cull_sites(
                gc.ws_cull_vxrange_sites.data(), (int)gc.ws_cull_vxrange_sites.size());
            gpu_ws_set_depth_cull_sites(
                gc.ws_cull_depth_sites.data(), (int)gc.ws_cull_depth_sites.size());
            gpu_ws_set_plane_nx_sites(
                gc.ws_cull_plane_nx_sites.data(), (int)gc.ws_cull_plane_nx_sites.size());
            gpu_ws_set_xclip_load_sites(
                gc.ws_cull_xclip_load_sites.data(), (int)gc.ws_cull_xclip_load_sites.size());
            gpu_ws_set_branch_cull_sites(
                gc.ws_cull_bltz_sites.data(), (int)gc.ws_cull_bltz_sites.size(),
                gc.ws_cull_bgez_sites.data(), (int)gc.ws_cull_bgez_sites.size(),
                gc.ws_cull_branch_keep_sites.data(),
                (int)gc.ws_cull_branch_keep_sites.size());
            gpu_ws_set_clip_edge_x_load_sites(
                gc.ws_cull_clip_edge_x_load_sites.data(),
                (int)gc.ws_cull_clip_edge_x_load_sites.size(),
                PSXRecompV4::ws_cull_clip_edge_width(gc));
            {
                std::vector<uint32_t> addresses, expected, results;
                addresses.reserve(gc.ws_cull_keep_sites.size());
                expected.reserve(gc.ws_cull_keep_sites.size());
                results.reserve(gc.ws_cull_keep_sites.size());
                for (const auto& site : gc.ws_cull_keep_sites) {
                    addresses.push_back(site.address);
                    expected.push_back(site.expected);
                    results.push_back(site.result);
                }
                gpu_ws_set_cull_keep_sites(
                    addresses.data(), expected.data(), results.data(),
                    (int)addresses.size());
            }
            {
                // [[widescreen.cull.sxy]]: four slots per site.
                std::vector<uint32_t> vertices, fold_addresses, fold_expected,
                    vertex_regs, consumer_addresses, consumer_expected;
                for (const auto& site : gc.ws_cull_sxy_sites) {
                    vertices.push_back(site.vertices);
                    for (size_t k = 0; k < 4; k++) {
                        const bool used = k < site.vertices;
                        fold_addresses.push_back(used ? site.fold_addresses[k] : 0u);
                        fold_expected.push_back(used ? site.fold_expected[k] : 0u);
                        vertex_regs.push_back(used ? site.vertex_regs[k] : 0u);
                    }
                    consumer_addresses.push_back(site.consumer_address);
                    consumer_expected.push_back(site.consumer_expected);
                }
                gpu_ws_set_sxy_cull_sites(
                    vertices.data(), fold_addresses.data(), fold_expected.data(),
                    vertex_regs.data(), consumer_addresses.data(),
                    consumer_expected.data(), (int)vertices.size());
            }
            {
                std::vector<uint32_t> addresses, expected;
                for (const auto& site : gc.ws_cull_packed_x_sites) {
                    addresses.push_back(site.address);
                    expected.push_back(site.expected);
                }
                gpu_ws_set_packed_x_sites(addresses.data(), expected.data(),
                    (int)addresses.size());
            }
            {
                std::vector<uint32_t> addresses, expected, masks;
                for (const auto& site : gc.ws_cull_masked_reject_sites) {
                    addresses.push_back(site.address);
                    expected.push_back(site.expected);
                    masks.push_back(site.reject_mask);
                }
                gpu_ws_set_masked_reject_sites(addresses.data(), expected.data(),
                    masks.data(), (int)addresses.size());
            }
            {
                std::vector<uint32_t> addresses, expected, operands, halves;
                for (const auto& site : gc.ws_cull_scale_sites) {
                    addresses.push_back(site.address);
                    expected.push_back(site.expected);
                    operands.push_back(site.operand);
                    halves.push_back(site.half_extent);
                }
                gpu_ws_set_cull_scale_sites(
                    addresses.data(), expected.data(), operands.data(),
                    halves.data(), (int)addresses.size());
            }
            {
                std::vector<uint32_t> addresses, expected;
                addresses.reserve(gc.ws_cull_angle_sites.size());
                expected.reserve(gc.ws_cull_angle_sites.size());
                for (const auto& site : gc.ws_cull_angle_sites) {
                    addresses.push_back(site.address);
                    expected.push_back(site.expected);
                }
                gpu_ws_set_angle_sites(
                    addresses.data(), expected.data(), (int)addresses.size());
            }
            {
                /* [[draw_distance.clamp]]: stored for the interpreter; the
                 * switch stays off until a mod's activation turns it on. */
                std::vector<PSXDrawDistanceClampSite> sites;
                sites.reserve(gc.draw_distance_clamp_sites.size());
                for (const auto& site : gc.draw_distance_clamp_sites)
                    sites.push_back({site.address, site.expected, site.reg,
                                     site.max});
                (void)psx_draw_distance_set_clamp_sites(sites.data(),
                                                        (int)sites.size());
            }
            {
                /* [[mod_immediate.sites]]: the interpreter's copy of the
                 * sites the generated code switches on. */
                std::vector<PSXModImmediateSite> sites;
                sites.reserve(gc.mod_immediate_sites.size());
                for (const auto& site : gc.mod_immediate_sites) {
                    PSXModImmediateSite out{};
                    out.address = site.address;
                    out.expected = site.expected;
                    out.group = site.group;
                    out.count = (uint32_t)site.values.size();
                    for (size_t i = 0; i < site.values.size() &&
                                       i < PSX_MOD_IMMEDIATE_VALUES_MAX; i++)
                        out.values[i] = site.values[i];
                    sites.push_back(out);
                }
                (void)psx_mod_immediate_set_sites(sites.data(), (int)sites.size());
            }
            {
                std::vector<uint32_t> addresses, expected, thresholds;
                std::vector<uint32_t> object_regs, x_regs, z_regs, y_regs;
                std::vector<uint32_t> queue_guards;
                addresses.reserve(gc.ws_aspect_cone.sites.size());
                expected.reserve(gc.ws_aspect_cone.sites.size());
                thresholds.reserve(gc.ws_aspect_cone.sites.size());
                object_regs.reserve(gc.ws_aspect_cone.sites.size());
                x_regs.reserve(gc.ws_aspect_cone.sites.size());
                z_regs.reserve(gc.ws_aspect_cone.sites.size());
                y_regs.reserve(gc.ws_aspect_cone.sites.size());
                queue_guards.reserve(gc.ws_aspect_cone.sites.size());
                const auto effective_reg = [](uint32_t site_reg,
                                              uint32_t default_reg) {
                    return site_reg == 0xFFFFFFFFu
                        ? default_reg : site_reg;
                };
                for (const auto& site : gc.ws_aspect_cone.sites) {
                    addresses.push_back(site.address);
                    expected.push_back(site.expected);
                    thresholds.push_back(site.cosine_threshold);
                    object_regs.push_back(effective_reg(
                        site.object_reg, gc.ws_aspect_cone.object_reg));
                    x_regs.push_back(effective_reg(
                        site.x_reg, gc.ws_aspect_cone.x_reg));
                    z_regs.push_back(effective_reg(
                        site.z_reg, gc.ws_aspect_cone.z_reg));
                    y_regs.push_back(effective_reg(
                        site.y_reg, gc.ws_aspect_cone.y_reg));
                    queue_guards.push_back(site.queue_guard ? 1u : 0u);
                }
                gpu_ws_set_aspect_cone(
                    addresses.data(), expected.data(), thresholds.data(),
                    object_regs.data(), x_regs.data(), z_regs.data(),
                    y_regs.data(), queue_guards.data(), (int)addresses.size(),
                    gc.ws_aspect_cone.forward_addr,
                    gc.ws_aspect_cone.forward_offsets.data(),
                    gc.ws_aspect_cone.object_type_offset,
                    gc.ws_aspect_cone.hysteresis_pixels,
                    gc.ws_aspect_cone.queue_reserve,
                    gc.ws_aspect_cone.queue_count_addrs.data(),
                    gc.ws_aspect_cone.queue_capacities.data(),
                    gc.ws_aspect_cone.queue_type_masks.data());
            }
            gte_ws_configure_dome_sites(
                gc.ws_dome_call_sites.data(), (int)gc.ws_dome_call_sites.size());
            /* [widescreen.cull] per-game gates + signature immediates for the
             * pattern-scanned interp widen hooks. A title that never opted in
             * must never have its live code scanned and rewritten. */
            gpu_ws_set_auto_hooks(gc.ws_auto_screen_x_cull ? 1 : 0,
                                  gc.ws_auto_backdrop_preload ? 1 : 0);
            gpu_ws_set_cull_screen_x_sites(
                gc.ws_cull_screen_x_sites.data(),
                (int)gc.ws_cull_screen_x_sites.size());
            if (!gc.ws_cull_w_imms.empty() || !gc.ws_cull_h_imms.empty())
                gpu_ws_set_cull_imms(gc.ws_cull_w_imms.data(), (int)gc.ws_cull_w_imms.size(),
                                     gc.ws_cull_h_imms.data(), (int)gc.ws_cull_h_imms.size());
            /* gc.runtime.offer_turbo_loads is deprecated and ignored — see
             * turbo_loads_offered above. Nothing to assign. */

            vulkan_offered = false;

            g_launcher_vulkan_available = vulkan_offered;
            /* Register the [widescreen.backdrop] store PCs so the dirty-RAM
             * interpreter applies the backdrop screenX squash on the interp
             * path (overlay backdrop handlers run interpreted when no cache
             * DLL is loaded — the recompiler emit only covers native). */
            if (!gc.ws_backdrop_x_sites.empty())
                psx_ws_set_backdrop_sites(gc.ws_backdrop_x_sites.data(),
                                          (int)gc.ws_backdrop_x_sites.size());
            g_audio_spu_hq     = gc.runtime.audio_spu_hq;
            g_title_look.screen_kind = gc.runtime.video_screen_kind;
            g_title_look.scanlines = gc.runtime.video_scanlines ? 1 : 0;
            g_title_look.scanline_strength_pct =
                (int)(gc.runtime.video_scanline_strength * 100.0 + 0.5);
            g_title_look.present_linear = gc.runtime.video_antialiasing ? 1 : 0;
            g_title_look.texture_filter = gc.runtime.video_texture_filter;
            g_title_look.fmv_filter = gc.runtime.video_fmv_filter;
            g_title_look.spu_hq = gc.runtime.audio_spu_hq ? 1 : 0;
            g_title_look.dithering = gc.runtime.video_dithering;
            g_title_post_shader = g_video_post_shader;
            g_title_post_look = {g_video_post_aa, g_video_bloom, g_title_post_shader.c_str()};
            g_auto_skip_fmv    = gc.runtime.video_auto_skip_fmv ? 1 : 0;
            /* [controller] game-declared input defaults (settings.toml/launcher
             * still override below). */
            g_jogcon_ffb = gc.runtime.experimental_jogcon_force_feedback;
            g_jogcon_ffb_invert =
                gc.runtime.experimental_jogcon_force_feedback_invert;
            if (g_jogcon_ffb)
                std::fprintf(stdout, "psxrecomp: EXPERIMENTAL JogCon force "
                             "feedback on by the title's default (wheels "
                             "only; the player setting overrides)\n");
            if (!gc.runtime.select_shortcuts) {
                g_title_select_shortcuts = 0;
                g_hotkey_pad_rewind = 0;
                g_hotkey_pad_save_state_menu = 0;
                g_hotkey_pad_fast_forward = 0;
            }
            if (!gc.runtime.direct_shortcut.empty())
                apply_title_direct_shortcut(gc.runtime.direct_shortcut,
                                            gc.runtime.direct_shortcut_button);
            if (gc.runtime.has_default_mode) {
                for (int i = 0; i < PSX_MAX_PLAYERS; ++i) {
                    player_mode[i] = (i == 0) ? gc.runtime.default_p1_mode
                                              : gc.runtime.default_p2_mode;
                    /* Beyond P2, reuse default_mode (same as P1 when set via default_mode). */
                    if (i >= 2) player_mode[i] = gc.runtime.default_p1_mode;
                }
            }
            if (gc.runtime.has_default_p1_device)
                player_device[0] = gc.runtime.default_p1_device;
            if (PSX_MAX_PLAYERS >= 2 && gc.runtime.has_default_p2_device)
                player_device[1] = gc.runtime.default_p2_device;
            for (int i = 0; i < PSX_MAX_PLAYERS; ++i)
                ctrl_locked_mode[i] = player_mode[i];
            ctrl_lock_mode    = gc.runtime.controller_lock_mode;
            ctrl_lock_device  = gc.runtime.controller_lock_device;
            if (gc.runtime.has_deadzone) {
                resolved_deadzone = gc.runtime.deadzone;
                for (int i = 0; i < PSX_MAX_PLAYERS; ++i)
                    player_deadzone[i] = gc.runtime.deadzone;
            }
            /* [controller] anti_deadzone — raises the minimum reported stick
             * magnitude to compensate for a game's own internal deadzone. */
            if (gc.runtime.has_anti_deadzone)
                controller_anti_deadzone = gc.runtime.anti_deadzone;
            /* Console port for SCPH-1070 when offline/netplay arms multitap.
             * Most titles use Port 1; Bomberman Party Edition needs Port 2. */
            if (gc.runtime.has_multitap_port) {
                const int phys = (gc.runtime.multitap_port == 2) ? 1 : 0;
                sio_set_multitap_port(phys);
            }
            if (gc.runtime.has_multitap_analog) {
                multitap_analog = gc.runtime.multitap_analog;
                sio_set_multitap_analog(multitap_analog ? 1 : 0);

            }
            /* LEGACY per-game pad-config opt-in (default modern). Only Tomba sets
             * it, so its launcher Hybrid mode's analog<->digital flip doesn't make
             * libpad manufacture a 1-frame "pad unplugged". sio_init() does not
             * touch this flag, so applying it here (config-load time) is stable.
             * Full history + removal plan: psxrecomp sio.c g_pad_legacy_cfg. */
            sio_set_legacy_cfg(gc.runtime.legacy_pad_config ? 1 : 0);
            { const char *e = std::getenv("PSX_GL_FORCE_CPU_PRESENT");
              if (e && e[0] && e[0] != '0') g_gl_fbo_present = 0; }
            game_entry_pc = gc.entry_pc;
            fast_boot     = gc.runtime.fast_boot;
            bios_hle      = gc.runtime.bios_hle;
            bios_hle_keep_intro = gc.runtime.bios_hle_keep_intro;
            game_fast_boot = fast_boot;
            game_bios_hle  = bios_hle;
            game_bios_hle_keep_intro = bios_hle_keep_intro;

            PSXRecompV4::mod_runtime_set_hide_hidden_features(
                gc.runtime.hide_hidden_mod_features);

            /* Developer compatibility finding, applied before BIOS selection.
             * Not exposed to settings.toml on purpose — see BIOS_SELECTION.md. */
            s_openbios_allowed  = gc.runtime.openbios;
            /* Let the dispatch layer distinguish "dirty because text was
             * loaded" from "diverged because runtime wrote different code over
             * the original EXE image". Packed/self-modifying games can rewrite
             * their own text; those pages must execute from live RAM, not stale
             * static native code. Arming is DEFERRED until the disc path is
             * resolved (arm_text_image_guard below): release installs have no
             * local EXE file, so the guard extracts the boot EXE from the
             * user's disc image instead. */
            text_guard_exe_path  = gc.exe_path.string();
            text_guard_load_addr = gc.load_address;
            /* HLE-tier scheduler subsystem replacement default (env
             * PSX_HLE_SCHEDULER still wins; latched at first dispatch). */
            psx_hle_scheduler_set_default(gc.runtime.hle_scheduler ? 1 : 0);
            /* Pin the overlay-region floor to THIS game's main-EXE text end so
             * runtime-loaded overlays (which load just above it) are dispatched
             * via in-interpreter local-flow chaining, NOT the slow block-by-block
             * + bail-prone non-local-call path. Hardcoding the floor to Tomba 1's
             * text end (0x98000) wedged Tomba 2 (text ends 0x38800, overlays at
             * 0x85000+) at the Whoopee-Camp splash. See dirty_ram_interp.h. */
            {
                extern uint32_t g_overlay_region_floor;
                extern uint32_t g_text_image_lo;
                uint32_t text_end = (gc.load_address + gc.text_size) & 0x1FFFFFFFu;
                if (text_end > 0x00010000u /* DIRTY_RAM_KERNEL_WINDOW_END */)
                    g_overlay_region_floor = text_end;
                /* Pin the text BASE too. The floor alone assumes the boot EXE
                 * sits at the bottom of RAM; a high-loading EXE (Klonoa
                 * 0x180000, SFA3 0x113B00) streams its overlays into the RAM
                 * BELOW itself, which must be overlay region, not text. */
                uint32_t text_lo = gc.load_address & 0x1FFFFFFFu;
                if (text_lo > 0x00010000u && text_lo < g_overlay_region_floor)
                    g_text_image_lo = text_lo;
                /* PSX_OVERLAY_REGION_FLOOR: per-title override for games whose TEXT
                 * range is itself partially overwritten by streamed level data
                 * (Driver 2 streams mission code over pages inside its static text
                 * range). Lowering the floor routes those regions through local-flow
                 * chaining and makes them overlay-cache candidates, so live-byte
                 * closures can own them instead of single-instruction dispatch
                 * thrash. Clamped to stay above the kernel window. */
                if (gc.runtime.has_overlay_region_floor) {
                    uint32_t v = gc.runtime.overlay_region_floor & 0x1FFFFFFFu;
                    if (v >= 0x00010000u) g_overlay_region_floor = v;
                }
                {
                    const char* fenv = std::getenv("PSX_OVERLAY_REGION_FLOOR");
                    if (fenv && fenv[0]) {
                        uint32_t v = (uint32_t)strtoul(fenv, nullptr, 0) & 0x1FFFFFFFu;
                        if (v >= 0x00010000u) g_overlay_region_floor = v;
                    }
                }
                std::fprintf(stdout,
                    "psxrecomp: overlay_region_floor = 0x%05X (game text end), "
                    "text_image_lo = 0x%05X\n",
                    g_overlay_region_floor, g_text_image_lo);
            }
            /* Overlay DLL cache (Layer A): stash config now; heavy init
             * (cache scan / ABI preflight / resident LoadLibrary) runs after
             * the launcher window so first UI paint is not blocked. */
            if (gc.runtime.overlay_cache) {
                deferred_overlay_cache = true;
                deferred_overlay_project_root = gc.project_root;
                deferred_overlay_native_block = gc.runtime.overlay_native_block;
                deferred_overlay_config_hash =
                    PSXRecompV4::overlay_codegen_config_hash(gc);
                deferred_overlay_backend = gc.runtime.overlay_backend;
                deferred_has_overlay_ac = gc.runtime.has_overlay_autocompile_cmd;
                deferred_overlay_ac = gc.runtime.overlay_autocompile_cmd;
                deferred_has_overlay_ac_tcc = gc.runtime.has_overlay_autocompile_cmd_tcc;
                deferred_overlay_ac_tcc = gc.runtime.overlay_autocompile_cmd_tcc;
                deferred_overlay_capture_history = gc.runtime.overlay_capture_history;
                deferred_overlay_capture_persist_dir = gc.runtime.overlay_capture_persist_dir;
            }
            std::fprintf(stdout, "psxrecomp: loaded game config %s (%s, %s)\n",
                         game_config_path, game_name.c_str(), game_id.c_str());
        } catch (const std::exception& ex) {
            std::fprintf(stderr, "psxrecomp: failed to load --game %s: %s\n",
                         game_config_path, ex.what());
            psx_start_refusal_set("config_unreadable",
                "Configuration could not be read",
                (std::string("This program could not read its configuration file and cannot start.\n\n") +
                 game_config_path + "\n\n" + ex.what()).c_str());
            psx_crash_trace_set_exit_origin("start_refused");
            return 1;
        }
    }

    if (!game_name.empty()) s_picker_game_name = game_name;

    /* Layer the launcher-written settings.toml (next to the exe) over the
     * bundled game.toml. Any field present there overrides the config value;
     * the command line (--bios/--disc) still wins over the file. Absent =>
     * fall through to game.toml. The file is the launcher's persistence. */
    bool skip_launcher_setting = false;  /* [launcher] skip_launcher from settings.toml */
    std::string settings_bios_storage;  /* must outlive resolve_bios_for_runtime */
    std::string netplay_player_name;     /* [netplay] player_name from settings.toml */
    bool has_netplay_player_name = false;
    {
        std::filesystem::path settings_path =
            exe_dir_from_argv(argv[0]) / "settings.toml";

        g_overlay_settings_path = settings_path;

        std::string preservation_error;
        if (!PSXRecompV4::preserve_legacy_player_settings(settings_path,&preservation_error,
                game_config_path ? std::filesystem::path(game_config_path) : std::filesystem::path{}))
            std::fprintf(stderr,"psxrecomp: legacy player settings were not preserved: %s\n",
                         preservation_error.c_str());
        PSXRecompV4::UserSettings us =
            PSXRecompV4::load_user_settings(settings_path);
        if (us.has_volume) host_volume_set(us.volume);
        g_player_title_select_allowed=g_title_select_shortcuts;
        apply_extra_player_settings(us,bios_hle_keep_intro,resolved_audio_buffer_ms);
        if (us.parse_error) {
            /* The file exists but is not valid TOML: every setting in it (the
             * user's renderer choice, BIOS/disc paths, ...) is being ignored,
             * and any later launcher save would overwrite it with defaults.
             * Preserve their file and say so loudly instead of both failing
             * silently (GH Tomba2Recomp#1 triage: a stray character disabled a
             * user's whole settings file with no indication anywhere). */
            std::error_code rn_ec;
            std::filesystem::path bad = settings_path;
            bad += ".bad";
            std::filesystem::remove(bad, rn_ec);
            rn_ec.clear();
            std::filesystem::rename(settings_path, bad, rn_ec);
            launcher_warning("Settings file ignored",
                "settings.toml has a TOML syntax error, so ALL settings in it were "
                "ignored this run (renderer, BIOS/disc paths, everything).\n\n" +
                (rn_ec ? "The broken file was left at:\n" + settings_path.string()
                       : "The broken file was preserved as:\n" + bad.string()) +
                "\n\nFix the syntax error and restore the file, or set your options "
                "again from the launcher (a fresh settings.toml will be written).");
        }
        /* sfex2p-port: a title with its own start does not use this setting. */
        if (us.has_skip_launcher && !PSXRecompV4::first_run_provider())
            skip_launcher_setting = us.skip_launcher;
        /* A start that skips the launcher by this setting alone is scripted
         * too: a refusal must not open a box there. */
        s_start_interactive = start_is_interactive(
            force_launcher, force_no_launcher, skip_launcher_setting);
        if (us.has_renderer) {
            if (us.renderer == 2 && !vulkan_offered) {
                g_video_renderer = 1;
                std::fprintf(stdout,
                    "psxrecomp: settings requested Vulkan, but this game does not "
                    "offer Vulkan in the launcher; using OpenGL.\n");
            } else {
                g_video_renderer = us.renderer;
            }
        }
        if (us.has_netplay_player_name && !us.netplay_player_name.empty()) {
            netplay_player_name = us.netplay_player_name;
            has_netplay_player_name = true;
        }

        if (us.has_window_width)   g_video_win_w     = us.window_width;
        /* Internal resolution (and supersampling, dynamic resolution), screen
         * model, scanlines, filtering, the high-quality SPU, rewind and the
         * PGXP corrections are not settings.toml keys any more: the built-in
         * mods own them over the title's baseline (host_enhancements.h,
         * pgxp_session.h). Neither is the audio sample rate (g_audio_freq). */
        /* fov_scale precedence: game.toml < settings.toml < PSX_GTE_FOV_SCALE.
         * Bad values warn and leave the lower layer's value in place. */
        if (us.has_fov_scale) {
            if (psx_projection_scale_valid(us.fov_scale)) g_fov_scale = us.fov_scale;
            else std::fprintf(stderr, "psxrecomp: settings.toml [video] fov_scale %g ignored "
                                      "(must be > 0 and <= 8)\n", us.fov_scale);
        }
        if (const char* fov_env = std::getenv("PSX_GTE_FOV_SCALE")) {
            double value;
            if (psx_projection_scale_parse(fov_env, &value)) g_fov_scale = value;
            else std::fprintf(stderr, "psxrecomp: PSX_GTE_FOV_SCALE=\"%s\" ignored "
                                      "(must be a number > 0 and <= 8)\n", fov_env);
        }
        if (us.has_auto_skip_fmv)  g_auto_skip_fmv   = us.auto_skip_fmv ? 1 : 0;
        /* turbo_loads is deliberately NOT restored from settings.toml. It is a
         * write-only latch: the launcher stopped drawing a Turbo loads row when
         * load acceleration moved to the Mods catalog, so a persisted `true`
         * was simultaneously authoritative and unreachable — one run of a build
         * whose game.toml said true latched it forever and no later config
         * change could undo it (MegaManX6Recomp#14). Report it and move on;
         * write_user_settings no longer emits the key, so the stale row is
         * dropped on the next save. */
        if (us.has_turbo_loads && us.turbo_loads)
            std::fprintf(stdout,
                "psxrecomp: settings.toml [video] turbo_loads = true is "
                "DEPRECATED and ignored; enable the \"Fast Loading (host "
                "pacing)\" mod instead. The stale key is dropped on the next "
                "settings save.\n");
        /* settings.toml overrides game.toml for these two only when the player
         * wrote them. A file from before settings_format 2 holds them because
         * the launcher echoed whatever was in force at every save; that echo
         * then outlived a later change of bios_hle in the game's game.toml,
         * and two netplay peers of one build could boot in different BIOS
         * modes. The loader has already dropped such lines: say so once. */
        if (us.boot_keys_were_echoes)
            std::fprintf(stdout,
                "psxrecomp: settings.toml holds fast_boot/bios_hle lines that "
                "an earlier launcher wrote by itself; they are ignored and the "
                "game's own values are used. The lines are dropped on the next "
                "settings save. To choose a value yourself, add the line again "
                "after that save.\n");
        if (us.has_fast_boot)      fast_boot = us.fast_boot;
        if (us.has_bios_hle)       bios_hle  = us.bios_hle;
        settings_chose_fast_boot = us.has_fast_boot;
        settings_chose_bios_hle  = us.has_bios_hle;
        if (us.has_fullscreen)     g_fullscreen      = us.fullscreen;
        if (us.has_aspect_ratio) {
            g_video_aspect_num = us.aspect_num;
            g_video_aspect_den = us.aspect_den;
        }
        if (us.has_hotkey_pad_rewind)
            g_hotkey_pad_rewind = normalize_hotkey_pad_binding(
                us.hotkey_pad_rewind,
                title_pad_default(PSX_ASSIST_BIND_REWIND));
        if (us.has_hotkey_pad_save_state_menu)
            g_hotkey_pad_save_state_menu = normalize_hotkey_pad_binding(
                us.hotkey_pad_save_state_menu,
                title_pad_default(PSX_ASSIST_BIND_SAVE_STATE_MENU));
        if (us.has_fast_forward_speed)
            g_fast_forward_preference = psx_fast_forward_preference(us.fast_forward_speed);
        if (us.has_fast_forward_mode)
            g_fast_forward_toggle_mode = us.fast_forward_toggle_mode;
        if (us.has_hotkey_pad_fast_forward)
            g_hotkey_pad_fast_forward = normalize_hotkey_pad_binding(
                us.hotkey_pad_fast_forward,
                title_pad_default(PSX_ASSIST_BIND_FAST_FORWARD));
        if (us.has_hotkey_pad_fast_forward_toggle)
            g_hotkey_pad_fast_forward_toggle = normalize_hotkey_pad_binding(
                us.hotkey_pad_fast_forward_toggle, 0);
        if (us.has_bios_path && !bios_from_cli && !us.bios_path.empty()) {
            settings_bios_storage = anchor_on_exe_dir(argv[0], us.bios_path).string();
            bios_path = settings_bios_storage.c_str();
            bios_explicit = true;
        }
        if (us.has_disc_path && !disc_override_path)
            resolved_disc = resolve_persisted_disc_path(us.disc_path, exe_dir_from_argv(argv[0]));
        /* Multi-disc precedence. [disc] selected is authoritative ONLY WHEN
         * PRESENT; absent it, [disc] path decides and the index is derived
         * from it.
         *
         * Getting this backwards is a live bug, not a hypothetical: an
         * external launcher that knows the path but cannot work out the roster
         * position writes `path` alone, and treating a missing key as
         * "selected = 1" then overrode a correct disc-2 path back to disc 1 on
         * every launch. `path` alone worked before the index existed and must
         * keep working -- a new field may add a way to choose a disc, it may
         * not take away the old one. */
        if (!game_discs.empty() && us.has_disc_index)
            selected_disc_index =
                std::min(std::max(us.disc_index, 1), (int)game_discs.size());
        if (!disc_override_path && game_discs.size() > 1) {
            if (us.has_disc_index) {
                const auto sel = resolve_selected_disc(game_discs,
                                                       selected_disc_index,
                                                       resolved_disc);
                /* Never normalize an empty path -- fs::absolute("") is the
                 * cwd, which would turn "no disc yet" into a bogus mount. */
                if (!sel.empty())
                    resolved_disc = normalize_disc_path_for_launch(sel);
            } else {
                /* Derive the index so the launcher still preselects the right
                 * row and a later save writes a consistent pair. An unknown
                 * path (the player browsed to something off-roster) leaves the
                 * default; it is not evidence for any disc. */
                const int idx = roster_index_for_disc(game_discs, resolved_disc);
                if (idx >= 0) selected_disc_index = idx + 1;
            }
        }
        /* The programs of a multi-program set share this settings file, so
         * [disc] path can name the disc the OTHER program last mounted. This
         * build boots only its own discs: fall back to its own selected (or
         * first) disc instead of mounting another program's. */
        if (!disc_override_path && !game_discs.empty() &&
            disc_belongs_to_other_program(resolved_disc)) {
            const int own = std::min(std::max(selected_disc_index, 1),
                                     (int)game_discs.size());
            std::fprintf(stdout,
                "psxrecomp: the remembered disc belongs to another program of "
                "this set; mounting this program's own disc instead\n");
            selected_disc_index = own;
            resolved_disc = normalize_disc_path_for_launch(game_discs[own - 1]);
        }
        /* Relative [memcard] values anchor on the exe directory; the
         * per-game options file also lives in memcard_dir. */
        if (us.has_memcard_dir)   memcard_dir   = anchor_card_path(argv[0], us.memcard_dir);
        if (us.has_memcard1_path) memcard1_path = anchor_card_path(argv[0], us.memcard1_path);
        if (us.has_memcard2_path) memcard2_path = anchor_card_path(argv[0], us.memcard2_path);
        if (us.has_memcard1_enabled) memcard1_enabled = us.memcard1_enabled;
        if (us.has_memcard2_enabled) memcard2_enabled = us.memcard2_enabled;
        if (us.has_multitap_enabled) multitap_enabled = us.multitap_enabled;
        if (us.has_jogcon_force_feedback)
            psx_jogcon_ffb_set_player_enabled(us.jogcon_force_feedback ? 1 : 0);
        if (us.has_multitap_analog) {
            multitap_analog = us.multitap_analog;
            sio_set_multitap_analog(multitap_analog ? 1 : 0);

        }
        if (us.has_language) resolved_language = us.language;
        {
            const int n = std::min(PSX_MAX_PLAYERS,
                                   PSXRecompV4::UserSettings::kMaxControllerPlayers);
            for (int i = 0; i < n; ++i) {
                if (us.has_p_device[i]) player_device[i] = us.p_device[i];
                if (us.has_p_mode[i])   player_mode[i]   = us.p_mode[i];
                if (us.has_p_deadzone[i]) player_deadzone[i] = us.p_deadzone[i];
            }
            if (us.has_deadzone) resolved_deadzone = us.deadzone;
        }
        if (us.has_mouse_sensitivity) {
            g_mouse_sensitivity = us.mouse_sensitivity;
            g_mouse_sensitivity_set = true;
        }
        if (us.has_mouse_capture) {
            g_mouse_capture_wanted = us.mouse_capture;
            g_mouse_capture_set = true;
        }
        apply_offline_pad_count(game_players, multitap_enabled);
        if (us.has_low_latency_input) g_low_latency_input = us.low_latency_input ? 1 : 0;
        if (us.has_render_thread)     g_render_thread     = us.render_thread ? 1 : 0;
        if (us.has_present_thread)    g_present_thread    = us.present_thread ? 1 : 0;
        if (us.has_frame_generation)  g_frame_generation = 0; /* retired legacy presentation */
        if (us.has_vsync)             g_video_vsync       = us.vsync;
        if (us.has_frame_interpolation)
            g_frame_interpolation = 0; /* retired legacy presentation */
        if (us.has_frame_interpolation_fps)
            g_frame_interpolation_fps = us.frame_interpolation_fps;
    }

    /* lock_mode: the game supports exactly ONE pad type (e.g. X4 / Tomba 2 are
     * digital-only — X4's pre-DualShock libpad silently discards input from a
     * pad answering id 0x73). The launcher hides its selector for such games,
     * but that alone left two holes: (a) launcher-less builds still honoured a
     * settings.toml p1_mode/p2_mode, and (b) a settings.toml persisted BEFORE
     * the game declared lock_mode fed the stale mode back as the launcher's
     * locked_mode. Clamp to the game-declared modes here, after every
     * config/settings source has been applied, so a locked game can never boot
     * a pad type it doesn't support. */
    g_controller_mode_locked = ctrl_lock_mode;
    g_force_digital_pads = 0;
    if (ctrl_lock_mode) {
        int all_digital = 1;
        for (int i = 0; i < PSX_MAX_PLAYERS; ++i) {
            player_mode[i] = ctrl_locked_mode[i];
            if (ctrl_locked_mode[i] != PSXRecompV4::PAD_MODE_DIGITAL)
                all_digital = 0;
        }
        /* Digital-only titles (e.g. BPE): DualShock-on-tap cannot be armed from
         * settings.toml or Lobby Settings either. */
        if (all_digital) {
            g_force_digital_pads = 1;
            multitap_analog = false;
            sio_set_multitap_analog(0);

        }
    }
    /* Skip FMVs is mod-owned on PSX. Clamp stale generic settings before
     * seeding recomp-ui; an enabled activation plugin applies the feature
     * after the final mod-plan commit. */
    if (!skip_fmv_offered && g_auto_skip_fmv) {
        std::fprintf(stdout,
            "psxrecomp: Skip FMVs is mod-owned on PSX; "
            "ignoring the legacy Settings value\n");
        g_auto_skip_fmv = 0;
    }
    /* Load acceleration is mod-owned on PSX, unconditionally. Nothing upstream
     * of this point is allowed to have enabled it (the game.toml and
     * settings.toml keys are both deprecated and ignored), so this is a
     * belt-and-braces clamp rather than the migration path it used to be — an
     * enabled Fast Loading / CD Speed plugin turns it on further down, after
     * the final mod-plan commit. */
    if (g_turbo_loads_enabled) {
        std::fprintf(stdout,
            "psxrecomp: Turbo loads is mod-owned on PSX; "
            "ignoring the legacy value\n");
        g_turbo_loads_enabled = 0;
    }
    /* Legacy image interpolation is retired. Clear persisted selections before
     * launcher-less starts as well as before seeding the launcher. */
    if (g_frame_interpolation || g_frame_interpolation_fps) {
        std::fprintf(stdout,
            "psxrecomp: Legacy frame interpolation is retired; "
            "ignoring the legacy Settings value\n");
        g_frame_interpolation = 0; /* retired legacy presentation */
        g_frame_interpolation_fps = 0;
    }

    /* Widescreen/View mode is mod-owned on PSX. Clamp the generic display
     * aspect to native 4:3 so neither a legacy game.toml offer/default nor a
     * stale settings.toml value can engage it before trusted mod activation. */
    if (!ws_offered && (g_video_aspect_num != 4 || g_video_aspect_den != 3)) {
        std::fprintf(stdout, "psxrecomp: widescreen is mod-owned on PSX; "
                     "clamping display aspect %d:%d -> 4:3\n",
                     g_video_aspect_num, g_video_aspect_den);
        g_video_aspect_num = 4;
        g_video_aspect_den = 3;
    }
    if (!ws_ultrawide_offered && g_video_aspect_num * 9 == g_video_aspect_den * 21) {
        std::fprintf(stdout, "psxrecomp: 21:9 is not offered for this title; clamping to %s\n",
                     ws_offered ? "16:9" : "4:3");
        g_video_aspect_num = ws_offered ? 16 : 4;
        g_video_aspect_den = ws_offered ? 9 : 3;
    }

    /* Latency knobs: env overrides win over config (for A/B measurement).
     * PSX_LOW_LATENCY_INPUT=0/1 ; PSX_VSYNC=1(vsync)/0(immediate)/-1(adaptive)
     * (vsync XOR wall-clock pacer — vsync clocks only ~60 Hz panels);
     * PSX_FRAME_INTERPOLATION=0/1; PSX_FRAME_INTERPOLATION_FPS=0|90+. */
    auto apply_player_presentation_environment = [&]() {
    if (const char *e = std::getenv("PSX_LOW_LATENCY_INPUT")) g_low_latency_input = atoi(e) ? 1 : 0;
    if (const char *e = std::getenv("PSX_VSYNC"))             g_video_vsync       = atoi(e);
    /* Legacy image-blending environment switches are retired. */
    };
    apply_player_presentation_environment();

    /* Apply writable-state isolation before game-options and launcher setup,
     * not with the later renderer/port overrides. Explicit slot paths from a
     * shared settings.toml must not escape the isolated directory. */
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
                "psxrecomp: cannot create --memcard-dir %s: %s\n",
                memcard_dir.string().c_str(), memcard_ec.message().c_str());
            return refuse_start("memcard_dir", "Save folder could not be created",
                "The folder for memory cards could not be created, so the game cannot start.\n\n" +
                memcard_dir.string() + "\n\n" + memcard_ec.message());
        }
        std::fprintf(stdout, "psxrecomp: CLI writable-state directory = %s\n",
                     memcard_dir.string().c_str());
    }

    /* Resolve the effective memory-card directory now (before the launcher) so
     * the launcher can introspect the real card files. The same default is used
     * by the runtime below. */
    if (memcard_dir.empty()) memcard_dir = default_memcard_dir(argv[0]);
    /* sfex2p-port: the disc image is gone, but its files were kept. */
    if (!disc_override_path) {
        std::filesystem::path found = resolved_disc;
        if (!found.empty() && found.is_relative())
            found = resolve_existing_runtime_path(found.string().c_str(), argv[0]);
        const std::filesystem::path kept = PSXRecompV4::disc_or_folder(
            memcard_dir, found, PSXRecompV4::DiscFolderAsk::Look);
        if (kept != found) resolved_disc = kept;
    }
    if (!board_manifest_path.empty()) {
        s_board_inputs=psx_board_get()->frontend;
        const auto input_directory=memcard_dir/".inputs";
        if (!s_board_inputs || !s_board_inputs->configure(board_manifest_path.c_str(),psx_path::utf8(input_directory).c_str())) {
            std::fprintf(stderr,"board input configuration failed: %s\n",s_board_inputs?s_board_inputs->error():"missing provider");return 1;
        }
        for (const auto& input:board_cli_inputs)
            if (!s_board_inputs->set_input(input.first.c_str(),input.second.c_str())) {
                std::fprintf(stderr,"board input refused: %s\n",s_board_inputs->error());return 1;
            }
        PsxBoardInputInfo selected{};
        if (board_input_role(PSX_BOARD_INPUT_GAME,&selected) && selected.path[0])
            resolved_disc=std::filesystem::u8path(selected.path);
        if (board_input_role(PSX_BOARD_INPUT_BIOS,&selected) && selected.path[0]) {
            board_bios_original=selected.path;bios_path=board_bios_original.c_str();bios_explicit=true;
        }
    } else if (!board_cli_inputs.empty()) {
        std::fprintf(stderr,"--board-input requires a ROM-board game config\n");return 2;
    }

    /* The game's OWN native OPTION settings (game_options.toml, next to
     * game.toml) — persisted across launches, kept separate from game.toml
     * (recomp config) and settings.toml (launcher). Values are saved to
     * <memcard_dir>/<game_id>.options. Best-effort: a malformed file disables
     * the feature, it never blocks boot. */
    if (game_config_path) {
        try {
            std::filesystem::path go_path =
                std::filesystem::path(game_config_path).parent_path() / "game_options.toml";
            const PSXRecompV4::GameOptions go = PSXRecompV4::load_game_options(go_path, game_id);
            if (!go.options.empty()) {
                std::vector<uint32_t>    go_addrs;
                std::vector<uint8_t>     go_sizes;
                std::vector<const char*> go_names;
                std::vector<int32_t>     go_vmins;
                std::vector<int32_t>     go_vmaxs;
                for (const auto& o : go.options) {
                    go_addrs.push_back(o.addr);
                    go_sizes.push_back((uint8_t)o.size);
                    go_names.push_back(o.name.c_str());
                    /* Declared range validates the persisted value at restore; no
                     * range => full int32 span (accept anything that fits). */
                    go_vmins.push_back(o.has_range ? (int32_t)o.vmin : (int32_t)0x80000000);
                    go_vmaxs.push_back(o.has_range ? (int32_t)o.vmax : (int32_t)0x7FFFFFFF);
                }
                std::string go_state = (memcard_dir /
                    ((game_id.empty() ? std::string("game") : game_id) + ".options")).string();
                game_options_configure(go_state.c_str(), go_addrs.data(), go_sizes.data(),
                                       go_names.data(), go_vmins.data(), go_vmaxs.data(),
                                       (int)go_addrs.size());
                std::fprintf(stdout,
                    "psxrecomp: game options persistence armed (%d field(s)) -> %s\n",
                    (int)go_addrs.size(), go_state.c_str());
            }
        } catch (const std::exception& ex) {
            std::fprintf(stderr, "psxrecomp: game_options.toml ignored: %s\n", ex.what());
        }
    }

    /* Scan <exe_dir>/mods and load persisted enable/option state. Everything
     * downstream — the launcher Mods tab (gi.mods), disc patching, the
     * psx_mod_set_* callbacks — is inert until this runs. */
    {
        std::string mod_error;
        if (!PSXRecompV4::mod_runtime_initialize(
                exe_dir_from_argv(argv[0]) / "mods", game_id,
                game_entry_pc, text_guard_exe_path, &mod_error)) {
            std::fprintf(stderr, "psxrecomp: mods unavailable: %s\n",
                         mod_error.c_str());
        }
    }

    /* Overlay cache: run ABI preflight / resident DLL loads on a worker so the
     * launcher can open immediately and init overlaps with UI time. Join before
     * guest boot. When the launcher is skipped, the join still runs below. */
    std::thread overlay_init_thread;
    std::exception_ptr overlay_init_exc;
    auto run_deferred_overlay_init = [&]() {
        PSXRecompV4::HostLaunchTimingScope timing(HOST_LAUNCH_OVERLAY_WORKER);
        std::filesystem::path exe_dir = exe_dir_from_argv(argv[0]);
        std::string cache_dir = (exe_dir / "cache").string();
        std::filesystem::path captures_path =
            resolve_overlay_capture_path(deferred_overlay_project_root, exe_dir, game_id);
        if (!overlay_capture_set_path(captures_path.string().c_str())) {
            captures_path = exe_dir / "overlay_captures.json";
            if (!overlay_capture_set_path(captures_path.string().c_str())) {
                throw std::runtime_error(
                    "overlay capture path exceeds runtime limit");
            }
        }
        overlay_capture_set_enabled(1);
        std::fprintf(stdout,
            "psxrecomp: additive overlay capture store = %s (+ .d history)\n",
            captures_path.string().c_str());
        std::string capture_persist_dir;
        if (deferred_overlay_capture_history &&
            !deferred_overlay_capture_persist_dir.empty()) {
            std::filesystem::path persist =
                deferred_overlay_project_root / deferred_overlay_capture_persist_dir;
            std::error_code persist_ec;
            std::filesystem::create_directories(persist, persist_ec);
            if (persist_ec) {
                std::fprintf(stderr,
                    "psxrecomp: cannot create overlay capture history %s: %s\n",
                    persist.string().c_str(), persist_ec.message().c_str());
            } else {
                capture_persist_dir = persist.string();
            }
        }
        overlay_capture_configure_history(
            deferred_overlay_capture_history ? 1 : 0,
            capture_persist_dir.empty() ? nullptr :
                capture_persist_dir.c_str(),
            game_id.c_str());
        overlay_loader_init(cache_dir.c_str(), game_id.c_str(),
                            deferred_overlay_config_hash);
        for (uint32_t addr : deferred_overlay_native_block) {
            overlay_loader_native_block_add(addr);
        }
        if (!deferred_overlay_native_block.empty()) {
            std::fprintf(stdout,
                "psxrecomp: overlay native blocklist seeded with %zu entr%s\n",
                deferred_overlay_native_block.size(),
                deferred_overlay_native_block.size() == 1 ? "y" : "ies");
        }
        overlay_autocapture_set_enabled(0);
        const char *cfg_backend = deferred_overlay_backend.empty()
                ? nullptr : deferred_overlay_backend.c_str();
        /* Load only native overlays already prepared by the developer.
         * Compiler discovery and runtime compilation are not player features.
         * Cache loading is independent of compilation-provider readiness.
         */
        code_provider_init(cfg_backend, 0);
        timing.success();
    };

    if (deferred_overlay_cache) {
        overlay_init_thread = std::thread([&]() {
            try {
                run_deferred_overlay_init();
            } catch (...) {
                overlay_init_exc = std::current_exception();
            }
        });
    }

    /* sfex2p-port: sin launcher. En Steam Deck, pantalla completa. */
    {
        PsxGameModeEnv gm_env{};
        gm_env.psx_game_mode = std::getenv("PSX_GAME_MODE");
        gm_env.xdg_current_desktop = std::getenv("XDG_CURRENT_DESKTOP");
        gm_env.gamescope_display = std::getenv("GAMESCOPE_WAYLAND_DISPLAY");
        gm_env.steam_gamepad_ui = std::getenv("SteamGamepadUI");
        gm_env.cli_game_mode = cli_game_mode;
        const char *gm_why = "";
        if (psx_game_mode_detect(&gm_env, &gm_why) && !g_headless && !g_hidden_window)
            g_fullscreen = 1;
    }
    g_lnch_expected_serial = game_id;
    g_lnch_expected_crc = game_disc_crc;
    g_lnch_has_crc = game_has_disc_crc;
    player_settings_configure(exe_dir_from_argv(argv[0])/"settings.toml",
        player_settings_baseline(fast_boot,bios_hle,bios_hle_keep_intro,resolved_audio_buffer_ms,memcard_dir));
    const bool title_start = s_start_interactive && !disc_override_path &&
        !net_cfg.enabled && PSXRecompV4::first_run_provider();

    if (overlay_init_thread.joinable()) {
        PSXRecompV4::HostLaunchTimingScope timing(HOST_LAUNCH_OVERLAY_JOIN);
        overlay_init_thread.join();
        if (overlay_init_exc) {
            try {
                std::rethrow_exception(overlay_init_exc);
            } catch (const std::exception& ex) {
                std::fprintf(stderr, "psxrecomp: overlay cache init failed: %s\n",
                             ex.what());
                return refuse_start("overlay_cache", "Game could not start",
                    std::string("The cache of compiled game code could not be prepared, "
                                "so the game cannot start.\n\n") + ex.what());
            }
        }
        timing.success();
    }

    if (s_board_inputs) {
        PsxBoardInputInfo selected{};
        if (!board_select_input(PSX_BOARD_INPUT_GAME,resolved_disc.string().c_str(),&selected) ||
            !s_board_inputs->prepare()) {
            return refuse_start("board_inputs","Original inputs required",s_board_inputs->error());
        }
        board_bios_runtime=s_board_inputs->bios_path();
        bios_path=board_bios_runtime.c_str();bios_explicit=true;
    } else if (game_config_path || disc_override_path || !resolved_disc.empty()) {
        /* The disc check shows its own box for an image it cannot open or
         * that lacks its .sbi; a cancelled picker shows none. */
        const unsigned disc_messages = s_player_message_seq;
        if (title_start) {
            PSXRecompV4::FirstRun ask;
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
            ask.check = [&](std::filesystem::path& p) -> std::string {
                p = normalize_disc_path_for_launch(p);
                std::string why;
                const DiscValidation v = validate_disc_image(p, game_id);
                if (!v.opened) return v.detail.empty() ? "This file is not a disc image." : v.detail;
                if (!v.has_header) return "This file is not a PlayStation disc image.";
                if (!v.wrong_disc.empty()) return v.wrong_disc;
                if (!PSXRecompV4::required_original_disc_matches(p, &why)) return why;
                return {};
            };
            ask.remember = [&](const std::filesystem::path& p) {
                write_cached_path(argv[0], "disc.cfg", p);
                /* A disc remembered in settings.toml comes first: update it too. */
                const auto settings_file = exe_dir_from_argv(argv[0]) / "settings.toml";
                auto us = PSXRecompV4::load_user_settings(settings_file);
                if (us.has_disc_path && !us.parse_error) {
                    us.disc_path = p;
                    (void)PSXRecompV4::save_user_settings(settings_file, us);
                }
            };
            resolved_disc = PSXRecompV4::first_run_provider()(ask);
            if (resolved_disc.empty()) {   /* the player quit */
                psx_crash_trace_set_exit_origin("first_run_quit");
                SDL_Quit();
                return 0;
            }
        }
        resolved_disc = resolve_disc_for_runtime(
            resolved_disc, disc_override_path, game_id, argv[0]);
        if (resolved_disc.empty() && !s_wrong_disc_sentence.empty()) {
            /* The disc check has shown its box (a person's start) and printed
             * its line; the report gets the kind and that sentence. */
            return refuse_start("wrong_disc", "Disc verification failed",
                                s_wrong_disc_sentence, disc_messages);
        }
        if (game_config_path && resolved_disc.empty()) {
            std::fprintf(stderr, "psxrecomp: no disc image selected; exiting.\n");
            return refuse_start("no_disc", "No disc selected",
                "No disc image was selected, so the game cannot start.",
                disc_messages);
        }
        /* sfex2p-port: from its own files when they are there. A match neither
         * starts nor needs the copy: both give the same disc. */
        if (!disc_override_path && !net_cfg.enabled)
            resolved_disc = PSXRecompV4::disc_or_folder(
                memcard_dir, resolved_disc, PSXRecompV4::DiscFolderAsk::Boot);
    }

    {
        /* Netplay is vanilla unless the title opted into content negotiation
         * ([netplay] content_negotiation); either way the user's persisted
         * offline mod selection is left untouched. */
        PSXRecompV4::HostLaunchTimingScope timing(HOST_LAUNCH_RUNTIME_COMMIT);
        std::string mod_error;
        if (net_cfg.enabled) {
            if (!netplay_commit_mods(resolved_disc, &mod_error)) {
                std::fprintf(stderr,
                             g_netplay_content_negotiation
                                 ? "psxrecomp: cannot apply netplay mods: %s\n"
                                 : "psxrecomp: cannot clear mods for netplay: %s\n",
                             mod_error.c_str());
                return refuse_start("mods", "Mods could not be switched off",
                    "A netplay match runs without mods, and they could not be "
                    "switched off, so the match cannot start.\n\n" + mod_error);
            }
        } else if (!PSXRecompV4::mod_runtime_commit(resolved_disc, &mod_error)) {
            std::fprintf(stderr, "psxrecomp: cannot launch with selected mods: %s\n",
                         mod_error.c_str());
            return refuse_start("mods", "Mods could not be applied",
                "The game cannot start with the selected mods.\n\n" + mod_error);
        }
        timing.success();
    }
    /* Session start: every session runs this after its mod commit or netplay
     * clear -- the first boot here, and the lobby rematch, which re-enters at
     * session_reboot below this block and so calls it itself. Both paths reach
     * renderer and window creation only after session_reboot, so activation
     * precedes them either way. A netplay clear leaves no plan, so nothing
     * activates and the session stays vanilla. */
    const int configured_audio_buffer_ms = resolved_audio_buffer_ms;
    auto start_mod_session = [&](bool netplay) -> bool {
        mod_runtime_set_progress_hook(starvation_watchdog_heartbeat);
        /* Clear game-owned controller overrides/policies and load/disc-speed
         * choices first so disabling a package cannot leave its prior state
         * latched across a soft return. */
        psx_audio_sync_set_enabled(0);
        g_mod_controller_mode_override.fill(-1);
        mod_controller_source_reset();
        mod_pad_transform_reset();
        g_direct_shortcut_allowed = 0;
        for (unsigned s = 0; s < PSX_MAX_PLAYERS; ++s)
            ri_haptics_set(controller_haptics(), s, 1, 0, 0, RI_HAPTIC_HELD, 0, 0);
        g_p1_claimed_buttons = 0;
        psx_rewind_set_title_blocked(0);
        savestate_set_title_blocked(0);
        for (auto& policy : g_mod_controller_policy)
            policy = ModControllerPresentationPolicy{};
        g_mod_load_wall_multiplier = -1;
        g_mod_load_release_frames = -1;
        g_mod_disc_speed_divisor = -1;
        g_mod_disc_instant_rate = -1;
        g_turbo_audio_sink_enabled = g_turbo_audio_sink_config_enabled;
        g_turbo_load_wall_multiplier = 0;
        g_turbo_load_release_frames = TURBO_LOADS_RELEASE_FRAMES;
        if (!turbo_loads_offered)
            g_turbo_loads_enabled = 0;
        /* Restore player presentation preferences before plugin activation. */
        reset_mod_owned_presentation();
        apply_player_presentation_environment();
        /* Existing titles cache allocation handles across rematches. Preserve
         * those process-lifetime resources by default. A title declaring the
         * session-owned build contract recreates all handles on activation;
         * retire registrations first, after renderer/audio/window teardown. */
        if (!mod_texture_banks_begin_session(PSX_MOD_SESSION_RESOURCES) ||
            !psx_mod_memory_begin_session(PSX_MOD_SESSION_RESOURCES)) {
            std::fprintf(stderr,
                         "psxrecomp: cannot reset enhancement resources at session start\n");
            return false;
        }
        /* Netplay own-view mods: the widescreen margin follows them into the
         * sandboxed own view only; the shared game keeps the stock cull. */
        gpu_ws_set_local_view_only(
            netplay && PSXRecompV4::mod_runtime_netplay_view_active() ? 1 : 0);
        psx_mod_immediate_begin_session(netplay ? 1 : 0);
        mod_runtime_activate_plugins();
        if (const char* error = mod_runtime_activation_error()) {
            std::fprintf(stderr,"psxrecomp: %s\n",error);
            return false;
        }
        resolved_audio_buffer_ms = psx_audio_sync_target(configured_audio_buffer_ms);
        func_override_install();
        if (!psx_mod_immediate_session_valid()) {
            std::fprintf(stderr, "psxrecomp: immediate-selector enhancements are offline-only\n");
            return false;
        }
        std::string save_scope, save_error;
        if (!PSXRecompV4::mod_runtime_savestate_scope(save_scope, &save_error) ||
            !savestate_set_content_scope(save_scope.c_str())) {
            (void)savestate_set_content_scope("invalid");
            std::fprintf(stderr, "psxrecomp: cannot establish save-state scope: %s\n", save_error.c_str());
            return false;
        }
        if (netplay && memcard_extension_codec_active()) {
            std::fprintf(stderr,
                "psxrecomp: selected mod uses extended memory cards, which are unsupported in netplay\n");
            return false;
        }
        const PSXModNetplayProfile* profile = psx_mod_netplay_profile();
        if (netplay && profile && profile->fixed_aspect_mask) {
            const int index = psx_mod_netplay_aspect();
            (void)psx_mod_set_fixed_display_aspect(index == 2 ? 21u : index == 1 ? 16u : 4u,
                                                 index ? 9u : 3u);
        }
        apply_netplay_local_viewport_aspect(netplay);
        for (int i = 0; i < PSX_MAX_PLAYERS; ++i) {
            if (g_mod_controller_mode_override[i] >= 0)
                player_mode[i] = g_mod_controller_mode_override[i];
        }
        if (g_mod_load_wall_multiplier >= 0 && g_fast_loading_optout) {
            std::fprintf(stdout, "psxrecomp: Fast Loading is off for this title "
                         "(game.toml [runtime] fast_loading_optout)\n");
        } else if (g_mod_load_wall_multiplier >= 0) {
            g_turbo_loads_enabled = 1;
            g_turbo_load_wall_multiplier = g_mod_load_wall_multiplier;
            g_turbo_load_release_frames = g_mod_load_release_frames;
            /* Fast Loading advances the guest at a host rate greater than real
             * time. Keep the canonical SPU/CD stream running, but discard the
             * accelerated presentation-side audio until pacing resumes;
             * otherwise the SDL bridge overflows and the load becomes
             * observably unstable. */
            g_turbo_audio_sink_enabled = g_turbo_load_wall_multiplier > 1;
            if (g_turbo_load_wall_multiplier) {
                std::fprintf(stdout,
                    "psxrecomp: mod selected %dx load acceleration "
                    "(%d release frames)\n",
                    g_turbo_load_wall_multiplier, g_turbo_load_release_frames);
            } else {
                std::fprintf(stdout,
                    "psxrecomp: mod selected uncapped load acceleration "
                    "(%d release frames)\n",
                    g_turbo_load_release_frames);
            }
        }
        return true;
    };
    if (!start_mod_session(net_cfg.enabled)) {
        SDL_Quit();
        return 1;
    }

    /* Re-apply the resolved language to the translation layer. text_xlate_init
     * (at config load) only saw the game.toml default; this folds in the
     * settings.toml override and the launcher's choice. No-op when unchanged. */
    text_xlate_set_language(resolved_language.c_str());

    /* CLI overrides win over config — applied last, before backend/port init.
     * Enables a soak fleet: several instances on distinct ports + renderers,
     * including BIOS instances that have no [game]-block config. */
    if (cli_debug_port >= 0) debug_port      = (uint16_t)cli_debug_port;
    if (cli_renderer   >= 0) g_video_renderer = cli_renderer;
    if (psx_capture_requested()) {
        /* Deterministic single-thread presentation, driver vsync off. */
        /* The capture default is GL; an explicit software selection wins. */
        g_render_thread = 0;
        g_present_thread = 0;
        g_present_thread_pref = 0;
        g_low_latency_input = 0;
        g_video_vsync = 0;
        host_volume_set(100);
    }
    if (cli_window_title)    window_title     = cli_window_title;
    if (cli_memcard_dir) {
        memcard_dir = std::filesystem::path(cli_memcard_dir);
        if (memcard_dir.is_relative())
            memcard_dir = exe_dir_from_argv(argv[0]) / memcard_dir;
        memcard_dir = memcard_dir.lexically_normal();
        memcard1_path.clear();
        memcard2_path.clear();
    }

    /* The BIOS check shows its own box for an image this build was not
     * compiled from and for a setup program; a cancelled picker shows none. */
    const unsigned bios_messages = s_player_message_seq;
    std::filesystem::path resolved_bios =
        resolve_bios_for_runtime(bios_path, argv[0], bios_explicit);
    if (resolved_bios.empty()) {
        std::fprintf(stderr, "psxrecomp: no BIOS selected; exiting.\n");
        /* A setup program links no game and no BIOS code: it cannot start a
         * game at all, whatever BIOS file is chosen. */
        return refuse_start(psx_bios_registry_count == 0 ? "setup_program" : "no_bios",
            "No PlayStation BIOS selected",
            "No PlayStation BIOS was selected, so the game cannot start.",
            bios_messages);
    }
    /* memcard_dir was resolved to its default before the launcher (above). */

    std::string bios_path_str    = resolved_bios.string();
    std::string memcard_dir_str  = memcard_dir.string();
    std::string disc_path_str = s_board_inputs?std::string{}:session_disc_path(resolved_disc);

    struct DiscMenuSession {
        int *selected;
        std::string *mounted;
        std::filesystem::path *resolved;
        std::filesystem::path settings;
    };
    DiscMenuSession disc_menu_session{};

session_reboot:
    /* A replay belongs to the session it started in. */
    replay_frontend_reset();
    s_replay_guest_restored = false;
    g_ovl_session_disc = resolved_disc.string();
    ovl_look_posted_reset();
    /* A new backend/session must not inherit the prior applied settings or
     * a refused live request. Capture its boot baseline again on first read. */
    g_video_boot_valid = false;
    video_res_set_applied(PSX_IR_UNSET, 1000);
    g_video_res_live_failed.store(false);
    g_video_res_live_capable.store(false);
    g_openxr_ready_execution_generation++;
    if (g_openxr_ready_execution_generation == 0)
        g_openxr_ready_execution_generation = 1;
    mod_runtime_set_mounted_disc_resolver(nullptr, nullptr);
    psx_disc_tray_reset_session();
    // Check the untouched base, never a mod's derived private image. Covers
    // CLI, no-launcher, zero-mod builds, and a changed disc on lobby rematch.
    {
        std::string identity_error;
        if (!PSXRecompV4::required_original_disc_matches(resolved_disc, &identity_error)) {
            std::fprintf(stderr, "psxrecomp: %s\n", identity_error.c_str());
            return 1;
        }
    }
    /* Rematch after lobby soft-return re-enters here with updated net_cfg. */
    static int s_emu_session = 0;
    const bool rematch_session = (++s_emu_session > 1);
    std::fprintf(stdout, "psxrecomp runtime: loading BIOS from %s%s\n",
                 bios_path_str.c_str(),
                 rematch_session ? " (rematch)" : "");
    /* Soft-exit longjmps out of device service with a leftover guest clock;
     * rematch must start from cycle 0 or vblanks never fire again. */
    psx_cycles_reset_for_boot();
    starvation_ring_reset();
    present_session_reset();
    /* Rematch ≈ cold start for netplay sim residue a cold peer lacks
     * (pad edges, dig0 latch, tip densify, FMV flags, IRQ resume).
     * Idempotent with BYE teardown; device *_init still runs below. */
    psx_netplay_cold_reset();
    {
        extern uint64_t s_frame_count;
        extern uint32_t g_debug_current_func_addr;
        extern uint32_t g_debug_last_store_pc;
        extern int g_call_unit_depth;
        extern int g_psx_dispatch_depth;
        s_frame_count = 0;
        g_debug_current_func_addr = 0;
        g_debug_last_store_pc = 0;
        /* Soft-exit mid-call can skip the depth restore if the longjmp path
         * was not taken; sticky depth suppresses overlay IRQ delivery and
         * freezes rematch after lockstep armed. */
        g_call_unit_depth = 0;
        g_psx_dispatch_depth = 0;
    }
    /* Cold start activates via resolve_bios_for_runtime before this label.
     * Rematch only rewrites bios_path_str — without re-activate, memory_init
     * loads new ROM bytes against the prior match's linked backend (e.g.
     * SCPH-1001 dump + sticky OPENBIOS) and dig0 never publishes cleanly. */
    {
        const unsigned activate_messages = s_player_message_seq;
        if (!validate_bios_for_launch(std::filesystem::path(bios_path_str))) {
            std::fprintf(stderr, "psxrecomp: BIOS activate failed for %s%s\n",
                         bios_path_str.c_str(),
                         rematch_session ? " (rematch)" : "");
            return refuse_start("bios_mismatch", "PlayStation BIOS could not be used",
                "The PlayStation BIOS could not be made active, so the game "
                "cannot start.\n\n" + bios_path_str,
                activate_messages);
        }
    }
    if (rematch_session) {
        std::fprintf(stdout,
            "psxrecomp: rematch BIOS activated id=%s bundled=%d "
            "deliver_event_ret=0x%x shell_entry=0x%x\n",
            psx_bios_image.image_id ? psx_bios_image.image_id : "?",
            psx_bios_image.image_bundled ? 1 : 0,
            (unsigned)psx_bios_image.deliver_event_ret,
            (unsigned)psx_bios_image.shell_entry_phys);
        std::fflush(stdout);
    }
    memory_init(bios_path_str.c_str());

    if (g_headless_opengl) g_video_renderer = 1;
    if (net_cfg.enabled && !psx_mod_netplay_renderer_allowed(g_video_renderer)) {
        std::fprintf(stderr, "psxrecomp: this title's netplay profile requires OpenGL "
                             "retained textures; select the OpenGL renderer\n");
        return 1;
    }

    /* Vulkan was not compiled in (PSX_ENABLE_VULKAN=OFF or no SDK found).
     * Refuse a vulkan request from ANY source (config / CLI / launcher seed)
     * and fall back to OpenGL, so the window is never created with
     * SDL_WINDOW_VULKAN against an inert backend stub. */
    if (g_video_renderer == 2) {
        std::fprintf(stdout, "psxrecomp: Vulkan renderer is not available in this build "
                             "(PSX_ENABLE_VULKAN=OFF); using OpenGL instead.\n");
        g_video_renderer = 1;
    }

    /* Netplay: CPU VRAM is digest/snap authority. Prefer dual-raster OpenGL
     * (SW@1× + GL@settings SSAA FBO present, never glReadPixels). Vulkan
     * present not yet cpu-auth — fall back to a software window. */
    s_netplay_gl_present = 0;
    s_netplay_sim_native_scale = 0;
    gl_renderer_set_cpu_auth_dual(0);
    if (net_cfg.enabled) {
        s_netplay_sim_native_scale = 1;
        if (g_video_renderer == 1) {
            s_netplay_gl_present = 1;
            g_gl_fbo_present = 1;
            gl_renderer_set_cpu_auth_dual(1);
            gr_set_backend(GR_BACKEND_OPENGL);
            std::fprintf(stdout,
                         "psxrecomp: netplay — dual-raster "
                         "(SW@1x CPU-auth + OpenGL present quality; no FBO readback)\n");
            std::fprintf(stdout,
                         "psxrecomp: renderer backend requested: opengl "
                         "(netplay dual-raster)\n");
        } else if (g_video_renderer == 2) {
            std::fprintf(stdout,
                         "psxrecomp: netplay — Vulkan present not yet CPU-auth; "
                         "using software window (was vulkan)\n");
            g_video_renderer = 0;
            gr_set_backend(GR_BACKEND_SOFTWARE);
            std::fprintf(stdout,
                         "psxrecomp: renderer backend requested: software "
                         "(netplay sim)\n");
        } else {
            gr_set_backend(GR_BACKEND_SOFTWARE);
            std::fprintf(stdout,
                         "psxrecomp: renderer backend requested: software "
                         "(netplay sim)\n");
        }
    } else {
        /* Select the renderer backend BEFORE gpu_init() (which runs gr_init ->
         * the backend's init on the VRAM buffer). Software is the default and
         * the fallback; an unavailable OpenGL backend reverts to software.
         * Ordinary headless has no context and uses software. The explicit
         * hidden-OpenGL mode creates a context below and refuses fallback. */
        const int backend_renderer = g_headless && !g_headless_opengl ? 0 : g_video_renderer;
        gr_set_backend(backend_renderer == 2 ? GR_BACKEND_VULKAN :
                       backend_renderer == 1 ? GR_BACKEND_OPENGL :
                                               GR_BACKEND_SOFTWARE);
        std::fprintf(stdout, "psxrecomp: renderer backend requested: %s%s\n",
                     backend_renderer == 2 ? "vulkan" :
                     backend_renderer == 1 ? "opengl" : "software",
                     g_headless_opengl ? " (hidden context)" :
                     g_headless && g_video_renderer != 0 ? " (headless)" : "");
    }
    gpu_init();
    /* This session's internal resolution: the title's baseline and the
     * player's setting (first boot and rematch alike); the env overrides
     * below still win. */
    session_internal_resolution();
    /* Internal-resolution supersampling (SSAA). Must follow gpu_init.
     * Dual-raster: gr_set_scale(N) arms GL hr FBO @ N× while glb_set_scale
     * keeps SW at 1×. SW-only netplay: force scale 1. Offline: full SSAA. */
    /* Internal resolution preset -> scale (no-op while unset). Match display
     * knows the monitor only once SDL video is up (launcher path); otherwise it
     * is re-resolved from the game window's display before GL context init.
     * PSX_INTERNAL_RESOLUTION (a preset id or a line count) overrides every
     * config layer for one run, like the other validation env overrides: two
     * local netplay peers share one settings.toml but may differ here. */
    if (const char* e = std::getenv("PSX_INTERNAL_RESOLUTION")) {
        int v = 0;
        if (psx_ir_parse(e, &v)) g_video_internal_res_env = v;
        else std::fprintf(stdout, "psxrecomp: PSX_INTERNAL_RESOLUTION=%s not understood "
                          "(native, 720p, 1080p, 1440p, 4k, 5k, 8k, display, or lines)\n", e);
    }
    /* PSX_SUPERSAMPLE (1.0..4.0) and PSX_AA_MODE (off, fxaa, fxaa_hq): one-run
     * overrides of [video] supersample / antialiasing_mode. */
    if (const char* e = std::getenv("PSX_SUPERSAMPLE")) {
        const int m = psx_ss_parse_milli(e);
        if (m) g_video_ss_milli = m;
        else std::fprintf(stdout, "psxrecomp: PSX_SUPERSAMPLE=%s not understood (1.0..4.0)\n", e);
    }
    if (const char* e = std::getenv("PSX_AA_MODE")) {
        if (!std::strcmp(e, "off")) g_video_post_aa_env = GL_POST_AA_OFF;
        else if (!std::strcmp(e, "fxaa")) g_video_post_aa_env = GL_POST_AA_FXAA;
        else if (!std::strcmp(e, "fxaa_hq")) g_video_post_aa_env = GL_POST_AA_FXAA_HQ;
        else std::fprintf(stdout, "psxrecomp: PSX_AA_MODE=%s not understood (off, fxaa, fxaa_hq)\n", e);
    }
    const int effective_ss = display_supersample(nullptr);
    if (!g_video_ss_disable_at_lines && effective_ss != 1000)
        std::fprintf(stdout, "psxrecomp: supersample %.3gx on the internal-resolution target\n",
                     effective_ss / 1000.0);
    apply_internal_resolution(match_display_px_h(nullptr));
    if (g_video_scale < 1) g_video_scale = 1;
    if (const char* e = std::getenv("PSX_DYNRES"))
        g_video_dynres_env = (*e && *e != '0') ? 1 : 0;
    if (const char* e = std::getenv("PSX_DYNRES_MIN")) {
        int v = 0;
        if (psx_ir_parse(e, &v)) g_video_dynres_min_env = v;
        else std::fprintf(stdout, "psxrecomp: PSX_DYNRES_MIN=%s not understood "
                          "(native, 720p, 1080p, 1440p, 4k, 5k, 8k, display, or lines)\n", e);
    }
    {
        /* Per-backend ceiling. OpenGL allocates its hr surface at context init
         * and clamps there to the driver's texture limits and a memory budget
         * (gl_scale_limits.h), so only its compile-time bound applies here.
         * Software keeps a CPU mirror of 1 MiB*S^2 and Vulkan accepts 1..4. */
        const int ceiling = (g_video_renderer == 1) ? GL_MAX_INTERNAL_SCALE
                                                    : SW_MAX_INTERNAL_SCALE;
        if (g_video_scale > ceiling) {
            std::fprintf(stdout, "psxrecomp: supersampling %dx clamped to %dx "
                         "(%s maximum)\n", g_video_scale, ceiling,
                         g_video_renderer == 2 ? "vulkan" : "software");
            g_video_scale = ceiling;
        }
    }
    if (net_cfg.enabled && s_netplay_gl_present && gl_renderer_cpu_auth_dual()) {
        gr_set_scale(g_video_scale);
        if (g_video_scale > 1) {
            std::fprintf(stdout,
                         "psxrecomp: netplay GL present supersampling %dx "
                         "(SW authority stays 1x)\n",
                         g_video_scale);
        }
    } else if (net_cfg.enabled || s_netplay_sim_native_scale) {
        gr_set_scale(1);
        if (g_video_scale > 1) {
            std::fprintf(stdout,
                         "psxrecomp: netplay sim supersampling clamped to 1x "
                         "(settings %dx kept for offline)\n",
                         g_video_scale);
        }
    } else {
        gr_set_scale(g_video_scale);
    }
    /* The scale we asked the backend for. Read it before the reflection below:
     * the GL backend's gr_scale() reports its REAL internal scale, which is
     * still 0/1 until the GL context comes up later, so g_video_scale does not
     * hold the effective factor at this point. */
    const int requested_scale = g_video_scale;
    g_video_requested_scale = requested_scale;
    g_video_scale_applies = !(net_cfg.enabled || s_netplay_sim_native_scale) ||
                            (net_cfg.enabled && s_netplay_gl_present &&
                             gl_renderer_cpu_auth_dual());
    g_video_scale = gr_scale(); /* reflect any clamp / alloc fallback */
    /* This session's look: the title's baseline and the host enhancement
     * mods' requests from start_mod_session's activation, which ran above for
     * the first boot and for a rematch. The env overrides below still win
     * for a validation run. */
    session_host_look();
    if (const char* e = std::getenv("PSX_TEXTURE_FILTER")) {
        g_video_texfilter = std::atoi(e);
        g_video_texfilter_from_env = true;
    }
    gr_set_texture_filter(session_texture_filter(g_mod_texfilter));
    /* Sub-pixel vertex precision + perspective-correct UVs. Both default off;
     * with both off every setter below leaves the tracking caches disabled and
     * the draw path is the faithful integer one, unchanged. */
    /* Env overrides (debug/validation path, like PSX_BIOS_HLE): arm the
     * corrections from process start so free-running (headless) boots can be
     * measured from the first projected vertex — a TCP toggle always arrives
     * after the interesting window. '0' = off, anything else = on. They win
     * over the player's settings too, so an A/B run can switch it off. */
    /* The [video] baseline and the player's PGXP settings, plus any request a
     * title mod's activation recorded (start_mod_session ran above, for the
     * first boot and for a rematch); psx_pgxp_session_arm takes that request,
     * so it cannot outlive this session (pgxp_session.h). */
    PSXPgxpSessionConfig pgxp_cfg{};
    pgxp_cfg.player_geometry_set=g_player_geometry_set;
    pgxp_cfg.player_texture_set=g_player_texture_set;
    pgxp_cfg.video_geometry = g_video_geometry_correction;
    pgxp_cfg.video_texture = g_video_perspective_texturing;
    pgxp_cfg.video_cpu_mode = g_video_pgxp_cpu_mode;
    pgxp_cfg.tolerance = g_video_pgxp_tolerance;
    pgxp_cfg.position_fallback = g_video_pgxp_position_fallback;
    pgxp_cfg.tolerance_set = g_video_pgxp_tolerance_set;
    pgxp_cfg.position_fallback_set = g_video_pgxp_position_fallback_set;
    pgxp_cfg.preserve_projection = g_video_pgxp_preserve_projection;
    pgxp_cfg.mod_only = g_video_pgxp_mod_only;
    /* Precise culling changes guest NCLIP results from host-only shadows, so
     * a netplay match holds it off whatever the settings say. */
    pgxp_cfg.netplay = net_cfg.enabled ? 1 : 0;
    /* The player's CPU-mode choice and precise culling: both are read by
     * psx_pgxp_session_arm alongside the fields above. */
    pgxp_cfg.player_cpu_mode_set = g_player_pgxp_cpu_set,
        pgxp_cfg.player_culling = g_player_pgxp_culling;
    PSXPgxpSessionInputs pgxp_in{};
    const PSXPgxpSessionArm pgxp_arm = psx_pgxp_session_arm(&pgxp_cfg, &pgxp_in);
    if (pgxp_in.env_geometry >= 0) g_video_geometry_correction = pgxp_in.env_geometry;
    if (pgxp_in.env_texture >= 0) g_video_perspective_texturing = pgxp_in.env_texture;
    if (pgxp_in.env_cpu_mode >= 0) g_video_pgxp_cpu_mode = pgxp_in.env_cpu_mode;
    /* PGXP renderer features (G1.14): [video] keys, env overrides. */
    if (const char* e = std::getenv("PSX_PGXP_DEPTH")) g_video_pgxp_depth_buffer = (*e && *e != '0');
    if (const char* e = std::getenv("PSX_PGXP_COLOR")) g_video_pgxp_color_correction = (*e && *e != '0');
    if (const char* e = std::getenv("PSX_PGXP_SEAM")) g_video_pgxp_seam = std::atoi(e);
    gl_renderer_set_pgxp_depth(g_video_pgxp_depth_buffer);
    if (const char* e = std::getenv("PSX_FMV_CHROMA")) g_video_fmv_chroma = (*e && *e != '0');
    gl_renderer_set_fmv_chroma_smoothing(g_video_fmv_chroma);
    if (const char* e = std::getenv("PSX_TEXTURE_LOD")) g_video_texture_lod = std::atoi(e);
    if (const char* e = std::getenv("PSX_ANISO")) g_video_aniso = std::atoi(e);
    gl_renderer_set_texture_lod(g_video_texture_lod, g_video_aniso);
    if (const char* e = std::getenv("PSX_ACCURATE_BLENDING")) g_video_accurate_blending = (*e && *e != '0');
    gl_renderer_set_accurate_blending(g_video_accurate_blending);
    gl_renderer_set_dithering(g_video_dithering);
    gl_renderer_set_pgxp_color_perspective(g_video_pgxp_color_correction);
    gl_renderer_set_pgxp_seam(g_video_pgxp_seam);
    if (const char* e = std::getenv("PSX_PGXP_DEPTH_THRESHOLD")) g_video_pgxp_depth_threshold = (float)std::atof(e);
    gl_renderer_set_pgxp_depth_threshold(g_video_pgxp_depth_threshold);
    /* [video] texture_window_batching A/B (same image, fewer GL draws). */
    if (const char* e = std::getenv("PSX_GL_TEXWIN_BATCH"))
        gl_renderer_set_texture_window_batching((*e && *e != '0') ? 1 : 0);
    /* [video] render_thread A/B; PSX_RENDER_THREAD_FRAMES bounds frames in
     * flight (default 2). */
    g_render_thread_pref = g_render_thread;
    g_present_thread_pref = g_present_thread;
    g_frame_generation_pref = g_frame_generation;
    if (const char* e = std::getenv("PSX_RENDER_THREAD"))
        g_render_thread = (*e && *e != '0') ? 1 : 0;
    if (const char* e = std::getenv("PSX_PRESENT_THREAD"))
        g_present_thread = (*e && *e != '0') ? 1 : 0;
    if (const char* e = std::getenv("PSX_PRESENT_THREAD_SLOTS"))
        g_present_thread_slots = std::atoi(e) > 0 ? std::atoi(e) : 3;
    if (const char* e = std::getenv("PSX_FRAME_GEN"))
        g_frame_generation = 0; /* retired legacy presentation */
    /* PSX_FRAME_GEN_METHOD=redraw|reprojection overrides [video]
     * frame_generation_method for one run. */
    if (const char* e = std::getenv("PSX_FRAME_GEN_METHOD")) {
        if (!std::strcmp(e, "reprojection")) g_frame_generation_method = GL_FG_METHOD_REPROJECTION;
        else if (!std::strcmp(e, "redraw")) g_frame_generation_method = GL_FG_METHOD_REDRAW;
        else if (*e) std::fprintf(stderr, "psxrecomp: PSX_FRAME_GEN_METHOD=%s ignored "
                                  "(redraw|reprojection)\n", e);
    }
    if (const char* e = std::getenv("PSX_RENDER_THREAD_FRAMES"))
        g_render_thread_frames = std::atoi(e) > 0 ? std::atoi(e) : 2;
    /* Scanlines: env override wins over config, same as the corrections above,
     * so a headless/free-run boot can be captured with the effect armed from the
     * first present. PSX_SCANLINES=0/1; PSX_SCANLINE_STRENGTH=0..1. Pushed to the
     * GL renderer, which holds the state and applies it per-draw. */
    if (const char* e = std::getenv("PSX_SCANLINES"))
        g_video_scanlines = (*e && *e != '0');
    if (const char* e = std::getenv("PSX_SCANLINE_STRENGTH")) {
        float s = (float)atof(e);
        if (s >= 0.f && s <= 1.f) g_video_scanline_strength = s;
    }
    gl_renderer_set_scanlines(g_video_scanlines ? 1 : 0,
                              g_video_scanline_strength);
    if (pgxp_arm.geometry || pgxp_arm.texture) {
        std::fprintf(stdout,
                     "psxrecomp: geometry correction %s, perspective texturing %s%s%s%s\n",
                     pgxp_arm.geometry ? "on" : "off",
                     pgxp_arm.texture ? "on" : "off",
                     pgxp_arm.culling ? ", precise culling" : "",
                     pgxp_in.mod_enabled ? " (title mod)" : "",
                     (pgxp_arm.geometry && requested_scale < 2)
                         ? " (needs an internal resolution of 2x or more to be visible)" : "");
    }
    /* Display aspect. Identity at the default 4:3. The present letterbox uses
     * this aspect; native-wide fills it with a genuinely wider frame (no
     * stretch), squash mode stretches the 4:3 frame into it. */
    gl_renderer_set_display_aspect(g_video_aspect_num, g_video_aspect_den);
    vk_renderer_set_display_aspect(g_video_aspect_num, g_video_aspect_den);
    if (g_video_aspect_num * 3 != g_video_aspect_den * 4) {
        /* Hold widescreen off through the BIOS boot (authentic 4:3 logos);
         * the per-frame present path engages it at game entry. */
        g_ws_engaged = false;
        std::fprintf(stdout,
                     "psxrecomp: widescreen %d:%d (%s%s%s; engages at game entry)\n",
                     g_video_aspect_num, g_video_aspect_den,
                     g_ws_native_wide ? "native-wide, present 1:1"
                                      : "GTE X-squash + stretched present",
                     g_ws_anchor_addr ? " + sprite tags" : "",
                     g_ws_hud_sprt ? " + HUD squash" : "");
    }
    /* Present-time screen-colour model (verified-enhancement LUT). Default raw
     * is byte-identical; PSX_SCREEN env overrides this at scanout. */
    gpu_set_screen_kind(g_video_screen);
    if (const int ir = effective_internal_resolution(); ir != PSX_IR_UNSET) {
        const char* lbl = psx_ir_label_for(ir);
        char custom[32];
        if (!lbl) {
            std::snprintf(custom, sizeof custom, "%d lines", ir);
            lbl = custom;
        }
        if (ir == PSX_IR_DISPLAY && requested_scale <= 1)
            std::fprintf(stdout,
                         "psxrecomp: internal resolution %s (reference %d lines): "
                         "measured when the game window opens\n", lbl, g_video_ref_lines);
        else
            std::fprintf(stdout,
                         "psxrecomp: internal resolution %s (reference %d lines): "
                         "%dx requested\n", lbl, g_video_ref_lines, requested_scale);
    }
    if (requested_scale > 1 || g_video_texfilter)
        std::fprintf(stdout,
                     "psxrecomp: supersampling %dx (antialiasing %s, texture filter %s)\n",
                     requested_scale, g_video_aa ? "on" : "off",
                     g_video_texfilter ? "bilinear" : "nearest");
    if (g_video_screen != 0)
        std::fprintf(stdout, "psxrecomp: screen-colour model %s\n",
                     g_video_screen == 1 ? "crt" : g_video_screen == 2 ? "composite"
                                                 : "trinitron");
    dma_init();
    mdec_init();
    timers_init();
    interrupts_init();
    sio_init();
    psx_event_step_conservative_env_init();
    /* Seed per-player device routing from the resolved [controller] config.
     * SDL controller handles are opened later (after SDL_Init); here we only
     * set the PSX-visible connection + pad type so the BIOS sees the right
     * ports during early boot. */
    for (int s = 0; s < PSX_MAX_PLAYERS; ++s) {
        set_player_device(g_players[s], player_device[s], player_mode[s]);
        g_players[s].preferred_instance = player_instance[s]
            ? (SDL_JoystickID)(player_instance[s] - 1) : -1;
        g_players[s].deadzone = player_deadzone[s];
    }
    /* Multitap stays OFF through BIOS boot: SCPH-1070 on port 1 breaks shell /
     * LoadExe pad bring-up for titles that expect a lone digital pad. Offline
     * 3+ player builds arm it after game entry (see vblank path); netplay arms
     * it from psx_netplay when slot_count >= 3. */
    if (net_cfg.enabled) {
        /* Netplay BIOS boot must not mirror per-peer DualShock vs keyboard —
         * that forked dig0 snap sio/pads (baseline ext) on rematch. Session
         * start also re-canonicalizes; seed here so early boot is identical. */
        int np_slots = net_cfg.slot_count;
        if (np_slots < 2) np_slots = 2;
        if (np_slots > PSX_MAX_PLAYERS) np_slots = PSX_MAX_PLAYERS;
        sio_netplay_canonicalize_session_pads(np_slots);
    } else {
        for (int s = 0; s < PSX_MAX_PLAYERS; s++) {
            /* Dev-any-input keeps P1 connected even with no assigned controller so the
             * keyboard / any plugged-in controller can drive port 1 standalone. */
            const bool dev_p1 = (dev_any_input_enabled() && s == 0);
            const int mode = assert_sio_pad_profile(s, dev_p1);
            if (live_pad_mode(s)) sio_reset_dualshock(s);
            else sio_set_pad_type(s, pad_type_boot_for_slot(s,g_players[s],mode), 0x80, 0x80, 0x80, 0x80);
        }
    }
    /* SPU float-shadow gate must be set before spu_init() (which runs
     * spu_shadow_reset()). Default OFF; PSX_AUDIO_SHADOW env overrides. */
    spu_shadow_set_enabled(g_audio_spu_hq ? 1 : 0);
    if (g_audio_spu_hq)
        std::fprintf(stdout, "psxrecomp: SPU float-shadow enabled (verified-enhancement)\n");
    spu_init();
    cdrom_init(disc_path_str.empty() ? NULL : disc_path_str.c_str());

    /* A disc was requested but nothing mounted. cdrom_init() is non-fatal here
     * (BIOS-only targets run with an empty drive on purpose), so without this
     * check the game would boot into an empty drive and render NOTHING -- the
     * "black screen on a .cue that works as a .bin" symptom. The earlier
     * validate_disc_for_launch() pass cannot catch it: identify_disc() reads
     * the data track FILE directly, so a cue whose sheet the mounting reader
     * rejects still shows a green "Disc verified" badge. Report the actual
     * failure instead of leaving the player staring at black. */
    if (!disc_path_str.empty() && !cdrom_has_disc()) {
        const PSXRecompV4::DiscPathResolution r =
            PSXRecompV4::resolve_disc_path(disc_path_str);
        std::string detail =
            "The disc image was found and verified, but the CD-ROM drive could "
            "not mount it, so the game would boot with an empty drive.\n\n"
            "Selected:\n" + disc_path_str;
        if (r.mount != r.picked) detail += "\nMounted as:\n" + r.mount.string();
        if (!r.note.empty())     detail += "\n\n" + r.note;
        detail += "\n\nIf this is a .cue, check that every FILE line it names "
                  "exists next to it; selecting the .bin directly also works.";
        const unsigned mount_messages = s_player_message_seq;
        launcher_warning("Disc Could Not Be Mounted", detail);
        return refuse_start("disc_not_mounted", "Disc Could Not Be Mounted",
                            detail, mount_messages);
    }
    /* Register the roster so the mounted image can still be changed once the
     * game runs (debug server `disc_select`). Take the current index from what
     * actually mounted rather than the requested one: a --disc override can
     * mount an image the persisted index does not name. */
    if (game_discs.size() > 1) {
        std::vector<std::string> roster_storage;
        std::vector<const char*> roster;
        roster_storage.reserve(game_discs.size());
        roster.reserve(game_discs.size());
        for (const auto& d : game_discs)
            roster_storage.push_back(normalize_disc_path_for_launch(d).string());
        for (const auto& s : roster_storage) roster.push_back(s.c_str());
        const int mounted = roster_index_for_disc(game_discs, disc_path_str);
        cdrom_disc_roster_set(roster.data(), (int)roster.size(),
                              mounted >= 0 ? mounted + 1 : selected_disc_index);
        /* A program of a set names its states by set position, also after
         * a disc change while it runs. */
        cdrom_disc_scope_tokens_set(g_program_discs.data(),
                                    (int)g_program_discs.size());
        /* --disc names a disc of the set, but the earlier index derivation is
         * skipped for an override, so selected_disc_index kept its default of
         * 1. That put the savestate disc token at _disc1 whatever was mounted,
         * which is the mix-up savestate_set_disc_scope() exists to prevent. */
        if (mounted >= 0) selected_disc_index = mounted + 1;
        /* A slot may show a state another disc of the set left there; loading
         * it mounts that disc. A recorded input replay restores its baseline
         * from the mounted disc's file, so it sees only that disc. */
        std::vector<int> state_discs;
        if (!g_program_discs.empty()) state_discs=g_program_discs;
        else for (int i = 1; i <= (int)roster.size(); ++i) state_discs.push_back(i);
        savestate_set_disc_roster(state_discs.data(), (int)state_discs.size());
        savestate_set_cross_disc(std::getenv("PSX_DIAGNOSTIC_REPLAY") == nullptr);
    }
    if (game_discs.size() > 1) {
        mod_runtime_set_mounted_disc_resolver(
            [](void) -> const char* { return cdrom_disc_roster_path(cdrom_disc_selected()); },
            [](void) -> int { return cdrom_disc_selected(); });
    }
    disc_menu_session = { &selected_disc_index, &disc_path_str, &resolved_disc,
                          exe_dir_from_argv(argv[0]) / "settings.toml" };
    psx_disc_tray_set_host_hook([](void *ctx, int disc, const char *path) {
        auto &session = *static_cast<DiscMenuSession*>(ctx);
        if (s_replay_terminal_boundary)
            replay_session_checkpoint_at_boundary();
        replay_frontend_shutdown();   /* a replay names one disc */
        *session.selected = disc;
        *session.mounted = path;
        *session.resolved = path;
        auto settings = PSXRecompV4::load_user_settings(session.settings);
        if (!settings.parse_error) {
            settings.disc_index = disc;
            settings.has_disc_index = true;
            settings.disc_path = path;
            settings.has_disc_path = true;
            PSXRecompV4::save_user_settings(session.settings, settings);
        }
        char message[64];
        snprintf(message, sizeof message, "Disc %d inserted", disc);
        host_osd_push(message, 2500);
        /* The warning describes the disc in the drive: read the new disc's
         * serial, and whether its SBI loaded, as the launch does. */
        note_mounted_disc_warning(path, PSXRecompV4::identify_disc(
            path, "", /*expected_crc*/0, /*has_expected_crc*/false,
            /*compute_crc*/false).detected_serial);
    }, &disc_menu_session);
    psx_runtime_menu_set_host(&kRuntimeMenuHost);
    psx_runtime_menu_init();
    for (const auto& route : warm_cd_routes) {
        cdrom_register_warm_route(route.arm_lba, route.lbas.data(),
                                  (int)route.lbas.size(),
                                  route.instant_max_per_frame);
        std::fprintf(stdout,
                     "psxrecomp: warm CD route armed at LBA %d (%zu entries, "
                     "%d sectors/frame)\n",
                     route.arm_lba, route.lbas.size(),
                     route.instant_max_per_frame);
    }
    /* A PAL console's BIOS starts the GPU in PAL; any other disc (or none)
     * starts NTSC. The game's own GP1(08h) writes decide the rate from then
     * on: VBlank, Timer 1 HBlank and host pacing all follow
     * psx_video_timing. Re-derived on every session reboot (disc swap). */
    int power_on_pal = 0;
    if (!disc_path_str.empty()) {
        /* GetID must report the inserted disc's license region (the BIOS CD
         * driver revalidates it mid-game). Derive it from the disc's boot
         * serial via the same disc_identity module the launch check uses. */

        const std::string& expected_serial = g_lnch_expected_serial;
        const uint32_t expected_crc = g_lnch_expected_crc;
        const bool has_crc = g_lnch_has_crc;

        const auto ident = PSXRecompV4::identify_disc(
            disc_path_str, expected_serial, expected_crc,
            has_crc, /*compute_crc*/false);
        note_mounted_disc_warning(disc_path_str, ident.detected_serial);
        if (ident.region == "PAL") {
            cdrom_set_disc_scex("SCEE");
            power_on_pal = 1;
        }
        else if (ident.region == "NTSC-J") cdrom_set_disc_scex("SCEI");
        else if (ident.region == "NTSC-U") cdrom_set_disc_scex("SCEA");
        if (!ident.region.empty())
            std::fprintf(stdout, "psxrecomp: disc region %s (serial %s)\n",
                         ident.region.c_str(), ident.detected_serial.c_str());
        /* The disc and BIOS a replay is played against. */
        replay_identity_set_product(ident.detected_serial.c_str(), disc_path_str.c_str(),
                                    bios_path_str.c_str());
        /* sfex2p-port: by content, so a .chd and the .cue/.bin it came from
         * share replays, and renaming files or editing the cue does not
         * matter. */
        replay_identity_set_content_hasher([](const char* path, uint8_t out[32]) -> int {
            std::string hex_digest, error;
            if (!PSXRecompV4::disc_content_sha256(std::filesystem::u8path(path), hex_digest, &error) ||
                hex_digest.size() != 64)
                return 0;
            for (int i = 0; i < 32; ++i)
                out[i] = (uint8_t)std::stoul(hex_digest.substr((size_t)i * 2, 2), nullptr, 16);
            return 1;
        });
        s_replay_serial = ident.detected_serial;
        s_replay_bios_file = bios_path_str;
        s_replay_product_hashed = s_replay_bios_crc_ok = false;
        s_replay_exe_sha256.clear();
    }

    gpu_set_power_on_video_mode(power_on_pal);
    sync_guest_cadence_to_video_standard();
    /* Arm the text-image guard now that both possible sources are resolved:
     * the local EXE file (dev checkouts) and the disc image (every install). */
    if (game_config_path && !PSX_BOARD_EXTERNAL)
        arm_text_image_guard(text_guard_exe_path, text_guard_load_addr,
                             disc_path_str);
    /* Executable/overlay patches from enabled mods, applied once the guard is
     * armed so a patched image is never mistaken for a divergent one. */
    mod_runtime_enable_disc_patches();
    {
        int divisor = 1; /* default: authentic 1x timing */
        if (disc_speed == "instant") divisor = 0;
        else if (disc_speed == "4x") divisor = 4;
        else if (disc_speed == "2x") divisor = 2;
        if (g_mod_disc_speed_divisor >= 0)
            divisor = g_mod_disc_speed_divisor;
        /* Store for post-BIOS application; boot always runs at 1x so the
         * BIOS disc-init sequence sees correct timing. */
        cdrom_set_game_speed(divisor);
        if (g_mod_disc_instant_rate > 0)
            cdrom_set_instant_rate(g_mod_disc_instant_rate);
        else if (instant_rate > 0)
            cdrom_set_instant_rate(instant_rate);
        if (divisor != 1)
            std::fprintf(stdout, "psxrecomp: disc speed divisor=%d (applied post-BIOS, "
                         "instant budget %d/frame)\n",
                         divisor, cdrom_get_instant_rate());
    }
    /* The programs of a multi-program set share the memory cards. Each keeps
     * them in memory and writes them back, so only one may run at a time
     * (program_set_lock.h). Any failure to establish exclusivity refuses
     * safely. A session reboot finds the lock already held by us. */
    if (!g_program_discs.empty()) {
        std::error_code lock_dir_ec;   /* a first run has no saves folder yet */
        std::filesystem::create_directories(memcard_dir, lock_dir_ec);
    }
    if (!g_program_discs.empty()) {
        const int lock_result=psx_program_set_lock_acquire(memcard_dir_str.c_str());
        if (lock_result < 0)
            return refuse_start("program_set_lock", "Memory cards unavailable",
                "Exclusive access to this game's shared memory cards could not be "
                "established. Check the saves folder's permissions and try again.",
                s_player_message_seq);
        if (lock_result == 0) {
            const unsigned lock_messages = s_player_message_seq;
            launcher_warning("Already running",
                "Another program of this game is running from this folder. They "
                "share the same memory cards, so only one can run at a time.\n\n"
                "Close the other one, then start this one again.");
            return refuse_start("already_running", "Already running", "",
                                lock_messages);
        }
    }

    {
        std::string mc1 = memcard1_path.string();
        std::string mc2 = memcard2_path.string();
        /* A one-slot title (MEMCARD_SLOTS 1) never reads port 2: leave it empty
         * whatever settings.toml or the launcher stored. */
        const bool slot2_on = memcard2_enabled && PSX_MEMCARD_SLOTS >= 2;
        const MemcardSlotConfig slots[2] = {
            { mc1.empty() ? nullptr : mc1.c_str(), !PSX_BOARD_EXTERNAL && memcard1_enabled ? 1 : 0 },
            { mc2.empty() ? nullptr : mc2.c_str(), !PSX_BOARD_EXTERNAL && slot2_on ? 1 : 0 },
        };
        memcard_init_slots(memcard_dir_str.c_str(), slots);
    }
    debug_server_set_shutdown_callback(shutdown_runtime);
    debug_server_apply_request(debug_port);
    if (!rematch_session) {
        std::atexit(memcard_flush_all);
        /* Persist the game's native OPTION settings on any exit path (belt-and-
         * suspenders; save-on-change already persists them live). No-op if not yet
         * armed, so it can't overwrite the saved file with boot defaults. */
        std::atexit(game_options_save_now);
        host_sampler_start();   /* diagnostic history; a no-op without rings */

        /* Heartbeat always on — see freeze_heartbeat.c rationale. */
        freeze_heartbeat_start("psx-runtime");
    } else {

    }
    /* Register game entry_pc for post-BIOS disc speed switch. Fires once when
     * the BIOS hands control to the game EXE — not on the BIOS shell. */
    if (game_entry_pc != 0)
        fntrace_set_game_range(game_entry_pc, 0);

  /* Headless still runs the SPU as a guest-cycle device. Register and prime
   * the pump before the frontend split so deterministic gates exercise the
   * same sample-deadline path as an operator run. Without the cycle-zero
   * prime, the first deadline service establishes a shifted epoch and the
   * headless smoke cannot detect the resulting audio/cutscene regression. */

  if (g_headless) {
    audio_trace_init();
    psx_set_midframe_audio_pump(sdl_audio_pump_midframe);
    spu_set_output_gate(spu_output_suppressed);
    sdl_audio_pump_midframe();
  }

  if (g_headless) {
    if (g_headless_opengl) {
        /* VIDEO only: no audio device, game-controller enumeration or host
         * input sampling. Keep sdl_window null so adaptive sizing and hotkeys
         * cannot use this invisible validation surface as a player window. */
        if (SDL_Init(SDL_INIT_VIDEO) != 0) {
            std::fprintf(stderr, "psxrecomp: hidden OpenGL SDL init failed: %s\n", SDL_GetError());
            return 1;
        }
        configure_core_gl_context_attributes();
        s_headless_gl_window = SDL_CreateWindow("psxrecomp hidden OpenGL validation",
            SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, 640, 480,
            SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL);
        if (!s_headless_gl_window) {
            std::fprintf(stderr, "psxrecomp: hidden OpenGL window failed: %s\n", SDL_GetError());
            SDL_Quit();
            return 1;
        }
        gl_renderer_set_swap_interval(0);
        (void)gl_renderer_set_post_aa(g_video_post_aa);
        gl_renderer_set_bloom(g_video_bloom);
        gl_renderer_set_post_shader(g_video_post_shader.c_str());
        g_gl_active = gl_renderer_init_context(s_headless_gl_window) != 0;
        if (!g_gl_active || gr_backend() != GR_BACKEND_OPENGL ||
            !(SDL_GetWindowFlags(s_headless_gl_window) & SDL_WINDOW_HIDDEN)) {
            std::fprintf(stderr, "psxrecomp: hidden OpenGL validation unavailable; refusing fallback\n");
            if (g_gl_active) gl_renderer_shutdown();
            SDL_DestroyWindow(s_headless_gl_window);
            s_headless_gl_window = nullptr;
            SDL_Quit();
            return 1;
        }
        if (!netplay_cpu_auth_gpu()) g_video_scale = gr_scale();
        gl_renderer_set_interpolation(0, 0, 0, 59.94, 0);
        latency_ring_set_backend("opengl");
        latency_ring_set_present_mode(0);
        std::fprintf(stdout, "psxrecomp: hidden OpenGL headless enabled (backend=opengl hidden=1 audio=0 controllers=0)\n");
    } else {
        std::fprintf(stdout, "psxrecomp: headless frontend enabled\n");
    }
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
    /* Per-monitor DPI awareness, BEFORE any SDL_Init.
     *
     * Without it Windows virtualises everything this process sees: on a
     * 7680x4320 panel at 400% scaling SDL_GetDisplayUsableBounds reports
     * 1920x1032, so the window is clamped to roughly 1376 LOGICAL pixels and
     * opens as a small box, while the desktop compositor then upscales it.
     * The internal render resolution is unaffected -- which is the trap: the
     * game renders at supersampling 16 and the result is thrown away scaling
     * a 1376-wide window up to an 8K display.
     *
     * permonitorv2 makes SDL report physical pixels, so the window sizes
     * against the real panel and the drawable matches it 1:1. */
#ifdef SDL_HINT_WINDOWS_DPI_AWARENESS
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
#endif
#ifdef SDL_HINT_WINDOWS_DPI_SCALING
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_SCALING, "0");
#endif
        const Uint32 flags = psx_capture_requested() ? SDL_INIT_VIDEO
            : SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER;
        if (SDL_Init(flags) != 0) {
            std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
            return refuse_start("video_init", "Game window could not be opened",
                std::string("The video system could not be started, so the game "
                            "cannot start.\n\nSDL_Init: ") + SDL_GetError());
        }
    }
    load_input_config(argv[0]);
    /* The launcher / settings.toml / game.toml deadzone (when set) is the
     * user-facing authority; apply it over the input.ini value here, after
     * load_input_config has read input.ini. */
    if (resolved_deadzone >= 0)
        controller_deadzone = std::max(0, std::min(32767, resolved_deadzone));
    else
        controller_deadzone = kDefaultDeadzoneRaw;
    for (int s = 0; s < PSX_MAX_PLAYERS; ++s) {
        if (player_deadzone[s] >= 0)
            g_players[s].deadzone = std::max(0, std::min(32767, player_deadzone[s]));
        else
            g_players[s].deadzone = controller_deadzone;
    }
    controller_deadzone = g_players[0].deadzone;
    if (!psx_capture_requested())
        refresh_player_devices();  /* open SDL handles to match the player config */

    audio_trace_init();
    /* Unattended capture opens no host audio device; the SPU mix is tapped. */
    if (!psx_capture_requested() && SDL_InitSubSystem(SDL_INIT_AUDIO) == 0) {
        PsxSdlAudioSpec want = {};
        PsxSdlAudioSpec have = {};
        want.freq = g_audio_freq;
        want.format = AUDIO_S16SYS;
        want.channels = 2;
        want.samples = 1024;
        const bool legacy = audio_legacy_mode();
        want.allow_frequency_change = legacy ? 0 : 1;
        if (!legacy)
            want.callback = sdl_drc_callback;  /* pull model: bridge resamples + DRC */
        sdl_audio_device = psx_sdl_audio_open(&want, &have);
        if (sdl_audio_device) {
            if (!legacy) {
                rab_config cfg; rab_config_defaults(&cfg);
                cfg.channels    = 2;
                cfg.source_rate = 44100.0;            /* SPU render rate */
                cfg.host_rate   = (double)have.freq;  /* actual device rate */
                cfg.target_ms   = (double)resolved_audio_buffer_ms;

                {
                    const char *fr = getenv("PSX_X_AUDIO_FAST_RESUME");
                    double ms = 0.0;
                    const bool bad = audio_fast_resume_parse(fr, &ms) != 0;
                    if (bad) ms = 0.0;
                    cfg.fast_resume_ms = ms;
                    char desc[160];
                    audio_fast_resume_describe(ms, cfg.target_ms, desc, sizeof desc);
                    fprintf(stderr, "[audio] PSX_X_AUDIO_FAST_RESUME %s%s\n", desc,
                            bad ? " - bad value ignored" : "");
                }
                if (rab_init(&s_drc, &cfg) == 0) { s_drc_ready = true; ++audio_bridge_inits; }
            }
            g_audio_host_rate = have.freq;
            audio_trace_set_tap_rate(AUDIO_TAP_HOST, (uint32_t)have.freq);
            (void)psx_sdl_audio_resume(sdl_audio_device);
        }
    }
    /* Always register: SPU advance is guest-cycle budgeted and must not
     * depend on a successful host open (Win↔Linux aux/spu fork). Routed
     * through the gated wrapper so turbo mute/sink still apply. */
    psx_set_midframe_audio_pump(sdl_audio_pump_midframe);
    spu_set_output_gate(spu_output_suppressed);
    /* Establish the cycle-zero audio epoch before the first device deadline.
     * Otherwise the first D-1 quiet-prefix service becomes the epoch and shifts
     * every nominal 768-cycle sample boundary. */
    sdl_audio_pump_midframe();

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
    if (g_video_renderer == 2) win_flags |= SDL_WINDOW_VULKAN;
    if (g_hidden_window) {
        win_flags &= ~(Uint32)SDL_WINDOW_SHOWN;
        win_flags |= SDL_WINDOW_HIDDEN;
        g_fullscreen = 0;
    }
    if (psx_capture_requested()) {
        /* The drawable must be exactly the requested size: fixed, no HiDPI. */
        win_flags &= ~(Uint32)SDL_WINDOW_RESIZABLE;
        win_flags &= ~(Uint32)PSX_SDL_WINDOW_HIGH_DENSITY;
        g_video_hidpi_window = 0;
    }
    /* Fullscreen on launch (launcher's tri-state Fullscreen control): 1 =
     * borderless desktop fullscreen (keeps the desktop resolution, letterboxes
     * the image), 2 = exclusive fullscreen (real display-mode change), 0 =
     * windowed. Matches the in-game Alt+Enter / Cmd+Ctrl+F hotkey behaviour. */
    /* Open at the user-chosen window size (default: see window_size.h)
     * instead of the old hardcoded 640x480. The
     * height follows the configured display aspect (4:3 native, wider for the
     * widescreen hack); the present path letterboxes to the same aspect, so
     * the image scales to fill the larger window with no further distortion. */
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
        /* sfex2p-port: the window the title asked for (psx_mod_set_window_aspect)
         * is at least three quarters of the screen's height (a multiple of 8,
         * at least 480), as in the KOF XI PS2 port; at most 95% of the width and
         * of the usable height. A larger size the player chose (launcher window
         * size) is kept. */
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
    if (psx_capture_requested()) {
        int cw = 0, ch = 0;
        psx_capture_size(&cw, &ch);
        if (cw > 0 && ch > 0) { game_w = cw; game_h = ch; }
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
    psx_apply_window_icon(sdl_window, argv[0]);
    s_capture_load_pending = false;
    if (!psx_capture_load_state_path()) {
        psx_capture_begin();
        if (psx_capture_failed()) return 2;
    }
    s_window_fullscreen = {};
    if (psx_window_fullscreen_set(sdl_window, &s_window_fullscreen, g_fullscreen) != 0)
        std::fprintf(stderr, "Fullscreen setup failed: %s\n", SDL_GetError());

    /* No maximise: the default size (window_size.h) leaves a third of the
     * usable height free, so the client plus title bar and borders fits on
     * screen without asking the window manager to fill the work area. */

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
            (ir == PSX_IR_DISPLAY || g_video_ss_disable_at_lines > 0)) {
            const int dh = match_display_px_h(sdl_window);
            const int ss = display_supersample(sdl_window);
            const int s = psx_host_enh_render_scale(ir, g_video_ref_lines,
                dh, GL_MAX_INTERNAL_SCALE, ss, g_video_match_max_lines,
                g_title_scale, g_video_mod_supersample_chosen);
            gr_set_scale(s);
            g_video_requested_scale = s;
            const char *label = psx_ir_label_for(ir);
            std::fprintf(stdout, "psxrecomp: internal resolution %s: "
                         "%d px -> %dx requested (supersample %.3gx)\n",
                         label ? label : "custom", dh, s, ss / 1000.0);
        }
        gl_renderer_set_swap_interval(present_effective_swap_interval()); /* applied at context init */

        /* Dynamic resolution: the surfaces are allocated at the scale above
         * (the ceiling) and the level steps under it (dynres_setup). */

        const bool dbg_live_scale = false;
        const int dbg_start_scale = 1;

        gl_renderer_set_dynamic_resolution(
            ((dynres_requested() || dbg_live_scale) && g_video_scale_applies) ? 1 : 0);
        (void)gl_renderer_set_post_aa(g_video_post_aa);
        gl_renderer_set_bloom(g_video_bloom);
        gl_renderer_set_post_shader(g_video_post_shader.c_str());
        g_gl_active = (gl_renderer_init_context(sdl_window) != 0);
        dynres_setup();
        psx_video_current(&g_video_boot);  /* boot snapshot for restart-only rows */
        recomp_overlay_setup(argv[0], s_picker_game_name, disc_path_str,
                             ctrl_lock_mode, ctrl_lock_device, ctrl_locked_mode);
        if (dbg_live_scale && g_gl_active) {
            if (!dynres_requested()) g_dynres.active = false;
            const int ceil_s = gl_renderer_dynamic_resolution_ceiling();
            if (ceil_s >= 2 && !g_dynres.active)
                (void)gl_renderer_step_internal_scale_now(dbg_start_scale);
            std::fprintf(stdout, "psxrecomp: debug toggles: surfaces at %dx, "
                         "starting at %dx (keys 0-9)\n", ceil_s, dbg_start_scale);
        }

        /* Bezel artwork (Mods): load after the GL context exists. */
        if (!g_bezel_pixels.empty() && g_gl_active) {
            gl_renderer_set_bezel(g_bezel_pixels.data(), g_bezel_pixels_w, g_bezel_pixels_h);
            std::fprintf(stdout, "psxrecomp: bezel artwork %dx%d (title pixels)\n",
                         g_bezel_pixels_w, g_bezel_pixels_h);
        } else if (!g_bezel_path.empty() && g_gl_active) {
            /* A relative artwork path names a file shipped beside the
             * executable (e.g. a title's staged bezels/), so anchor it on the
             * exe directory -- never cwd (see exe_dir_from_argv). An absolute
             * path, such as the builtin bezel's owner-selected resource, is
             * used unchanged. */
            const std::filesystem::path bp = PSXRecompV4::host_resolve(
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
                std::fprintf(stdout, "psxrecomp: bezel artwork %dx%d from %s\n",
                             bw, bh, bp.string().c_str());
            } else {
                std::fprintf(stdout, "psxrecomp: bezel artwork not loaded: %s\n",
                             bp.string().c_str());
            }
        }
        /* sfex2p-port: the window shows the bezel (and the title's HUD layer,
         * e.g. a "Loading..." note) from the start, not black until the
         * game's first frame. */
        if (g_gl_active) gl_renderer_present_blank();
        if (!g_gl_active) {
            gr_set_backend(GR_BACKEND_SOFTWARE);
            gl_renderer_set_cpu_auth_dual(0);
            g_gl_fbo_present = 0;
            s_netplay_gl_present = 0;
            if (net_cfg.enabled) {
                gr_set_scale(1);
                s_netplay_sim_native_scale = 1;
            }
        } else if (net_cfg.enabled || s_netplay_gl_present) {
            /* Dual-raster: FBO present at settings SSAA; SW@1× authority.
             * Scale was applied via s_req_scale before init_gpu_raster. */
            gl_renderer_set_cpu_auth_dual(1);
            g_gl_fbo_present = 1;
            s_netplay_gl_present = 1;
            s_netplay_sim_native_scale = 1;
        }
        /* The GL backend establishes its real internal scale HERE (raster init),
         * which is AFTER the earlier offline `g_video_scale = gr_scale()` sync.
         * Re-sync offline so staging matches. Netplay keeps g_video_scale as
         * the settings preference (equals gr_scale() under dual-raster). */
        if (!netplay_cpu_auth_gpu())
            g_video_scale = gr_scale();
        gl_renderer_set_interpolation(g_frame_interpolation, g_host_refresh_hz,
                                      (double)g_frame_interpolation_fps,
                                      g_frame_period_ms > 0.0
                                          ? 1000.0 / g_frame_period_ms
                                          : 59.94,
                                      g_frame_interpolation_blend);
        gl_renderer_set_interpolation_source(g_frame_interpolation_source);
    }
    /* Vulkan backend: create the instance/device/swapchain on the
     * SDL_WINDOW_VULKAN window. On failure, fall back to software (vkb_init
     * already initialized the software renderer on the shared VRAM array). */
    if (g_video_renderer == 2) {
        vk_renderer_set_present_mode(present_effective_swap_interval());
        g_vk_active = (vk_renderer_init_context(sdl_window) != 0);
        if (!g_vk_active) gr_set_backend(GR_BACKEND_SOFTWARE);
        if (!netplay_cpu_auth_gpu())
            g_video_scale = gr_scale();
    }
    latency_ring_set_backend(g_vk_active ? "vulkan" : g_gl_active ? "opengl" : "software");
    latency_ring_set_present_mode(present_effective_swap_interval());
    /* Title bar shows the clean game title (set at window creation); the active
     * renderer is reported via the debug server / config, not appended here. */

    /* Force OpenGL renderer.
     *
     * History (TombaRecomp/ISSUES.md #6):
     *   1. Originally SDL_RENDERER_ACCELERATED with fallback to software.
     *      Froze "Not Responding" after extended uptime — was thought to
     *      be GPU-driver-side hangs.
     *   2. Switched to SDL_RENDERER_SOFTWARE only. Still froze. Software
     *      renderer goes through Windows GDI; the GDI path hangs the SDL
     *      main thread under heavy emulation load.
     *   3. Bisection: NO_AUDIO+NO_RENDER ran indefinitely (~7+ min, 40k+
     *      frames) but the game never progressed past BIOS boot because
     *      it depends on the renderer being present. NO_AUDIO alone with
     *      software renderer froze at frame 3084 — same as full debug
     *      build. So audio is innocent; software renderer (GDI path) is
     *      the culprit.
     *   4. SDL_HINT_RENDER_DRIVER=opengl + SDL_RENDERER_ACCELERATED.
     *      Ran indefinitely past every prior freeze point. OpenGL driver
     *      uses a different presentation path that doesn't hit the GDI
     *      hang. This is now the default.
     *
     * Note: the freeze became prevalent only after the FMV-speed fix
     * (commit b486c13) raised cycle throughput. Before that, the slower
     * MDEC/DMA workload was below whatever GDI threshold trips the bug. */
    /* The OpenGL force above is a Windows-only workaround for the GDI
     * presentation hang; macOS/Linux have no GDI path, so let SDL choose its
     * native backend (Metal on Apple Silicon). PRESENTVSYNC removes tearing;
     * fall back progressively if a driver can't provide vsync/accel. */
  if (!g_gl_active && !g_vk_active) {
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

    /* Present in a logical space of the configured aspect (640x480 at native
     * 4:3, wider at widescreen aspects; scaled by the supersampling factor so
     * the full internal resolution reaches a large/fullscreen window; SDL
     * still scales and letterboxes to the real output). Identity in the
     * default window when supersampling is off, so native rendering is
     * unchanged. Netplay CPU-auth: always 1× (sim has no hi-res mirror). */
    {
        const int tex_scale = netplay_cpu_auth_gpu() ? 1 : g_video_scale;
        g_logical_w = 480 * g_video_aspect_num * tex_scale / g_video_aspect_den;
        SDL_RenderSetLogicalSize(sdl_renderer, g_logical_w, 480 * tex_scale);
    }
  }

    /* Staging buffer + backing texture preserve the 576-row interlaced PAL
     * canvas, times the supersampling factor. Netplay: 1×. */
    {
        /* The CPU present path only runs above 1x on the software backend
         * (<= SW_MAX_INTERNAL_SCALE); under OpenGL it is native (see
         * active_scale), so an 8K GL scale never sizes this buffer by S^2. */
        int tex_scale = netplay_cpu_auth_gpu() ? 1 : g_video_scale;
        if (tex_scale > SW_MAX_INTERNAL_SCALE) tex_scale = SW_MAX_INTERNAL_SCALE;
        if (!ensure_sdl_pixel_buf_capacity(
                (size_t)640 * tex_scale * PSX_DISPLAY_PRESENT_MAX_HEIGHT *
                tex_scale)) {
            std::fprintf(stderr, "failed to allocate %dx staging buffer\n", tex_scale);
            return refuse_start("video_init", "Game window could not be opened",
                "There was not enough memory for the picture at " +
                std::to_string(tex_scale) + "x internal resolution, so the game "
                "cannot start. Choose a lower resolution.");
        }
    }

  if (!g_gl_active && !g_vk_active) {
    const int tex_scale = netplay_cpu_auth_gpu() ? 1 : g_video_scale;
    if (ensure_sdl_present_texture(
            640 * tex_scale,
            (int)PSX_DISPLAY_PRESENT_MAX_HEIGHT * tex_scale) != 0) {
        std::fprintf(stderr, "SDL_CreateTexture failed: %s\n", SDL_GetError());
        return refuse_start("video_init", "Game window could not be opened",
            std::string("The picture surface could not be created, so the game "
                        "cannot start.\n\nSDL_CreateTexture: ") + SDL_GetError());
    }
  }
    log_present_cadence();
  }

    if (net_cfg.enabled && psx_mod_netplay_requires_texture_banks() &&
        !psx_mod_texture_banks_supported()) {
        std::fprintf(stderr, "psxrecomp: this title's netplay profile requires "
                             "OpenGL retained texture banks; the backend is unavailable\n");
        return 1;
    }
    /* Register vblank presentation callback. */
    gpu_set_vblank_callback(sdl_vblank_present);

    /* Delay-sync LAN (recomp-net). Menu/lobby UI is later work — CLI/env only.
     * Must start after SDL so local pad capture has devices; before the guest
     * fiber so the first vblanks already pump HELLO/START. */
    if (net_cfg.enabled) {
        /* Refuse mismatched / incomplete mounts before opening transport.
         * Launcher already gates create/join; this covers CLI --netplay and
         * any path that skipped the UI verify. */
        {
            const std::filesystem::path disc_check = resolved_disc;
            if (!disc_check.empty()) {

                const std::string expect_serial =
                    expected_serial_for_disc(disc_check, g_lnch_expected_serial);
                const uint32_t expect_crc = g_lnch_expected_crc;
                const bool has_crc = g_lnch_has_crc;

                const PSXRecompV4::NetplayDiscExpect np_expect =
                    netplay_expect_for_disc(disc_check);
                PSXRecompV4::DiscIdentity nid = PSXRecompV4::identify_disc(
                    disc_check, expect_serial, expect_crc, has_crc,
                    /*compute_crc*/ false, &np_expect);
                g_session_disc_fp = nid.disc_fp;
                g_session_netplay_disc_ok = nid.netplay_ok && !nid.disc_fp.empty();
                psx_lobby_set_disc_fp(nid.disc_fp.c_str());
                if (!g_session_netplay_disc_ok) {
                    std::fprintf(stderr,
                        "psxrecomp: netplay refused — disc mount not valid for "
                        "online (%s)\n",
                        nid.netplay_detail.empty()
                            ? "TOC fingerprint missing or policy failed"
                            : nid.netplay_detail.c_str());
                    return refuse_start("netplay_disc", "Disc not valid for online play",
                        "This disc image cannot be used for online play, so the "
                        "match cannot start.\n\n" +
                        (nid.netplay_detail.empty()
                             ? std::string("Its track list could not be read or does "
                                           "not match the disc this build needs.")
                             : nid.netplay_detail));
                }
            } else if (!g_session_netplay_disc_ok || g_session_disc_fp.empty()) {
                std::fprintf(stderr,
                    "psxrecomp: netplay refused — no verified disc TOC "
                    "fingerprint (mount the supported .cue dump)\n");
                return refuse_start("netplay_disc", "Disc not valid for online play",
                    "Online play needs a verified disc image and none is selected, "
                    "so the match cannot start. Select the disc image this build "
                    "needs, with its .cue file.");
            }
        }
        /* Transport role and gameplay slot are independent. An empty peer
         * means this process listens for the first peer, even when the lobby
         * owner was reordered into gameplay slot 1 (Player 2). */
        if (!net_cfg.bind_hostport[0]) {
            std::fprintf(stderr,
                "psxrecomp: netplay refused — empty bind "
                "(bind='%s' peer='%s' session=%u)\n",
                net_cfg.bind_hostport, net_cfg.peer_hostport,
                (unsigned)net_cfg.session_id);
            return refuse_start("netplay_address", "Match could not start",
                "No address to listen on was given for this match, so it "
                "cannot start.");
        }
        /* Resolve which host PlayerInput feeds this peer's net sample.
         * Auto (-1): always prefer dashboard P1 ("PLAYER N / NETPLAY") — that
         * pad is published as lobby local_slot. Seat-card P2/P3… are only used
         * when P1 is empty (legacy same-PC layout). Else sole assigned / P1. */
        if (net_cfg.input_player < 0 || net_cfg.input_player >= PSX_MAX_PLAYERS) {
            const int seat = net_cfg.local_slot;
            int sole = -1, n_assigned = 0;
            for (int i = 0; i < PSX_MAX_PLAYERS; ++i) {
                if (g_players[i].kind == 0) continue;
                ++n_assigned;
                sole = i;
            }
            if (g_players[0].kind != 0)
                net_cfg.input_player = 0;
            else if (seat >= 0 && seat < PSX_MAX_PLAYERS && g_players[seat].kind != 0)
                net_cfg.input_player = seat;
            else if (n_assigned == 1)
                net_cfg.input_player = sole;
            else
                net_cfg.input_player = 0;
        }
        if (net_cfg.slot_count < 2)
            net_cfg.slot_count = game_players >= 2 ? game_players : 2;
        if (net_cfg.slot_count > PSX_MAX_PLAYERS)
            net_cfg.slot_count = PSX_MAX_PLAYERS;
        s_netplay_present_sim_watermark = 0; /* §74: sim restarts per session */
        // LAN has no host-published caps. With content negotiation, require
        // the full portable SHA-256 to agree before either side executes even
        // its first guest frame. Off: no content gate (vanilla sessions).
        net_cfg.content_fingerprint[0] = '\0';
        if (g_netplay_content_negotiation &&
            (net_cfg.transport == 2 || !psx_lobby_match_caps() || !psx_lobby_match_caps()->valid))
            std::snprintf(net_cfg.content_fingerprint, sizeof(net_cfg.content_fingerprint),
                          "%s", PSXRecompV4::mod_runtime_session_plan_fp().c_str());
        // [timing] guest_cycle_scale changes guest timing, so every peer must
        // run the same one. It is a title constant, but fold it into the
        // content gate as a safety net (a peer that differs, e.g. through
        // the test env override, never matches and the session does not
        // start). 1 (faithful) leaves the fingerprint, and vanilla sessions,
        // exactly as before.
        if (psx_guest_cycle_scale_config() != 1u) {
            char tag[9];
            std::snprintf(tag, sizeof tag, "%08x",
                          psx_gcs_session_profile(psx_guest_cycle_scale_config(), g_psx_gcs_batch));
            if (std::strlen(net_cfg.content_fingerprint) != 64)
                std::snprintf(net_cfg.content_fingerprint, sizeof(net_cfg.content_fingerprint),
                              "%s", "0c0c0c0c0c0c0c0c0c0c0c0c0c0c0c0c0c0c0c0c0c0c0c0c0c0c0c0c00000000");
            for (int i = 0; i < 8; ++i) {
                char* d = &net_cfg.content_fingerprint[56 + i];
                auto hv = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
                *d = "0123456789abcdef"[hv(*d) ^ hv(tag[i])];
            }
            std::printf("psxrecomp: netplay requires guest_cycle_scale %u, batch profile %d on every peer\n",
                        psx_guest_cycle_scale_config(), g_psx_gcs_batch != 0);
        }
    }

    if(net_cfg.enabled&&!psx_host_fp_environment_set_default()){
        std::fprintf(stderr,"psxrecomp: canonical simulation FP setup failed\n");return 1;
    }
    /* Initialize CPU state. */
    CPUState cpu;
    std::memset(&cpu, 0, sizeof(cpu));
    /* R3000A load-delay interlock init (Beetle: BACKED_LDWhich=0x20 = no pending
     * load; ReadFudge=0 so the first load gets no fudge). Rest is correctly 0. */
    cpu.ld_which_t = 0x20;
    psx_icache_reset();   /* all I-cache lines cold at reset */

    /* Wire memory function pointers. Guest data loads now route their CPU cycle
     * cost through the faithful load-delay interlock (psx_cyc_load_* in memory.c),
     * so these VALUE accessors are the UNCHARGED psx_read_* — the data-access
     * wait-state is charged once, inside the interlock, never here. */
    cpu.read_word  = psx_read_word;
    cpu.write_word = psx_write_word;
    cpu.read_half  = psx_read_half;
    cpu.write_half = psx_write_half;
    cpu.read_byte  = psx_read_byte;
    cpu.write_byte = psx_write_byte;
    /* (sljit removed 2026-07-15: overlay_sljit_init_helpers wired the JIT-shard
     * host-helper table into cpu here; no shards consume it now.) */

    /* BIOS backend select (CLAUDE.md §0 amendment 2026-07-02): LLE (the
     * recompiled BIOS — default, reference implementation, oracle) vs the
     * opt-in HLE tier (implemented kernel services computed in-runtime, LLE
     * fallback for everything else). Boot always starts at the real reset
     * vector; with the HLE boot-skip on, the tier's dispatch hook intercepts
     * the shell entry one-shot (the boot animation is skipped; kernel init +
     * game EXE load still run in the real recompiled BIOS, unpaced) — this
     * REPLACES the old fast_boot snapshot restore, and fast_boot=true now
     * aliases the boot-skip alone. Env overrides: PSX_BIOS_HLE /
     * PSX_BIOS_HLE_KEEP_INTRO ('0' = off, anything else = on). */
    {
        /* How this session boots. Offline it is the player's choice (the
         * game's game.toml, then settings.toml, then the launcher). The peers
         * of a netplay match must boot the same way, and nothing compares it:
         * a peer whose settings.toml still held bios_hle = true from an older
         * build met a fresh peer on false, the match started (the boot digest
         * at tick 0 is the same in both modes) and the cores forked for good
         * at sim 22. So a match takes all three values from the game's
         * game.toml, which both peers of one build share, and says so to a
         * player who had chosen otherwise. The player's choice is not
         * changed: it applies again offline, also in this process. The two
         * environment variables stay test overrides on top (set them on both
         * peers). */
        NetplayBootMode boot = { bios_hle ? 1 : 0, bios_hle_keep_intro ? 1 : 0,
                                 fast_boot ? 1 : 0 };
        if (net_cfg.enabled) {
            const NetplayBootMode game = { game_bios_hle ? 1 : 0,
                                           game_bios_hle_keep_intro ? 1 : 0,
                                           game_fast_boot ? 1 : 0 };
            if (netplay_boot_mode_settle(&game, &boot)) {
                std::fprintf(stdout, "psxrecomp: %s\n", NETPLAY_BOOT_MODE_NOTICE);
                host_osd_push(NETPLAY_BOOT_MODE_NOTICE, 8000);
            }
        }
        if (const char* e = std::getenv("PSX_BIOS_HLE"))
            boot.bios_hle = (e[0] && e[0] != '0');
        if (const char* e = std::getenv("PSX_BIOS_HLE_KEEP_INTRO"))
            boot.keep_intro = (e[0] && e[0] != '0');
        /* The two axes (kernel-call HLE, boot-skip) have DIFFERENT per-image
         * requirements, so they are decided in ONE pure place —
         * psx_bios_hle_plan(), runtime/src/bios_hle_plan.c. Conflating them
         * broke boot-skip on OpenBIOS: call-HLE needs deliver_event_ret, the
         * boot-skip needs only shell_entry_phys, so refusing the former must
         * not silently cancel the latter. */
        PsxBiosHleRequest req;
        req.bios_hle               = boot.bios_hle;
        req.keep_intro             = boot.keep_intro;
        req.fast_boot              = boot.fast_boot;
        req.have_deliver_event_ret = (psx_bios_image.deliver_event_ret != 0);
        req.have_shell_entry       = (psx_bios_image.shell_entry_phys != 0);
        req.have_game_entry        = (game_entry_pc != 0);
        const PSXModNetplayProfile* boot_profile = psx_mod_netplay_profile();
        if (net_cfg.enabled && boot_profile && boot_profile->skip_bios_intro) {
            req.bios_hle = 0;
            req.keep_intro = 0;
            req.fast_boot = 1;
        }
        const PsxBiosHlePlan plan = psx_bios_hle_plan(req);

        /* Call-HLE is a per-image capability, not just a preference: an image
         * exporting no DeliverEvent anchor (OpenBIOS until validated) declares
         * that axis STRUCTURALLY UNAVAILABLE — servicing B0 events with
         * mismatched semantics wedges the guest in event waits. */
        if (plan.call_hle_denied) {
            std::fprintf(stdout,
                "psxrecomp: bios_hle kernel-call tier unavailable on %s (no "
                "DeliverEvent anchor); kernel calls stay LLE\n",
                psx_bios_image.image_id);
        }
        if (plan.boot_skip_denied) {
            std::fprintf(stdout,
                "psxrecomp: BIOS boot-skip unavailable on %s (no shell entry "
                "anchor); playing the real intro\n",
                psx_bios_image.image_id);
        }
        psx_bios_hle_configure(plan.call_hle, plan.boot_skip);
        std::fprintf(stdout,
                     "psxrecomp: bios_backend=%s  bios_boot=%s  image=%s\n",
                     psx_bios_hle_backend_name(),
                     psx_bios_hle_boot_skip_enabled()
                         ? "HLE (shell skipped)" : "LLE (real intro)",
                     psx_bios_image.image_id ? psx_bios_image.image_id : "?");
    }

    /* R3000A reset state. */
    cpu.pc = 0xBFC00000u;
    cpu.cop0[12] = 0x00400000u; /* SR: BEV=1 (boot exception vectors) */

    /* Host hotkeys: config.ini [KeyMap] next to the exe (VolumeUp/Down).
     * Prefer exe-dir file; if missing, fall back to cwd config.ini so a
     * launcher edit made before config_path was wired still applies. */
    load_host_keymap(argv[0]);

    /* User save states: slots live under
     * <memcard>/<openbios|scph1001|scph5552|...>/ (the booted image's id,
     * PS1B-291), keyed by entry_pc + boot_state integrity
     * (codegen hash/abi/ver). Memory cards stay in the memcard root. */
    if (!game_entry_pc && psx_capture_load_state_path()) {
        std::fprintf(stderr, "psxrecomp capture: --load-state requires a game save-state context\n");
        return 2;
    }
    if (game_entry_pc != 0) {
        char bios_token[32];
        savestate_bios_token_for_image(psx_bios_image.image_id,
                                       psx_bios_image.image_bundled,
                                       bios_token, sizeof(bios_token));

        uint32_t openbios_ws = 0;
        if (const PsxBiosBackend* bundled = psx_bios_bundled()) {
            if (bundled->image)
                openbios_ws = bundled->image->image_wordsum;
        }
        /* Multi-disc sets tag savestates with the disc, inside the existing
         * BIOS directory. A savestate is whole-machine state, so one taken on
         * disc 2 and restored while disc 1 is mounted resumes a guest that
         * believes it is still reading disc 2 -- and nothing in the slot list
         * would say so, because every disc of a set shares one entry_pc, which
         * is the key the slot files already use. Single-disc titles pass 0 and
         * keep their existing filenames untouched.
         *
         * A program of a multi-program set shares the saves folder with the
         * set's other programs, and two of them can share an entry_pc (Rival
         * Schools). Its states take the disc's position in the SET, so they
         * never collide with another program's. */
        savestate_set_disc_scope(
            !g_program_discs.empty()
                ? PSXRecompV4::disc_roster_program_set_position(
                      g_program_discs, selected_disc_index)
                : (game_discs.size() > 1 ? selected_disc_index : 0));
        savestate_configure(memcard_dir.string().c_str(),
                            memory_get_bios_checksum(), game_entry_pc,
                            bios_token, openbios_ws);
        /* PSX_X_INPUT_RECORD / PSX_X_INPUT_REPLAY: before any state load. */
        input_replay_init();
        input_replay_set_quit_handler(live_request_quit);
        (void)inject_full_enabled();   /* its boot line */
        psx_rewind_set_enabled(g_rewind_enabled);
        psx_rewind_set_depth((uint32_t)g_rewind_depth);
        psx_rewind_set_interval((uint32_t)g_rewind_interval);
        psx_rewind_configure(memory_get_bios_checksum(), game_entry_pc);
        /* Capture starts at the first guest vblank after a successful restore. */
        if (const char *lp = psx_capture_load_state_path()) {
            const char *replay_env = std::getenv("PSX_REPLAY_FILE");
            if (g_replay_cli_path || (replay_env && *replay_env)) {
                std::fprintf(stderr, "psxrecomp capture: the replay supplies its own initial state\n");
                return 2;
            }
            if (!savestate_request_load_file_quiet(lp)) {
                std::fprintf(stderr, "psxrecomp capture: cannot stage --load-state '%s'\n", lp);
                return 2;
            }
            s_capture_load_pending = true;
        } else if (const char *ls = std::getenv("PSX_LOAD_SLOT"); ls && *ls) {
            /* Headless slot loads still use the next safe block boundary. */
            char *end = nullptr;
            const long parsed = std::strtol(ls, &end, 10);
            if (!end || *end != '\0' || parsed < 0 || parsed >= SAVESTATE_SLOTS) {
                openxr_ready_record_load_request(
                    -1, "state_load_request_invalid");
                std::fprintf(stderr,
                             "psxrecomp: PSX_LOAD_SLOT=%s ignored (expected 0..%d)\n",
                             ls, SAVESTATE_SLOTS - 1);
            } else {
                const int slot = static_cast<int>(parsed);
                if (psx_netplay_active()) {
                    openxr_ready_record_load_request(
                        slot, "state_load_unavailable_netplay");
                    std::fprintf(stdout,
                        "psxrecomp: PSX_LOAD_SLOT=%d ignored (use the save-state menu after netplay starts)\n",
                        slot);
                } else if (savestate_request_load(slot)) {
                    openxr_ready_record_load_request(slot, nullptr);
                    std::fprintf(stdout, "psxrecomp: PSX_LOAD_SLOT=%d staged\n", slot);
                } else {
                    openxr_ready_record_load_request(
                        slot, "state_load_request_refused");
                    std::fprintf(stderr,
                        "psxrecomp: PSX_LOAD_SLOT=%d could not be staged\n", slot);
                }
            }
        }
    }

    s_replay_cpu = &cpu;
    /* Netplay: refresh RB bios/entry after savestate_configure (start() ran
     * earlier with zeros); guest also sandboxes .pst/.mcd under saves/netplay/. */
    psx_netplay_bind_guest_saves();

    /* Let memory subsystem see SR for cache-isolation checks. */
    memory_set_sr_ptr(&cpu.cop0[12]);

    /* Wire the CAUSE.IP2 mirror. IP2 is combinational on real hardware and has
     * to track (I_STAT & I_MASK) through raises, acks and mask writes; this
     * hands interrupts.c the one location it is allowed to maintain. Also
     * performs the power-on recompute. */
    psx_irq_set_cause_ptr(&cpu.cop0[13]);

    /* Wire debug server to CPU state for register queries. */
    debug_server_set_cpu(&cpu);
    /* Master digests / FRAME_COMMIT for netplay hash_confirm watermark. */
    psx_netplay_bind_cpu(&cpu);
    /* Solo rollback resim self-check (PSX_RB_SELFCHECK=1, offline only). */
    psx_selfcheck_init(&cpu, memory_get_bios_checksum(), game_entry_pc);

    /* The game runs from here: nothing refused this start, and what the
     * launcher's rows said is no longer why anything ended. */
    psx_start_refusal_reset();

    /* Execute. */
    std::fprintf(stdout, "psxrecomp runtime: executing from PC=0x%08X\n", cpu.pc);

    /* Deterministic TCB-scheduler trampoline (carve-out): wraps the top-level
     * dispatch so a cooperative thread switch unwinds here and re-dispatches the
     * target thread, instead of the old per-frame host-fiber recreate. Returns
     * only on the abnormal top-level pc==0 exit; the diagnostic dump below runs
     * exactly as it did for the bare psx_dispatch. (HLE_SCHEDULER_CARVEOUT_PLAN.md)
     *
     * Hidden toggle: PSX_HLE_SCHEDULER=0 reverts to the legacy LLE host-fiber
     * bridge (default 1 = HLE). The trampoline is transparent in LLE mode (the
     * fiber path never longjmps to it). */
    std::fprintf(stdout, "psxrecomp: thread scheduler = %s (PSX_HLE_SCHEDULER)\n",
                 psx_hle_scheduler_enabled() ? "HLE (deterministic TCB)"
                                             : "LLE (host fibers)");
    std::fflush(stdout);

    /* General control-flow parity trace (parity_trace.h). Armed from boot via
     * PSX_PARITY_TRACE=1 so the pre-divergence window is always covered (never
     * arm-then-time). Watched TCB / freeze trigger / watch words are env-tunable;
     * defaults target the MMX6 cutscene→gameplay wedge (thread1 0xA000E35C,
     * trigger dispatch 0x800CD3F8, watch the handshake flag + state struct). */
    if (const char* pt = std::getenv("PSX_PARITY_TRACE"); pt && pt[0] && pt[0] != '0') {
        auto envhex = [](const char* k, uint32_t dflt) -> uint32_t {
            const char* v = std::getenv(k);
            return (v && v[0]) ? (uint32_t)std::strtoul(v, nullptr, 0) : dflt;
        };
        uint32_t tcb     = envhex("PSX_PARITY_TCB",     0xA000E35Cu);
        uint32_t trigger = envhex("PSX_PARITY_TRIGGER", 0x800CD3F8u);
        uint32_t watch[PARITY_WATCH_MAX] = {
            0x801FEB78u, /* thread1 stack saved-ra slot */
            0x8006D9ACu, /* handshake flag (setter target) */
            0x800CD3F8u, /* cutscene state struct: outer/sub */
            0x800CD3FCu, /* countdown */
            0x800CD404u, /* done flag region */
            0x800200F4u, /* func_8002000C resume point */
        };
        int wc = PARITY_WATCH_MAX;
        if (const char* wl = std::getenv("PSX_PARITY_WATCH"); wl && wl[0]) {
            wc = 0; std::string s(wl); size_t p = 0;
            while (p < s.size() && wc < PARITY_WATCH_MAX) {
                size_t c = s.find(',', p);
                std::string tok = s.substr(p, c == std::string::npos ? c : c - p);
                if (!tok.empty()) watch[wc++] = (uint32_t)std::strtoul(tok.c_str(), nullptr, 0);
                if (c == std::string::npos) break; p = c + 1;
            }
        }
        parity_trace_config(tcb, trigger, 0x88u, 0x00u, watch, wc);
        parity_trace_arm(1);
        std::fprintf(stdout, "psxrecomp: parity trace ARMED tcb=0x%08X trigger=0x%08X (%d watch)\n",
                     tcb, trigger, wc);
        std::fflush(stdout);
    }

    /* Device-event cycle ring (device_trace.h): armed from boot under the same
     * PSX_PARITY_TRACE gate, or PSX_DEVTRACE=1 standalone. Captures every
     * CD/DMA/timer/VBlank/SIO/SPU IRQ raise with its guest cycle for the
     * cross-process device-timing diff (tools/devtrace_diff.py). */
    {
        const char* pt = std::getenv("PSX_PARITY_TRACE");
        const char* dt = std::getenv("PSX_DEVTRACE");
        if ((pt && pt[0] && pt[0] != '0') || (dt && dt[0] && dt[0] != '0')) {
            device_trace_arm(1);
            std::fprintf(stdout, "psxrecomp: device-event trace ARMED\n");
            std::fflush(stdout);
        }
    }

    /* CPU/device/renderer setup and overlay-cache joins above have completed.
     * Install initialized capabilities before transport or guest execution. */
    if(net_cfg.enabled&&!psx_return_to_lobby_requested()){
        const PsxBiosBackend *builtin_bios=nullptr;
        for(uint32_t i=0;i<psx_bios_builtin_registry_count;++i)
            if(psx_bios_active==psx_bios_builtin_registry[i])builtin_bios=psx_bios_active;
        const uint32_t initialized=(cpu.read_word&&cpu.write_word&&cpu.read_half&&cpu.write_half&&
            cpu.read_byte&&cpu.write_byte)?psx_host_compiled_backend():0u;
        std::string host_error;
        const bool host_ok=psx_install_required_host_profile(net_cfg,initialized,builtin_bios,
            g_gl_active?1:(g_vk_active?2:0),psx_mod_texture_banks_supported(),host_error);
        const int nrc=host_ok?psx_netplay_start(&net_cfg):-7;
        if(nrc){
            static char host_reason[256];
            std::snprintf(host_reason,sizeof host_reason,"%s",host_ok?netplay_start_failure(nrc,net_cfg):host_error.c_str());
            psx_lobby_set_last_error(host_reason);
            std::fprintf(stderr,"psxrecomp: netplay refused: %s\n",host_reason);
            if(!g_netplay_from_lobby)return 1;
            netplay_soft_exit("netplay_host_profile_start_failed");
            g_netplay_exit_reason_text=host_reason;
        }else apply_netplay_local_viewport_aspect(net_cfg.enabled);
    }

    /* Delay-sync: do not free-run boot while HELLO/START is in flight.
     * Park until tick 0 pads are published, then enter the guest. */
    if (psx_netplay_active()) {
        SDL_PumpEvents();
        SDL_FlushEvent(SDL_QUIT);
        std::printf("psxrecomp: netplay waiting for peer START + tick-0 admit…\n");
        std::fflush(stdout);
        netplay_barrier_admit(-1);
        if (psx_return_to_lobby_requested())
            goto soft_return_lobby;
        std::string settled_error;
        if(!psx_log_required_host_profile_settled(psx_get_cycle_count(),psx_netplay_sim_tick(),settled_error)){
            std::fprintf(stderr,"psxrecomp: netplay refused: %s\n",settled_error.c_str());
            if(!g_netplay_from_lobby)return 1;
            netplay_soft_exit("netplay_host_profile_unsettled");
            goto soft_return_lobby;
        }
        netplay_host_present_uncap();
        /* Idle-skip advances guest cycles without CD/device aging in lockstep —
         * force off so both peers share the same CD FSM (dig_c folds CD). */
        {
            extern int g_idle_skip_enabled;
            if (g_idle_skip_enabled != 0) {
                g_idle_skip_enabled = 0;
                std::printf("psxrecomp: netplay — idle_skip forced off\n");
                std::fflush(stdout);
            }
        }
        g_auto_skip_fmv = 0;
        std::printf("psxrecomp: netplay lockstep armed (sim_tick=%u, vsync off)\n",
                    (unsigned)psx_netplay_sim_tick());
        std::fflush(stdout);
        /* Rematch: dump sticky guards once before guest entry (soft-exit can
         * leave device_service / call_unit elevated if a path skipped the
         * longjmp fixup). */
        if (rematch_session) {
            extern int psx_in_device_service;
            extern int g_call_unit_depth;
            char stall[96];
            uint32_t sim = 0;
            int lead = 0;
            stall[0] = '\0';
            psx_netplay_admit_wait_info(stall, sizeof(stall), &sim, &lead);
            std::fprintf(stderr,
                "psxrecomp: rematch enter-guest sim=%u stall=%s lead=%d "
                "device_svc=%d call_unit=%d cyc=%llu\n",
                (unsigned)sim, stall[0] ? stall : "-", lead,
                psx_in_device_service, g_call_unit_depth,
                (unsigned long long)psx_get_cycle_count());
            std::fflush(stderr);
        }
    }

    /* A match whose start failed has no session and must not run the guest.
     * Go back to the room; do not boot the game offline. */
    if (psx_return_to_lobby_requested() && g_netplay_from_lobby)
        goto soft_return_lobby;
    psx_scheduler_run(&cpu);
    if (psx_return_to_lobby_requested() && g_netplay_from_lobby)
        goto soft_return_lobby;

    /* If we reach here, all execution completed without MMIO abort.
     * During normal operation the guest runs an infinite main loop and the
     * top-level psx_dispatch NEVER returns. Reaching this point means the
     * outermost trampoline loop saw cpu->pc == 0 (some jr/tail-transfer
     * published a null PC) — an abnormal boot exit. Dump the always-on
     * fntrace ring tail (last dispatch chain) to a JSON artifact so we can
     * see exactly which targets led to the null PC. (CLAUDE.md ring-buffer
     * model: consume the always-on ring after the fact, not arm-and-time.) */
    {
        FILE* tf = std::fopen("psx_cps_exit_trace.json", "wb");
        if (tf) {
            std::fprintf(tf, "{\n  \"final_pc\": \"0x%08X\",\n  \"final_ra\": \"0x%08X\",\n"
                            "  \"final_sp\": \"0x%08X\",\n  \"fntrace_seq\": %llu,\n  \"tail\": [\n",
                         cpu.pc, cpu.gpr[31], cpu.gpr[29],
                         (unsigned long long)g_fntrace_seq);
            uint64_t seq = g_fntrace_seq;
            uint32_t n = seq < 128u ? (uint32_t)seq : 128u;
            for (uint32_t i = 0; i < n; i++) {
                uint64_t idx = seq - n + i;
                const FntraceEntry* e = &g_fntrace_ring[idx % FNTRACE_RING_CAP];
                std::fprintf(tf,
                    "    {\"seq\":%llu,\"frame\":%u,\"target\":\"0x%08X\",\"ra\":\"0x%08X\","
                    "\"sp\":\"0x%08X\",\"a0\":\"0x%08X\",\"a1\":\"0x%08X\"}%s\n",
                    (unsigned long long)idx, e->frame, e->target, e->ra, e->sp,
                    e->a0, e->a1, (i + 1 < n) ? "," : "");
            }
            std::fprintf(tf, "  ],\n  \"stack\": [\n");
            uint32_t sbase = (cpu.gpr[29] - 0x40u) & ~3u;
            for (int w = 0; w < 40; w++) {
                uint32_t a = sbase + (uint32_t)w * 4u;
                uint32_t v = cpu.read_word(a);
                std::fprintf(tf, "    {\"addr\":\"0x%08X\",\"val\":\"0x%08X\"}%s\n",
                             a, v, (w < 39) ? "," : "");
            }
            std::fprintf(tf, "  ]\n}\n");
            std::fclose(tf);
        }
    }

    /* Diagnostic: the guest published a null PC at the top level (abnormal). With
     * PSX_EXIT_HALT set, halt-and-serve here instead of shutting down so the
     * still-loaded overlays + full guest state are live-inspectable over TCP. */
    { const char *e = std::getenv("PSX_EXIT_HALT");
      if (e && e[0] && e[0] != '0') {
          extern void psx_fatal_halt(const char *reason);
          psx_fatal_halt("top-level dispatch returned PC=0 (abnormal boot exit — inspect live)");
      }
    }

    std::fprintf(stdout, "psxrecomp runtime: execution completed, PC=0x%08X\n", cpu.pc);
    { extern uint64_t g_slice_fired, g_slice_irq_taken, g_dirty_ram_insns_run;
      extern uint32_t g_slice_exit_pc, g_slice_exit_reason, g_slice_exit_iter;
      extern uint32_t g_slice_exit_dispatchable, g_slice_exit_dirty, g_slice_exit_in_text, g_slice_exit_want;
      std::fprintf(stdout, "psxrecomp runtime: [slice diag] slice_fired=%llu slice_irq_taken=%llu dirty_insns=%llu exit_pc=0x%08X reason=%u iter=%u dispatchable=%u dirty=%u in_text=%u want=%u\n",
                   (unsigned long long)g_slice_fired, (unsigned long long)g_slice_irq_taken,
                   (unsigned long long)g_dirty_ram_insns_run, g_slice_exit_pc, g_slice_exit_reason,
                   g_slice_exit_iter, g_slice_exit_dispatchable, g_slice_exit_dirty,
                   g_slice_exit_in_text, g_slice_exit_want); }

    shutdown_runtime();
    if (g_gl_active) gl_renderer_shutdown();
    SDL_DestroyTexture(sdl_texture);   /* NULL-safe in GL mode */
    SDL_DestroyRenderer(sdl_renderer); /* NULL-safe in GL mode */
    SDL_DestroyWindow(sdl_window);
    SDL_DestroyWindow(s_headless_gl_window);
    s_headless_gl_window = nullptr;
    SDL_Quit();

    return 0;

soft_return_lobby:
    /* Netplay soft-exit: tear down the match, keep the lobby seat, and reopen
     * the launcher on the LOBBY room so every peer can rematch. */
    teardown_game_session_keep_lobby();
    PSXRecompV4::mod_runtime_end_netplay();

    psx_lobby_disconnect();
    SDL_Quit();
    return 0;
}
