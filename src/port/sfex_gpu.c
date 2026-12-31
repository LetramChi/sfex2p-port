/* sfex_gpu.c - the game's drawing commands.
 *
 * It replaces psxrecomp's gpu.c (9,100 lines: the whole video chip plus
 * widescreen, movies and diagnostics for other games). The game builds lists
 * of commands (polygons, rectangles, lines, copies and textures) and here they are translated
 * to calls to whoever draws (sfex_draw.h). Measured in fights, menus, bonus and Director: it does not read
 * video memory back nor use 24-bit color; if it did, it would be written to
 * sfex_port.log.
 *
 * The gpu_* names are kept because the writes of the translated code,
 * the save states and the presentation on screen come in through there. */
#include "../net/sfex_net.h"
#include "sfex_console.h"

#include "sfex_game.h"
#include "sfex_draw.h"
#include "sfex_rollback.h"
#include "sfex_exact.h"
#include "sfex_options.h"
#include "sfex_log.h"

#include <string.h>

/* The chip does not draw what measures more than 1023 x 511. */
static int too_big(const int32_t* x, const int32_t* y, int n)
{
    int32_t x0 = x[0], x1 = x0, y0 = y[0], y1 = y0;
    for (int i = 1; i < n; i++) {
        if (x[i] < x0) x0 = x[i];
        if (x[i] > x1) x1 = x[i];
        if (y[i] < y0) y0 = y[i];
        if (y[i] > y1) y1 = y[i];
    }
    return x1 - x0 > 1023 || y1 - y0 > 511;
}
static int line_too_big(int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    return too_big((int32_t[]){ x0, x1 }, (int32_t[]){ y0, y1 }, 2);
}

#define NO_ADDR   0xFFFFFFFFu
#define VRAM_W    1024u
#define VRAM_H    512u
#define FULL_QUAD 256               /* minimum width of a band that is raised */

extern int      gl_renderer_pgxp_render_wanted(void);

enum { IDLE, COLLECTING, UPLOAD, POLYLINE, POLYLINE_SHADED };

typedef struct Vertex { int32_t x, y; int u, v; uint32_t color; int word; } Vertex;

static uint16_t s_vram[VRAM_W * VRAM_H];

/* Command in progress. */
static uint32_t s_cmd[16];
static uint32_t s_state;
static int32_t  s_have, s_need;
static uint32_t s_next_addr = NO_ADDR, s_addr = NO_ADDR;    /* where it came from in memory */
static uint64_t s_words, s_count_nop, s_count_fill, s_count_draw, s_count_env, s_count_copy;

/* Drawing settings (E1 to E6). */
static uint32_t s_page_x, s_page_y, s_blend, s_page_depth, s_dither, s_to_display;
static uint32_t s_window, s_mask_set, s_mask_check;
static uint32_t s_left, s_top, s_right, s_bottom;
static int32_t  s_off_x, s_off_y;

/* Screen (GP1). */
static uint32_t s_hres, s_hres368, s_vres, s_pal, s_deep, s_interlace, s_reverse, s_field;
static uint32_t s_off = 1, s_dma, s_line, s_irq;
static uint32_t s_show_x, s_show_y, s_h1, s_h2, s_v1, s_v2;
static uint32_t s_answer, s_answer_bus;
static uint32_t s_power_on_pal;

/* Line with several points (4C). */
static uint16_t s_line_color, s_line_prev_color;
static int32_t  s_line_x, s_line_y, s_line_semi, s_line_step;

/* Texture being sent (A0). */
static uint16_t s_up_x, s_up_y, s_up_w, s_up_h, s_up_col, s_up_row;
static uint32_t s_up_left;
static uint16_t s_up_pixels[VRAM_W * VRAM_H];
static uint16_t s_rd_x, s_rd_y, s_rd_w, s_rd_h, s_rd_col, s_rd_row;
static int32_t  s_rd_active;

/* Requests from the port: top lines the original cut off, and whole pages. */
static uint32_t s_show_a, s_show_b, s_show_h, s_show_rows;
static int      s_whole_pages;

static gpu_vblank_cb s_present;

static uint16_t rgb15(uint32_t c)
{
    return (uint16_t)((c >> 3 & 0x1F) | (c >> 11 & 0x1F) << 5 | (c >> 19 & 0x1F) << 10);
}
static int32_t signed11(uint32_t v) { return (int32_t)((v & 0x7FF) ^ 0x400) - 0x400; }

/* --- revealed top lines (psx_mod_set_reveal_top_rows) -------------------------------- */
void gpu_set_reveal_top_rows(int top_a, int top_b, int height, int rows)
{
    s_show_a = (uint32_t)top_a;
    s_show_b = (uint32_t)top_b;
    s_show_h = (uint32_t)height;
    s_show_rows = (uint32_t)rows;
}
void gpu_set_whole_page_rects(int on) { s_whole_pages = on != 0; }

static int is_top(uint32_t y) { return s_show_rows && (y == s_show_a || y == s_show_b); }

/* `y` is the original top edge of the frame being drawn on. */
static int starts_at_top(int32_t y) { return y >= 0 && is_top((uint32_t)y) && s_top + s_show_rows == (uint32_t)y; }

/* A band without a texture (menu title, filter) half a screen wide or more that starts
 * at that edge: it is raised to cover the revealed lines. */
static void raise_band(Vertex* v)
{
    int first = -1, second = -1;
    if (!s_show_rows) return;
    for (int i = 0; i < 4; i++) {
        if (starts_at_top(v[i].y)) {
            if (first < 0) first = i;
            else if (second < 0) second = i;
            else return;
        } else if (v[i].y < (int32_t)(s_top + s_show_rows)) {
            return;
        }
    }
    if (second < 0) return;
    const int32_t wide = v[first].x - v[second].x;
    if ((wide < 0 ? -wide : wide) < FULL_QUAD) return;
    v[first].y -= (int32_t)s_show_rows;
    v[second].y -= (int32_t)s_show_rows;
}

