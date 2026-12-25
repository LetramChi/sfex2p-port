/* sfex2p-port: el dibujo por CPU, para cuando no hay OpenGL (o --renderer software).
 *
 * Reemplaza gpu_sw_renderer.c de psxrecomp (2.100 lineas) y da los mismos pixeles: lo compara
 * tools/prueba/dibujo.c. Dibuja en la memoria de video y, con resolucion interna mayor que 1,
 * otra vez en una copia ampliada, que es la que se muestra. Las texturas salen siempre de la
 * memoria de video. */
#include "sfex_draw.h"

#include <stdlib.h>
#include <string.h>

enum { W = 1024, H = 512 };

/* Donde se dibuja: la memoria de video o la copia ampliada. */
typedef struct Target { uint16_t *px; int w, s, x0, y0, x1, y1; } Target;
typedef struct Texture { int x, y, depth, clut_x, clut_y, raw; } Texture;

static uint16_t *s_vram, *s_big;
static int      s_scale = 1;
static int      s_area[4] = { 0, 0, W - 1, H - 1 };
static int      s_semi, s_mode, s_mask_set, s_mask_check;
static int      s_win_and_u = 255, s_win_and_v = 255, s_win_or_u, s_win_or_v;
static int      s_exact, s_persp;
static int32_t  s_px[3], s_py[3];
static float    s_q[3];

static int least(int a, int b) { return a < b ? a : b; }
static int most(int a, int b) { return a > b ? a : b; }
static int limit(int v, int hi) { return v < 0 ? 0 : v > hi ? hi : v; }

static Target target(int big)
{
    const int s = big ? s_scale : 1;
    return (Target){ big ? s_big : s_vram, W * s, s, s_area[0] * s, s_area[1] * s,
                     s_area[2] * s + s - 1, s_area[3] * s + s - 1 };
}
#define TARGETS(t) for (int big_ = 0; big_ <= (s_big != NULL); big_++) for (Target t = target(big_); t.px; t.px = NULL)

/* --- pixeles --------------------------------------------------------------------------- */
static uint16_t blend(uint16_t back, int r, int g, int b)
{
    const int br = back & 31, bg = back >> 5 & 31, bb = back >> 10 & 31;
    switch (s_mode) {
    case 0:  r = (br + r) >> 1; g = (bg + g) >> 1; b = (bb + b) >> 1; break;
    case 1:  r = least(br + r, 31); g = least(bg + g, 31); b = least(bb + b, 31); break;
    case 2:  r = most(br - r, 0); g = most(bg - g, 0); b = most(bb - b, 0); break;
    default: r = least(br + (r >> 2), 31); g = least(bg + (g >> 2), 31); b = least(bb + (b >> 2), 31);
    }
    return (uint16_t)(r | g << 5 | b << 10);
}
static void plot(uint16_t *at, uint16_t color)
{
    if (s_mask_check && (*at & 0x8000)) return;
    if (s_semi) color = blend(*at, color & 31, color >> 5 & 31, color >> 10 & 31);
    *at = s_mask_set ? color | 0x8000 : color;
}
static uint16_t texel(const Texture *t, int u, int v)
{
    u = (u & s_win_and_u) | s_win_or_u;
    v = (v & s_win_and_v) | s_win_or_v;
    const uint16_t *const row = s_vram + ((t->y + v) & (H - 1)) * W;
    if (t->depth >= 2) return row[(t->x + u) & (W - 1)];
    const int index = t->depth ? row[(t->x + u / 2) & (W - 1)] >> (u & 1) * 8 & 255
                               : row[(t->x + u / 4) & (W - 1)] >> (u & 3) * 4 & 15;
    return s_vram[(t->clut_y & (H - 1)) * W + ((t->clut_x + index) & (W - 1))];
}
static void plot_texel(uint16_t *at, uint16_t c, int r, int g, int b, int raw)
{
    if (!c || (s_mask_check && (*at & 0x8000))) return;
    int cr = c & 31, cg = c >> 5 & 31, cb = c >> 10 & 31;
    if (!raw) {
        cr = least(cr * r >> 4, 31);
        cg = least(cg * g >> 4, 31);
        cb = least(cb * b >> 4, 31);
    }
    const uint16_t mix = s_semi && (c & 0x8000) ? blend(*at, cr, cg, cb) : (uint16_t)(cr | cg << 5 | cb << 10);
    *at = (uint16_t)(mix | (c & 0x8000) | (s_mask_set ? 0x8000 : 0));
}

/* --- triangulos ------------------------------------------------------------------------ */
enum { U, V, Q, UQ, VQ, R, G, B, VALUES };
typedef struct Corner { int x, y; int c[3]; float k[VALUES]; } Corner;

