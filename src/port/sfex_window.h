/* sfex2p-port: tamano de la ventana, pantalla completa, resolucion interna y VSync. Solo para
 * sfex_host.cpp y sfex_settings.cpp. */
#ifndef SFEX_WINDOW_H
#define SFEX_WINDOW_H
#include <cmath>
#include <cstdlib>
#include "sfex_sdl.h"

/* --- resolucion interna: un factor, o la altura que se quiere en pixeles --- */
#define PSX_IR_UNSET     0
#define PSX_IR_NATIVE    1
#define PSX_IR_DISPLAY  (-1)
#define PSX_IR_AUTO     (-2)
#define PSX_IR_DEFAULT_REF_LINES 240
#define PSX_IR_MAX_SCALE 32
#define PSX_IR_SCALE_BASE (-100)
#define PSX_IR_SCALE(scale) (PSX_IR_SCALE_BASE - (scale))
#define PSX_IR_MIN_LINES 2
#define PSX_IR_MAX_LINES 8640
typedef struct PsxIrPreset {
    const char *id;
    const char *label;
    int         value;
} PsxIrPreset;
static const PsxIrPreset k_psx_ir_presets[] = {
    { "1x", "1x (Native)", PSX_IR_SCALE(1) },
    { "2x", "2x", PSX_IR_SCALE(2) },
    { "3x", "3x", PSX_IR_SCALE(3) },
    { "4x", "4x", PSX_IR_SCALE(4) },
    { "5x", "5x", PSX_IR_SCALE(5) },
    { "6x", "6x", PSX_IR_SCALE(6) },
    { "7x", "7x", PSX_IR_SCALE(7) },
    { "8x", "8x", PSX_IR_SCALE(8) },
    { "9x", "9x", PSX_IR_SCALE(9) },
    { "10x", "10x", PSX_IR_SCALE(10) },
    { "11x", "11x", PSX_IR_SCALE(11) },
    { "12x", "12x", PSX_IR_SCALE(12) },
    { "13x", "13x", PSX_IR_SCALE(13) },
    { "14x", "14x", PSX_IR_SCALE(14) },
    { "15x", "15x", PSX_IR_SCALE(15) },
    { "16x", "16x", PSX_IR_SCALE(16) },
    { "17x", "17x", PSX_IR_SCALE(17) },
    { "18x", "18x", PSX_IR_SCALE(18) },
    { "19x", "19x", PSX_IR_SCALE(19) },
    { "20x", "20x", PSX_IR_SCALE(20) },
    { "21x", "21x", PSX_IR_SCALE(21) },
    { "22x", "22x", PSX_IR_SCALE(22) },
    { "23x", "23x", PSX_IR_SCALE(23) },
    { "24x", "24x", PSX_IR_SCALE(24) },
    { "25x", "25x", PSX_IR_SCALE(25) },
    { "26x", "26x", PSX_IR_SCALE(26) },
    { "27x", "27x", PSX_IR_SCALE(27) },
    { "28x", "28x", PSX_IR_SCALE(28) },
    { "29x", "29x", PSX_IR_SCALE(29) },
    { "30x", "30x", PSX_IR_SCALE(30) },
    { "31x", "31x", PSX_IR_SCALE(31) },
    { "32x", "32x", PSX_IR_SCALE(32) },
    { "native",  "Native",        PSX_IR_NATIVE  },
    { "720p",    "720p",          720            },
    { "1080p",   "1080p",         1080           },
    { "1440p",   "1440p",         1440           },
    { "4k",      "4K",            2160           },
    { "5k",      "5K",            2880           },
    { "8k",      "8K",            4320           },
    { "display", "Match display", PSX_IR_DISPLAY },
    { "auto",    "Auto",          PSX_IR_AUTO    },
};
#define PSX_IR_PRESET_COUNT ((int)(sizeof(k_psx_ir_presets) / sizeof(k_psx_ir_presets[0])))
static inline int psx_ir_lower_eq(const char *a, const char *b) {
    for (; *a && *b; a++, b++) {
        char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a - 'A' + 'a') : *a;
        if (ca != *b) return 0;
    }
    return *a == 0 && *b == 0;
}
static inline int psx_ir_is_scale(int value) {
    return value <= PSX_IR_SCALE(1) && value >= PSX_IR_SCALE(PSX_IR_MAX_SCALE);
}
static inline int psx_ir_is_auto(int value) { return value == PSX_IR_AUTO; }
static inline int psx_ir_ceiling(int value) {
    return value == PSX_IR_AUTO ? PSX_IR_DISPLAY : value;
}
static inline int psx_ir_parse(const char *s, int *out) {
    if (!s || !*s) return 0;
    for (int i = 0; i < PSX_IR_PRESET_COUNT; i++)
        if (psx_ir_lower_eq(s, k_psx_ir_presets[i].id)) { *out = k_psx_ir_presets[i].value; return 1; }
    long v = 0;
    const char *p = s;
    while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; if (v > PSX_IR_MAX_LINES) return 0; }
    if (p == s || *p) return 0;
    if (v < PSX_IR_MIN_LINES) return 0;
    *out = (int)v;
    return 1;
}
static inline const char *psx_ir_id_for(int value) {
    for (int i = 0; i < PSX_IR_PRESET_COUNT; i++)
        if (k_psx_ir_presets[i].value == value) return k_psx_ir_presets[i].id;
    return NULL;
}
static inline const char *psx_ir_label_for(int value) {
    for (int i = 0; i < PSX_IR_PRESET_COUNT; i++)
        if (k_psx_ir_presets[i].value == value) return k_psx_ir_presets[i].label;
    return NULL;
}
static inline int psx_ir_scale_for(int value, int ref_lines, int display_px_h) {
    if (psx_ir_is_scale(value)) return PSX_IR_SCALE_BASE - value;
    if (ref_lines < 1) ref_lines = PSX_IR_DEFAULT_REF_LINES;
    value = psx_ir_ceiling(value);
    int target;
    if (value == PSX_IR_DISPLAY) target = display_px_h;
    else if (value >= PSX_IR_MIN_LINES) target = value;
    else return 1;
    if (target <= ref_lines) return 1;
    return (target + ref_lines - 1) / ref_lines;
}
static inline int psx_resolve_internal_scale(int value, int ref_lines,
                                             int display_px_h, int s_max) {
    int s = psx_ir_scale_for(value, ref_lines, display_px_h);
    if (s_max >= 1 && s > s_max) s = s_max;
    return s < 1 ? 1 : s;
}
#define PSX_SS_MILLI_MIN 1000
#define PSX_SS_MILLI_MAX 4000
static inline int psx_ss_milli_clamp(int m) {
    return m < PSX_SS_MILLI_MIN ? PSX_SS_MILLI_MIN
         : m > PSX_SS_MILLI_MAX ? PSX_SS_MILLI_MAX : m;
}
static inline int psx_resolve_internal_scale_ss(int value, int ref_lines,
                                                int display_px_h, int s_max,
                                                int ss_milli) {
    ss_milli = psx_ss_milli_clamp(ss_milli);
    value = psx_ir_ceiling(value);
    if (ss_milli != PSX_SS_MILLI_MIN) {
        if (value == PSX_IR_DISPLAY) {
            if (display_px_h > 0)
                display_px_h = (int)(((long long)display_px_h * ss_milli + 999) / 1000);
        } else if (value >= PSX_IR_MIN_LINES) {
            long long t = ((long long)value * ss_milli + 999) / 1000;
            value = t > 4LL * PSX_IR_MAX_LINES ? 4 * PSX_IR_MAX_LINES : (int)t;
        }
    }
    return psx_resolve_internal_scale(value, ref_lines, display_px_h, s_max);
}
static inline int psx_resolve_internal_scale_ss_cap(int value, int ref_lines,
        int display_px_h, int s_max, int ss_milli, int max_display_lines) {
    int s = psx_resolve_internal_scale_ss(value, ref_lines, display_px_h, s_max, ss_milli);
    if (psx_ir_ceiling(value) == PSX_IR_DISPLAY && max_display_lines > 0) {
        int cap = psx_resolve_internal_scale(max_display_lines, ref_lines, 0, s_max);
        if (s > cap) s = cap;
    }
    return s;
}

