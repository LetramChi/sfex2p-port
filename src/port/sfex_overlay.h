/* sfex2p-port: pausa, velocidad, quien dibuja encima y ajustes de video que se cambian jugando
 * (sfex_overlay.c), y lo que el menu F1 (src/menu) y el programa se piden entre si. */
#ifndef SFEX_OVERLAY_H
#define SFEX_OVERLAY_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

struct RecompLauncherCGameInfo;
struct RecompLauncherCSettings;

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
    int frame_generation;
    int renderer;
    int internal_resolution;
    int supersampling;
    int render_thread;
    int present_thread;
    int supersample_milli;
    int vsync;
} PsxHostVideoSettings;
#define PSX_HOST_VIDEO_HAS_VSYNC 1
#define PSX_VIDEO_RESTART_RENDERER    (1u << 0)
#define PSX_VIDEO_RESTART_RESOLUTION  (1u << 1)
#define PSX_VIDEO_LIVE_FULLSCREEN     (1u << 0)
#define PSX_VIDEO_LIVE_VSYNC          (1u << 8)
#define PSX_VIDEO_LIVE_FRAME_GEN      (1u << 6)
#define PSX_VIDEO_LIVE_RESOLUTION     (1u << 7)
unsigned psx_host_video_live_changes(const PsxHostVideoSettings *prev,
                                     const PsxHostVideoSettings *next);
unsigned psx_host_video_restart_bits(const PsxHostVideoSettings *boot,
                                     const PsxHostVideoSettings *next);
unsigned psx_host_video_restart_bits_backend(const PsxHostVideoSettings *boot,
                                             const PsxHostVideoSettings *next, int res_live_ok);

/* --- el menu --- */
#define PSX_MENU_ABI_VERSION 2
#define PSX_MENU_HOST_HAS_DEFAULT_SELECTION 1
#define PSX_MENU_HOST_HAS_SESSION 1
enum {
    PSX_MENU_SESSION_WINDOW_SCALE = 1,
    PSX_MENU_SESSION_VOLUME = 2,
    PSX_MENU_SESSION_CONTROLLER_PORT = 3,
    PSX_MENU_SESSION_REINSERT_DISC = 4
};
#define PSX_MENU_HOST_HAS_LOOK_ROWS 1
enum { PSX_MENU_SESSION_RESTART_GAME = 5,
       PSX_MENU_SESSION_INTERNAL_RESOLUTION = 6,
       PSX_MENU_SESSION_PGXP = 7,
       PSX_MENU_SESSION_CRT_FILTER = 8,
       PSX_MENU_SESSION_ANTIALIASING = 9,
       PSX_MENU_SESSION_SCANLINES = 10,
       PSX_MENU_SESSION_SMOOTHING = 11,
       PSX_MENU_SESSION_TEXTURE_FILTERING = 12,
       PSX_MENU_SESSION_DITHERING = 14 };
#define PSX_MENU_SESSION_AT_RESTART 2
enum {
    PSX_MENU_EXIT_QUIT = 0,
    PSX_MENU_EXIT_TO_FRONTEND = 1,
    PSX_MENU_EXIT_RELAUNCH = 2
};
#define PSX_MENU_RESTART_AFTER_MATCH (1u << 31)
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
    int abi_version;
    int  (*set_paused)(int paused);
    int  (*netplay_active)(void);
    void     (*video_get)(PsxHostVideoSettings *out);
    unsigned (*video_apply)(const PsxHostVideoSettings *next);
    int  (*mod_set)(const char *package_id, const char *feature_id,
                    const char *option_id, const char *value);
    void (*reload_bindings)(void);
    void (*request_exit)(int how);
    int  (*disc_count)(void);
    int  (*disc_mounted)(void);
    const char *(*disc_path)(int disc_1based);
    int  (*disc_insert)(int disc_1based);
    void     (*launcher_game_info)(struct RecompLauncherCGameInfo *out);
    void     (*launcher_settings_get)(struct RecompLauncherCSettings *out);
    unsigned (*launcher_settings_apply)(const struct RecompLauncherCSettings *next);
    const char *assets_dir;
    int default_selection;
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
    int abi_version;
    const char *name;
    void *ctx;
    int  (*attach)(void *ctx, void *sdl_window, void *gl_context, const PsxMenuHost *host);
    int  (*event)(void *ctx, const void *sdl_event);
    int  (*is_open)(void *ctx);
    void (*set_open)(void *ctx, int open);
    void (*draw)(void *ctx, int framebuffer_w, int framebuffer_h);
    void (*detach)(void *ctx);
} PsxMenuProvider;
const PsxMenuProvider *psx_menu_provider(void);

#ifdef __cplusplus
}
#endif
#endif