/* Un borde en punto fijo de 32 bits: el paso se redondea hacia afuera y el comienzo un poco
 * bajo el pixel siguiente, como el chip. */
static int64_t edge_step(const Corner *a, const Corner *b)
{
    const int64_t d = (int64_t)(b->x - a->x) * (INT64_C(1) << 32), dy = b->y - a->y, step = d / dy;
    return step + (d % dy ? d < 0 ? -1 : 1 : 0);
}
static int edge_x(const Corner *a, int64_t step, int y)
{
    const int64_t from = (int64_t)a->x * (INT64_C(1) << 32) + (INT64_C(1) << 32) - 2048;
    return (int)((uint64_t)(from + step * (y - a->y)) >> 32);
}

static void draw_triangle(const Target *t, const Corner *a, const Corner *b, const Corner *c, const Texture *tex)
{
    const Corner *swap;
    if (a->y > b->y) { swap = a; a = b; b = swap; }
    if (a->y > c->y) { swap = a; a = c; c = swap; }
    if (b->y > c->y) { swap = b; b = c; c = swap; }
    if (a->y == c->y) return;
    const int64_t step_ac = edge_step(a, c);
    const int64_t step_ab = a->y < b->y ? edge_step(a, b) : 0, step_bc = b->y < c->y ? edge_step(b, c) : 0;

    for (int y = most(a->y, t->y0), end = least(c->y - 1, t->y1); y <= end; y++) {
        const int low = y >= b->y;
        const Corner *const from = low ? b : a, *const to = low ? c : b;
        const float fl = (float)(y - a->y) / (float)(c->y - a->y);
        const float fs = (float)(y - from->y) / (float)(to->y - from->y);
        int xl = edge_x(a, step_ac, y), xr = edge_x(from, low ? step_bc : step_ab, y);
        const int turn = xl > xr;                   /* el borde largo queda a la derecha */
        if (turn) { const int x = xl; xl = xr; xr = x; }
        const int x0 = most(xl, t->x0), x1 = least(xr - 1, t->x1);
        const float wide = (float)(xr - xl);
        uint16_t *const row = t->px + (size_t)y * (size_t)t->w;

        if (!tex) {
            int l[3], d[3];
            for (int i = 0; i < 3; i++) {
                const int m = a->c[i] + (int)((float)(c->c[i] - a->c[i]) * fl);
                const int n = from->c[i] + (int)((float)(to->c[i] - from->c[i]) * fs);
                l[i] = turn ? n : m;
                d[i] = (turn ? m : n) - l[i];
            }
            for (int x = x0; x <= x1; x++) {
                const float f = (float)(x - xl) / wide;
                int p[3];
                for (int i = 0; i < 3; i++) p[i] = limit(l[i] + (int)((float)d[i] * f), 31);
                plot(row + x, (uint16_t)(p[0] | p[1] << 5 | p[2] << 10));
            }
            continue;
        }
        float l[VALUES], d[VALUES];
        for (int i = 0; i < VALUES; i++) {
            const float m = a->k[i] + (c->k[i] - a->k[i]) * fl;
            const float n = from->k[i] + (to->k[i] - from->k[i]) * fs;
            l[i] = turn ? n : m;
            d[i] = (turn ? m : n) - l[i];
        }
        for (int x = x0; x <= x1; x++) {
            const float f = (float)(x - xl) / wide;
            const float q = s_persp ? l[Q] + d[Q] * f : 0;
            float u, v;
            if (q > 1.0e-12f) {
                u = (l[UQ] + d[UQ] * f) / q;
                v = (l[VQ] + d[VQ] * f) / q;
            } else {
                u = l[U] + d[U] * f;
                v = l[V] + d[V] * f;
            }
            plot_texel(row + x, texel(tex, (int)u & 255, (int)v & 255), limit((int)(l[R] + d[R] * f), 31),
                       limit((int)(l[G] + d[G] * f), 31), limit((int)(l[B] + d[B] * f), 31), tex->raw);
        }
    }
}

