/* sfex_log.c - ver sfex_log.h */
#include "sfex_log.h"

#include "sfex_sdl.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Ajuste General "Save log (sfex_port.log)": [runtime] port_log en
 * settings.toml junto al exe. Sin la linea vale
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

/* Quien escribe es otro hilo: en un pendrive cada escritura puede tomar decenas de ms y el juego
 * no la espera. Lo pendiente sale entero en una sola escritura. */
enum { WAITING = 1 << 16 };
static char             s_wait[WAITING];
static size_t           s_wait_n;
static int              s_writing;            /* el hilo tiene algo a medio escribir */
static SDL_Mutex*       s_lock;
static SDL_Condition*   s_more;

static int SDLCALL writer(void* unused)
{
    static char now[WAITING];
    (void)unused;
    for (;;) {
        SDL_LockMutex(s_lock);
        while (!s_wait_n) SDL_WaitCondition(s_more, s_lock);
        const size_t n = s_wait_n;
        memcpy(now, s_wait, n);
        s_wait_n = 0;
        s_writing = 1;
        SDL_UnlockMutex(s_lock);
        fwrite(now, 1, n, s_log);
        fflush(s_log);                          /* el log se lee con el juego abierto */
        SDL_LockMutex(s_lock);
        s_writing = 0;
        SDL_UnlockMutex(s_lock);
    }
}
static void start_writer(void)
{
    s_lock = SDL_CreateMutex();
    s_more = SDL_CreateCondition();
    SDL_Thread* const t = s_lock && s_more ? SDL_CreateThread(writer, "sfex_log", NULL) : NULL;
    if (t) SDL_DetachThread(t);
    else s_state = -1;
}
static void queue(const char* text, size_t n)
{
    SDL_LockMutex(s_lock);
    if (n <= WAITING - s_wait_n) {              /* si no cabe se pierde: antes que frenar el juego */
        memcpy(s_wait + s_wait_n, text, n);
        s_wait_n += n;
        SDL_SignalCondition(s_more);
    }
    SDL_UnlockMutex(s_lock);
}
void sfex_log_flush(void)
{
    if (s_state != 1) return;
    for (int i = 0; i < 1500; i++) {            /* un disco trabado no impide cerrar */
        SDL_LockMutex(s_lock);
        const int left = s_wait_n || s_writing;
        SDL_UnlockMutex(s_lock);
        if (!left) return;
        SDL_Delay(1);
    }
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
            s_state = 1;
            start_writer();
        }
    }
}

static char s_last[SFEX_LOG_KEPT][200];
static unsigned s_last_at;

const char* sfex_log_last(int back) { return s_last[(s_last_at - 1u - (unsigned)back) % SFEX_LOG_KEPT]; }

void sfex_logf(const char* fmt, ...)
{
    char text[2400];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n >= (int)sizeof text) n = (int)sizeof text - 1;
    char* const kept = s_last[s_last_at++ % SFEX_LOG_KEPT];
    snprintf(kept, sizeof s_last[0], "%s", text);
    kept[strcspn(kept, "\r\n")] = 0;
    fwrite(text, 1, (size_t)n, stderr);
    if (s_state == 0) open_log();
    if (s_state == 1) queue(text, (size_t)n);
}
