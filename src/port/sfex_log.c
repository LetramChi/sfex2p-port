/* sfex_log.c - ver sfex_log.h */
#include "sfex_log.h"

#include "psx_sdl.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Ajuste General "Save log (sfex_port.log)": [runtime] port_log en
 * settings.toml junto al exe (patches/psxrecomp/0011). Sin la linea vale
 * true. Se lee en el primer mensaje; cambiarlo aplica al reiniciar. */
static FILE* s_log;
static int s_state;   /* 0 sin decidir, 1 escribiendo, -1 apagado */

static int setting_on(const char* base)
{
    char path[1024], line[256];
    snprintf(path, sizeof(path), "%ssettings.toml", base ? base : "");
    FILE* f = fopen(path, "r");
    if (!f) return 1;
    int in_runtime = 0, on = 1;
    while (fgets(line, sizeof(line), f)) {
        char* p = line;
        while (isspace((unsigned char)*p)) p++;
        if (*p == '[') { in_runtime = strncmp(p, "[runtime]", 9) == 0; continue; }
        if (in_runtime && strncmp(p, "port_log", 8) == 0) {
            char* eq = strchr(p, '=');
            if (eq) {
                eq++;
                while (isspace((unsigned char)*eq)) eq++;
                on = strncmp(eq, "false", 5) != 0;
            }
        }
    }
    fclose(f);
    return on;
}

static void open_log(void)
{
    const char* base = SDL_GetBasePath();
    char path[1024], old[1024];
    s_state = -1;
    if (setting_on(base)) {
        snprintf(path, sizeof(path), "%ssfex_port.log", base ? base : "");
        snprintf(old, sizeof(old), "%ssfex_port.old.log", base ? base : "");
        remove(old);
        rename(path, old);
        s_log = fopen(path, "w");
        if (s_log) {
            setvbuf(s_log, NULL, _IONBF, 0);   /* nada se pierde si se cierra de golpe */
            s_state = 1;
        }
    }
#if !defined(PSX_SDL3)
    if (base) SDL_free((void*)base);
#endif
}

static char s_last[SFEX_LOG_KEPT][200];
static unsigned s_last_at;

const char* sfex_log_last(int back) { return s_last[(s_last_at - 1u - (unsigned)back) % SFEX_LOG_KEPT]; }

void sfex_logf(const char* fmt, ...)
{
    va_list ap;
    char* const kept = s_last[s_last_at++ % SFEX_LOG_KEPT];
    va_start(ap, fmt);
    vsnprintf(kept, sizeof s_last[0], fmt, ap);
    va_end(ap);
    kept[strcspn(kept, "\r\n")] = 0;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    if (s_state == 0) open_log();
    if (s_log) {
        va_start(ap, fmt);
        vfprintf(s_log, fmt, ap);
        va_end(ap);
        fflush(s_log);   /* el log se lee con el juego abierto */
    }
}