/* --- PGXP: exact positions and depth, if active ------------------------------------------- */
static uint32_t word_addr(const Vertex* v) { return s_addr == NO_ADDR ? NO_ADDR : s_addr + (uint32_t)v->word * 4u; }

static void precise(const Vertex* const t[3])
{
    const int want_depth = gl_renderer_pgxp_render_wanted();
    int exact = 0;
    int32_t x[3], y[3];
    float z[3] = { 0 };
    if (sfex_exact_geometry) {
        for (int i = 0; i < 3; i++) {
            const uint32_t word = s_cmd[t[i]->word];
            exact += sfex_exact_find(word_addr(t[i]), word, &x[i], &y[i], &z[i]) != SFEX_EXACT_NONE;
            x[i] = (int32_t)((int64_t)x[i] + (int64_t)(t[i]->x - signed11(word)) * 65536);
            y[i] = (int32_t)((int64_t)y[i] + (int64_t)(t[i]->y - signed11(word >> 16)) * 65536);
        }
    }
    const int depth = want_depth && z[0] && z[1] && z[2];
    sfex_draw->set_exact(exact || depth ? x : NULL, y);
    sfex_draw->set_z(depth ? z : NULL);
}

static void perspective(const Vertex* const t[3])
{
    float q[3], most = 0;
    sfex_draw->set_q(NULL);
    if (!sfex_exact_perspective || s_addr == NO_ADDR) return;
    for (int i = 0; i < 3; i++) {
        const float depth = sfex_exact_depth(word_addr(t[i]), s_cmd[t[i]->word]);
        if (depth <= 0) return;
        q[i] = 1.0f / depth;
        if (q[i] > most) most = q[i];
    }
    for (int i = 0; i < 3; i++) q[i] /= most;
    sfex_draw->set_q(q);
}

/* The four corners come exact from the 3D math: it is part of the stage, not a
 * flat drawing, even if it fits a rectangle. */
static int is_scenery(const Vertex* v)
{
    if (!sfex_exact_on || s_addr == NO_ADDR) return 0;
    for (int i = 0; i < 4; i++) {
        int32_t x, y;
        float z;
        if (sfex_exact_find(word_addr(&v[i]), s_cmd[v[i].word], &x, &y, &z) != SFEX_EXACT_TRACKED)
            return 0;
    }
    return 1;
}

/* --- drawing ------------------------------------------------------------------------------- */
static int outside(int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    return x1 < (int32_t)s_left || x0 > (int32_t)s_right || y1 < (int32_t)s_top || y0 > (int32_t)s_bottom;
}
static int polygon_outside(const Vertex* v, int n)
{
    int32_t x0 = v[0].x, x1 = x0, y0 = v[0].y, y1 = y0;
    for (int i = 1; i < n; i++) {
        if (v[i].x < x0) x0 = v[i].x;
        if (v[i].x > x1) x1 = v[i].x;
        if (v[i].y < y0) y0 = v[i].y;
        if (v[i].y > y1) y1 = v[i].y;
    }
    return outside(x0, y0, x1, y1);
}
static uint16_t page(void) { return (uint16_t)(s_page_x | s_page_y << 4 | s_blend << 5 | s_page_depth << 7); }

/* A texture that reaches the edge of its page stores 255 where 256 goes. */
static void whole_page(int* a, int* b, int size)
{
    if (*b == 255 && size == 256 - *a) *b = 256;
    else if (*a == 255 && size == 256 - *b) *b -= 1;        /* mirrored */
}

/* Four corners forming a straight rectangle, on the screen and in the texture. */
static int textured_rect(const Vertex* v, uint16_t clut_x, uint16_t clut_y, uint16_t tpage, int raw)
{
    if (v[0].y != v[1].y || v[2].y != v[3].y || v[0].x != v[2].x || v[1].x != v[3].x ||
        v[0].u != v[2].u || v[1].u != v[3].u || v[0].v != v[1].v || v[2].v != v[3].v || is_scenery(v))
        return 0;
    const Vertex* l = v[0].x < v[1].x ? &v[0] : &v[1];
    const Vertex* r = v[0].x < v[1].x ? &v[1] : &v[0];
    const Vertex* t = v[0].y < v[2].y ? &v[0] : &v[2];
    const Vertex* b = v[0].y < v[2].y ? &v[2] : &v[0];
    const int w = r->x - l->x, h = b->y - t->y;
    int u0 = l->u, u1 = r->u, v0 = t->v, v1 = b->v;
    if (w <= 0 || h <= 0) return 0;
    if (s_whole_pages) {
        whole_page(&u0, &u1, w);
        whole_page(&v0, &v1, h);
    }
    sfex_draw->tex_rect(l->x, t->y, w, h, u0, v0, u1, v1, v[0].color, clut_x, clut_y, tpage, raw);
    return 1;
}

/* A quad without a texture that is a rectangle is drawn whole: as two
 * triangles, a transparent one would blend the diagonal twice. */
static int flat_rect(const Vertex* v, int32_t* x, int32_t* y, int* w, int* h)
{
    int32_t x0 = v[0].x, x1 = x0, y0 = v[0].y, y1 = y0;
    unsigned corners = 0;
    for (int i = 1; i < 4; i++) {
        if (v[i].x < x0) x0 = v[i].x;
        if (v[i].x > x1) x1 = v[i].x;
        if (v[i].y < y0) y0 = v[i].y;
        if (v[i].y > y1) y1 = v[i].y;
    }
    for (int i = 0; i < 4; i++) {
        if ((v[i].x != x0 && v[i].x != x1) || (v[i].y != y0 && v[i].y != y1)) return 0;
        corners |= 1u << ((v[i].x == x0 ? 0 : 1) + (v[i].y == y0 ? 0 : 2));
    }
    *x = x0;
    *y = y0;
    *w = x1 - x0;
    *h = y1 - y0;
    return corners == 15u;
}

