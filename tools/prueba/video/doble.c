/* Corre sfex_gpu.c y gpu.c de psxrecomp a la vez dentro del juego y compara cada
 * llamada de dibujo y cada respuesta (ver armar.sh). Dibuja solo el nuevo. */
#include "gpu.h"
#include "gpu_render.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { int64_t v[8192]; int n; } Log;
static Log s_log[2];
static uint64_t s_checked, s_bad;
static void put(int k, int64_t v) { if (s_log[k].n < 8192) s_log[k].v[s_log[k].n++] = v; }
static int64_t bits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static int64_t hash(const uint16_t* d, int n) { uint64_t h = 1469598103934665603ull; for (int i = 0; i < n; i++) h = (h ^ d[i]) * 1099511628211ull; return (int64_t)h; }
static void bad(const char* what, uint32_t a, uint32_t b) { if (s_bad++ < 40) fprintf(stderr, "VIDEO distinto: %s %08X nuevo / %08X viejo (llamada %llu)\n", what, a, b, (unsigned long long)s_checked); }
static void check(uint32_t w)
{
    s_checked++;
    Log* a = &s_log[0]; Log* b = &s_log[1];
    if (a->n != b->n || memcmp(a->v, b->v, (size_t)a->n * 8)) {
        int i = 0; while (i < a->n && i < b->n && a->v[i] == b->v[i]) i++;
        if (s_bad++ < 40) {
            fprintf(stderr, "VIDEO distinto: orden %08X, en %d de %d/%d:", w, i, a->n, b->n);
            for (int k = 0; k < 2; k++) { fprintf(stderr, k ? " | viejo" : " nuevo"); for (int j = i > 4 ? i - 4 : 0; j < s_log[k].n && j < i + 12; j++) fprintf(stderr, " %lld", (long long)s_log[k].v[j]); }
            fprintf(stderr, "\n");
        }
    }
    a->n = b->n = 0;
}
static void summary(void) { fprintf(stderr, "VIDEO comparado: %llu llamadas, %llu distintas\n", (unsigned long long)s_checked, (unsigned long long)s_bad); }

