/* sfex2p-port: los tres relojes de la consola (root counters).
 *
 * Reemplaza timers.c de psxrecomp. Cada uno cuenta a su ritmo (ciclos, lineas
 * de pantalla o ciclos / 8) y puede avisar al llegar a un numero o al dar la
 * vuelta. El juego usa el de lineas para medir su propio tiempo de cuadro.
 *
 * Prueba: tools/prueba/dma/comparar.sh, contra timers.c. */
#include <stdint.h>
#include <string.h>

#include "psx_video_timing.h"
#include "timers.h"

extern void psx_irq_raise(uint32_t bit, uint32_t detail);

enum {   /* modo */
    M_SYNC = 1 << 0, M_RESET = 1 << 3, M_IRQ_TARGET = 1 << 4, M_IRQ_WRAP = 1 << 5, M_REPEAT = 1 << 6,
    M_TOGGLE = 1 << 7, M_QUIET = 1 << 10, M_HIT = 1 << 11, M_WRAPPED = 1 << 12
};
#define NEVER 0xFFFFFFFFu

static struct {
    uint32_t count, target, mode, part;  /* part: ciclos que aun no completan una cuenta */
    int32_t  line;                       /* aviso alternado */
    uint32_t told, rest;                 /* ya aviso; ciclos en cero tras llegar */
} s_t[3];

static uint32_t rate(int t)              /* ciclos por cuenta */
{
    const uint32_t from = s_t[t].mode >> 8 & 3u;
    if (t == 2) return from >= 2u ? 8 : 1;
    return !(from & 1u) ? 1 : t == 1 ? g_psx_hblank_cycles : 5;
}
static int stopped(int t)
{
    const uint32_t how = s_t[t].mode >> 1 & 3u;
    return t == 2 && (s_t[t].mode & M_SYNC) && (how == 0 || how == 3);
}

static void tell(int t)
{
    if (!(s_t[t].mode & M_REPEAT) && s_t[t].told) return;
    s_t[t].told = 1;
    if (s_t[t].mode & M_TOGGLE) s_t[t].line ^= 1;
    if (!(s_t[t].mode & M_TOGGLE) || s_t[t].line) psx_irq_raise((uint32_t)(4 + t), (uint32_t)t);
    if ((s_t[t].mode & M_TOGGLE) && s_t[t].line) s_t[t].mode &= ~(uint32_t)M_QUIET;
    else s_t[t].mode |= M_QUIET;
}

static uint32_t to_target(int t)
{
    const uint32_t d = (s_t[t].target - s_t[t].count) & 0xFFFFu;
    return d ? d : 0x10000u;
}
static void run(int t, uint32_t counts)
{
    while (counts) {
        if (s_t[t].rest) {
            const uint32_t n = counts < s_t[t].rest ? counts : s_t[t].rest;
            s_t[t].count = 0;
            s_t[t].rest -= n;
            counts -= n;
            continue;
        }
        const uint32_t hit = to_target(t), wrap = 0x10000u - s_t[t].count;
        uint32_t n = counts < hit ? counts : hit;
        if (n > wrap) n = wrap;
        s_t[t].count = (s_t[t].count + n) & 0xFFFFu;
        counts -= n;
        if (n == hit) {
            s_t[t].mode |= M_HIT;
            if (s_t[t].mode & M_IRQ_TARGET) tell(t);
            if (s_t[t].mode & M_RESET) {
                if (t == 2 && rate(t) == 1 && s_t[t].target) s_t[t].rest = 2;
                else s_t[t].count = 0;
            }
        }
        if (n == wrap) {
            s_t[t].mode |= M_WRAPPED;
            if (s_t[t].mode & M_IRQ_WRAP) tell(t);
        }
    }
}
void timers_advance(uint32_t cycles)
{
    for (int t = 0; cycles && t < 3; t++) {
        const uint32_t every = rate(t);
        if (stopped(t)) continue;
        if (every == 1) { run(t, cycles); continue; }
        const uint32_t total = s_t[t].part + cycles;
        s_t[t].part = total % every;
        run(t, total / every);
    }
}

