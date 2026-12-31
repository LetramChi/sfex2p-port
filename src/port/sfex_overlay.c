/* sfex2p-port: what goes on top of the game: pause, frame step, speed, who
 * draws and who gets the keys before the game. And opening the executable again. */
#include "sfex_log.h"
#include "sfex_overlay.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- pause: one for each menu that asks for it ---------------------------------------- */
static int s_paused, s_step, s_speed = 100;
int  psx_host_pause_push(const char* who) { (void)who; if (s_paused == 8) return 0; s_paused++; return 1; }
void psx_host_pause_pop(void) { if (s_paused) s_paused--; }
int  psx_host_pause_depth(void) { return s_paused; }
void psx_host_pause_step(void) { s_step = 1; }
int  psx_host_pause_take_step(void) { const int s = s_step; s_step = 0; return s; }
void psx_host_set_speed_percent(int p) { s_speed = p < 10 ? 10 : p > 1600 ? 1600 : p; }
int  psx_host_speed_percent(void) { return s_speed; }

/* --- drawing and keys ----------------------------------------------------------------- */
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

/* --- opening the executable again ------------------------------------------------------ */
/* With this time's arguments and `extra` at the end. If it goes well, it does not come back. */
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
        /* They are options and paths to a file: they never have quotes or end in a slash. */
        at += (size_t)swprintf(line + at, 32768 - at, L" \"%ls\"", arg);
    }
    sfex_log_flush();
    fflush(NULL);
    if (!CreateProcessW(exe, line, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) return;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    /* Everything was already saved and closed. An ordinary close could get stuck in the video driver and
     * leave two windows. */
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
    sfex_log_flush();
    fflush(NULL);
    execv(n > 0 ? exe : argv[0], all);
    free(all);
}
#endif