static void triangle(const Vertex* a, const Vertex* b, const Vertex* c, int textured, int shaded, int raw,
                     uint16_t clut_x, uint16_t clut_y, uint16_t tpage)
{
    const Vertex* const t[3] = { a, b, c };
    const int x[3] = { a->x, b->x, c->x }, y[3] = { a->y, b->y, c->y };
    precise(t);
    if (textured) {
        const int u[3] = { a->u, b->u, c->u }, v[3] = { a->v, b->v, c->v };
        const uint32_t color[3] = { a->color, b->color, c->color };
        perspective(t);
        sfex_draw->tex_triangle(x, y, u, v, color, clut_x, clut_y, tpage, raw);
    } else {
        const uint16_t color[3] = { rgb15(a->color), rgb15(b->color), rgb15(c->color) };
        sfex_draw->triangle(x, y, color, shaded);
    }
}

/* Intro, the tiger and the dragon: the first two rows of the image bring leftovers of another texture. The
 * original cut them off with the top 12; here they are covered with the third one. */
static void stray_rows(const Vertex* v, uint16_t clut_x, uint16_t clut_y, uint16_t tpage, int raw)
{
    if (!s_show_rows || clut_x != 256 || clut_y != 506 || (tpage & 0x1E) != 0x1C || v[0].y != (int32_t)s_top || v[1].y != v[0].y ||
        v[2].y - v[0].y != 240 || v[1].x - v[0].x != 256 || v[0].v || v[1].v || v[2].v != 240 || v[3].v != 240) return;
    for (int i = 0; i < 2; i++)
        sfex_draw->tex_rect(v[0].x, v[0].y + i, 256, 1, v[0].u, 2, v[1].u, 3, v[0].color, clut_x, clut_y, tpage, raw);
}

/* 20..3F: 3 or 4 corners, with or without a texture, in one color or with a gradient. */
static void polygon(uint32_t op)
{
    const int raw = op & 1, semi = op >> 1 & 1, textured = op >> 2 & 1, quad = op >> 3 & 1, shaded = op >> 4 & 1;
    const int n = quad ? 4 : 3, stride = 1 + textured + shaded;
    uint16_t clut_x = 0, clut_y = 0, tpage = 0;
    Vertex v[4];
    int32_t px[4], py[4];

    for (int i = 0; i < n; i++) {
        const int at = 1 + i * stride;
        v[i].word = at;
        v[i].x = px[i] = signed11(s_cmd[at]);
        v[i].y = py[i] = signed11(s_cmd[at] >> 16);
        v[i].color = s_cmd[shaded ? at - 1 : 0] & 0xFFFFFFu;
        v[i].u = textured ? (int)(s_cmd[at + 1] & 0xFF) : 0;
        v[i].v = textured ? (int)(s_cmd[at + 1] >> 8 & 0xFF) : 0;
    }
    if (textured) {
        const uint32_t clut = s_cmd[2] >> 16, word = s_cmd[2 + stride] >> 16;
        clut_x = (uint16_t)((clut & 0x3F) * 16);
        clut_y = (uint16_t)(clut >> 6 & (VRAM_H - 1));
        tpage = (uint16_t)(word & 0x1FF);
        s_page_x = word & 15;                       /* stays for the rectangles that follow */
        s_page_y = word >> 4 & 1;
        s_blend = word >> 5 & 3;
        s_page_depth = word >> 7 & 3;
    }
    /* The chip discards triangles that are too large. */
    const int skip_a = too_big(px, py, 3);
    const int skip_b = !quad || too_big(px + 1, py + 1, 3);
    if (skip_a && skip_b) return;

    if (quad && !textured && !shaded && v[0].x == v[2].x && v[1].x == v[3].x && v[0].y == v[1].y &&
        v[2].y == v[3].y && v[0].x <= 0 && v[0].y <= 0) {   /* a filter over the whole screen */
        GpuDisplayInfo d;
        gpu_get_display_info(&d);
        if (v[1].x >= (int32_t)(d.width ? d.width : 320u) && v[2].y >= (int32_t)(d.height ? d.height : 240u)) {
            sfex_draw->set_semi(semi, (int)s_blend);
            sfex_draw->rect(v[0].x + s_off_x, v[0].y + s_off_y, v[1].x - v[0].x, v[2].y - v[0].y,
                              rgb15(v[0].color));
            return;
        }
    }
    for (int i = 0; i < n; i++) {
        v[i].x += s_off_x;
        v[i].y += s_off_y;
    }
    if (quad && !textured) raise_band(v);
    if (polygon_outside(v, n)) return;

    sfex_draw->set_semi(semi, (int)s_blend);
    if (quad && !shaded) {
        int32_t x, y;
        int w, h;
        if (textured && textured_rect(v, clut_x, clut_y, tpage, raw)) { stray_rows(v, clut_x, clut_y, tpage, raw); return; }
        if (!textured && semi && flat_rect(v, &x, &y, &w, &h) && w > 0 && h > 0) {
            sfex_draw->rect(x, y, w, h, rgb15(v[0].color));
            return;
        }
    }
    if (!skip_a) triangle(&v[0], &v[1], &v[2], textured, shaded, raw, clut_x, clut_y, tpage);
    if (!skip_b) triangle(&v[2], &v[1], &v[3], textured, shaded, raw, clut_x, clut_y, tpage);
    if (quad && textured) stray_rows(v, clut_x, clut_y, tpage, raw);
}