/* Una punta exacta (16.16), redondeada al pixel ampliado. */
static int exact(int32_t v, int s)
{
    const int64_t n = (int64_t)v * s;
    return n >= 0 ? (int)((n + 0x8000) >> 16) : -(int)((-n + 0x8000) >> 16);
}
static void place(const Target *t, Corner *p, const int *x, const int *y)
{
    for (int i = 0; i < 3; i++) {
        p[i].x = s_exact && t->px == s_big ? exact(s_px[i], t->s) : x[i] * t->s;
        p[i].y = s_exact && t->px == s_big ? exact(s_py[i], t->s) : y[i] * t->s;
    }
}
static void triangle(const int *x, const int *y, const uint16_t *color, int shaded)
{
    Corner p[3];
    (void)shaded;
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 3; k++) p[i].c[k] = color[i] >> k * 5 & 31;
    TARGETS(t) {
        place(&t, p, x, y);
        draw_triangle(&t, &p[0], &p[1], &p[2], NULL);
    }
    s_exact = s_persp = 0;
}
static Texture texture(uint16_t clut_x, uint16_t clut_y, uint16_t page, int raw)
{
    return (Texture){ (page & 15) * 64, (page >> 4 & 1) * 256, page >> 7 & 3, clut_x, clut_y, raw };
}
static void tex_triangle(const int *x, const int *y, const int *u, const int *v, const uint32_t *color,
                         uint16_t clut_x, uint16_t clut_y, uint16_t page, int raw)
{
    const Texture tex = texture(clut_x, clut_y, page, raw);
    Corner p[3];
    for (int i = 0; i < 3; i++) {
        float *const k = p[i].k;
        k[U] = (float)u[i];
        k[V] = (float)v[i];
        k[Q] = s_persp ? s_q[i] : 0;
        k[UQ] = k[U] * k[Q];
        k[VQ] = k[V] * k[Q];
        for (int c = 0; c < 3; c++) k[R + c] = (float)(color[i] >> (c * 8 + 3) & 31);
    }
    if ((int64_t)(x[1] - x[0]) * (y[2] - y[0]) != (int64_t)(x[2] - x[0]) * (y[1] - y[0]))
        TARGETS(t) {
            place(&t, p, x, y);
            draw_triangle(&t, &p[0], &p[1], &p[2], &tex);
        }
    s_exact = s_persp = 0;
}

/* --- rectangulos y lineas ---------------------------------------------------------------- */
static void rect(int x, int y, int w, int h, uint16_t color)
{
    TARGETS(t)
        for (int py = most(y * t.s, t.y0), y1 = least((y + h) * t.s - 1, t.y1); py <= y1; py++)
            for (int px = most(x * t.s, t.x0), x1 = least((x + w) * t.s - 1, t.x1); px <= x1; px++)
                plot(t.px + (size_t)py * (size_t)t.w + px, color);
}
static void tex_rect(int x, int y, int w, int h, int u0, int v0, int u1, int v1, uint32_t color,
                     uint16_t clut_x, uint16_t clut_y, uint16_t page, int raw)
{
    const Texture tex = texture(clut_x, clut_y, page, raw);
    const int r = color >> 3 & 31, g = color >> 11 & 31, b = color >> 19 & 31;
    TARGETS(t) {
        const int left = x * t.s, top = y * t.s, wide = w * t.s, tall = h * t.s;
        for (int py = most(top, t.y0), end_y = least(top + tall - 1, t.y1); py <= end_y; py++) {
            const int v = v0 + (v1 - v0) * (py - top) / tall;
            for (int px = most(left, t.x0), end_x = least(left + wide - 1, t.x1); px <= end_x; px++)
                plot_texel(t.px + (size_t)py * (size_t)t.w + px,
                           texel(&tex, (u0 + (u1 - u0) * (px - left) / wide) & 255, v & 255), r, g, b, raw);
        }
    }
}
static void line(int x0, int y0, uint16_t c0, int x1, int y1, uint16_t c1, int shaded)
{
    const int dx = abs(x1 - x0), dy = -abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    const int total = most(most(dx, -dy), 1);
    (void)shaded;
    for (int step = 0, err = dx + dy;; step++) {
        uint16_t color = 0;
        for (int k = 0; k < 15; k += 5) {
            const int a = c0 >> k & 31, b = c1 >> k & 31;
            color |= (uint16_t)((a + (b - a) * step / total) << k);
        }
        rect(x0, y0, 1, 1, color);
        if (x0 == x1 && y0 == y1) return;
        const int twice = 2 * err;
        if (twice >= dy) { err += dy; x0 += sx; }
        if (twice <= dx) { err += dx; y0 += sy; }
    }
}

/* --- memoria de video ---------------------------------------------------------------------- */
static uint16_t *big_at(int x, int y) { return s_big + ((size_t)y * (size_t)s_scale * W + (size_t)x) * (size_t)s_scale; }