/* Ciclos hasta el proximo aviso que el juego espera. */
uint32_t timers_cycles_to_irq(uint32_t i_mask)
{
    uint32_t best = NEVER;
    for (int t = 0; t < 3; t++) {
        const uint32_t mode = s_t[t].mode, hit = to_target(t), wrap = 0x10000u - s_t[t].count;
        uint32_t n = NEVER;
        if (!(i_mask >> (4 + t) & 1u) || stopped(t) || (!(mode & M_REPEAT) && s_t[t].told)) continue;
        if (mode & M_IRQ_TARGET) n = s_t[t].rest ? s_t[t].rest + s_t[t].target : hit;
        if ((mode & M_IRQ_WRAP) && !((mode & M_RESET) && (s_t[t].rest || hit < wrap)) && wrap < n) n = wrap;
        if (n == NEVER) continue;
        const uint64_t cycles = (uint64_t)n * rate(t);
        const uint64_t left = cycles > s_t[t].part ? cycles - s_t[t].part : 0;
        if (left < best) best = (uint32_t)left;
    }
    return best;
}

uint32_t timers_read(uint32_t addr)
{
    const uint32_t t = (addr - TIMER_BASE) >> 4;
    if (t > 2u) return 0;
    switch (addr & 15u) {
    case 0: return s_t[t].count;
    case 8: return s_t[t].target;
    case 4: {
        const uint32_t mode = s_t[t].mode;
        s_t[t].mode &= ~(uint32_t)(M_HIT | M_WRAPPED);
        return mode;
    }
    default: return 0;
    }
}
void timers_write(uint32_t addr, uint32_t value)
{
    const uint32_t t = (addr - TIMER_BASE) >> 4;
    if (t > 2u) return;
    switch (addr & 15u) {
    case 0: s_t[t].count = value & 0xFFFFu; s_t[t].rest = 0; break;
    case 8: s_t[t].target = value & 0xFFFFu; break;
    case 4:
        s_t[t].mode = (value & 0x3FFu) | M_QUIET;
        s_t[t].count = s_t[t].told = s_t[t].rest = s_t[t].part = 0;
        s_t[t].line = 0;
        break;
    default: break;
    }
}

void timers_init(void) { memset(s_t, 0, sizeof s_t); }

/* Estados: en los bits altos del modo van "ya aviso" (16) y la pausa (17-18). */
void timers_get_snapshot(uint16_t count[3], uint32_t mode[3], uint16_t target[3], int32_t line[3], uint32_t part[3])
{
    for (int t = 0; t < 3; t++) {
        count[t] = (uint16_t)s_t[t].count;
        target[t] = (uint16_t)s_t[t].target;
        mode[t] = s_t[t].mode | s_t[t].told << 16 | s_t[t].rest << 17;
        line[t] = s_t[t].line;
        part[t] = s_t[t].part;
    }
}
void timers_set_snapshot(const uint16_t count[3], const uint32_t mode[3], const uint16_t target[3],
                         const int32_t line[3], const uint32_t part[3])
{
    for (int t = 0; t < 3; t++) {
        s_t[t].count = count[t];
        s_t[t].target = target[t];
        s_t[t].mode = mode[t] & 0x1FFFu;
        s_t[t].told = mode[t] >> 16 & 1u;
        s_t[t].rest = mode[t] >> 17 & 3u;
        s_t[t].line = line[t];
        s_t[t].part = part[t];
    }
}

/* Solo para el informe de cuelgue de Windows (freeze_heartbeat.c). */
void timers_get_debug(int t, uint16_t* count, uint16_t* target, uint32_t* mode, uint64_t* told)
{
    if (t < 0 || t > 2) return;
    if (count) *count = (uint16_t)s_t[t].count;
    if (target) *target = (uint16_t)s_t[t].target;
    if (mode) *mode = s_t[t].mode;
    if (told) *told = s_t[t].told;
}