/* 60..7F: rectangles and sprites. */
static void rectangle(uint32_t op)
{
    static const int k_size[4] = { 0, 1, 8, 16 };
    const int raw = op & 1, semi = op >> 1 & 1, textured = op >> 2 & 1, fixed = k_size[op >> 3 & 3];
    const int32_t x = signed11(s_cmd[1]) + s_off_x, y = signed11(s_cmd[1] >> 16) + s_off_y;
    int w = fixed, h = fixed;

    if (!fixed && textured) {
        w = (int)(s_cmd[3] & 0x3FF);
        h = (int)(s_cmd[3] >> 16 & (VRAM_H - 1));
    } else if (!fixed) {
        w = (int)(s_cmd[2] & 0xFFFF);
        h = (int)(s_cmd[2] >> 16);
        if (w > 1023) w = 1023;
        if (h > 511) h = 511;
    }
    if (w <= 0 || h <= 0 || outside(x, y, x + w - 1, y + h - 1)) return;
    sfex_draw->set_semi(semi, (int)s_blend);
    if (!textured) {
        sfex_draw->rect(x, y, w, h, rgb15(s_cmd[0]));
        return;
    }
    const int u = (int)(s_cmd[2] & 0xFF), v = (int)(s_cmd[2] >> 8 & 0xFF);
    const uint32_t clut = s_cmd[2] >> 16, color = s_cmd[0] & 0xFFFFFFu;
    const uint16_t clut_x = (uint16_t)((clut & 0x3F) * 16), clut_y = (uint16_t)(clut >> 6 & (VRAM_H - 1));
    if (!fixed && (uint32_t)h == s_show_h && starts_at_top(y)) {
        /* A full-height background also covers the revealed lines: if the texture
         * repeats it starts earlier; if it is an image, it is stretched. */
        const int up = (int)s_show_rows;
        const uint32_t mask = s_window >> 5 & 0x1F;
        if (!mask) {
            sfex_draw->tex_rect(x, y - up, w, h + up, u, v, u + w, v + h, color, clut_x, clut_y, page(), raw);
            return;
        }
        const int period = (int)(mask & (~mask + 1u)) * 8;
        int above = v - up;
        while (above < 0) above += period;
        sfex_draw->tex_rect(x, y - up, w, up, u, above, u + w, above + up, color, clut_x, clut_y, page(), raw);
    }
    sfex_draw->tex_rect(x, y, w, h, u, v, u + w, v + h, color, clut_x, clut_y, page(), raw);
}

/* 40..47 and 50..57: a single line. */
static void line(uint32_t op)
{
    const int shaded = op >> 4 & 1;
    const uint32_t to = s_cmd[shaded ? 3 : 2];
    int32_t x0 = signed11(s_cmd[1]), y0 = signed11(s_cmd[1] >> 16), x1 = signed11(to), y1 = signed11(to >> 16);
    if (line_too_big(x0, y0, x1, y1)) return;
    x0 += s_off_x;
    x1 += s_off_x;
    y0 += s_off_y;
    y1 += s_off_y;
    if (outside(x0 < x1 ? x0 : x1, y0 < y1 ? y0 : y1, x0 > x1 ? x0 : x1, y0 > y1 ? y0 : y1)) return;
    sfex_draw->set_semi(op >> 1 & 1, (int)s_blend);
    sfex_draw->line(x0, y0, rgb15(s_cmd[0]), x1, y1, rgb15(s_cmd[shaded ? 2 : 0]), shaded);
}

/* 48..4F and 58..5F: a line with several points, up to the end mark. The mark only counts
 * from the third point. s_line_step: points read; with a gradient, 1 and 3 = a color comes next. */
static void polyline(uint32_t word)
{
    const int end = (word & 0xF000F000u) == 0x50005000u;
    const int32_t x = signed11(word) + s_off_x, y = signed11(word >> 16) + s_off_y;
    if (s_state == POLYLINE) {
        if (s_line_step >= 2 && end) { s_state = IDLE; return; }
        if (s_line_step && !line_too_big(s_line_x, s_line_y, x, y))
            sfex_draw->line(s_line_x, s_line_y, s_line_color, x, y, s_line_color, 0);
        if (s_line_step < 2) s_line_step++;
    } else if (s_line_step & 1) {
        if (s_line_step == 3 && end) { s_state = IDLE; return; }
        s_line_color = rgb15(word);
        s_line_step = 2;
        return;
    } else {
        if (s_line_step && !line_too_big(s_line_x, s_line_y, x, y))
            sfex_draw->line(s_line_x, s_line_y, s_line_prev_color, x, y, s_line_color, 1);
        s_line_prev_color = s_line_color;
        s_line_step = s_line_step ? 3 : 1;
    }
    s_line_x = x;
    s_line_y = y;
}

/* --- video memory -------------------------------------------------------------------------- */
static void fill(void)
{
    uint32_t y = s_cmd[1] >> 16 & (VRAM_H - 1), h = s_cmd[2] >> 16 & (VRAM_H - 1);
    if (h == s_show_h && is_top(y)) {
        y -= s_show_rows;
        h += s_show_rows;
    }
    sfex_draw->fill((int)(s_cmd[1] & 0x3F0), (int)y, (int)(((s_cmd[2] & 0x3FF) + 15u) & ~15u), (int)h, rgb15(s_cmd[0]));
}
static void copy(void)
{
    int sy = (int)(s_cmd[1] >> 16 & (VRAM_H - 1)), dy = (int)(s_cmd[2] >> 16 & (VRAM_H - 1));
    int w = (int)(s_cmd[3] & 0x3FF), h = (int)(s_cmd[3] >> 16 & (VRAM_H - 1));
    if (!w) w = (int)VRAM_W;
    if (!h) h = (int)VRAM_H;
    if ((uint32_t)h == s_show_h && is_top((uint32_t)sy) && is_top((uint32_t)dy)) {
        sy -= (int)s_show_rows;
        dy -= (int)s_show_rows;
        h += (int)s_show_rows;
    }
    sfex_draw->copy((int)(s_cmd[1] & 0x3FF), sy, (int)(s_cmd[2] & 0x3FF), dy, w, h);
}
static void area(uint16_t* x, uint16_t* y, uint16_t* w, uint16_t* h)
{
    *x = (uint16_t)(s_cmd[1] & 0x3FF);
    *y = (uint16_t)(s_cmd[1] >> 16 & (VRAM_H - 1));
    *w = (uint16_t)(s_cmd[2] & 0x3FF ? s_cmd[2] & 0x3FF : VRAM_W);
    *h = (uint16_t)(s_cmd[2] >> 16 & (VRAM_H - 1) ? s_cmd[2] >> 16 & (VRAM_H - 1) : VRAM_H);
}
/* Online. Before each fight the game keeps a photo of the screen (the VS one) and later uploads it
 * again. Those pixels would stay in its memory, which has to be the same on both PCs, and they depend on
 * the card and on whether the frame was drawn or redone without a picture. So it gets a mark, each pair of
 * pixels says where it came from, and on uploading it is swapped for this PC's photo (the game sets bit
 * 15 on each pixel: that is respected). */