/* --- ventana --- */
#define PSX_WINDOW_NATIVE_LINES 240
#define PSX_WINDOW_DEFAULT_HEIGHT_NUM 2
#define PSX_WINDOW_DEFAULT_HEIGHT_DEN 3
#define PSX_WINDOW_MIN_WIDTH 640
static inline void psx_window_size(int* w, int* h, int num, int den,
                                   int have_bounds, int bounds_w, int bounds_h) {
    int width = *w;
    if (width <= 0) {
        int scale = 2;
        if (have_bounds) {
            scale = (bounds_h * PSX_WINDOW_DEFAULT_HEIGHT_NUM) /
                    (PSX_WINDOW_DEFAULT_HEIGHT_DEN * PSX_WINDOW_NATIVE_LINES);
            if (scale < 2) scale = 2;
        }
        width = PSX_WINDOW_NATIVE_LINES * scale * num / den;
    }
    if (width < PSX_WINDOW_MIN_WIDTH) width = PSX_WINDOW_MIN_WIDTH;
    if (have_bounds) {
        if (width > bounds_w)             width = bounds_w;
        if (width * den / num > bounds_h) width = bounds_h * num / den;
    }
    *w = width;
    *h = width * den / num;
}

struct PsxWindowFullscreen {
    int mode = 0;
    int x = 0, y = 0, width = 0, height = 0;
    bool maximized = false;
    bool bordered = true;
    bool resizable = true;
    bool cursor_visible = true;
};
static inline int psx_window_fullscreen_set(SDL_Window* window,
                                           PsxWindowFullscreen* state, int mode)
{
    if (!window || !state || mode < 0 || mode > 2) return -1;
    if (state->mode == mode) return 0;
    if (state->mode == 0) {
        const auto flags = SDL_GetWindowFlags(window);
        state->maximized = (flags & SDL_WINDOW_MAXIMIZED) != 0;
        state->bordered = (flags & SDL_WINDOW_BORDERLESS) == 0;
        state->resizable = (flags & SDL_WINDOW_RESIZABLE) != 0;
        if (state->maximized) {
            SDL_RestoreWindow(window);
            SDL_SyncWindow(window);
        }
        SDL_GetWindowPosition(window, &state->x, &state->y);
        SDL_GetWindowSize(window, &state->width, &state->height);
        state->cursor_visible = SDL_CursorVisible();
    }
    SDL_Rect desktop{};
    const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
    if (mode == 1 && (!display || !SDL_GetDisplayBounds(display, &desktop))) return -1;
    SDL_DisplayMode exclusive{};
    if (mode == 2) {
        const SDL_DisplayMode* current = SDL_GetDesktopDisplayMode(display);
        if (!current || !SDL_GetClosestFullscreenDisplayMode(display, current->w,
                current->h, current->refresh_rate, true, &exclusive)) return -1;
        if (const char *text = std::getenv("PSX_EXCLUSIVE_REFRESH_HZ")) {
            const double hz = std::atof(text);
            SDL_DisplayMode requested{};
            if (hz >= 30.0 && hz <= 1000.0 &&
                SDL_GetClosestFullscreenDisplayMode(display, current->w, current->h,
                    (float)hz, true, &requested) &&
                requested.w == current->w && requested.h == current->h &&
                std::fabs((double)requested.refresh_rate - hz) <= hz * 0.002)
                exclusive = requested;
        }
    }
    if (!SDL_SetWindowFullscreen(window, false)) return -1;
    if (!SDL_SetWindowFullscreenMode(window, mode == 2 ? &exclusive : nullptr)) return -1;
    SDL_RestoreWindow(window);
    SDL_SyncWindow(window);
    if (mode == 1) {
#if defined(_WIN32)
        SDL_SetWindowBordered(window, SDL_FALSE);
        SDL_SetWindowResizable(window, SDL_FALSE);
        SDL_SetWindowPosition(window, desktop.x, desktop.y);
        SDL_SetWindowSize(window, desktop.w, desktop.h + 1);
        SDL_SyncWindow(window);
#else
        if (!SDL_SetWindowFullscreen(window, true)) return -1;
#endif
    } else {
        SDL_SetWindowBordered(window, state->bordered ? SDL_TRUE : SDL_FALSE);
        SDL_SetWindowResizable(window, state->resizable ? SDL_TRUE : SDL_FALSE);
        SDL_SetWindowSize(window, state->width, state->height);
        SDL_SetWindowPosition(window, state->x, state->y);
        if (mode == 2) {
            if (!SDL_SetWindowFullscreen(window, true)) return -1;
        } else if (state->maximized) {
            SDL_MaximizeWindow(window);
        }
    }
    state->mode = mode;
    if (mode || !state->cursor_visible) SDL_HideCursor();
    else SDL_ShowCursor();
    return 0;
}

static inline int psx_present_sync_interval(int requested, int blocked,
                                           double guest_hz, double host_hz) {
    if (blocked || (requested != 1 && requested != -1))
        return 0;
    if (!(guest_hz > 0.0) || !(host_hz > 0.0))
        return 0;
    return host_hz >= guest_hz * 0.98 ? requested : 0;
}

static inline int psx_vsync_to_launcher(int value) {
#ifdef RECOMP_LAUNCHER_HAS_VSYNC_VRR
    if (value == 2) return 4;
#endif
    return value == 0 ? 2 : value == -1 ? 3 : 1;
}
static inline int psx_vsync_from_launcher(int value, int previous) {
#ifdef RECOMP_LAUNCHER_HAS_VSYNC_VRR
    if (value == 4) return 2;
#endif
    if (previous == 2 && value == psx_vsync_to_launcher(previous)) return previous;
    return value == 2 ? 0 : value == 3 ? -1 : 1;
}
#endif
