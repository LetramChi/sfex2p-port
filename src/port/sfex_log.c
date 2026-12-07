/* sfex_log.c - ver sfex_log.h */
#include "sfex_log.h"

#include "psx_sdl.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Opcion "Save log" (feature sfex.port-log). Hasta que se activa los
 * mensajes se guardan en memoria; si la opcion esta apagada su activacion no
 * llega nunca y no se crea archivo. */
static FILE* s_log;
static int s_enabled;
static char s_pending[16384];
static size_t s_pending_len;

static void open_log(void)
{
    const char* base = SDL_GetBasePath();
    char path[1024], old[1024];
    snprintf(path, sizeof(path), "%ssfex_port.log", base ? base : "");
    snprintf(old, sizeof(old), "%ssfex_port.old.log", base ? base : "");
#if !defined(PSX_SDL3)
    if (base) SDL_free((void*)base);
#endif
    remove(old);
    rename(path, old);
    s_log = fopen(path, "w");
    if (s_log) setvbuf(s_log, NULL, _IONBF, 0);   /* nada se pierde si se cierra de golpe */
}

void sfex_log_enable(void)
{
    if (s_enabled) return;
    s_enabled = 1;
    open_log();
    if (s_log && s_pending_len) fwrite(s_pending, 1, s_pending_len, s_log);
    s_pending_len = 0;
}

void sfex_logf(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    if (s_log) {
        va_start(ap, fmt);
        vfprintf(s_log, fmt, ap);
        va_end(ap);
    } else if (!s_enabled && s_pending_len < sizeof(s_pending) - 1) {
        va_start(ap, fmt);
        int n = vsnprintf(s_pending + s_pending_len, sizeof(s_pending) - s_pending_len, fmt, ap);
        va_end(ap);
        if (n > 0) {
            s_pending_len += (size_t)n;
            if (s_pending_len > sizeof(s_pending) - 1) s_pending_len = sizeof(s_pending) - 1;
        }
    }
}
