/* Cinta de dibujo: graba lo que el juego le pide al dibujo con OpenGL y despues
 * lo repite con distintas opciones, guardando cada imagen de la ventana. Con la
 * misma cinta pasada por dos ejecutables (cinta.sh) se comparan dos dibujos
 * punto por punto (comparar.py).
 *
 *   SFEX_TAPE_REC=archivo      graba SFEX_TAPE_N cuadros cada SFEX_TAPE_EVERY
 *   SFEX_TAPE_PLAY=archivo     repite y termina; deja <SFEX_TAPE_OUT>/<nombre>.rgb
 *   SFEX_TAPE_CONFIGS          "nombre opcion=valor opcion=valor;nombre ..."
 *
 * cinta.sh cambia los nombres dentro del objeto del dibujo: lo que era X pasa a
 * ser real_X y aca se define X. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "gpu_gl_renderer.h"
#include "gpu_render.h"

const GpuRenderBackend *real_gl_backend_get(void);
void real_gl_renderer_present_vram(int, int, int, int, int, int);
void real_gl_renderer_restage_vram_after_savestate(void);
int  real_gl_renderer_pgxp_render_wanted(void);
void psx_host_hud_draw(int, int);
void psx_host_overlay_draw(int, int);
int  host_osd_image(const uint32_t **, int *, int *);
int  host_osd_status_image(const uint32_t **, int *, int *);
int  host_osd_volume_image(const uint32_t **, int *, int *);

enum { SEMI, MASK, WINDOW, MOD, DITHER, AREA, OFFSET, NSTATE, PRECISE = NSTATE, PERSP, DEPTH, FILL, COPY,
       FLAT, GOURAUD, TEX, SHTEX, FRECT, TRECT, TRECT_S, LINE, SHLINE, WRITE, IN, OUT, PRESENT, VRAM };

static FILE *s_rec, *s_out;
static int s_playing, s_every = 40, s_count = 3, s_seen, s_left;
static int32_t s_state[NSTATE][5];
static const GpuRenderBackend *R;

static void put(int op, int n, const int32_t *a)
{
    int32_t h[2] = { op, n };
    fwrite(h, 4, 2, s_rec);
    fwrite(a, 4, (size_t)n, s_rec);
}
static void rec(int op, int n, ...)
{
    int32_t a[24] = { 0 };
    va_list v;
    if (s_playing) return;
    va_start(v, n);
    for (int i = 0; i < n; i++) a[i] = va_arg(v, int32_t);
    va_end(v);
    if (op < NSTATE) memcpy(s_state[op], a, sizeof s_state[op]);
    if (s_left) put(op, n, a);
}
static int32_t fbits(float f) { int32_t i; memcpy(&i, &f, 4); return i; }
static float bitsf(int32_t i) { float f; memcpy(&f, &i, 4); return f; }

static void t_semi(int a, int b) { rec(SEMI, 2, a, b); R->set_semi_transparency(a, b); }
static void t_mask(int a, int b) { rec(MASK, 2, a, b); R->set_mask_bits(a, b); }
static void t_window(uint32_t a) { rec(WINDOW, 1, a); R->set_texture_window(a); }
static void t_mod(int a, int b, int c, int d) { rec(MOD, 4, a, b, c, d); R->set_color_modulation(a, b, c, d); }
static void t_dither(int a) { rec(DITHER, 1, a); R->set_dither(a); }
static void t_area(int a, int b, int c, int d) { rec(AREA, 4, a, b, c, d); R->set_draw_area(a, b, c, d); }
static void t_offset(int a, int b) { rec(OFFSET, 2, a, b); R->set_draw_offset(a, b); }
static void t_precise(int e, int32_t a, int32_t b, int32_t c, int32_t d, int32_t f, int32_t g)
{ rec(PRECISE, 7, e, a, b, c, d, f, g); R->set_precise_triangle(e, a, b, c, d, f, g); }
static void t_persp(int e, float a, float b, float c) { rec(PERSP, 4, e, fbits(a), fbits(b), fbits(c)); R->set_perspective_triangle(e, a, b, c); }
static void t_depth(int e, float a, float b, float c) { rec(DEPTH, 4, e, fbits(a), fbits(b), fbits(c)); R->set_depth_triangle(e, a, b, c); }
static void t_fill(int x, int y, int w, int h, uint16_t c) { rec(FILL, 5, x, y, w, h, c); R->fill_rect(x, y, w, h, c); }
static void t_copy(int a, int b, int c, int d, int w, int h) { rec(COPY, 6, a, b, c, d, w, h); R->copy_rect(a, b, c, d, w, h); }
static void t_flat(int a, int b, int c, int d, int e, int f, uint16_t k) { rec(FLAT, 7, a, b, c, d, e, f, k); R->draw_flat_triangle(a, b, c, d, e, f, k); }
static void t_gouraud(int a, int b, uint16_t k, int c, int d, uint16_t l, int e, int f, uint16_t m)
{ rec(GOURAUD, 9, a, b, k, c, d, l, e, f, m); R->draw_gouraud_triangle(a, b, k, c, d, l, e, f, m); }
static void t_tex(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l, uint16_t m, uint16_t n, uint16_t o)
{ rec(TEX, 15, a, b, c, d, e, f, g, h, i, j, k, l, m, n, o); R->draw_textured_triangle(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o); }
static void t_shtex(int a, int b, int c, int d, uint32_t p, int e, int f, int g, int h, uint32_t q, int i, int j, int k, int l, uint32_t r, uint16_t m, uint16_t n, uint16_t o, int s)
{ rec(SHTEX, 19, a, b, c, d, p, e, f, g, h, q, i, j, k, l, r, m, n, o, s); R->draw_shaded_textured_triangle(a, b, c, d, p, e, f, g, h, q, i, j, k, l, r, m, n, o, s); }
static void t_frect(int x, int y, int w, int h, uint16_t c) { rec(FRECT, 5, x, y, w, h, c); R->draw_flat_rect(x, y, w, h, c); }
static void t_trect(int x, int y, int w, int h, int u, int v, uint16_t a, uint16_t b, uint16_t c)
{ rec(TRECT, 9, x, y, w, h, u, v, a, b, c); R->draw_textured_rect(x, y, w, h, u, v, a, b, c); }
static void t_trect_s(int x, int y, int w, int h, int u, int v, int u1, int v1, uint16_t a, uint16_t b, uint16_t c)
{ rec(TRECT_S, 11, x, y, w, h, u, v, u1, v1, a, b, c); R->draw_textured_rect_scaled(x, y, w, h, u, v, u1, v1, a, b, c); }
static void t_line(int a, int b, int c, int d, uint16_t k) { rec(LINE, 5, a, b, c, d, k); R->draw_line(a, b, c, d, k); }
static void t_shline(int a, int b, uint16_t k, int c, int d, uint16_t l) { rec(SHLINE, 6, a, b, k, c, d, l); R->draw_shaded_line(a, b, k, c, d, l); }
static void t_write(int x, int y, uint16_t c) { rec(WRITE, 3, x, y, c); R->vram_write(x, y, c); }
static void t_in(int x, int y, int w, int h, const uint16_t *d)
{
    rec(IN, 4, x, y, w, h);
    if (s_left && !s_playing) fwrite(d, 2, (size_t)w * h, s_rec);
    R->vram_transfer_in(x, y, w, h, d);
}
static void t_out(int x, int y, int w, int h, uint16_t *d) { rec(OUT, 4, x, y, w, h); R->vram_transfer_out(x, y, w, h, d); }

const GpuRenderBackend *gl_backend_get(void)
{
    static GpuRenderBackend b;
    if (R) return &b;
    R = real_gl_backend_get();
    b = *R;
    if (!getenv("SFEX_TAPE_REC")) return &b;
    b.set_semi_transparency = t_semi; b.set_mask_bits = t_mask; b.set_texture_window = t_window;
    b.set_color_modulation = t_mod; b.set_dither = t_dither; b.set_draw_area = t_area; b.set_draw_offset = t_offset;
    b.set_precise_triangle = t_precise; b.set_perspective_triangle = t_persp; b.set_depth_triangle = t_depth;
    b.fill_rect = t_fill; b.copy_rect = t_copy; b.draw_flat_triangle = t_flat; b.draw_gouraud_triangle = t_gouraud;
    b.draw_textured_triangle = t_tex; b.draw_shaded_textured_triangle = t_shtex; b.draw_flat_rect = t_frect;
    b.draw_textured_rect = t_trect; b.draw_textured_rect_scaled = t_trect_s; b.draw_line = t_line;
    b.draw_shaded_line = t_shline; b.vram_write = t_write; b.vram_transfer_in = t_in; b.vram_transfer_out = t_out;
    return &b;
}

/* ---- repetir ---- */

