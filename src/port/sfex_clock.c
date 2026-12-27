/* sfex2p-port: el reloj de la computadora. Espera hasta que toque el cuadro siguiente y
 * mide cada cuanto se muestra uno (el contador de FPS). */
#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE 1
#endif
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "sfex_clock.h"

#include "sfex_sdl.h"
#ifdef _WIN32
#include <windows.h>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#else
#include <errno.h>
#include <time.h>
#endif

/* --- dormir -------------------------------------------------------------------------- */
#ifdef _WIN32
/* Sleep() despierta de a 15 ms; un temporizador de alta resolucion, a tiempo. Lo usan
 * varios hilos: cada uno crea el suyo. */
void sfex_sleep_us(unsigned us)
{
    static _Thread_local HANDLE timer;
    LARGE_INTEGER due = { .QuadPart = -(LONGLONG)us * 10 };
    if (!us) return;
    if (!timer) timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!timer) timer = CreateWaitableTimerW(NULL, FALSE, NULL);
    /* Con limite: una senal perdida cuesta 2 ms, no un juego detenido. */
    if (timer && SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) WaitForSingleObject(timer, us / 1000u + 2u);
    else Sleep(us < 1000u ? 1u : us / 1000u);
}
#else
void sfex_sleep_us(unsigned us)
{
    struct timespec t = { .tv_sec = us / 1000000u, .tv_nsec = (long)(us % 1000000u) * 1000L };
    while (nanosleep(&t, &t) != 0 && errno == EINTR) {}
}
#endif

/* --- el paso de los cuadros ---------------------------------------------------------- */
/* Un cuadro que se atrasa no corre los siguientes: se recuperan. Con mas de CATCH_UP
 * cuadros de atraso (una pausa, una carga) se empieza de nuevo desde ahora. */
#define CATCH_UP 12u

double g_sfex_slept_ms;
void sfex_pace(uint64_t* next, double period_ms)
{
    const uint64_t freq = SDL_GetPerformanceFrequency();
    const uint64_t period = (uint64_t)((double)freq * (period_ms / 1000.0));
    uint64_t now = SDL_GetPerformanceCounter();
    if (!*next || now >= *next + period * CATCH_UP) {
        *next = now + period;
        return;
    }
    uint64_t until = *next;
    *next += period;
    if (now >= until) return;
    if (until - now > period) until = now + period;     /* nunca mas de un cuadro */
    /* Dormir hasta 0,2 ms antes; lo que falta, mirando el reloj. */
    const uint64_t began = now;
    while (now < until) {
        const double us = (double)(until - now) * 1e6 / (double)freq;
        if (us > 300.0) sfex_sleep_us((unsigned)us - 200u);
        now = SDL_GetPerformanceCounter();
    }
    g_sfex_slept_ms += (double)(now - began) * 1000.0 / (double)freq;
}

/* --- del control a la imagen ---------------------------------------------------------- */
static uint64_t s_read_at, s_used_at;
static double s_lag_sum, s_lag_most;
static unsigned s_lag_count;

void sfex_lag_frame(void) { s_used_at = s_read_at; }
void sfex_lag_read(void) { s_read_at = SDL_GetPerformanceCounter(); }
void sfex_lag_shown(void)
{
    if (!s_used_at) return;
    const double ms = (double)(SDL_GetPerformanceCounter() - s_used_at) * 1000.0 / (double)SDL_GetPerformanceFrequency();
    if (ms > 200.0) return;                              /* una pausa */
    s_lag_sum += ms;
    s_lag_count++;
    if (ms > s_lag_most) s_lag_most = ms;
}
int sfex_lag_take(double* mean_ms, double* most_ms)
{
    if (!s_lag_count) return 0;
    *mean_ms = s_lag_sum / s_lag_count;
    *most_ms = s_lag_most;
    s_lag_sum = s_lag_most = 0;
    s_lag_count = 0;
    return 1;
}

/* --- cada cuanto se muestra ---------------------------------------------------------- */
/* Escribe el hilo que muestra; lee el del juego, una vez por segundo. */
#define SHOWN 1024u
static _Atomic uint32_t s_gap[SHOWN];
static _Atomic uint32_t s_gaps;

void sfex_presented(void)
{
    static uint64_t last;
    const uint64_t now = SDL_GetPerformanceCounter();
    if (last) {
        const uint32_t n = atomic_load(&s_gaps);
        atomic_store(&s_gap[n % SHOWN], (uint32_t)((double)(now - last) * 1e6 / (double)SDL_GetPerformanceFrequency()));
        atomic_store(&s_gaps, n + 1u);
    }
    last = now;
}
static int by_size(const void* a, const void* b)
{
    const uint32_t x = *(const uint32_t*)a, y = *(const uint32_t*)b;
    return (x > y) - (x < y);
}
void sfex_present_rate(double* fps, unsigned* hitches, unsigned* worst_ms)
{
    uint32_t v[SHOWN], n = 0;
    double sum = 0;
    const uint32_t end = atomic_load(&s_gaps);
    *fps = 0;
    *hitches = *worst_ms = 0;
    while (n < SHOWN / 2u && n < end) {                  /* el ultimo segundo */
        const uint32_t us = atomic_load(&s_gap[(end - 1u - n) % SHOWN]);
        if (sum + us > 1e6) break;
        sum += us;
        v[n++] = us;
    }
    if (!n || sum <= 0) return;
    qsort(v, n, sizeof v[0], by_size);
    *fps = n * 1e6 / sum;
    *worst_ms = v[n - 1] / 1000u;
    for (uint32_t i = 0; i < n; i++) *hitches += v[i] * 2.0 > v[n / 2] * 3.0;
}
