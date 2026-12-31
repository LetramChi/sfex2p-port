/* sfex2p-port: the computer's clock. It waits until the next frame is due and
 * measures how often one is shown (the FPS counter). */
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

/* --- sleeping ------------------------------------------------------------------------ */
#ifdef _WIN32
/* Sleep() wakes up in steps of 15 ms; a high resolution timer, on time. Several
 * threads use it: each one creates its own. */
void sfex_sleep_us(unsigned us)
{
    static _Thread_local HANDLE timer;
    LARGE_INTEGER due = { .QuadPart = -(LONGLONG)us * 10 };
    if (!us) return;
    if (!timer) timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!timer) timer = CreateWaitableTimerW(NULL, FALSE, NULL);
    /* With a limit: a lost signal costs 2 ms, not a stopped game. */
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

/* --- the pace of the frames --------------------------------------------------------- */
/* A late frame does not move the next ones: they catch up. More than CATCH_UP
 * frames behind (a pause, a load) and it starts again from now. */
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
    if (until - now > period) until = now + period;     /* never more than one frame */
    /* Sleep until 0.2 ms before; the rest, watching the clock. */
    const uint64_t began = now;
    while (now < until) {
        const double us = (double)(until - now) * 1e6 / (double)freq;
        if (us > 300.0) sfex_sleep_us((unsigned)us - 200u);
        now = SDL_GetPerformanceCounter();
    }
    g_sfex_slept_ms += (double)(now - began) * 1000.0 / (double)freq;
}

/* --- from the controller to the picture ----------------------------------------------- */
static uint64_t s_read_at, s_used_at;
static double s_lag_sum, s_lag_most;
static unsigned s_lag_count;

void sfex_lag_frame(void) { s_used_at = s_read_at; }
void sfex_lag_read(void) { s_read_at = SDL_GetPerformanceCounter(); }
void sfex_lag_shown(void)
{
    if (!s_used_at) return;
    const double ms = (double)(SDL_GetPerformanceCounter() - s_used_at) * 1000.0 / (double)SDL_GetPerformanceFrequency();
    if (ms > 200.0) return;                              /* a pause */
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

/* --- how often one is shown ----------------------------------------------------------- */
/* The thread that shows writes; the game's reads, once per second. */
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
    while (n < SHOWN / 2u && n < end) {                  /* the last second */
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