void new_gr_copy_rect(int src_x, int src_y, int dst_x, int dst_y, int w, int h) { put(0, 1000); put(0, src_x); put(0, src_y); put(0, dst_x); put(0, dst_y); put(0, w); put(0, h); gr_copy_rect(src_x, src_y, dst_x, dst_y, w, h); }
void old_gr_copy_rect(int src_x, int src_y, int dst_x, int dst_y, int w, int h) { put(1, 1000); put(1, src_x); put(1, src_y); put(1, dst_x); put(1, dst_y); put(1, w); put(1, h); }
void new_gr_display_mode_changed(void) { put(0, 1001); gr_display_mode_changed(); }
void old_gr_display_mode_changed(void) { put(1, 1001); }
void new_gr_draw_flat_rect(int x, int y, int w, int h, uint16_t color) { put(0, 1002); put(0, x); put(0, y); put(0, w); put(0, h); put(0, color); gr_draw_flat_rect(x, y, w, h, color); }
void old_gr_draw_flat_rect(int x, int y, int w, int h, uint16_t color) { put(1, 1002); put(1, x); put(1, y); put(1, w); put(1, h); put(1, color); }
void new_gr_draw_flat_triangle(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t color) { put(0, 1003); put(0, x0); put(0, y0); put(0, x1); put(0, y1); put(0, x2); put(0, y2); put(0, color); gr_draw_flat_triangle(x0, y0, x1, y1, x2, y2, color); }
void old_gr_draw_flat_triangle(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t color) { put(1, 1003); put(1, x0); put(1, y0); put(1, x1); put(1, y1); put(1, x2); put(1, y2); put(1, color); }
void new_gr_draw_gouraud_triangle(int x0, int y0, uint16_t c0, int x1, int y1, uint16_t c1, int x2, int y2, uint16_t c2) { put(0, 1004); put(0, x0); put(0, y0); put(0, c0); put(0, x1); put(0, y1); put(0, c1); put(0, x2); put(0, y2); put(0, c2); gr_draw_gouraud_triangle(x0, y0, c0, x1, y1, c1, x2, y2, c2); }
void old_gr_draw_gouraud_triangle(int x0, int y0, uint16_t c0, int x1, int y1, uint16_t c1, int x2, int y2, uint16_t c2) { put(1, 1004); put(1, x0); put(1, y0); put(1, c0); put(1, x1); put(1, y1); put(1, c1); put(1, x2); put(1, y2); put(1, c2); }
void new_gr_draw_line(int x0, int y0, int x1, int y1, uint16_t color) { put(0, 1005); put(0, x0); put(0, y0); put(0, x1); put(0, y1); put(0, color); gr_draw_line(x0, y0, x1, y1, color); }
void old_gr_draw_line(int x0, int y0, int x1, int y1, uint16_t color) { put(1, 1005); put(1, x0); put(1, y0); put(1, x1); put(1, y1); put(1, color); }
void new_gr_draw_shaded_line(int x0, int y0, uint16_t c0, int x1, int y1, uint16_t c1) { put(0, 1006); put(0, x0); put(0, y0); put(0, c0); put(0, x1); put(0, y1); put(0, c1); gr_draw_shaded_line(x0, y0, c0, x1, y1, c1); }
void old_gr_draw_shaded_line(int x0, int y0, uint16_t c0, int x1, int y1, uint16_t c1) { put(1, 1006); put(1, x0); put(1, y0); put(1, c0); put(1, x1); put(1, y1); put(1, c1); }
void new_gr_draw_shaded_textured_triangle(int x0, int y0, int u0, int v0, uint32_t color0, int x1, int y1, int u1, int v1, uint32_t color1, int x2, int y2, int u2, int v2, uint32_t color2, uint16_t clut_x, uint16_t clut_y, uint16_t texpage, int raw_texture) { put(0, 1007); put(0, x0); put(0, y0); put(0, u0); put(0, v0); put(0, color0); put(0, x1); put(0, y1); put(0, u1); put(0, v1); put(0, color1); put(0, x2); put(0, y2); put(0, u2); put(0, v2); put(0, color2); put(0, clut_x); put(0, clut_y); put(0, texpage); put(0, raw_texture); gr_draw_shaded_textured_triangle(x0, y0, u0, v0, color0, x1, y1, u1, v1, color1, x2, y2, u2, v2, color2, clut_x, clut_y, texpage, raw_texture); }
void old_gr_draw_shaded_textured_triangle(int x0, int y0, int u0, int v0, uint32_t color0, int x1, int y1, int u1, int v1, uint32_t color1, int x2, int y2, int u2, int v2, uint32_t color2, uint16_t clut_x, uint16_t clut_y, uint16_t texpage, int raw_texture) { put(1, 1007); put(1, x0); put(1, y0); put(1, u0); put(1, v0); put(1, color0); put(1, x1); put(1, y1); put(1, u1); put(1, v1); put(1, color1); put(1, x2); put(1, y2); put(1, u2); put(1, v2); put(1, color2); put(1, clut_x); put(1, clut_y); put(1, texpage); put(1, raw_texture); }
void new_gr_draw_textured_rect(int x, int y, int w, int h, int u, int v, uint16_t clut_x, uint16_t clut_y, uint16_t texpage) { put(0, 1008); put(0, x); put(0, y); put(0, w); put(0, h); put(0, u); put(0, v); put(0, clut_x); put(0, clut_y); put(0, texpage); gr_draw_textured_rect(x, y, w, h, u, v, clut_x, clut_y, texpage); }
void old_gr_draw_textured_rect(int x, int y, int w, int h, int u, int v, uint16_t clut_x, uint16_t clut_y, uint16_t texpage) { put(1, 1008); put(1, x); put(1, y); put(1, w); put(1, h); put(1, u); put(1, v); put(1, clut_x); put(1, clut_y); put(1, texpage); }
void new_gr_draw_textured_rect_scaled(int x, int y, int w, int h, int u0, int v0, int u1, int v1, uint16_t clut_x, uint16_t clut_y, uint16_t texpage) { put(0, 1009); put(0, x); put(0, y); put(0, w); put(0, h); put(0, u0); put(0, v0); put(0, u1); put(0, v1); put(0, clut_x); put(0, clut_y); put(0, texpage); gr_draw_textured_rect_scaled(x, y, w, h, u0, v0, u1, v1, clut_x, clut_y, texpage); }
void old_gr_draw_textured_rect_scaled(int x, int y, int w, int h, int u0, int v0, int u1, int v1, uint16_t clut_x, uint16_t clut_y, uint16_t texpage) { put(1, 1009); put(1, x); put(1, y); put(1, w); put(1, h); put(1, u0); put(1, v0); put(1, u1); put(1, v1); put(1, clut_x); put(1, clut_y); put(1, texpage); }
void new_gr_draw_textured_triangle(int x0, int y0, int u0, int v0, int x1, int y1, int u1, int v1, int x2, int y2, int u2, int v2, uint16_t clut_x, uint16_t clut_y, uint16_t texpage) { put(0, 1010); put(0, x0); put(0, y0); put(0, u0); put(0, v0); put(0, x1); put(0, y1); put(0, u1); put(0, v1); put(0, x2); put(0, y2); put(0, u2); put(0, v2); put(0, clut_x); put(0, clut_y); put(0, texpage); gr_draw_textured_triangle(x0, y0, u0, v0, x1, y1, u1, v1, x2, y2, u2, v2, clut_x, clut_y, texpage); }
void old_gr_draw_textured_triangle(int x0, int y0, int u0, int v0, int x1, int y1, int u1, int v1, int x2, int y2, int u2, int v2, uint16_t clut_x, uint16_t clut_y, uint16_t texpage) { put(1, 1010); put(1, x0); put(1, y0); put(1, u0); put(1, v0); put(1, x1); put(1, y1); put(1, u1); put(1, v1); put(1, x2); put(1, y2); put(1, u2); put(1, v2); put(1, clut_x); put(1, clut_y); put(1, texpage); }
void new_gr_fill_rect(int x, int y, int w, int h, uint16_t color) { put(0, 1011); put(0, x); put(0, y); put(0, w); put(0, h); put(0, color); gr_fill_rect(x, y, w, h, color); }
void old_gr_fill_rect(int x, int y, int w, int h, uint16_t color) { put(1, 1011); put(1, x); put(1, y); put(1, w); put(1, h); put(1, color); }
void new_gr_init(uint16_t *vram) { put(0, 1012); gr_init(vram); }
void old_gr_init(uint16_t *vram) { put(1, 1012); (void)vram; }
void new_gr_set_color_modulation(int r, int g, int b, int raw_texture) { put(0, 1013); put(0, r); put(0, g); put(0, b); put(0, raw_texture); gr_set_color_modulation(r, g, b, raw_texture); }
void old_gr_set_color_modulation(int r, int g, int b, int raw_texture) { put(1, 1013); put(1, r); put(1, g); put(1, b); put(1, raw_texture); }
void new_gr_set_depth_triangle(int enabled, float z0, float z1, float z2) { put(0, 1014); put(0, enabled); put(0, bits(z0)); put(0, bits(z1)); put(0, bits(z2)); gr_set_depth_triangle(enabled, z0, z1, z2); }
void old_gr_set_depth_triangle(int enabled, float z0, float z1, float z2) { put(1, 1014); put(1, enabled); put(1, bits(z0)); put(1, bits(z1)); put(1, bits(z2)); }
void new_gr_set_dither(int enabled) { put(0, 1015); put(0, enabled); gr_set_dither(enabled); }
void old_gr_set_dither(int enabled) { put(1, 1015); put(1, enabled); }
void new_gr_set_draw_area(int x1, int y1, int x2, int y2) { put(0, 1016); put(0, x1); put(0, y1); put(0, x2); put(0, y2); gr_set_draw_area(x1, y1, x2, y2); }
void old_gr_set_draw_area(int x1, int y1, int x2, int y2) { put(1, 1016); put(1, x1); put(1, y1); put(1, x2); put(1, y2); }
void new_gr_set_draw_offset(int x, int y) { put(0, 1017); put(0, x); put(0, y); gr_set_draw_offset(x, y); }
void old_gr_set_draw_offset(int x, int y) { put(1, 1017); put(1, x); put(1, y); }
void new_gr_set_mask_bits(int set_bit, int check_bit) { put(0, 1018); put(0, set_bit); put(0, check_bit); gr_set_mask_bits(set_bit, check_bit); }
void old_gr_set_mask_bits(int set_bit, int check_bit) { put(1, 1018); put(1, set_bit); put(1, check_bit); }
void new_gr_set_perspective_triangle(int enabled, float q0, float q1, float q2) { put(0, 1019); put(0, enabled); put(0, bits(q0)); put(0, bits(q1)); put(0, bits(q2)); gr_set_perspective_triangle(enabled, q0, q1, q2); }
void old_gr_set_perspective_triangle(int enabled, float q0, float q1, float q2) { put(1, 1019); put(1, enabled); put(1, bits(q0)); put(1, bits(q1)); put(1, bits(q2)); }
void new_gr_set_precise_triangle(int enabled, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2) { put(0, 1020); put(0, enabled); put(0, x0); put(0, y0); put(0, x1); put(0, y1); put(0, x2); put(0, y2); gr_set_precise_triangle(enabled, x0, y0, x1, y1, x2, y2); }
void old_gr_set_precise_triangle(int enabled, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2) { put(1, 1020); put(1, enabled); put(1, x0); put(1, y0); put(1, x1); put(1, y1); put(1, x2); put(1, y2); }
void new_gr_set_semi_transparency(int enabled, int mode) { put(0, 1021); put(0, enabled); put(0, mode); gr_set_semi_transparency(enabled, mode); }
void old_gr_set_semi_transparency(int enabled, int mode) { put(1, 1021); put(1, enabled); put(1, mode); }
void new_gr_set_texture_window(uint32_t raw) { put(0, 1022); put(0, raw); gr_set_texture_window(raw); }
void old_gr_set_texture_window(uint32_t raw) { put(1, 1022); put(1, raw); }
uint16_t new_gr_vram_read(int x, int y) { put(0, 1023); put(0, x); put(0, y); return gr_vram_read(x, y); }
uint16_t old_gr_vram_read(int x, int y) { put(1, 1023); put(1, x); put(1, y); return gr_vram_read(x, y); }
void new_gr_vram_upload_begin(int x, int y, int w, int h) { put(0, 1024); put(0, x); put(0, y); put(0, w); put(0, h); gr_vram_upload_begin(x, y, w, h); }
void old_gr_vram_upload_begin(int x, int y, int w, int h) { put(1, 1024); put(1, x); put(1, y); put(1, w); put(1, h); }
void new_gr_vram_upload_commit(int x, int y, int w, int h, const uint16_t *data) { put(0, 1025); put(0, x); put(0, y); put(0, w); put(0, h); put(0, hash(data, w * h)); gr_vram_upload_commit(x, y, w, h, data); }
void old_gr_vram_upload_commit(int x, int y, int w, int h, const uint16_t *data) { put(1, 1025); put(1, x); put(1, y); put(1, w); put(1, h); put(1, hash(data, w * h)); }
void new_gr_vram_upload_set_open(int open) { put(0, 1026); put(0, open); gr_vram_upload_set_open(open); }
void old_gr_vram_upload_set_open(int open) { put(1, 1026); put(1, open); }
extern void new_gpu_write_gp0(uint32_t v); extern void old_gpu_write_gp0(uint32_t v);
void gpu_write_gp0(uint32_t v) { new_gpu_write_gp0(v); old_gpu_write_gp0(v); check(v); }
extern void new_gpu_write_gp1(uint32_t v); extern void old_gpu_write_gp1(uint32_t v);
void gpu_write_gp1(uint32_t v) { new_gpu_write_gp1(v); old_gpu_write_gp1(v); check(v); }
extern void new_gpu_set_gp0_source(uint32_t a); extern void old_gpu_set_gp0_source(uint32_t a);
void gpu_set_gp0_source(uint32_t a) { new_gpu_set_gp0_source(a); old_gpu_set_gp0_source(a); check(a); }
extern void new_gpu_submit_gp0_node(uint32_t a, uint32_t n, const uint32_t* w); extern void old_gpu_submit_gp0_node(uint32_t a, uint32_t n, const uint32_t* w);
void gpu_submit_gp0_node(uint32_t a, uint32_t n, const uint32_t* w) { new_gpu_submit_gp0_node(a, n, w); old_gpu_submit_gp0_node(a, n, w); check(n ? w[0] : 0); }
extern void new_gpu_set_reveal_top_rows(int a, int b, int h, int r); extern void old_gpu_set_reveal_top_rows(int a, int b, int h, int r);
void gpu_set_reveal_top_rows(int a, int b, int h, int r) { new_gpu_set_reveal_top_rows(a, b, h, r); old_gpu_set_reveal_top_rows(a, b, h, r); check(0); }
extern void new_gpu_set_whole_page_rects(int on); extern void old_gpu_set_whole_page_rects(int on);
void gpu_set_whole_page_rects(int on) { new_gpu_set_whole_page_rects(on); old_gpu_set_whole_page_rects(on); check(0); }
extern void new_gpu_texture_correction_set(int on); extern void old_gpu_texture_correction_set(int on);
void gpu_texture_correction_set(int on) { new_gpu_texture_correction_set(on); old_gpu_texture_correction_set(on); check(0); }
extern void new_gpu_pgxp_rederive_enable(void); extern void old_gpu_pgxp_rederive_enable(void);
void gpu_pgxp_rederive_enable(void) { new_gpu_pgxp_rederive_enable(); old_gpu_pgxp_rederive_enable(); check(0); }
extern void new_gpu_set_power_on_video_mode(int p); extern void old_gpu_set_power_on_video_mode(int p);
void gpu_set_power_on_video_mode(int p) { new_gpu_set_power_on_video_mode(p); old_gpu_set_power_on_video_mode(p); check(0); }
extern void new_gpu_init(void); extern void old_gpu_init(void);
void gpu_init(void) { static int once; if (!once++) atexit(summary); new_gpu_init(); old_gpu_init(); check(1); }
extern uint32_t new_gpu_read_gpustat(void); extern uint32_t old_gpu_read_gpustat(void);
uint32_t gpu_read_gpustat(void) { const uint32_t a = new_gpu_read_gpustat(), b = old_gpu_read_gpustat(); s_checked++; if (a != b) bad("estado", a, b); return a; }
extern uint32_t new_gpu_read_gpuread(void); extern uint32_t old_gpu_read_gpuread(void);
uint32_t gpu_read_gpuread(void) { const uint32_t a = new_gpu_read_gpuread(), b = old_gpu_read_gpuread(); s_checked++; if (a != b) bad("lectura", a, b); check(2); return a; }
extern void new_gpu_vblank_tick(void); extern void old_gpu_vblank_tick(void);
extern void new_gpu_get_display_info(GpuDisplayInfo*); extern void old_gpu_get_display_info(GpuDisplayInfo*);
extern uint32_t new_gpu_snapshot_bytes(void); extern uint32_t old_gpu_snapshot_bytes(void);
extern void new_gpu_snapshot_write(uint8_t*); extern void old_gpu_snapshot_write(uint8_t*);
extern int new_gpu_snapshot_read(const uint8_t*, uint32_t); extern int old_gpu_snapshot_read(const uint8_t*, uint32_t);
extern const uint16_t* new_gpu_get_vram(void); extern const uint16_t* old_gpu_get_vram(void);
static void compare_state(void)
{
    static uint8_t a[4096], b[4096];
    const uint32_t n = new_gpu_snapshot_bytes(), m = old_gpu_snapshot_bytes();
    if (n != m) { bad("tamano del estado", n, m); return; }
    new_gpu_snapshot_write(a); old_gpu_snapshot_write(b);
    /* alto de la banda y filas de peliculas: no existen en el nuevo */
    const uint32_t band = n - 4 * (3 + 16);
    memset(a + band, 0, 4); memset(b + band, 0, 4);
    for (uint32_t i = 0; i < n; i++) if (a[i] != b[i]) { bad("estado guardado, byte", i, (uint32_t)a[i] << 8 | b[i]); break; }
    s_checked++;
}
void gpu_vblank_tick(void)
{
    GpuDisplayInfo a, b;
    old_gpu_vblank_tick();      /* sin aviso ni interrupcion: esos son del nuevo */
    memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
    static int k; k++;
    new_gpu_vblank_tick();
    new_gpu_get_display_info(&a); old_gpu_get_display_info(&b);
    if (memcmp(&a, &b, sizeof a)) bad("pantalla", a.width << 16 | a.height, b.width << 16 | b.height);
    compare_state();
    if (k % 60 == 0 && 0) (void)new_gpu_get_vram;
    s_log[0].n = s_log[1].n = 0;
}
void gpu_get_display_info(GpuDisplayInfo* o) { new_gpu_get_display_info(o); }
uint32_t gpu_snapshot_bytes(void) { return new_gpu_snapshot_bytes(); }
void gpu_snapshot_write(uint8_t* p) { new_gpu_snapshot_write(p); }
int gpu_snapshot_read(const uint8_t* p, uint32_t n) { const int a = new_gpu_snapshot_read(p, n), b = old_gpu_snapshot_read(p, n); if (a != b) bad("abrir estado", (uint32_t)a, (uint32_t)b); check(3); return a; }
void old_sink(void) {}
void old_sink_irq(uint32_t a, uint32_t b) { (void)a; (void)b; }
