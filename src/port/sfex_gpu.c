/* sfex_gpu.c - las ordenes de dibujo del juego.
 *
 * Reemplaza gpu.c de psxrecomp (9.100 lineas: el chip de video completo mas
 * pantalla ancha, peliculas y diagnosticos de otros juegos). El juego arma listas
 * de ordenes (poligonos, rectangulos, lineas, copias y texturas) y aqui se traducen
 * a llamadas gr_* del que dibuja. Medido en peleas, menus, bonus y Director: no lee
 * de vuelta la memoria de video ni usa color de 24 bits; si lo hiciera queda en
 * sfex_port.log.
 *
 * tools/prueba/video compara, orden por orden, contra gpu.c dentro del juego.
 *
 * Se conservan los nombres gpu_* porque por ahi entran las escrituras del codigo
 * traducido, los estados guardados y la presentacion en pantalla. Lo de pantalla
 * ancha que psxrecomp todavia consulta esta en sfex_gpu_none.c. */
#include "gpu.h"

#include "display_scanout.h"
#include "gpu_primitive_reject.h"
#include "gpu_render.h"
#include "gpu_vram_dirty.h"
#include "interrupts.h"
#include "mod_plugins.h"
#include "mod_runtime.h"
#include "pgxp.h"
#include "psx_board_config.h"
#include "psx_video_timing.h"
#include "sfex_log.h"

#include <string.h>

#define NO_ADDR   0xFFFFFFFFu
#define VRAM_W    1024u
#define VRAM_H    512u
#define FULL_QUAD 256               /* ancho minimo de una franja que se sube */

extern int      gte_geometry_correction_enabled(void);
extern int      gte_precision_load_word(uint32_t addr, uint32_t word, int32_t* x16, int32_t* y16, uint16_t* z);
extern int      gl_renderer_pgxp_render_wanted(void);
extern uint32_t psx_mod_gpu_dma_resolve_address(uint32_t address);
extern uint32_t psx_gpu_packet_key(uint32_t address);

enum { IDLE, COLLECTING, UPLOAD, POLYLINE, POLYLINE_SHADED };

typedef struct Vertex { int32_t x, y; int u, v; uint32_t color; int word; } Vertex;

static uint16_t s_vram[VRAM_W * VRAM_H];

/* Orden en curso. */
static uint32_t s_cmd[16];
static uint32_t s_state;
static int32_t  s_have, s_need;
static uint32_t s_next_addr = NO_ADDR, s_addr = NO_ADDR;    /* de donde salio en la memoria */
static uint64_t s_words, s_count_nop, s_count_fill, s_count_draw, s_count_env, s_count_copy;

/* Ajustes de dibujo (E1 a E6). */
static uint32_t s_page_x, s_page_y, s_blend, s_page_depth, s_dither, s_to_display;
static uint32_t s_window, s_mask_set, s_mask_check;
static uint32_t s_left, s_top, s_right, s_bottom;
static int32_t  s_off_x, s_off_y;

/* Pantalla (GP1). */
static uint32_t s_hres, s_hres368, s_vres, s_pal, s_deep, s_interlace, s_reverse, s_field;
static uint32_t s_off = 1, s_dma, s_line, s_irq;
static uint32_t s_show_x, s_show_y, s_h1, s_h2, s_v1, s_v2;
static uint32_t s_answer, s_answer_bus;
static uint32_t s_power_on_pal;

/* Linea de varios puntos (4C). */
static uint16_t s_line_color, s_line_prev_color;
static int32_t  s_line_x, s_line_y, s_line_semi, s_line_step;

/* Textura que se esta enviando (A0). */
static uint16_t s_up_x, s_up_y, s_up_w, s_up_h, s_up_col, s_up_row;
static uint32_t s_up_left;
static uint16_t s_up_pixels[VRAM_W * VRAM_H];
static uint16_t s_rd_x, s_rd_y, s_rd_w, s_rd_h, s_rd_col, s_rd_row;
static int32_t  s_rd_active;

/* Pedidos del port: filas de arriba que el original recortaba y paginas enteras. */
static uint32_t s_show_a, s_show_b, s_show_h, s_show_rows;
static int      s_whole_pages;

