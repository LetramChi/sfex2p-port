/* sfex2p-port: exact positions and depths (PGXP).
 *
 * The game computes each vertex, stores the whole pixel the chip gives it and forgets the fraction
 * and the distance; that is why on the console models shake and textures bend. Here they are
 * remembered on the side: the 3D math writes down the unrounded value, the copy to memory (SWC2) takes
 * it to the destination address and when drawing it is looked up by the command's address. It is only
 * used if the word is still the same, and the game sees nothing of this.
 *
 * It replaces psxrecomp's pgxp.cpp and pgxp_session.cpp (2,700 lines): this game stores its
 * vertices straight from the chip, so there is no need to follow the CPU's registers. */
#include "sfex_exact.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { WORDS = 0x200000 / 4, SIDE = 2048 };

/* z: distance (0 = not known). far: it fell outside what the chip can represent, and x and y
 * are the real ones. known: 0 if the game set the value. */
typedef struct Point { uint32_t word, age; int32_t x, y; float z; uint8_t known, far; } Point;
/* The last position seen at each pixel, for vertices that arrived by another way. If two
 * different ones fell on the same one, it is not guessed. */
typedef struct Seen { int32_t x, y; uint32_t age, unsure; } Seen;

int sfex_exact_geometry, sfex_exact_perspective, sfex_exact_on;
static Point   *s_memory;                       /* per word of memory */
static Point    s_fifo[3];                      /* SXY0, SXY1 and SXY2 */
static Seen    *s_seen;
static uint32_t s_age = 1;

void sfex_exact_forget(void)
{
    if (++s_age) return;
    s_age = 1;
    memset(s_fifo, 0, sizeof s_fifo);
    if (s_memory) memset(s_memory, 0, WORDS * sizeof *s_memory);
    if (s_seen) memset(s_seen, 0, (size_t)SIDE * SIDE * sizeof *s_seen);
}
void sfex_exact_set(int geometry, int perspective)
{
    if ((geometry || perspective) && !s_memory) s_memory = calloc(WORDS, sizeof *s_memory);
    if (geometry && !s_seen) s_seen = calloc((size_t)SIDE * SIDE, sizeof *s_seen);
    sfex_exact_geometry = geometry && s_memory && s_seen;
    sfex_exact_perspective = perspective && s_memory;
    sfex_exact_on = sfex_exact_geometry || sfex_exact_perspective;
    sfex_exact_forget();
}

static Point *at(uint32_t addr)
{
    addr &= 0x1FFFFFFFu;
    return s_memory && addr < 0x800000u ? &s_memory[(addr & 0x1FFFFFu) >> 2] : NULL;
}
static Seen *seen_at(uint32_t word)
{
    const int x = (int16_t)word, y = (int16_t)(word >> 16);
    if (x < -1024 || x > 1023 || y < -1024 || y > 1023) return NULL;
    return &s_seen[(y + 1024) * SIDE + x + 1024];
}

/* Is it the same position as `pixel`? The chip's division strays from the exact one by up to a
 * few pixels; at the edge of what it represents, or if it does not fit in 11 bits, it has to match. */
static int agrees(int32_t v16, int32_t pixel, uint32_t half)
{
    const int64_t d = (int64_t)v16 - (int64_t)pixel * 65536;
    if (pixel <= -0x400 || pixel >= 0x3FF || (half & 0x1800u) != (pixel < 0 ? 0x1800u : 0u)) return v16 >> 16 == pixel;
    return d > -4 * 65536 && d < 5 * 65536;
}
static int32_t inside(double v)
{
    const double limit = 4096.0 * 65536.0;      /* so that it does not wrap around in 32 bits */
    return (int32_t)floor(v < -limit ? -limit : v > limit - 1.0 ? limit - 1.0 : v);
}

