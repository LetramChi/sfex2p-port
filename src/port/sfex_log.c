/* sfex_log.c - ver sfex_log.h */
#include "sfex_log.h"

#include "psx_sdl.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static FILE* s_log;
static int s_tried;

static void open_log(void)
{
    s_tried = 1;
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

void sfex_logf(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    if (!s_tried) open_log();
    if (s_log) {
        va_start(ap, fmt);
        vfprintf(s_log, fmt, ap);
        va_end(ap);
    }
}