static int      s_perspective;      /* texturas con perspectiva correcta (PGXP) */
static gpu_vblank_cb s_present;
static int      s_present_pending, s_presenting;

static uint16_t rgb15(uint32_t c)
{
    return (uint16_t)((c >> 3 & 0x1F) | (c >> 11 & 0x1F) << 5 | (c >> 19 & 0x1F) << 10);
}
static int32_t signed11(uint32_t v) { return (int32_t)((v & 0x7FF) ^ 0x400) - 0x400; }

/* --- filas de arriba reveladas (psx_mod_set_reveal_top_rows) ---------------------------- */
void gpu_set_reveal_top_rows(int top_a, int top_b, int height, int rows)
{
    s_show_a = (uint32_t)top_a;
    s_show_b = (uint32_t)top_b;
    s_show_h = (uint32_t)height;
    s_show_rows = (uint32_t)rows;
}
void gpu_set_whole_page_rects(int on) { s_whole_pages = on != 0; }

static int is_top(uint32_t y) { return s_show_rows && (y == s_show_a || y == s_show_b); }

/* `y` es el borde de arriba original del cuadro donde se esta dibujando. */
static int starts_at_top(int32_t y) { return y >= 0 && is_top((uint32_t)y) && s_top + s_show_rows == (uint32_t)y; }

/* Una franja sin textura (titulo de menu, filtro) de media pantalla o mas que nace
 * en ese borde: se sube para cubrir las filas reveladas. */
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

/* --- PGXP: posiciones y profundidad exactas, si estan activas ---------------------------- */
void gpu_pgxp_rederive_enable(void) { pgxp_set_enabled(s_perspective || gte_geometry_correction_enabled()); }
void gpu_texture_correction_set(int on)
{
    s_perspective = on != 0;
    gpu_pgxp_rederive_enable();
}
static uint32_t word_addr(const Vertex* v) { return s_addr == NO_ADDR ? NO_ADDR : s_addr + (uint32_t)v->word * 4u; }

static void precise(const Vertex* const t[3])
{
    const int want_depth = gl_renderer_pgxp_render_wanted();
    gr_set_perspective_triangle(0, 0, 0, 0);
    if (want_depth) gr_set_depth_triangle(0, 0, 0, 0);
    int exact = 0;
    int32_t x[3], y[3];
    float z[3] = { 0 };
    if (gte_geometry_correction_enabled()) {
        for (int i = 0; i < 3; i++) {
            const uint32_t word = s_cmd[t[i]->word];
            const int32_t raw_x = signed11(word), raw_y = signed11(word >> 16);
            uint16_t depth = 0;
            x[i] = raw_x * 65536;
            y[i] = raw_y * 65536;
            if (pgxp_get_precise_vertex(word_addr(t[i]), word, raw_x, raw_y, &x[i], &y[i], &depth) != PGXP_SRC_NATIVE)
                exact++;
            z[i] = depth;
            if (depth == 65535u) {
                const float full = pgxp_get_unclamped_depth(word_addr(t[i]), word);
                if (full > 0) z[i] = full;
            }
            x[i] = (int32_t)((int64_t)x[i] + (int64_t)(t[i]->x - raw_x) * 65536);
            y[i] = (int32_t)((int64_t)y[i] + (int64_t)(t[i]->y - raw_y) * 65536);
        }
    }
    const int depth = want_depth && z[0] && z[1] && z[2];
    if (!exact && !depth) {
        gr_set_precise_triangle(0, 0, 0, 0, 0, 0, 0);
        return;
    }
    gr_set_precise_triangle(1, x[0], y[0], x[1], y[1], x[2], y[2]);
    if (depth) gr_set_depth_triangle(1, z[0], z[1], z[2]);
}

