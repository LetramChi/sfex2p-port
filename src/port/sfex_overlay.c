/* sfex2p-port: lo que va encima del juego: pausa, paso de a un cuadro, velocidad, quien
 * dibuja y quien recibe las teclas antes que el juego. Y volver a abrir el ejecutable. */
#include "sfex_overlay.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- pausa: una por cada menu que la pide --------------------------------------------- */
static int s_paused, s_step, s_speed = 100;
int  psx_host_pause_push(const char* who) { (void)who; if (s_paused == 8) return 0; s_paused++; return 1; }
void psx_host_pause_pop(void) { if (s_paused) s_paused--; }
int  psx_host_pause_depth(void) { return s_paused; }
void psx_host_pause_step(void) { s_step = 1; }
int  psx_host_pause_take_step(void) { const int s = s_step; s_step = 0; return s; }
void psx_host_set_speed_percent(int p) { s_speed = p < 10 ? 10 : p > 1600 ? 1600 : p; }
int  psx_host_speed_percent(void) { return s_speed; }

/* --- dibujo y teclas ------------------------------------------------------------------ */
static struct { PsxHostOverlayDrawFn fn; void* ctx; } s_menu, s_hud;
static struct { PsxHostInputSinkFn fn; void* ctx; } s_keys;
static int s_capture;
void psx_host_overlay_set_draw_cb(PsxHostOverlayDrawFn fn, void* ctx) { s_menu.fn = fn; s_menu.ctx = ctx; }
void psx_host_overlay_draw(int w, int h) { if (s_menu.fn && w > 0 && h > 0) s_menu.fn(w, h, s_menu.ctx); }
void psx_host_set_hud_draw_cb(PsxHostOverlayDrawFn fn, void* ctx) { s_hud.fn = fn; s_hud.ctx = ctx; }
void psx_host_hud_draw(int w, int h) { if (s_hud.fn && w > 0 && h > 0) s_hud.fn(w, h, s_hud.ctx); }
void psx_host_set_input_sink(PsxHostInputSinkFn fn, void* ctx) { s_keys.fn = fn; s_keys.ctx = ctx; }
int  psx_host_input_sink_dispatch(const void* event) { return s_keys.fn && event && s_keys.fn(event, s_keys.ctx); }
void psx_host_set_ui_capture(int on) { s_capture = on != 0; }
int  psx_host_ui_capture_active(void) { return s_capture; }

/* --- que cambio en los ajustes de video ----------------------------------------------- */
static int size_changed(const PsxHostVideoSettings* a, const PsxHostVideoSettings* b)
{
    return a->internal_resolution != b->internal_resolution || a->supersample_milli != b->supersample_milli;
}
unsigned psx_host_video_live_changes(const PsxHostVideoSettings* a, const PsxHostVideoSettings* b)
{
    if (!a || !b) return 0;
    return (a->vsync != b->vsync ? PSX_VIDEO_LIVE_VSYNC : 0u) |
           (a->fullscreen != b->fullscreen ? PSX_VIDEO_LIVE_FULLSCREEN : 0u) |
           (size_changed(a, b) ? PSX_VIDEO_LIVE_RESOLUTION : 0u);
}
unsigned psx_host_video_restart_bits(const PsxHostVideoSettings* a, const PsxHostVideoSettings* b)
{
    if (!a || !b) return 0;
    return (a->renderer != b->renderer ? PSX_VIDEO_RESTART_RENDERER : 0u) |
           (a->supersampling != b->supersampling ? PSX_VIDEO_RESTART_RESOLUTION : 0u);
}
unsigned psx_host_video_restart_bits_backend(const PsxHostVideoSettings* a, const PsxHostVideoSettings* b, int live)
{
    return psx_host_video_restart_bits(a, b) | (a && b && !live && size_changed(a, b) ? PSX_VIDEO_RESTART_RESOLUTION : 0u);
}

/* --- abrir de nuevo el ejecutable ------------------------------------------------------ */
/* Con los argumentos de esta vez y `extra` al final. Si sale bien, no vuelve. */
#ifdef _WIN32
#include <windows.h>
void psx_relaunch_self_with(int argc, char** argv, const char* const* extra, int extra_n)
{
    static wchar_t exe[32768], line[32768];
    STARTUPINFOW si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    (void)argc;
    (void)argv;
    const DWORD n = GetModuleFileNameW(NULL, exe, 32768);
    size_t at = wcslen(GetCommandLineW());
    if (!n || n >= 32768 || at >= 32768) return;
    wcscpy(line, GetCommandLineW());
    for (int i = 0; i < extra_n; i++) {
        wchar_t arg[1024];
        if (!MultiByteToWideChar(CP_UTF8, 0, extra[i], -1, arg, 1024) || at + wcslen(arg) + 4 >= 32768) return;
        /* Son opciones y rutas a un archivo: nunca llevan comillas ni terminan en barra. */
        at += (size_t)swprintf(line + at, 32768 - at, L" \"%ls\"", arg);
    }
    fflush(NULL);
    if (!CreateProcessW(exe, line, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) return;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    /* Ya se guardo y cerro todo. Un cierre comun podia trabarse en el controlador de video y
     * dejar dos ventanas. */
    TerminateProcess(GetCurrentProcess(), 0);
}
#else
#include <unistd.h>
void psx_relaunch_self_with(int argc, char** argv, const char* const* extra, int extra_n)
{
    char exe[4096];
    char** const all = calloc((size_t)argc + (size_t)extra_n + 1u, sizeof *all);
    const ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (!all) return;
    exe[n > 0 ? n : 0] = 0;
    memcpy(all, argv, (size_t)argc * sizeof *all);
    for (int i = 0; i < extra_n; i++) all[argc + i] = (char*)extra[i];
    fflush(NULL);
    execv(n > 0 ? exe : argv[0], all);
    free(all);
}
#endif