enum { SHOT_W = 512, SHOT_H = 480 };
static uint16_t s_shot[SHOT_H][SHOT_W];
static int in_shot(int x, int y) { return x < SHOT_W && y < SHOT_H; }
static uint16_t shot_mark(int x, int y) { return (uint16_t)(x & 1 ? 0x5A00 | x >> 1 : 0x2400 | y); }
static void shot_take(int x, int y, int w, int h)
{
    for (int r = y; r < y + h && r < SHOT_H; r++)
        for (int c = x; c < x + w && c < SHOT_W; c++) s_shot[r][c] = sfex_draw->read(c, r);
}
static int shot_give(uint16_t* p, int n)                  /* a row the game uploads */
{
    int given = 0;
    for (int i = 0; i + 1 < n; ) {
        const int y = p[i] & 0x1FF, x = (p[i + 1] & 0xFF) * 2;
        int run = 0;                                      /* how many in a row: a texture can look alike in two */
        while (i + run + 1 < n && x + run < SHOT_W && y < SHOT_H && 
               (p[i + run] & 0x7FFF) == shot_mark(0, y) && (p[i + run + 1] & 0x7FFF) == shot_mark(x + run + 1, y)) run += 2;
        if (run < 16) run = 0;
        for (int k = 0; k < run; k++) p[i + k] = s_shot[y][x + k] | (p[i + k] & 0x8000);
        given += run;
        i += run ? run : 2;
    }
    return given;
}
static void upload_begin(void)
{
    area(&s_up_x, &s_up_y, &s_up_w, &s_up_h);
    s_up_col = s_up_row = 0;
    s_up_left = ((uint32_t)s_up_w * s_up_h + 1u) / 2u;
    s_state = UPLOAD;
}
static void upload_end(void)
{
    for (uint32_t r = 0; r < s_up_h; r++)
        for (uint32_t c = 0; c < s_up_w; c++)
            s_up_pixels[r * s_up_w + c] = s_vram[((s_up_y + r) % VRAM_H) * VRAM_W + (s_up_x + c) % VRAM_W];
    if (psx_netplay_active()) {
        int given = 0;
        for (uint32_t r = 0; r < s_up_h; r++) given += shot_give(s_up_pixels + r * s_up_w, s_up_w);
        for (uint32_t r = 0; given && r < s_up_h; r++)
            for (uint32_t c = 0; c < s_up_w; c++)
                s_vram[((s_up_y + r) % VRAM_H) * VRAM_W + (s_up_x + c) % VRAM_W] = s_up_pixels[r * s_up_w + c];
    }
    sfex_draw->put(s_up_x, s_up_y, s_up_w, s_up_h, s_up_pixels);
    s_state = IDLE;
    s_up_left = 0;
}
static void upload(uint32_t word)
{
    for (int i = 0; i < 2; i++, word >>= 16) {
        const uint32_t x = (uint32_t)(s_up_x + s_up_col) % VRAM_W, y = (uint32_t)(s_up_y + s_up_row) % VRAM_H;
        if (!s_mask_check || !(sfex_draw->read((int)x, (int)y) & 0x8000)) {
            s_vram[y * VRAM_W + x] = (uint16_t)(word | (s_mask_set ? 0x8000u : 0u));
        }
        if (++s_up_col == s_up_w) {
            s_up_col = 0;
            if (++s_up_row == s_up_h) { upload_end(); return; }
        }
    }
    if (--s_up_left == 0) upload_end();
}
static void read_begin(void)
{
    static int s_told;
    if (!s_told++) sfex_logf("sfex: the game read the video memory\n");
    area(&s_rd_x, &s_rd_y, &s_rd_w, &s_rd_h);
    s_rd_col = s_rd_row = 0;
    s_rd_active = 1;
    if (psx_netplay_active()) shot_take(s_rd_x, s_rd_y, s_rd_w, s_rd_h);
}
uint32_t gpu_read_gpuread(void)
{
    uint32_t word = 0;
    if (!s_rd_active) return s_answer;
    for (int i = 0; i < 2; i++) {
        const int x = (s_rd_x + s_rd_col) % (int)VRAM_W, y = (s_rd_y + s_rd_row) % (int)VRAM_H;
        word |= (uint32_t)(psx_netplay_active() && in_shot(x, y) ? shot_mark(x, y) : sfex_draw->read(x, y)) << (i * 16);
        if (++s_rd_col == s_rd_w) {
            if (s_rd_row + 1 == s_rd_h) s_rd_active = 0;
            else { s_rd_row++; s_rd_col = 0; }
        }
    }
    s_answer_bus = word;
    return word;
}