/* Un pixel sin mezcla ni recorte, tambien en la copia ampliada. */
static void store(int x, int y, uint16_t color)
{
    x &= W - 1;
    y &= H - 1;
    s_vram[y * W + x] = color;
    if (!s_big) return;
    uint16_t *at = big_at(x, y);
    for (int j = 0; j < s_scale; j++, at += W * s_scale)
        for (int i = 0; i < s_scale; i++) at[i] = color;
}
static void fill(int x, int y, int w, int h, uint16_t color)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) store(x + i, y + j, color);
}
static void put(int x, int y, int w, int h, const uint16_t *pixels)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) store(x + i, y + j, *pixels++);
}
static void copy(int sx, int sy, int dx, int dy, int w, int h)
{
    static uint16_t row[W], big[W * SFEX_SOFT_MAX_SCALE * SFEX_SOFT_MAX_SCALE];
    const int s = s_scale;
    const uint16_t set = s_mask_set ? 0x8000 : 0;
    for (int j = 0; j < h; j++) {                   /* por filas: pueden cruzarse */
        const int from = (sy + j) & (H - 1), to = (dy + j) & (H - 1);
        for (int i = 0; i < w; i++) {
            const int x = (sx + i) & (W - 1);
            row[i] = s_vram[from * W + x];
            for (int k = 0; s_big && k < s; k++)
                memcpy(big + (i * s + k) * s, big_at(x, from) + k * W * s, (size_t)s * 2u);
        }
        for (int i = 0; i < w; i++) {
            const int x = (dx + i) & (W - 1);
            uint16_t *const at = s_vram + to * W + x;
            if (s_mask_check && (*at & 0x8000)) continue;
            *at = row[i] | set;
            for (int k = 0; s_big && k < s * s; k++)
                big_at(x, to)[k / s * W * s + k % s] = big[i * s * s + k] | set;
        }
    }
}
static uint16_t read(int x, int y) { return s_vram[(y & (H - 1)) * W + (x & (W - 1))]; }
static void get_all(uint16_t *pixels) { memcpy(pixels, s_vram, W * H * 2); }

/* --- ajustes ----------------------------------------------------------------------------------- */
static void init(uint16_t *vram)
{
    s_vram = vram;
    s_area[0] = s_area[1] = 0;
    s_area[2] = W - 1;
    s_area[3] = H - 1;
    s_semi = s_mode = s_mask_set = s_mask_check = 0;
    s_win_and_u = s_win_and_v = 255;
    s_win_or_u = s_win_or_v = 0;
}
static void set_scale(int scale)
{
    free(s_big);
    s_big = NULL;
    s_scale = scale < 1 ? 1 : least(scale, SFEX_SOFT_MAX_SCALE);
    if (s_scale > 1 && !(s_big = calloc((size_t)W * H * (size_t)(s_scale * s_scale), 2))) s_scale = 1;
}
static int  scale(void) { return s_scale; }
static void set_filter(int filter) { (void)filter; }
static void set_semi(int on, int mode) { s_semi = on; s_mode = mode & 3; }
static void set_mask(int set, int check) { s_mask_set = set; s_mask_check = check; }
static void set_window(uint32_t raw)
{
    const int mu = raw & 31, mv = raw >> 5 & 31;
    s_win_and_u = ~(mu * 8);
    s_win_and_v = ~(mv * 8);
    s_win_or_u = (int)(raw >> 10 & 31 & (uint32_t)mu) * 8;
    s_win_or_v = (int)(raw >> 15 & 31 & (uint32_t)mv) * 8;
}
static void set_area(int x0, int y0, int x1, int y1)
{
    s_area[0] = limit(x0, W - 1);
    s_area[1] = limit(y0, H - 1);
    s_area[2] = limit(x1, W - 1);
    s_area[3] = limit(y1, H - 1);
}
static void set_dither(int on) { (void)on; }
static void set_exact(const int32_t *x16, const int32_t *y16)
{
    s_exact = x16 != NULL;
    for (int i = 0; s_exact && i < 3; i++) { s_px[i] = x16[i]; s_py[i] = y16[i]; }
}
static void set_q(const float *q)
{
    s_persp = q && q[0] > 0 && q[1] > 0 && q[2] > 0;
    if (s_persp) memcpy(s_q, q, sizeof s_q);
}
static void set_z(const float *z) { (void)z; }

const SfexDraw SFEX_DRAW_SOFT = {
    init, set_scale, scale, set_filter, set_semi, set_mask, set_window, set_area, set_dither,
    set_exact, set_q, set_z, fill, copy, triangle, tex_triangle, rect, tex_rect, line, read, put, get_all,
};
const SfexDraw *sfex_draw = &SFEX_DRAW_SOFT;

/* --- a la pantalla -------------------------------------------------------------------------------- */
void sfex_soft_picture(uint32_t *argb, int pitch, int x, int y, int w, int h)
{
    const int s = s_scale;
    const uint16_t *const px = s_big ? s_big : s_vram;
    for (int j = 0; j < h * s; j++) {
        const uint16_t *const row = px + (size_t)((y * s + j) % (H * s)) * (size_t)(W * s);
        uint32_t *const out = (uint32_t *)((uint8_t *)argb + (size_t)j * (size_t)pitch);
        for (int i = 0; i < w * s; i++) {
            const uint32_t c = row[(x * s + i) % (W * s)], r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
            out[i] = 0xFF000000u | (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);
        }
    }
}
