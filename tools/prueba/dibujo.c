/* Compara el dibujo por CPU del port (sfex_soft.c) con el de psxrecomp, orden por orden:
 *   P=psxrecomp/runtime; gcc -O2 -w -Isrc/port -I$P/include -I$P/src tools/prueba/dibujo.c \
 *       src/port/sfex_soft.c $P/src/gpu_sw_renderer.c -lm -o /tmp/dibujo && /tmp/dibujo */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "sfex_draw.h"
#include "gpu_sw_renderer.h"

int g_psx_vram_dirty_tracking, g_ws_bd_stretch_on, g_ws_bd_stretch_pct;
void gpu_vram_dirty_mark_row_impl(uint32_t y) {}
void gpu_vram_dirty_mark_rect(int x, int y, int w, int h) {}
void gpu_vram_dirty_mark_all(void) {}
int gpu_ws_local_split_source_width(void) { return 0; }
int psx_ws_prim_in_backdrop(void) { return 0; }

static uint16_t a[1024 * 512], b[1024 * 512], big[1024 * 512];
static uint32_t pa[640 * 480 * 16], pb[640 * 480 * 16], seed = 1;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; return seed ^= seed << 5; }
static int in(int lo, int hi) { return lo + (int)(rnd() % (uint32_t)(hi - lo + 1)); }
#define D SFEX_DRAW_SOFT
int main(void)
{
    static const char *names[] = { "fill", "copy", "flat", "gouraud", "tex", "shaded tex", "rect", "tex rect",
                                   "tex rect scaled", "line", "shaded line", "put" };
    int count[12] = { 0 };
    clock_t ta = 0, tb = 0;
    for (int scale = 1; scale <= 4; scale++) {
        sw_renderer_init(a); D.init(b);
        sw_renderer_set_scale(scale); D.set_scale(scale);
        for (int i = 0; i < 1024 * 512; i++) big[i] = (uint16_t)(rnd() % 5 ? rnd() : 0);
        sw_vram_transfer_in(0, 0, 1024, 512, big); D.put(0, 0, 1024, 512, big);
        for (int n = 0; n < 40000 / scale / scale; n++) {
            const int op = in(0, 11);
            int x[3], y[3], u[3], v[3]; uint32_t c[3]; uint16_t k[3]; int32_t ex[3], ey[3]; float q[3];
            const int span = in(0, 3) ? 60 : 1023, bx = in(-40, 1000), by = in(-40, 500);
            for (int i = 0; i < 3; i++) {
                x[i] = bx + in(0, span); y[i] = by + in(0, span / 2);
                u[i] = in(0, 255); v[i] = in(0, 255); c[i] = rnd() & 0xFFFFFF; k[i] = rnd() & 0x7FFF;
                ex[i] = x[i] * 65536 + in(-40000, 40000); ey[i] = y[i] * 65536 + in(-40000, 40000);
                q[i] = (float)in(1, 1000) / 1000.0f;
            }
            const int w = in(1, 90), h = in(1, 70), raw = in(0, 1), cx = in(0, 63) * 16, cy = in(0, 511), page = in(0, 0x1FF);
            if (!in(0, 3)) { int o = in(0, 1), m = in(0, 3); sw_set_semi_transparency(o, m); D.set_semi(o, m); }
            if (!in(0, 9)) { int s = !in(0, 3), m = !in(0, 3); sw_set_mask_bits(s, m); D.set_mask(s, m); }
            if (!in(0, 9)) { uint32_t r = in(0, 1) ? 0 : rnd() & 0xFFFFF; sw_set_texture_window(r); D.set_window(r); }
            if (!in(0, 9)) { int l = in(0, 900), t = in(0, 400), r = l + in(0, 600), d = t + in(0, 400);
                             sw_set_draw_area(l, t, r, d); D.set_area(l, t, r, d); }
            const int e = in(0, 1), p = in(0, 1);
            if (op >= 2 && op <= 5) {
                sw_set_precise_triangle(e, ex[0], ey[0], ex[1], ey[1], ex[2], ey[2]); D.set_exact(e ? ex : NULL, ey);
                sw_set_perspective_triangle(p, q[0], q[1], q[2]); D.set_q(p ? q : NULL);
            }
            if (op == 4) c[1] = c[2] = c[0];
            if (op == 2) k[1] = k[2] = k[0];
            if (op == 9) k[1] = k[0];
            if (op == 4 || op == 7 || op == 8) sw_set_color_modulation(c[0] & 255, c[0] >> 8 & 255, c[0] >> 16, raw);
            clock_t t0 = clock();
            switch (op) {
            case 0: sw_fill_rect(x[0], y[0], w, h, k[0]); break;
            case 1: sw_copy_rect(x[0], y[0], x[1], y[1], w, h); break;
            case 2: sw_draw_flat_triangle(x[0], y[0], x[1], y[1], x[2], y[2], k[0]); break;
            case 3: sw_draw_gouraud_triangle(x[0], y[0], k[0], x[1], y[1], k[1], x[2], y[2], k[2]); break;
            case 4: sw_draw_textured_triangle(x[0], y[0], u[0], v[0], x[1], y[1], u[1], v[1], x[2], y[2], u[2], v[2], cx, cy, page); break;
            case 5: sw_draw_shaded_textured_triangle(x[0], y[0], u[0], v[0], c[0], x[1], y[1], u[1], v[1], c[1], x[2], y[2], u[2], v[2], c[2], cx, cy, page, raw); break;
            case 6: sw_draw_flat_rect(x[0], y[0], w, h, k[0]); break;
            case 7: sw_draw_textured_rect(x[0], y[0], w, h, u[0], v[0], cx, cy, page); break;
            case 8: sw_draw_textured_rect_scaled(x[0], y[0], w, h, u[0], v[0], u[1], v[1], cx, cy, page); break;
            case 9: sw_draw_line(x[0], y[0], x[1], y[1], k[0]); break;
            case 10: sw_draw_shaded_line(x[0], y[0], k[0], x[1], y[1], k[1]); break;
            case 11: sw_vram_transfer_in(x[0], y[0], w, h, big); break;
            }
            clock_t t1 = clock();
            switch (op) {
            case 0: D.fill(x[0], y[0], w, h, k[0]); break;
            case 1: D.copy(x[0], y[0], x[1], y[1], w, h); break;
            case 2: case 3: D.triangle(x, y, k, op == 3); break;
            case 4: case 5: D.tex_triangle(x, y, u, v, c, cx, cy, page, raw); break;
            case 6: D.rect(x[0], y[0], w, h, k[0]); break;
            case 7: D.tex_rect(x[0], y[0], w, h, u[0], v[0], u[0] + w, v[0] + h, c[0], cx, cy, page, raw); break;
            case 8: D.tex_rect(x[0], y[0], w, h, u[0], v[0], u[1], v[1], c[0], cx, cy, page, raw); break;
            case 9: case 10: D.line(x[0], y[0], k[0], x[1], y[1], k[1], op == 10); break;
            case 11: D.put(x[0], y[0], w, h, big); break;
            }
            ta += t1 - t0; tb += clock() - t1;
            count[op]++;
            if (n % 50 && n > 300) continue;
            const int px = in(0, 384), py = in(0, 32);
            sw_render_display_hires(pa, 640 * scale * 4, px, py, 640, 480);
            sfex_soft_picture(pb, 640 * scale * 4, px, py, 640, 480);
            if (memcmp(a, b, sizeof a) || memcmp(pa, pb, (size_t)640 * 480 * 4 * scale * scale)) {
                printf("DISTINTO: escala %d, orden %d (%s o hasta 50 antes)\n", scale, n, names[op]);
                return 1;
            }
        }
        printf("escala %d: igual\n", scale);
    }
    printf("psxrecomp %.1f s, port %.1f s\n", (double)ta / CLOCKS_PER_SEC, (double)tb / CLOCKS_PER_SEC);
    return 0;
}