/* --- commands ---------------------------------------------------------------------------------- */
static void set_area(void) { sfex_draw->set_area((int)s_left, (int)s_top, (int)s_right, (int)s_bottom); }

static void setting(uint32_t op, uint32_t v)
{
    switch (op) {
    case 0xE1:
        s_page_x = v & 15;
        s_page_y = v >> 4 & 1;
        s_blend = v >> 5 & 3;
        s_page_depth = v >> 7 & 3;
        s_dither = v >> 9 & 1;
        s_to_display = v >> 10 & 1;
        sfex_draw->set_dither((int)s_dither);
        break;
    case 0xE2:
        s_window = v & 0xFFFFF;
        sfex_draw->set_window(s_window);
        break;
    case 0xE3:
        s_left = v & 0x3FF;
        s_top = v >> 10 & 0x3FF;
        if (is_top(s_top)) s_top -= s_show_rows;
        set_area();
        break;
    case 0xE4:
        s_right = v & 0x3FF;
        s_bottom = v >> 10 & 0x3FF;
        set_area();
        break;
    case 0xE5:
        s_off_x = signed11(v);
        s_off_y = signed11(v >> 11);
        break;
    case 0xE6:
        s_mask_set = v & 1;
        s_mask_check = v >> 1 & 1;
        sfex_draw->set_mask((int)s_mask_set, (int)s_mask_check);
        break;
    }
}

/* Words of each command; -1 = line with several points. */
static int command_words(uint32_t op)
{
    static const uint8_t k_rect[4] = { 3, 2, 2, 2 };
    switch (op >> 5) {
    case 0: return op == 2 ? 3 : 1;
    case 1: return 1 + (op & 8 ? 4 : 3) * (1 + (op >> 2 & 1) + (op >> 4 & 1)) - (op >> 4 & 1);
    case 2: return op & 8 ? -1 : op & 16 ? 4 : 3;
    case 3: return k_rect[op >> 3 & 3] + (int)(op >> 2 & 1);
    case 4: return 4;
    case 5: case 6: return 3;
    default: return 1;
    }
}

static void execute(void)
{
    const uint32_t op = s_cmd[0] >> 24;
    switch (op >> 5) {
    case 0:
        if (op == 2) { s_count_fill++; fill(); }
        else if (op < 2) s_count_nop++;
        break;
    case 1: s_count_draw++; polygon(op); break;
    case 2: s_count_draw++; line(op); break;
    case 3: s_count_draw++; rectangle(op); break;
    case 4: s_count_copy++; copy(); break;
    case 5: s_count_copy++; upload_begin(); break;
    case 6: s_count_copy++; read_begin(); break;
    default:
        if (op >= 0xE1 && op <= 0xE6) s_count_env++;
        setting(op, s_cmd[0] & 0xFFFFFFu);
    }
}

void gpu_set_gp0_source(uint32_t addr) { s_next_addr = addr; }

void gpu_write_gp0(uint32_t word)
{
    s_words++;
    switch (s_state) {
    case UPLOAD: upload(word); return;
    case POLYLINE: case POLYLINE_SHADED: polyline(word); return;
    case COLLECTING:
        s_cmd[s_have++] = word;
        break;
    default:
        s_need = command_words(word >> 24);
        if (s_need < 0) {
            s_state = word >> 28 & 1 ? POLYLINE_SHADED : POLYLINE;
            s_line_semi = (int32_t)(word >> 25 & 1);
            s_line_color = s_line_prev_color = rgb15(word);
            s_line_step = 0;
            sfex_draw->set_semi(s_line_semi, (int)s_blend);
            s_count_draw++;
            return;
        }
        s_cmd[0] = word;
        s_addr = s_next_addr;
        s_have = 1;
        s_state = COLLECTING;
    }
    if (s_have < s_need) return;
    s_state = IDLE;
    execute();
}

/* A node of the drawing list: almost always whole commands. */
void gpu_submit_gp0_node(uint32_t addr, uint32_t count, const uint32_t* words)
{
    for (uint32_t at = 0; at < count;) {
        const uint32_t from = (addr + 4u + at * 4u) & 0x1FFFFCu;
        const int n = s_state == IDLE ? command_words(words[at] >> 24) : 0;
        if (n > 0 && (uint32_t)n <= count - at) {
            memcpy(s_cmd, words + at, (size_t)n * 4u);
            s_words += (uint32_t)n;
            s_addr = from;
            s_next_addr = (addr + 4u + (at + (uint32_t)n - 1u) * 4u) & 0x1FFFFCu;
            s_have = s_need = n;
            execute();
            at += (uint32_t)n;
        } else {
            s_next_addr = from;
            gpu_write_gp0(words[at++]);
        }
    }
}

/* --- screen -------------------------------------------------------------------------------------- */
static void reset(int clear)
{
    if (clear) {
        memset(s_vram, 0, sizeof(s_vram));
    }
    sfex_draw->init(s_vram);
    memset(s_cmd, 0, sizeof(s_cmd));
    s_state = IDLE;
    s_have = s_need = 0;
    s_next_addr = s_addr = NO_ADDR;
    s_line_color = s_line_prev_color = 0;
    s_line_x = s_line_y = s_line_semi = s_line_step = 0;
    s_up_x = s_up_y = s_up_w = s_up_h = s_up_col = s_up_row = 0;
    s_up_left = 0;
    s_rd_x = s_rd_y = s_rd_w = s_rd_h = s_rd_col = s_rd_row = 0;
    s_rd_active = 0;
    s_page_x = s_page_y = s_blend = s_page_depth = s_dither = s_to_display = 0;
    sfex_draw->set_dither(0);
    s_window = s_mask_set = s_mask_check = 0;
    s_left = s_top = s_right = s_bottom = 0;
    s_off_x = s_off_y = 0;
    s_hres = s_hres368 = s_vres = s_pal = s_deep = s_interlace = s_reverse = s_field = 0;
    (void)psx_video_timing_set_pal(0);
    s_off = 1;
    s_irq = s_dma = s_line = 0;
    s_show_x = s_show_y = 0;
    s_h1 = 0x200;
    s_h2 = 0xC00;
    s_v1 = 0x010;
    s_v2 = 0x100;
    s_answer = s_answer_bus = 0;
}
void gpu_init(void)
{
    reset(1);
    gpu_set_power_on_video_mode((int)s_power_on_pal);
}
void gpu_set_power_on_video_mode(int pal)
{
    s_power_on_pal = s_pal = pal ? 1u : 0u;
    (void)psx_video_timing_set_pal((int)s_pal);
}