static void perspective(const Vertex* const t[3])
{
    float q[3], most = 0;
    gr_set_perspective_triangle(0, 0, 0, 0);
    if (!s_perspective || s_addr == NO_ADDR) return;
    for (int i = 0; i < 3; i++) {
        const uint32_t addr = psx_gpu_packet_key(word_addr(t[i])), word = s_cmd[t[i]->word];
        uint16_t z;
        if (!gte_precision_load_word(addr, word, NULL, NULL, &z) || !z) return;
        float depth = z;
        if (z == 65535u) {
            const float full = pgxp_get_unclamped_depth(addr, word);
            if (full > 0) depth = full;
        }
        q[i] = 1.0f / depth;
        if (q[i] > most) most = q[i];
    }
    if (most > 0) gr_set_perspective_triangle(1, q[0] / most, q[1] / most, q[2] / most);
}

/* Las cuatro esquinas vienen exactas del calculo 3D: es parte del escenario, no un
 * dibujo plano, aunque calce en un rectangulo. */
static int is_scenery(const Vertex* v)
{
    if ((!gte_geometry_correction_enabled() && !s_perspective) || s_addr == NO_ADDR) return 0;
    for (int i = 0; i < 4; i++) {
        const uint32_t word = s_cmd[v[i].word];
        if (pgxp_probe_precise_vertex(word_addr(&v[i]), word, signed11(word), signed11(word >> 16)) !=
            PGXP_SRC_DATAFLOW)
            return 0;
    }
    return 1;
}

/* --- dibujo ------------------------------------------------------------------------------- */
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

static void modulate(uint32_t color, int raw)
{
    gr_set_color_modulation((int)(color & 0xFF), (int)(color >> 8 & 0xFF), (int)(color >> 16 & 0xFF), raw);
}

/* Una textura que llega al borde de su pagina guarda 255 donde va 256. */
static void whole_page(int* a, int* b, int size)
{
    if (*b == 255 && size == 256 - *a) *b = 256;
    else if (*a == 255 && size == 256 - *b) *b -= 1;        /* espejada */
}

/* Cuatro puntas que forman un rectangulo derecho, en la pantalla y en la textura. */
static int textured_rect(const Vertex* v, uint16_t clut_x, uint16_t clut_y, uint16_t tpage)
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
    if (u1 - u0 == w && v1 - v0 == h) gr_draw_textured_rect(l->x, t->y, w, h, u0, v0, clut_x, clut_y, tpage);
    else gr_draw_textured_rect_scaled(l->x, t->y, w, h, u0, v0, u1, v1, clut_x, clut_y, tpage);
    return 1;
}

/* Un cuadrilatero sin textura que es un rectangulo se dibuja entero: en dos
 * triangulos, uno transparente mezclaria dos veces la diagonal. */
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
    precise(t);
    if (textured) perspective(t);
    if (textured && shaded)
        gr_draw_shaded_textured_triangle(a->x, a->y, a->u, a->v, a->color, b->x, b->y, b->u, b->v, b->color,
                                         c->x, c->y, c->u, c->v, c->color, clut_x, clut_y, tpage, raw);
    else if (textured)
        gr_draw_textured_triangle(a->x, a->y, a->u, a->v, b->x, b->y, b->u, b->v, c->x, c->y, c->u, c->v,
                                  clut_x, clut_y, tpage);
    else if (shaded)
        gr_draw_gouraud_triangle(a->x, a->y, rgb15(a->color), b->x, b->y, rgb15(b->color),
                                 c->x, c->y, rgb15(c->color));
    else
        gr_draw_flat_triangle(a->x, a->y, b->x, b->y, c->x, c->y, rgb15(a->color));
}