static int opt(const char *cfg, const char *name, int def)
{
    char key[40];
    snprintf(key, sizeof key, " %s=", name);
    const char *p = strstr(cfg, key);
    return p ? atoi(p + strlen(key)) : def;
}

static uint16_t s_buf[1024 * 512], s_vram[1024 * 512];
static uint64_t hash(const void *d, size_t n)
{
    uint64_t h = 1469598103934665603ull;
    for (const uint8_t *p = d; n--; p++) h = (h ^ *p) * 1099511628211ull;
    return h;
}

static int one(FILE *f, int pgxp, int linear, uint64_t *mem)
{
    int32_t h[2], a[24];
    if (fread(h, 4, 2, f) != 2 || h[1] > 24 || fread(a, 4, (size_t)h[1], f) != (size_t)h[1]) return 0;
    switch (h[0]) {
    case SEMI: R->set_semi_transparency(a[0], a[1]); break;
    case MASK: R->set_mask_bits(a[0], a[1]); break;
    case WINDOW: R->set_texture_window((uint32_t)a[0]); break;
    case MOD: R->set_color_modulation(a[0], a[1], a[2], a[3]); break;
    case DITHER: R->set_dither(a[0]); break;
    case AREA: R->set_draw_area(a[0], a[1], a[2], a[3]); break;
    case OFFSET: R->set_draw_offset(a[0], a[1]); break;
    case PRECISE: if (pgxp) R->set_precise_triangle(a[0], a[1], a[2], a[3], a[4], a[5], a[6]); break;
    case PERSP: if (pgxp) R->set_perspective_triangle(a[0], bitsf(a[1]), bitsf(a[2]), bitsf(a[3])); break;
    case DEPTH: if (pgxp > 1) R->set_depth_triangle(a[0], bitsf(a[1]), bitsf(a[2]), bitsf(a[3])); break;
    case FILL: R->fill_rect(a[0], a[1], a[2], a[3], (uint16_t)a[4]); break;
    case COPY: R->copy_rect(a[0], a[1], a[2], a[3], a[4], a[5]); break;
    case FLAT: R->draw_flat_triangle(a[0], a[1], a[2], a[3], a[4], a[5], (uint16_t)a[6]); break;
    case GOURAUD: R->draw_gouraud_triangle(a[0], a[1], (uint16_t)a[2], a[3], a[4], (uint16_t)a[5], a[6], a[7], (uint16_t)a[8]); break;
    case TEX: R->draw_textured_triangle(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9], a[10], a[11], (uint16_t)a[12], (uint16_t)a[13], (uint16_t)a[14]); break;
    case SHTEX: R->draw_shaded_textured_triangle(a[0], a[1], a[2], a[3], (uint32_t)a[4], a[5], a[6], a[7], a[8], (uint32_t)a[9], a[10], a[11], a[12], a[13], (uint32_t)a[14], (uint16_t)a[15], (uint16_t)a[16], (uint16_t)a[17], a[18]); break;
    case FRECT: R->draw_flat_rect(a[0], a[1], a[2], a[3], (uint16_t)a[4]); break;
    case TRECT: R->draw_textured_rect(a[0], a[1], a[2], a[3], a[4], a[5], (uint16_t)a[6], (uint16_t)a[7], (uint16_t)a[8]); break;
    case TRECT_S: R->draw_textured_rect_scaled(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], (uint16_t)a[8], (uint16_t)a[9], (uint16_t)a[10]); break;
    case LINE: R->draw_line(a[0], a[1], a[2], a[3], (uint16_t)a[4]); break;
    case SHLINE: R->draw_shaded_line(a[0], a[1], (uint16_t)a[2], a[3], a[4], (uint16_t)a[5]); break;
    case WRITE: R->vram_write(a[0], a[1], (uint16_t)a[2]); break;
    case OUT:
        R->vram_transfer_out(a[0], a[1], a[2], a[3], s_buf);
        *mem = *mem * 31 + hash(s_buf, (size_t)a[2] * a[3] * 2);
        break;
    case IN: case VRAM:
        if (fread(s_buf, 2, (size_t)a[2] * a[3], f) != (size_t)a[2] * a[3]) return 0;
        R->vram_transfer_in(a[0], a[1], a[2], a[3], s_buf);
        if (h[0] == VRAM) real_gl_renderer_restage_vram_after_savestate();
        break;
    case PRESENT:
        real_gl_renderer_present_vram(a[0], a[1], a[2], a[3], linear, a[5]);
        R->vram_transfer_out(0, 0, 1024, 512, s_vram);
        *mem = *mem * 31 + hash(s_vram, sizeof s_vram);
        fwrite(s_vram, 2, 1024 * 512, s_out);
        break;
    }
    return 1;
}