static uint32_t display_mode(void)
{
    return s_hres | s_vres << 2 | s_pal << 3 | s_deep << 4 | s_interlace << 5 | s_hres368 << 6 | s_reverse << 7;
}
static void set_display_mode(uint32_t v)
{
    const uint32_t before = display_mode();
    s_hres = v & 3;
    s_vres = v >> 2 & 1;
    s_pal = (uint32_t)psx_gp1_display_mode_is_pal(v);
    s_deep = v >> 4 & 1;
    s_interlace = v >> 5 & 1;
    s_hres368 = v >> 6 & 1;
    s_reverse = v >> 7 & 1;
    if (!s_interlace) s_field = 0;
    (void)psx_video_timing_set_pal((int)s_pal);
    if (display_mode() == before) return;
    if (s_deep) sfex_logf("sfex: the game asked for 24-bit video\n");
}
static void get_info(uint32_t which)
{
    switch (which) {
    case 2: s_answer = (s_answer_bus & 0xFFF00000u) | s_window; break;
    case 3: s_answer = (s_answer_bus & 0xFFF00000u) | s_left | s_top << 10; break;
    case 4: s_answer = (s_answer_bus & 0xFFF00000u) | s_right | s_bottom << 10; break;
    case 5: s_answer = (s_answer_bus & 0xFFC00000u) | ((uint32_t)s_off_x & 0x7FF) |
                       ((uint32_t)s_off_y & 0x7FF) << 11; break;
    case 7: s_answer = 2; break;        /* the chip's version */
    case 8: s_answer = 0; break;
    default: return;
    }
    s_answer_bus = s_answer;
}
void gpu_write_gp1(uint32_t v)
{
    const uint32_t op = v >> 24 & 0x3F;
    switch (op) {
    case 0: reset(0); break;
    case 1:
        s_state = IDLE;
        s_have = s_need = 0;
        s_up_left = 0;
        break;
    case 2: s_irq = 0; break;
    case 3: s_off = v & 1; break;
    case 4: s_dma = v & 3; break;
    case 5:
        s_show_x = v & 0x3FF;
        s_show_y = v >> 10 & (VRAM_H - 1);
        break;
    case 6:
        s_h1 = v & 0xFFF;
        s_h2 = v >> 12 & 0xFFF;
        break;
    case 7:
        s_v1 = v & 0x3FF;
        s_v2 = v >> 10 & 0x3FF;
        break;
    case 8: set_display_mode(v); break;
    default:
        if (op >= 0x10 && op < 0x20) get_info(v & 15);
        else sfex_logf("sfex: unknown screen command: %08X\n", (unsigned)v);
    }
}

uint32_t gpu_read_gpustat(void)
{
    uint32_t odd = s_line;
    if (s_interlace && s_vres) {        /* 0 while the vertical blank lasts */
        const uint32_t lines = s_pal ? 314u : 263u;
        const uint32_t start = s_v1 < lines ? s_v1 : lines, end = s_v2 < lines ? s_v2 : lines;
        const uint64_t phase = interrupts_get_cycles_since_vblank();
        if (phase * lines < (uint64_t)(lines - (end > start ? end - start : 0u)) * g_psx_vblank_cycles) odd = 0;
    }
    return s_page_x | s_page_y << 4 | s_blend << 5 | s_page_depth << 7 | s_dither << 9 | s_to_display << 10 |
           s_mask_set << 11 | s_mask_check << 12 | s_field << 13 | s_reverse << 14 | s_hres368 << 16 |
           s_hres << 17 | s_vres << 19 | s_pal << 20 | s_deep << 21 | s_interlace << 22 | s_off << 23 |
           s_irq << 24 | (s_dma ? 1u << 25 : 0u) | 1u << 26 | (s_rd_active ? 1u << 27 : 0u) | 1u << 28 |
           s_dma << 29 | odd << 31;
}

void gpu_get_display_info(GpuDisplayInfo* out)
{
    static const uint32_t k_clock[4] = { 10, 8, 5, 4 }, k_width[4] = { 256, 320, 512, 640 };
    const uint32_t clock = s_hres368 ? 7 : k_clock[s_hres];
    uint32_t w = s_hres368 ? 368 : k_width[s_hres];
    if (s_h2 > s_h1) {
        w = ((s_h2 - s_h1) / clock + 2u) & ~3u;
        if (!w) w = 4;
    }
    /* The requested lines that fall inside the screen, and how far they are from the center. */
    const int first = s_pal ? 20 : 16, last = s_pal ? 308 : 256, middle = s_pal ? 0xA3 : 0x88;
    const int y1 = (int)s_v1 < first ? first : (int)s_v1 > last ? last : (int)s_v1;
    const int y2 = (int)s_v2 < first ? first : (int)s_v2 > last ? last : (int)s_v2;
    uint32_t h = s_v2 <= s_v1 ? 240u : y2 > y1 ? (uint32_t)(y2 - y1) : 0u;
    if (s_vres) h *= 2u;
    memset(out, 0, sizeof(*out));
    out->display_x = s_show_x;
    out->display_y = s_show_y;
    out->disabled = (int)s_off;
    out->width = w > 640 ? 640 : w;
    out->height = h > 512 ? 512 : h;
    out->screen_offset_y = (s_v2 > s_v1 && y2 > y1 ? (y1 + y2 - middle * 2) / 2 : 0) * (s_vres ? 2 : 1);
}
uint32_t gpu_display_pixel_argb(const GpuDisplayInfo* d, uint32_t x, uint32_t y)
{
    const uint32_t c = s_vram[(d->display_y + y) % VRAM_H * VRAM_W + (d->display_x + x) % VRAM_W];
    const uint32_t r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
    return 0xFF000000u | (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);
}
const uint16_t* gpu_get_vram(void) { return s_vram; }
void gpu_get_gp0_stats(uint64_t* nop, uint64_t* fills, uint64_t* draw, uint64_t* env, uint64_t* copies)
{
    *nop = s_count_nop;
    *fills = s_count_fill;
    *draw = s_count_draw;
    *env = s_count_env;
    *copies = s_count_copy;
}