/* 20..3F: 3 o 4 puntas, con o sin textura, de un color o con degradado. */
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
        tpage = (uint16_t)(word & PSX_GPU_TPAGE_MASK);
        s_page_x = word & 15;                       /* queda para los rectangulos que sigan */
        s_page_y = word >> 4 & 1;
        s_blend = word >> 5 & 3;
        s_page_depth = word >> 7 & 3;
    }
    /* El chip descarta los triangulos demasiado grandes. */
    const int skip_a = psx_gpu_triangle_oversize(px, py, 0, 1, 2);
    const int skip_b = !quad || psx_gpu_triangle_oversize(px, py, 2, 1, 3);
    if (skip_a && skip_b) return;

    if (quad && !textured && !shaded && v[0].x == v[2].x && v[1].x == v[3].x && v[0].y == v[1].y &&
        v[2].y == v[3].y && v[0].x <= 0 && v[0].y <= 0) {   /* un filtro sobre toda la pantalla */
        GpuDisplayInfo d;
        gpu_get_display_info(&d);
        if (v[1].x >= (int32_t)(d.width ? d.width : 320u) && v[2].y >= (int32_t)(d.height ? d.height : 240u)) {
            gr_set_semi_transparency(semi, (int)s_blend);
            gr_draw_flat_rect(v[0].x + s_off_x, v[0].y + s_off_y, v[1].x - v[0].x, v[2].y - v[0].y,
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

    if (textured && !shaded) modulate(v[0].color, raw);
    gr_set_semi_transparency(semi, (int)s_blend);
    if (quad && !shaded) {
        int32_t x, y;
        int w, h;
        if (textured && textured_rect(v, clut_x, clut_y, tpage)) return;
        if (!textured && semi && flat_rect(v, &x, &y, &w, &h) && w > 0 && h > 0) {
            gr_draw_flat_rect(x, y, w, h, rgb15(v[0].color));
            return;
        }
    }
    if (!skip_a) triangle(&v[0], &v[1], &v[2], textured, shaded, raw, clut_x, clut_y, tpage);
    if (!skip_b) triangle(&v[2], &v[1], &v[3], textured, shaded, raw, clut_x, clut_y, tpage);
}

/* 60..7F: rectangulos y sprites. */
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
    if (textured) modulate(s_cmd[0] & 0xFFFFFFu, raw);
    gr_set_semi_transparency(semi, (int)s_blend);
    if (!textured) {
        gr_draw_flat_rect(x, y, w, h, rgb15(s_cmd[0]));
        return;
    }
    const int u = (int)(s_cmd[2] & 0xFF), v = (int)(s_cmd[2] >> 8 & 0xFF);
    const uint32_t clut = s_cmd[2] >> 16;
    const uint16_t clut_x = (uint16_t)((clut & 0x3F) * 16), clut_y = (uint16_t)(clut >> 6 & (VRAM_H - 1));
    if (!fixed && (uint32_t)h == s_show_h && starts_at_top(y)) {
        /* Un fondo de alto completo cubre tambien las filas reveladas: si la textura se
         * repite parte antes; si es una imagen, se estira. */
        const int up = (int)s_show_rows;
        const uint32_t mask = s_window >> 5 & 0x1F;
        if (!mask) {
            gr_draw_textured_rect_scaled(x, y - up, w, h + up, u, v, u + w, v + h, clut_x, clut_y, page());
            return;
        }
        const int period = (int)(mask & (~mask + 1u)) * 8;
        int above = v - up;
        while (above < 0) above += period;
        gr_draw_textured_rect(x, y - up, w, up, u, above, clut_x, clut_y, page());
    }
    gr_draw_textured_rect(x, y, w, h, u, v, clut_x, clut_y, page());
}

/* 40..47 y 50..57: una linea suelta. */
static void line(uint32_t op)
{
    const int shaded = op >> 4 & 1;
    const uint32_t to = s_cmd[shaded ? 3 : 2];
    int32_t x0 = signed11(s_cmd[1]), y0 = signed11(s_cmd[1] >> 16), x1 = signed11(to), y1 = signed11(to >> 16);
    if (psx_gpu_line_oversize(x0, y0, x1, y1)) return;
    x0 += s_off_x;
    x1 += s_off_x;
    y0 += s_off_y;
    y1 += s_off_y;
    if (outside(x0 < x1 ? x0 : x1, y0 < y1 ? y0 : y1, x0 > x1 ? x0 : x1, y0 > y1 ? y0 : y1)) return;
    gr_set_semi_transparency(op >> 1 & 1, (int)s_blend);
    if (shaded) gr_draw_shaded_line(x0, y0, rgb15(s_cmd[0]), x1, y1, rgb15(s_cmd[2]));
    else gr_draw_line(x0, y0, x1, y1, rgb15(s_cmd[0]));
}

/* 48..4F y 58..5F: linea de varios puntos, hasta la marca de fin. La marca solo vale
 * desde el tercer punto. s_line_step: puntos leidos; con degradado, 1 y 3 = viene un color. */
static void polyline(uint32_t word)
{
    const int end = (word & 0xF000F000u) == 0x50005000u;
    const int32_t x = signed11(word) + s_off_x, y = signed11(word >> 16) + s_off_y;
    if (s_state == POLYLINE) {
        if (s_line_step >= 2 && end) { s_state = IDLE; return; }
        if (s_line_step && !psx_gpu_line_oversize(s_line_x, s_line_y, x, y))
            gr_draw_line(s_line_x, s_line_y, x, y, s_line_color);
        if (s_line_step < 2) s_line_step++;
    } else if (s_line_step & 1) {
        if (s_line_step == 3 && end) { s_state = IDLE; return; }
        s_line_color = rgb15(word);
        s_line_step = 2;
        return;
    } else {
        if (s_line_step && !psx_gpu_line_oversize(s_line_x, s_line_y, x, y))
            gr_draw_shaded_line(s_line_x, s_line_y, s_line_prev_color, x, y, s_line_color);
        s_line_prev_color = s_line_color;
        s_line_step = s_line_step ? 3 : 1;
    }
    s_line_x = x;
    s_line_y = y;
}

/* --- memoria de video ---------------------------------------------------------------------- */
static void fill(void)
{
    uint32_t y = s_cmd[1] >> 16 & (VRAM_H - 1), h = s_cmd[2] >> 16 & (VRAM_H - 1);
    if (h == s_show_h && is_top(y)) {
        y -= s_show_rows;
        h += s_show_rows;
    }
    gr_fill_rect((int)(s_cmd[1] & 0x3F0), (int)y, (int)(((s_cmd[2] & 0x3FF) + 15u) & ~15u), (int)h, rgb15(s_cmd[0]));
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
    gr_copy_rect((int)(s_cmd[1] & 0x3FF), sy, (int)(s_cmd[2] & 0x3FF), dy, w, h);
}
static void area(uint16_t* x, uint16_t* y, uint16_t* w, uint16_t* h)
{
    *x = (uint16_t)(s_cmd[1] & 0x3FF);
    *y = (uint16_t)(s_cmd[1] >> 16 & (VRAM_H - 1));
    *w = (uint16_t)(s_cmd[2] & 0x3FF ? s_cmd[2] & 0x3FF : VRAM_W);
    *h = (uint16_t)(s_cmd[2] >> 16 & (VRAM_H - 1) ? s_cmd[2] >> 16 & (VRAM_H - 1) : VRAM_H);
}
static void upload_begin(void)
{
    area(&s_up_x, &s_up_y, &s_up_w, &s_up_h);
    gr_vram_upload_begin(s_up_x, s_up_y, s_up_w, s_up_h);
    s_up_col = s_up_row = 0;
    s_up_left = ((uint32_t)s_up_w * s_up_h + 1u) / 2u;
    s_state = UPLOAD;
}
static void upload_end(void)
{
    for (uint32_t r = 0; r < s_up_h; r++)
        for (uint32_t c = 0; c < s_up_w; c++)
            s_up_pixels[r * s_up_w + c] = s_vram[((s_up_y + r) % VRAM_H) * VRAM_W + (s_up_x + c) % VRAM_W];
    gr_vram_upload_commit(s_up_x, s_up_y, s_up_w, s_up_h, s_up_pixels);
    s_state = IDLE;
    s_up_left = 0;
}
static void upload(uint32_t word)
{
    for (int i = 0; i < 2; i++, word >>= 16) {
        const uint32_t x = (uint32_t)(s_up_x + s_up_col) % VRAM_W, y = (uint32_t)(s_up_y + s_up_row) % VRAM_H;
        if (!s_mask_check || !(gr_vram_read((int)x, (int)y) & 0x8000)) {
            s_vram[y * VRAM_W + x] = (uint16_t)(word | (s_mask_set ? 0x8000u : 0u));
            gpu_vram_dirty_mark_row(y);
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
    if (!s_told++) sfex_logf("sfex: el juego leyo la memoria de video\n");
    area(&s_rd_x, &s_rd_y, &s_rd_w, &s_rd_h);
    s_rd_col = s_rd_row = 0;
    s_rd_active = 1;
}
uint32_t gpu_read_gpuread(void)
{
    uint32_t word = 0;
    if (!s_rd_active) return s_answer;
    for (int i = 0; i < 2; i++) {
        word |= (uint32_t)gr_vram_read((s_rd_x + s_rd_col) % (int)VRAM_W, (s_rd_y + s_rd_row) % (int)VRAM_H)
                << (i * 16);
        if (++s_rd_col == s_rd_w) {
            if (s_rd_row + 1 == s_rd_h) s_rd_active = 0;
            else { s_rd_row++; s_rd_col = 0; }
        }
    }
    s_answer_bus = word;
    return word;
}

/* --- ordenes ----------------------------------------------------------------------------------- */
static void set_area(void) { gr_set_draw_area((int)s_left, (int)s_top, (int)s_right, (int)s_bottom); }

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
        gr_set_dither((int)s_dither);
        break;
    case 0xE2:
        s_window = v & 0xFFFFF;
        gr_set_texture_window(s_window);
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
        gr_set_draw_offset(s_off_x, s_off_y);
        break;
    case 0xE6:
        s_mask_set = v & 1;
        s_mask_check = v >> 1 & 1;
        gr_set_mask_bits((int)s_mask_set, (int)s_mask_check);
        break;
    }
}

/* Palabras de cada orden; -1 = linea de varios puntos. */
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
int gpu_gp0_command_word_count(uint8_t op) { return command_words(op); }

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
            gr_set_semi_transparency(s_line_semi, (int)s_blend);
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

/* Un nodo de la lista de dibujo: casi siempre ordenes completas. */
void gpu_submit_gp0_node(uint32_t addr, uint32_t count, const uint32_t* words)
{
    for (uint32_t at = 0; at < count;) {
        const uint32_t from = psx_mod_gpu_dma_resolve_address(addr + 4u + at * 4u);
        const int n = s_state == IDLE ? command_words(words[at] >> 24) : 0;
        if (n > 0 && (uint32_t)n <= count - at) {
            memcpy(s_cmd, words + at, (size_t)n * 4u);
            s_words += (uint32_t)n;
            s_addr = from;
            s_next_addr = psx_mod_gpu_dma_resolve_address(addr + 4u + (at + (uint32_t)n - 1u) * 4u);
            s_have = s_need = n;
            execute();
            at += (uint32_t)n;
        } else {
            s_next_addr = from;
            gpu_write_gp0(words[at++]);
        }
    }
}

/* --- pantalla ------------------------------------------------------------------------------------ */
static void reset(int clear)
{
    if (clear) {
        memset(s_vram, 0, sizeof(s_vram));
        gpu_vram_dirty_mark_all();
    }
    gr_init(s_vram);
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
    gr_set_dither(0);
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
    gr_display_mode_changed();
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
    if (s_deep) sfex_logf("sfex: el juego pidio video de 24 bits\n");
    gr_display_mode_changed();
}
static void get_info(uint32_t which)
{
    switch (which) {
    case 2: s_answer = (s_answer_bus & 0xFFF00000u) | s_window; break;
    case 3: s_answer = (s_answer_bus & 0xFFF00000u) | s_left | s_top << 10; break;
    case 4: s_answer = (s_answer_bus & 0xFFF00000u) | s_right | s_bottom << 10; break;
    case 5: s_answer = (s_answer_bus & 0xFFC00000u) | ((uint32_t)s_off_x & 0x7FF) |
                       ((uint32_t)s_off_y & 0x7FF) << 11; break;
    case 7: s_answer = 2; break;        /* version del chip */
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
        if (s_state == UPLOAD) gr_vram_upload_set_open(0);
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
        else sfex_logf("sfex: orden de pantalla desconocida: %08X\n", (unsigned)v);
    }
}

uint32_t gpu_read_gpustat(void)
{
    uint32_t odd = s_line;
    if (s_interlace && s_vres) {        /* 0 mientras dura el retorno vertical */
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
    const PsxDisplayVerticalLayout v = psx_display_vertical_layout(s_pal != 0, s_v1, s_v2);
    uint32_t h = psx_display_source_height(v, 240u);
    if (s_vres) h = psx_display_interlaced_rows(h, 1);
    memset(out, 0, sizeof(*out));
    out->display_x = s_show_x;
    out->display_y = s_show_y;
    out->disabled = (int)s_off;
    out->width = w > 640 ? 640 : w;
    out->height = out->screen_height = h > 512 ? 512 : h;
    out->screen_offset_y = (v.valid ? v.offset_y : 0) * (s_vres ? 2 : 1);
}
int gpu_ws_display_width(void)
{
    GpuDisplayInfo d;
    gpu_get_display_info(&d);
    return d.width ? (int)d.width : 320;
}
void gpu_get_crtc_debug(uint32_t* x1, uint32_t* x2, uint32_t* y1, uint32_t* y2, uint32_t* h1, uint32_t* h2)
{
    if (x1) *x1 = s_h1;
    if (x2) *x2 = s_h2;
    if (y1) *y1 = s_v1;
    if (y2) *y2 = s_v2;
    if (h1) *h1 = s_hres;
    if (h2) *h2 = s_hres368;
}
uint32_t gpu_display_pixel_argb(const GpuDisplayInfo* d, uint32_t x, uint32_t y)
{
    const uint32_t c = s_vram[(d->display_y + y) % VRAM_H * VRAM_W + (d->display_x + x) % VRAM_W];
    const uint32_t r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
    return 0xFF000000u | (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);
}
const uint16_t* gpu_get_vram(void) { return s_vram; }
uint64_t        gpu_get_gp0_count(void) { return s_words; }
void gpu_get_gp0_stats(uint64_t* nop, uint64_t* fills, uint64_t* draw, uint64_t* env, uint64_t* copies)
{
    *nop = s_count_nop;
    *fills = s_count_fill;
    *draw = s_count_draw;
    *env = s_count_env;
    *copies = s_count_copy;
}

/* --- un cuadro (VBlank) ------------------------------------------------------------------------------ */
void gpu_set_vblank_callback(gpu_vblank_cb present) { s_present = present; }

void gpu_vblank_tick(void)
{
    extern int psx_netplay_active(void);
    s_line ^= 1u;
    if (s_interlace) s_field = s_line ^ 1u;
    mod_runtime_on_vblank();
    psx_irq_raise(0, 0);
    if (!s_present) return;
    if (psx_netplay_active()) s_present_pending = 1;        /* espera un punto fijo del juego */
    else s_present();
}
void gpu_vblank_flush_present(void)
{
    extern int psx_get_in_exception(void);
    if (s_presenting || !s_present_pending || psx_get_in_exception()) return;
    s_presenting = 1;
    s_present_pending = 0;
    if (s_present) s_present();
    s_presenting = 0;
}
int  gpu_vblank_present_pending(void) { return s_present_pending; }
void gpu_vblank_release_present_flush_guard(void) { s_presenting = 0; }
void gpu_vblank_clear_deferred_present(void) { s_present_pending = s_presenting = 0; }

/* --- estados guardados ---------------------------------------------------------------------------------
 * El mismo formato que escribia gpu.c; `skip` es lo que aqui no existe. */
#include "pst_wire.h"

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
    skip(s, 1, 0);                      /* video de 24 bits */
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
    if (s_have < 0 || s_have > 15) s_have = 0;      /* un archivo danado no escribe fuera de s_cmd */
    if (s_need < 0 || s_need > 16) s_need = 0;
    if (s_state > POLYLINE_SHADED) s_state = IDLE;
    s_hres &= 3u;
    (void)psx_video_timing_set_pal((int)s_pal);
    set_area();
    gr_set_dither((int)s_dither);
    gr_vram_upload_set_open(s_state == UPLOAD);
    return 1;
}
