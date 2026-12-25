/* sfex2p-port: pausa, velocidad, quien dibuja encima y ajustes de video que se cambian jugando
 * (sfex_overlay.c), y lo que el menu F1 (src/menu) y el programa se piden entre si. */
#ifndef SFEX_OVERLAY_H
#define SFEX_OVERLAY_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

struct MenuInfo;
struct MenuDevices;

/* --- pausa, velocidad y dibujos encima --- */
int  psx_host_pause_push(const char *reason);
void psx_host_pause_pop(void);
int  psx_host_pause_depth(void);
void psx_host_pause_step(void);
int  psx_host_pause_take_step(void);
void psx_host_set_speed_percent(int percent);
int  psx_host_speed_percent(void);
void psx_host_hold_image(int vblanks);
typedef void (*PsxHostOverlayDrawFn)(int width, int height, void *ctx);
void psx_host_overlay_set_draw_cb(PsxHostOverlayDrawFn fn, void *ctx);
void psx_host_overlay_draw(int width, int height);
void psx_host_set_hud_draw_cb(PsxHostOverlayDrawFn fn, void *ctx);
void psx_host_hud_draw(int width, int height);
typedef int (*PsxHostInputSinkFn)(const void *event, void *ctx);
void psx_host_set_input_sink(PsxHostInputSinkFn fn, void *ctx);
int  psx_host_input_sink_dispatch(const void *event);
void psx_host_set_ui_capture(int on);
int  psx_host_ui_capture_active(void);
void psx_relaunch_self_with(int argc, char** argv, const char* const* extra, int extra_n);

/* --- ajustes de video --- */
typedef struct PsxHostVideoSettings {
    int fullscreen;
    int renderer;                       /* 0 por CPU, 1 OpenGL */
    int internal_resolution;            /* PSX_IR_* (sfex_window.h) */
    int vsync;                          /* 0 no, 1 si, 2 vrr, -1 adaptable */
} PsxHostVideoSettings;

/* --- el menu --- */
enum {
    PSX_MENU_SESSION_WINDOW_SCALE = 1,
    PSX_MENU_SESSION_VOLUME = 2,
    PSX_MENU_SESSION_CONTROLLER_PORT = 3,
    PSX_MENU_SESSION_RESTART_GAME = 5,
    PSX_MENU_SESSION_INTERNAL_RESOLUTION = 6,
    PSX_MENU_SESSION_PGXP = 7,
    PSX_MENU_SESSION_CRT_FILTER = 8,
    PSX_MENU_SESSION_ANTIALIASING = 9,
    PSX_MENU_SESSION_SCANLINES = 10,
    PSX_MENU_SESSION_SMOOTHING = 11,
    PSX_MENU_SESSION_TEXTURE_FILTERING = 12,
    PSX_MENU_SESSION_DITHERING = 14
};
#define PSX_MENU_SESSION_AT_RESTART 2
enum {
    PSX_MENU_EXIT_QUIT = 0,
    PSX_MENU_EXIT_RELAUNCH = 2
};
typedef struct PsxReplayMenu {
    int  (*count)(void);
    int  (*label)(int index, char *out, size_t cap);
    int  (*play)(int index);
    void (*status)(char *out, size_t cap);
    int  (*playing)(void);
    void (*stop)(void);
} PsxReplayMenu;
void psx_menu_set_replay_menu(const PsxReplayMenu *menu);
const PsxReplayMenu *psx_menu_replay_menu(void);
void psx_menu_request_open(void);
int psx_menu_take_open_request(void);
typedef struct PsxMenuHost {
    int  (*set_paused)(int paused);
    int  (*netplay_active)(void);
    void     (*video_get)(PsxHostVideoSettings *out);
    int  (*video_apply)(const PsxHostVideoSettings *next);   /* 1: falta reiniciar */
    int  (*mod_set)(const char *package_id, const char *feature_id,
                    const char *option_id, const char *value);
    void (*reload_bindings)(void);
    void (*request_exit)(int how);
    void (*info)(struct MenuInfo *out);
    void (*devices_get)(struct MenuDevices *out);
    void (*devices_set)(const struct MenuDevices *next);
    int  (*state_slot_count)(void);
    int  (*state_available)(void);
    int  (*state_info)(int slot, long long *mtime);
    int  (*state_thumb)(int slot, unsigned *argb, int w, int h);
    int  (*state_save)(int slot);
    int  (*state_load)(int slot);
    int  (*session_get)(int setting, int *value_out);
    int  (*session_set)(int setting, int value);
    int  (*session_enabled)(int setting);
    const PsxReplayMenu *(*replay_menu)(void);
} PsxMenuHost;
typedef struct PsxMenuProvider {
    const char *name;
    void *ctx;
    int  (*attach)(void *ctx, void *sdl_window, void *gl_context, const PsxMenuHost *host);
    int  (*event)(void *ctx, const void *sdl_event);
    int  (*is_open)(void *ctx);
    void (*set_open)(void *ctx, int open);
    void (*draw)(void *ctx, int framebuffer_w, int framebuffer_h);
    void (*detach)(void *ctx);
} PsxMenuProvider;

#ifdef __cplusplus
}
#endif
#endif