/* --- a frame (VBlank) ------------------------------------------------------------------------------- */
void gpu_set_vblank_callback(gpu_vblank_cb present) { s_present = present; }

void gpu_vblank_tick(void)
{
    s_line ^= 1u;
    if (s_interlace) s_field = s_line ^ 1u;
    sfex_options_vblank();
    psx_irq_raise(0, 0);
    if (!s_present) return;
    if (sfex_rollback_frame_begin() || g_sfex_resimulating) return;                        /* no picture or keyboard: they already went by */
    s_present();
    sfex_rollback_frame_end();
}

/* --- save states ---------------------------------------------------------------------------------------
 * The same format gpu.c wrote; `skip` is what does not exist here. */

#include "sfex_wire.h"

typedef struct Wire { PstW w; PstR r; int reading; } Wire;

static void w32(Wire* s, uint32_t* v)
{
    if (s->reading) pst_r_u32(&s->r, v);
    else pst_w_u32(&s->w, *v);
}
static void i32(Wire* s, int32_t* v)
{
    if (s->reading) pst_r_i32(&s->r, v);
    else pst_w_i32(&s->w, *v);
}
static void w16(Wire* s, uint16_t* v)
{
    if (s->reading) pst_r_u16(&s->r, v);
    else pst_w_u16(&s->w, *v);
}
static void skip(Wire* s, int n, uint32_t value)
{
    while (n--) {
        uint32_t v = value;
        w32(s, &v);
    }
}
static void registers(Wire* s)
{
    uint32_t* const a[] = { &s_page_x, &s_page_y, &s_blend, &s_page_depth, &s_dither, &s_to_display };
    uint32_t* const b[] = { &s_window, &s_mask_set, &s_mask_check, &s_field, &s_reverse, &s_left, &s_top,
                            &s_right, &s_bottom };
    uint32_t* const c[] = { &s_hres, &s_hres368, &s_vres, &s_pal, &s_deep, &s_interlace, &s_off, &s_irq, &s_dma,
                            &s_line, &s_show_x, &s_show_y, &s_h1, &s_h2, &s_v1, &s_v2, &s_answer, &s_state };
    uint16_t* const up[] = { &s_up_x, &s_up_y, &s_up_w, &s_up_h, &s_up_col, &s_up_row };
    uint16_t* const rd[] = { &s_rd_x, &s_rd_y, &s_rd_w, &s_rd_h, &s_rd_col, &s_rd_row };
    for (int i = 0; i < 6; i++) w32(s, a[i]);
    skip(s, 1, 0);
    for (int i = 0; i < 9; i++) w32(s, b[i]);
    i32(s, &s_off_x);
    i32(s, &s_off_y);
    for (int i = 0; i < 18; i++) w32(s, c[i]);
    for (int i = 0; i < 16; i++) w32(s, &s_cmd[i]);
    i32(s, &s_have);
    i32(s, &s_need);
    w32(s, &s_next_addr);
    w32(s, &s_addr);
    w16(s, &s_line_color);
    i32(s, &s_line_x);
    i32(s, &s_line_y);
    w16(s, &s_line_prev_color);
    i32(s, &s_line_semi);
    i32(s, &s_line_step);
    for (int i = 0; i < 6; i++) w16(s, up[i]);
    w32(s, &s_up_left);
    i32(s, &s_rd_active);
    for (int i = 0; i < 6; i++) w16(s, rd[i]);
    skip(s, 1, 0);                      /* 24-bit video */
    skip(s, 1, 0x200);
    skip(s, 1, 0);
    w32(s, &s_answer_bus);
    skip(s, 1 + VRAM_H / 32, 0);
}
uint32_t gpu_snapshot_bytes(void)
{
    Wire s = { .reading = 0 };
    pst_w_init(&s.w, NULL, 0);
    registers(&s);
    return (uint32_t)s.w.written;
}
void gpu_snapshot_write(uint8_t* out)
{
    Wire s = { .reading = 0 };
    pst_w_init(&s.w, out, gpu_snapshot_bytes());
    registers(&s);
}
int gpu_snapshot_read(const uint8_t* in, uint32_t len)
{
    Wire s = { .reading = 1 };
    if (!in || len != gpu_snapshot_bytes()) return 0;
    pst_r_init(&s.r, in, len);
    registers(&s);
    if (s_have < 0 || s_have > 15) s_have = 0;      /* a damaged file does not write outside s_cmd */
    if (s_need < 0 || s_need > 16) s_need = 0;
    if (s_state > POLYLINE_SHADED) s_state = IDLE;
    s_hres &= 3u;
    (void)psx_video_timing_set_pal((int)s_pal);
    set_area();
    sfex_draw->set_window(s_window);
    sfex_draw->set_mask((int)s_mask_set, (int)s_mask_check);
    sfex_draw->set_dither((int)s_dither);
    return 1;
}