static void play(const char *path)
{
    const char *dir = getenv("SFEX_TAPE_OUT"), *cfgs = getenv("SFEX_TAPE_CONFIGS");
    char *all = strdup(cfgs ? cfgs : "base");
    s_playing = 1;
    for (char *c = strtok(all, ";"); c; c = strtok(NULL, ";")) {
        char name[64], file[600], cfg[256];
        uint64_t mem = 0;
        snprintf(cfg, sizeof cfg, "%s ", c);
        sscanf(c, "%63s", name);
        snprintf(file, sizeof file, "%s/%s.rgb", dir ? dir : ".", name);
        s_out = fopen(file, "wb");
        FILE *f = fopen(path, "rb");
        if (!f || !s_out) { printf("CINTA no se pudo abrir %s\n", path); break; }
        gl_renderer_set_internal_scale_live(opt(cfg, "scale", 1));
        R->set_texture_filter(opt(cfg, "filter", 0));
        gl_renderer_set_texture_lod(opt(cfg, "lod", 0), opt(cfg, "aniso", 1));
        gl_renderer_set_dithering(opt(cfg, "dither", 1));
        gl_renderer_set_post_aa(opt(cfg, "aa", 0));
        gl_renderer_set_bloom((float)opt(cfg, "bloom", 0) / 100.0f);
        gl_renderer_set_scanlines(opt(cfg, "scan", 0) > 0, (float)opt(cfg, "scan", 0) / 100.0f);
        gl_renderer_set_pgxp_depth(opt(cfg, "depth", 0));
        gl_renderer_set_pgxp_color_perspective(opt(cfg, "color", 0));
        gl_renderer_set_pgxp_seam(opt(cfg, "seam", 0));
        gl_renderer_set_present_shift_y(opt(cfg, "shift", 0));
        struct timespec a, b;
        clock_gettime(CLOCK_MONOTONIC, &a);
        while (one(f, opt(cfg, "pgxp", 0), opt(cfg, "linear", 1), &mem)) {}
        clock_gettime(CLOCK_MONOTONIC, &b);
        printf("CINTA %-10s memoria %016llx  %.1f s\n", name, (unsigned long long)mem,
               (double)(b.tv_sec - a.tv_sec) + (double)(b.tv_nsec - a.tv_nsec) / 1e9);
        fflush(stdout);
        fclose(f);
        fclose(s_out);
    }
    _Exit(0);
}