/* --- from the 3D math ---------------------------------------------------------------------- */
/* The projection without the chip's table. 0 = not possible; 2 = the chip clipped it. */
static int project(const SfexExactIn *in, int32_t *x, int32_t *y)
{
    const int64_t *const m = in->mac, ix = m[0] >> 12, iy = m[1] >> 12, z = m[2] >> 12;
    const int64_t top = INT64_C(1) << 43;
    if (in->shift != 12 || z <= 0 || in->h >= 2 * z || (uint32_t)(z > 0xFFFF ? 0xFFFF : z) != in->z) return 0;
    const int cut = ix != in->ir1 || iy != in->ir2 || z > 0xFFFF;
    if (cut) {
        for (int i = 0; i < 3; i++) if (m[i] < -top || m[i] >= top) return 0;
        if ((ix < -32768 ? -32768 : ix > 32767 ? 32767 : ix) != in->ir1 ||
            (iy < -32768 ? -32768 : iy > 32767 ? 32767 : iy) != in->ir2) return 0;
    }
    const double k = (double)in->h * 65536.0 / (double)m[2];
    *x = inside((double)in->off_x + (double)m[0] * k);
    *y = inside((double)in->off_y + (double)m[1] * k);
    return cut ? 2 : 1;
}
static void note_seen(const SfexExactIn *in)
{
    const int x = (int16_t)in->word, y = (int16_t)(in->word >> 16);
    if (!sfex_exact_geometry || x <= -0x400 || x >= 0x3FF || y <= -0x400 || y >= 0x3FF) return;
    Seen *const e = seen_at(in->word);
    const int32_t x16 = (int32_t)in->x16, y16 = (int32_t)in->y16;
    if (e->age == s_age) e->unsure |= e->x != x16 || e->y != y16;
    else *e = (Seen){ x16, y16, s_age, 0 };
}
void sfex_exact_vertex(const SfexExactIn *in)
{
    int32_t x, y;
    const int how = project(in, &x, &y);
    const int good = how == 2 || (how == 1 && agrees(x, (int16_t)in->word, in->word & 0xFFFFu) &&
                                  agrees(y, (int16_t)(in->word >> 16), in->word >> 16));
    if (!good) {
        x = inside((double)in->x16);
        y = inside((double)in->y16);
    }
    s_fifo[0] = s_fifo[1];
    s_fifo[1] = s_fifo[2];
    s_fifo[2] = (Point){ in->word, s_age, x, y, how == 2 ? (float)(in->mac[2] >> 12) : (float)(in->z & 0xFFFFu), 1, how == 2 };
    note_seen(in);
}
void sfex_exact_written(int reg, uint32_t value)
{
    if (reg == 15) {                            /* enters at the end of the queue */
        s_fifo[0] = s_fifo[1];
        s_fifo[1] = s_fifo[2];
        reg = 14;
    }
    s_fifo[reg - 12] = (Point){ .word = value, .age = s_age };
}
/* SWC2: the game's code calls it on each one. */
void gte_precision_store_word(uint32_t addr, uint8_t reg)
{
    if (!sfex_exact_on || reg < 12 || reg > 15) return;
    const Point *const from = &s_fifo[reg == 15 ? 2 : reg - 12];
    Point *const to = at(addr);
    if (to && from->age == s_age) *to = *from;
}
void sfex_exact_erase(uint32_t addr)
{
    Point *const p = sfex_exact_on ? at(addr) : NULL;
    if (p) p->age = 0;
}

/* --- when drawing -------------------------------------------------------------------------- */
static const Point *find(uint32_t addr, uint32_t word)
{
    const Point *const p = sfex_exact_on ? at(addr) : NULL;
    return p && p->age == s_age && p->word == word && p->known ? p : NULL;
}
float sfex_exact_depth(uint32_t addr, uint32_t word)
{
    const Point *const p = find(addr, word);
    return p ? p->z : 0;
}
/* Whoever draws only looks at 11 bits: if the game stored more, the position wraps around the same way. */
static int32_t wrap11(int32_t v16, uint32_t half, int32_t pixel)
{
    if (pixel == (int16_t)half || half >> 11 == (half & 0x8000u ? 0x1Fu : 0u)) return v16;
    return (int32_t)((int64_t)v16 + ((int64_t)pixel - (int16_t)half) * 65536);
}
static int close_to(int32_t v16, int32_t pixel) { return llabs((int64_t)v16 - (int64_t)pixel * 65536) <= 32768; }

int sfex_exact_find(uint32_t addr, uint32_t word, int32_t *x16, int32_t *y16, float *z)
{
    const uint32_t hx = word & 0xFFFFu, hy = word >> 16;
    const int32_t x = (int32_t)(hx << 21) >> 21, y = (int32_t)(hy << 21) >> 21;
    const Point *const p = find(addr, word);
    const Seen *const e = !p && sfex_exact_geometry ? seen_at(word) : NULL;
    *x16 = x * 65536;
    *y16 = y * 65536;
    *z = 0;
    if (!p && (!e || e->age != s_age || e->unsure)) return SFEX_EXACT_NONE;
    const int32_t ex = wrap11(p ? p->x : e->x, hx, x), ey = wrap11(p ? p->y : e->y, hy, y);
    if (!(p && p->far) && !(agrees(ex, x, hx) && agrees(ey, y, hy))) return SFEX_EXACT_NONE;
    if (p) *z = p->z;                           /* the distance is good even if the position is not */
    if (!close_to(ex, x) || !close_to(ey, y)) return SFEX_EXACT_NONE;
    *x16 = ex;
    *y16 = ey;
    return p ? SFEX_EXACT_TRACKED : SFEX_EXACT_SEEN;
}