/* ---- lo que llama el juego ---- */

void gl_renderer_present_vram(int x, int y, int w, int h, int linear, int f43)
{
    const char *p = getenv("SFEX_TAPE_PLAY");
    if (p && !s_playing) play(p);
    if (s_rec && s_left) {
        rec(PRESENT, 6, x, y, w, h, linear, f43);
        if (!--s_left) fflush(s_rec);
    }
    real_gl_renderer_present_vram(x, y, w, h, linear, f43);
    p = getenv("SFEX_TAPE_REC");
    if (!p) return;
    if (!s_rec) {
        s_rec = fopen(p, "wb");
        if (getenv("SFEX_TAPE_N")) s_count = atoi(getenv("SFEX_TAPE_N"));
        if (getenv("SFEX_TAPE_EVERY")) s_every = atoi(getenv("SFEX_TAPE_EVERY"));
    }
    if (!s_left && ++s_seen % s_every == 0) {
        const int32_t full[4] = { 0, 0, 1024, 512 };
        R->vram_transfer_out(0, 0, 1024, 512, s_vram);
        put(VRAM, 4, full);
        fwrite(s_vram, 2, 1024 * 512, s_rec);
        for (int i = 0; i < NSTATE; i++) put(i, 5, s_state[i]);
        s_left = s_count;
    }
}
void gl_renderer_restage_vram_after_savestate(void)
{
    s_left = 0;                      /* la cinta retoma en el proximo tramo */
    real_gl_renderer_restage_vram_after_savestate();
}
int gl_renderer_pgxp_render_wanted(void) { return s_rec || real_gl_renderer_pgxp_render_wanted(); }

/* ---- lo que el dibujo le pide al programa ---- */

int  tape_wants(void) { return s_playing; }
void tape_store(const uint8_t *rgb, int w, int h)
{
    int32_t s[2] = { w, h };
    fwrite(s, 4, 2, s_out);
    fwrite(rgb, 3, (size_t)w * h, s_out);
}
int  tape_dirty(void) { return s_playing; }
void tape_hud(int w, int h) { if (!s_playing) psx_host_hud_draw(w, h); }
void tape_overlay(int w, int h) { if (!s_playing) psx_host_overlay_draw(w, h); }
int  tape_osd(const uint32_t **p, int *w, int *h) { return s_playing ? 0 : host_osd_image(p, w, h); }
int  tape_status(const uint32_t **p, int *w, int *h) { return s_playing ? 0 : host_osd_status_image(p, w, h); }
int  tape_volume(const uint32_t **p, int *w, int *h) { return s_playing ? 0 : host_osd_volume_image(p, w, h); }
