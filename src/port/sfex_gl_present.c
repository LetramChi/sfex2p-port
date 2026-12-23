/* La imagen del juego en la ventana, con OpenGL.
 *
 * Cada cuadro: paneles laterales, imagen del juego en su proporcion (con
 * scanlines si se piden), efectos (bloom, antialiasing), capa del port (panel,
 * dialogos), textos y barras del programa, menu de F1 y por ultimo el cambio de
 * imagen. Si nada cambio desde el cuadro anterior no se hace nada. */
#include "sfex_gl.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "frame_pacing.h"
#include "gpu_gl_renderer.h"
#include "host_osd.h"
#include "host_overlay.h"
#include "psx_capture.h"
#include "psx_host_menu.h"
#include "psx_rewind.h"
#include "video_telemetry.h"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../../psxrecomp/runtime/src/png_write.h"
#pragma GCC diagnostic pop

extern int  present_shot_take(char *out, int n);
extern void present_shot_done(int ok);

typedef struct Box { int x, y, w, h; } Box;   /* pixeles de la ventana; y desde arriba salvo aviso */

static SDL_Window *s_win;
static SDL_GLContext s_ctx;
static int s_swap_interval = 1;
static _Atomic uint32_t s_slow_swaps;
static _Atomic int s_vsync_off;

static int   s_aspect[2] = { 4, 3 }, s_picture[2];
static int   s_shift_rows, s_osd_in_game, s_osd_in_band;
static int   s_band_px, s_band_y;             /* franja negra de arriba, en la ventana */
static int   s_scanlines, s_aa;
static float s_scan_strength = 0.5f, s_bloom;

static GLuint s_quad_prog, s_bezel, s_osd_tex, s_cpu_tex;
static int    s_osd_w, s_osd_h, s_cpu_w, s_cpu_h;
static struct { GLint tex, uv_rect, area, tex_size, ratio, lines, strength, pitch; } q;

static GLuint s_hold_tex;                     /* la ultima imagen mostrada */
static int    s_hold_w, s_hold_h, s_hold_ok;

static struct { int on, x, y, w, h; } s_last; /* zona mostrada por ultima vez */
static int      s_force;                      /* cuadros que se muestran si o si */
static uint64_t s_skipped, s_swapped;

/* ------------------------------------------------------------------------ */
/* Programas                                                                */

static const char *QUAD_VS =
    "#version 330\n"
    "out vec2 v_uv; uniform vec4 u_uv_rect;\n"
    "void main(){\n"
    "  vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);\n"
    "  v_uv = vec2(mix(u_uv_rect.x, u_uv_rect.z, p.x), mix(u_uv_rect.y, u_uv_rect.w, 1.0 - p.y));\n"
    "  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

static const char *QUAD_FS =
    "#version 330\n"
    "in vec2 v_uv; out vec4 frag;\n"
    "uniform sampler2D u_tex; uniform vec4 u_uv_rect;\n"
    "uniform int u_area; uniform vec2 u_tex_size, u_ratio;\n"
    "uniform float u_lines, u_strength, u_pitch;\n"
    /* La imagen interna es mas grande que la ventana: promedio de lo que cae
     * en cada pixel, que es el suavizado de "Internal resolution". */
    "vec4 average(){\n"
    "  vec2 foot = 1.0 / max(u_ratio, vec2(1e-6)), n = clamp(ceil(foot * 0.5), 1.0, 8.0), st = foot / n;\n"
    "  vec2 base = v_uv * u_tex_size - 0.5 * foot + 0.5 * st;\n"
    "  vec2 lo = min(u_uv_rect.xy, u_uv_rect.zw), hi = max(u_uv_rect.xy, u_uv_rect.zw);\n"
    "  vec4 sum = vec4(0.0);\n"
    "  for (int j = 0; j < int(n.y); j++) for (int i = 0; i < int(n.x); i++)\n"
    "    sum += texture(u_tex, clamp((base + vec2(i, j) * st) / u_tex_size, lo, hi));\n"
    "  return sum / (n.x * n.y);\n"
    "}\n"
    "void main(){\n"
    "  frag = u_area != 0 ? average() : texture(u_tex, v_uv);\n"
    /* u_lines: lineas de la textura entera; u_pitch: pixeles de ventana por linea */
    "  float gate = clamp(u_pitch - 1.0, 0.0, 1.0);\n"
    "  if (u_lines > 0.0 && gate > 0.0)\n"
    "    frag.rgb *= 1.0 - u_strength * gate * (1.0 - sin(3.14159265 * fract(v_uv.y * u_lines)));\n"
    "}\n";

/* FXAA 3.11 (Timothy Lottes): suaviza los bordes de la imagen ya armada. */
static const char *FXAA_FS =
    "#version 330\n"
    "in vec2 v_uv; out vec4 o; uniform sampler2D u_tex; uniform vec2 u_px; uniform int u_high;\n"
    "float L(vec3 c){ return dot(c, vec3(0.299, 0.587, 0.114)); }\n"
    "float S(vec2 p){ return L(textureLod(u_tex, p, 0.0).rgb); }\n"
    "void main(){\n"
    "  vec2 ex = vec2(u_px.x, 0.0), ey = vec2(0.0, u_px.y);\n"
    "  vec3 cM = textureLod(u_tex, v_uv, 0.0).rgb;\n"
    "  float M = L(cM), N = S(v_uv + ey), Z = S(v_uv - ey), E = S(v_uv + ex), W = S(v_uv - ex);\n"
    "  float hi = max(M, max(max(N, Z), max(E, W))), lo = min(M, min(min(N, Z), min(E, W))), range = hi - lo;\n"
    "  if (range < max(u_high != 0 ? 0.0417 : 0.0625, hi * 0.125)) { o = vec4(cM, 1.0); return; }\n"
    "  float NE = S(v_uv + u_px), SW = S(v_uv - u_px), NW = S(v_uv + ey - ex), SE = S(v_uv + ex - ey);\n"
    "  float eH = abs(NW + NE - 2.0 * N) + 2.0 * abs(W + E - 2.0 * M) + abs(SW + SE - 2.0 * Z);\n"
    "  float eV = abs(NW + SW - 2.0 * W) + 2.0 * abs(N + Z - 2.0 * M) + abs(NE + SE - 2.0 * E);\n"
    "  bool horz = eH >= eV;\n"
    "  float a = horz ? Z : W, b = horz ? N : E, ga = abs(a - M), gb = abs(b - M);\n"
    "  float grad = 0.25 * max(ga, gb), st = horz ? u_px.y : u_px.x, mid;\n"
    "  if (ga >= gb) { st = -st; mid = 0.5 * (a + M); } else mid = 0.5 * (b + M);\n"
    "  vec2 p = v_uv + (horz ? vec2(0.0, 0.5 * st) : vec2(0.5 * st, 0.0)), along = horz ? ex : ey;\n"
    "  vec2 p1 = p - along, p2 = p + along;\n"
    "  float e1 = S(p1) - mid, e2 = S(p2) - mid;\n"
    "  bool d1 = abs(e1) >= grad, d2 = abs(e2) >= grad;\n"
    "  int steps = u_high != 0 ? 12 : 8;\n"
    "  for (int i = 1; i < steps && !(d1 && d2); i++) {\n"
    "    float k = i < 2 ? 1.0 : (i < 5 ? 1.5 : (i < 8 ? 2.0 : 4.0));\n"
    "    if (!d1) { p1 -= along * k; e1 = S(p1) - mid; d1 = abs(e1) >= grad; }\n"
    "    if (!d2) { p2 += along * k; e2 = S(p2) - mid; d2 = abs(e2) >= grad; }\n"
    "  }\n"
    "  float l1 = horz ? v_uv.x - p1.x : v_uv.y - p1.y, l2 = horz ? p2.x - v_uv.x : p2.y - v_uv.y;\n"
    "  bool good = ((l1 < l2 ? e1 : e2) < 0.0) != (M - mid < 0.0);\n"
    "  float edge = good ? 0.5 - min(l1, l2) / (l1 + l2) : 0.0;\n"
    "  float sub = clamp(abs((2.0 * (N + Z + E + W) + NE + NW + SE + SW) / 12.0 - M) / range, 0.0, 1.0);\n"
    "  sub = (-2.0 * sub + 3.0) * sub * sub; sub = sub * sub * 0.75;\n"
    "  float f = max(edge, sub) * st;\n"
    "  o = vec4(textureLod(u_tex, v_uv + (horz ? vec2(0.0, f) : vec2(f, 0.0)), 0.0).rgb, 1.0);\n"
    "}\n";

/* Bloom: lo brillante de lo marcado (3D y aditivo), desenfocado y sumado solo
 * sobre lo marcado, para que los textos queden como estan. */
static const char *MARK_FS =
    "#version 330\n"
    "in vec2 v_uv; out vec4 o; uniform float u_v; void main(){ o = vec4(u_v); }\n";
static const char *MAP_FS =
    "#version 330\n"
    "in vec2 v_uv; out vec4 o; uniform sampler2D u_tex; uniform ivec4 u_src; uniform vec2 u_dst;\n"
    "void main(){\n"
    "  vec2 f = vec2(gl_FragCoord.x, u_dst.y - gl_FragCoord.y) * vec2(u_src.zw - u_src.xy) / u_dst;\n"
    "  o = vec4(texelFetch(u_tex, u_src.xy + ivec2(floor(f)), 0).r);\n"
    "}\n";
static const char *BRIGHT_FS =
    "#version 330\n"
    "in vec2 v_uv; out vec4 o; uniform sampler2D u_tex, u_mask; uniform vec2 u_px;\n"
    "float K(float x, float y){ return textureLod(u_mask, v_uv + 0.25 * u_px * vec2(x, y), 0.0).r; }\n"
    "void main(){\n"
    "  vec3 c = textureLod(u_tex, v_uv, 0.0).rgb * 0.25 * (K(-1.0,-1.0) + K(1.0,-1.0) + K(-1.0,1.0) + K(1.0,1.0));\n"
    "  float l = max(c.r, max(c.g, c.b)), s = clamp(l - 0.40, 0.0, 0.30);\n"
    "  o = vec4(c * max(s * s / 0.60001, l - 0.55) / max(l, 1e-4), 1.0);\n"
    "}\n";
static const char *BLUR_FS =
    "#version 330\n"
    "in vec2 v_uv; out vec4 o; uniform sampler2D u_tex; uniform vec2 u_px;\n"
    "vec3 T(float k){ return textureLod(u_tex, v_uv + u_px * k, 0.0).rgb + textureLod(u_tex, v_uv - u_px * k, 0.0).rgb; }\n"
    "void main(){ o = vec4(textureLod(u_tex, v_uv, 0.0).rgb * 0.2270270 + T(1.3846154) * 0.3162162 + T(3.2307692) * 0.0702703, 1.0); }\n";
static const char *GLOW_FS =
    "#version 330\n"
    "in vec2 v_uv; out vec4 o; uniform sampler2D u_tex, u_mask; uniform ivec2 u_org; uniform float u_v;\n"
    "void main(){\n"
    "  if (texelFetch(u_mask, ivec2(gl_FragCoord.xy) - u_org, 0).r < 0.5) discard;\n"
    "  o = vec4(clamp(textureLod(u_tex, v_uv, 0.0).rgb * u_v, 0.0, 1.0), 0.0);\n"
    "}\n";

typedef struct Fx { const char **src; GLuint prog; GLint uv_rect, tex, mask, px, v, high, src_rect, dst, org; } Fx;
static Fx s_fxaa = { .src = &FXAA_FS }, s_mark = { .src = &MARK_FS }, s_map = { .src = &MAP_FS }, s_bright = { .src = &BRIGHT_FS },
          s_blur = { .src = &BLUR_FS }, s_glow = { .src = &GLOW_FS };

static int fx_use(Fx *f)
{
    if (!f->prog) {
        if (!(f->prog = sfex_gl_program(QUAD_VS, *f->src, 0))) return 0;
#define LOC(field, name) f->field = gl.GetUniformLocation(f->prog, name)
        LOC(uv_rect, "u_uv_rect"); LOC(tex, "u_tex"); LOC(mask, "u_mask"); LOC(px, "u_px"); LOC(v, "u_v");
        LOC(high, "u_high"); LOC(src_rect, "u_src"); LOC(dst, "u_dst"); LOC(org, "u_org");
#undef LOC
    }
    gl.UseProgram(f->prog);
    gl.Uniform4f(f->uv_rect, 0.0f, 1.0f, 1.0f, 0.0f);
    gl.Uniform1i(f->tex, 0);
    gl.Uniform1i(f->mask, 1);
    return 1;
}

static void triangle(void)
{
    gl.BindVertexArray(sfex_gl_vram.vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    gl.BindVertexArray(0);
}

/* ------------------------------------------------------------------------ */
/* Tamanos                                                                  */

static void window_size(int *w, int *h)
{
    *w = *h = 0;
    SDL_GL_GetDrawableSize(s_win, w, h);
}

static Box fit(int ww, int wh, int num, int den)
{
    if (s_picture[0] > 0 && num * 3 == den * 4) { num = s_picture[0]; den = s_picture[1]; }
    Box b = { 0, 0, ww, (ww * den) / num };
    if (b.h > wh) { b.h = wh; b.w = (wh * num) / den; }
    b.x = (ww - b.w) / 2;
    b.y = (wh - b.h) / 2;
    return b;
}
static Box game_box(int ww, int wh) { return fit(ww, wh, s_aspect[0], s_aspect[1]); }

static void window_begin(int ww, int wh)
{
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glViewport(0, 0, ww, wh);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
}

/* ------------------------------------------------------------------------ */
/* Dibujar una textura en la ventana                                        */

/* v: glViewport (y desde abajo). lines: lineas de consola en la textura entera
 * y shown las que se ven, para las scanlines (0 = sin). */
static void quad(GLuint tex, Box v, float u0, float v0, float u1, float v1, int linear, float lines, int shown)
{
    glViewport(v.x, v.y, v.w, v.h);
    gl.ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, linear ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, linear ? GL_LINEAR : GL_NEAREST);
    gl.Uniform4f(q.uv_rect, u0, v0, u1, v1);
    gl.Uniform1f(q.lines, s_scanlines ? lines : 0.0f);
    gl.Uniform1f(q.strength, s_scan_strength);
    gl.Uniform1f(q.pitch, shown > 0 ? (float)v.h / (float)shown : 0.0f);
    triangle();
}

static void quad_begin(void)
{
    gl.UseProgram(s_quad_prog);
    gl.Uniform1i(q.area, 0);
}

static void draw_bezel(int ww, int wh, Box game)
{
    if (!s_bezel || (game.x <= 0 && game.y <= 0 && game.w >= ww && game.h >= wh)) return;
    quad_begin();
    quad(s_bezel, (Box){ 0, 0, ww, wh }, 0, 0, 1, 1, 1, 0, 0);
}

static void draw_image(const uint32_t *px, int w, int h, int dw, int dh, int x, int y, int ww, int wh)
{
    if (!px || w <= 0 || h <= 0) return;
    if (x + dw > ww) dw = ww - x;
    if (y + dh > wh) dh = wh - y;
    if (dw < 1 || dh < 1) return;
    gl.ActiveTexture(GL_TEXTURE0);
    if (!s_osd_tex) s_osd_tex = sfex_gl_texture(GL_RGBA8, 0, 0, 0, 0, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, s_osd_tex);
    if (w != s_osd_w || h != s_osd_h)
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_BGRA, GL_UNSIGNED_BYTE, px);
    else
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_BGRA, GL_UNSIGNED_BYTE, px);
    s_osd_w = w;
    s_osd_h = h;
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    quad_begin();
    quad(s_osd_tex, (Box){ x, wh - y - dh, dw, dh }, 0, 0, 1, 1, 0, 0, 0);
    gl.UseProgram(0);
}

/* ------------------------------------------------------------------------ */
/* Efectos                                                                  */

typedef struct Target { GLuint tex, fbo; int w, h; } Target;
static Target s_copy, s_marks, s_mask, s_small, s_half[2];
static GLuint s_marks_rb;

/* Devuelve 1 si la textura es nueva o cambio de tamano. */
static int target(Target *t, int w, int h, GLenum internal, GLint filter, GLuint depth_stencil)
{
    if (t->tex && t->w == w && t->h == h) return 0;
    const GLenum format = internal == GL_R8 ? GL_RED : GL_RGBA;
    const GLenum type = internal == GL_RGBA16F ? GL_FLOAT : GL_UNSIGNED_BYTE;
    if (t->tex) glDeleteTextures(1, &t->tex);
    t->tex = sfex_gl_texture(internal, w, h, format, type, filter);
    t->w = w;
    t->h = h;
    sfex_gl_target(&t->fbo, t->tex, depth_stencil);
    return 1;
}

static void unit(int n, GLuint tex)
{
    gl.ActiveTexture(GL_TEXTURE0 + (GLenum)n);
    glBindTexture(GL_TEXTURE_2D, tex);
}

static void draw_to(GLuint fbo, int x, int y, int w, int h)
{
    gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(x, y, w, h);
}

static void fxaa(Box b)
{
    if (!fx_use(&s_fxaa)) return;
    gl.ActiveTexture(GL_TEXTURE0);
    target(&s_copy, b.w, b.h, GL_RGBA8, GL_LINEAR, 0);
    unit(0, s_copy.tex);
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, b.x, b.y, b.w, b.h);
    glViewport(b.x, b.y, b.w, b.h);
    gl.Uniform2f(s_fxaa.px, 1.0f / (float)b.w, 1.0f / (float)b.h);
    gl.Uniform1i(s_fxaa.high, s_aa == GL_POST_AA_FXAA_HQ);
    triangle();
}

/* sx..sy2: la zona mostrada, en pixeles de sfex_gl_vram (y1 = primera fila). */
static void bloom(Box b, int sx, int sy, int sx2, int sy2)
{
    const SfexGlVram *V = &sfex_gl_vram;
    if (V->rb != s_marks_rb) { s_marks.w = 0; s_marks_rb = V->rb; }
    target(&s_marks, VRAM_W * V->scale, VRAM_H * V->scale, GL_R8, GL_NEAREST, V->rb);
    target(&s_mask, b.w, b.h, GL_R8, GL_NEAREST, 0);
    const int w = b.w / 4 > 0 ? b.w / 4 : 1, h = b.h / 4 > 0 ? b.h / 4 : 1;
    target(&s_small, w, h, GL_RGBA8, GL_LINEAR, 0);
    target(&s_half[0], w, h, GL_RGBA16F, GL_LINEAR, 0);
    target(&s_half[1], w, h, GL_RGBA16F, GL_LINEAR, 0);

    /* de la plantilla a una textura, y de ahi al tamano de la ventana */
    if (!fx_use(&s_mark)) return;
    draw_to(s_marks.fbo, sx, sy, sx2 - sx, sy2 - sy);
    gl.Uniform1f(s_mark.v, 0.0f);
    triangle();
    glEnable(GL_STENCIL_TEST);
    glStencilMask(0);
    glStencilFunc(GL_EQUAL, 2, 2);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    gl.Uniform1f(s_mark.v, 1.0f);
    triangle();
    glDisable(GL_STENCIL_TEST);
    if (!fx_use(&s_map)) return;
    draw_to(s_mask.fbo, 0, 0, b.w, b.h);
    unit(0, s_marks.tex);
    gl.Uniform4i(s_map.src_rect, sx, sy, sx2, sy2);
    gl.Uniform2f(s_map.dst, (float)b.w, (float)b.h);
    triangle();

    gl.BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, s_small.fbo);
    gl.BlitFramebuffer(b.x, b.y, b.x + b.w, b.y + b.h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    if (!fx_use(&s_bright)) return;
    draw_to(s_half[0].fbo, 0, 0, w, h);
    unit(1, s_mask.tex);
    unit(0, s_small.tex);
    gl.Uniform2f(s_bright.px, 1.0f / (float)w, 1.0f / (float)h);
    triangle();
    if (!fx_use(&s_blur)) return;
    for (int i = 0; i < 6; i++) {
        const float k = (float)(i / 2 + 1);
        draw_to(s_half[~i & 1].fbo, 0, 0, w, h);
        unit(0, s_half[i & 1].tex);
        gl.Uniform2f(s_blur.px, i & 1 ? 0.0f : k / (float)w, i & 1 ? k / (float)h : 0.0f);
        triangle();
    }
    if (!fx_use(&s_glow)) return;
    draw_to(0, b.x, b.y, b.w, b.h);
    unit(1, s_mask.tex);
    unit(0, s_half[0].tex);
    gl.Uniform2i(s_glow.org, b.x, b.y);
    gl.Uniform1f(s_glow.v, s_bloom);
    glEnable(GL_BLEND);
    gl.BlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_COLOR, GL_ZERO, GL_ONE);
    triangle();
    glDisable(GL_BLEND);
}

/* ------------------------------------------------------------------------ */
/* Textos, capturas y cambio de imagen                                      */

/* El status (indicador de carga, etc.) va en el panel de la izquierda si entra;
 * si no, en la franja de arriba o sobre el juego. */
static void draw_status(const uint32_t *px, int w, int h, int unit_px, int osd_x, int band_used, Box g, int ww, int wh)
{
    const int pad = ww / 200 > 2 ? ww / 200 : 2, room_w = g.x - 2 * pad, room_h = wh / 14 - 2 * pad;
    int dw = w * unit_px, dh = h * unit_px;
    if (room_w > 0 && dw > room_w) { dh = (int)((int64_t)dh * room_w / dw); dw = room_w; }
    if (room_h > 0 && dh > room_h) { dw = (int)((int64_t)dw * room_h / dh); dh = room_h; }
    if (room_w > 0 && room_h > 0 && dh >= 7) {
        draw_image(px, w, h, dw, dh, pad, wh - pad - dh, ww, wh);
    } else if (!band_used && s_band_px >= 10) {
        int k = s_band_px * 9 / 10 / h;
        while (k > 1 && w * k > g.w) k--;
        if (k < 1) k = 1;
        draw_image(px, w, h, w * k, h * k, g.x + (g.w - w * k) / 2, s_band_y + (s_band_px - h * k) / 2, ww, wh);
    } else if (!band_used) {
        draw_image(px, w, h, w * unit_px, h * unit_px, osd_x, 8 * unit_px, ww, wh);
    }
}

static void draw_overlays(int ww, int wh)
{
    const uint32_t *px = NULL;
    int w = 0, h = 0, k = wh / 480, band_used = 0;
    if (k < 1) k = 1;
    if (k > 8) k = 8;
    const int margin = 8 * k;
    const Box g = game_box(ww, wh);
    const int osd_x = s_osd_in_game ? g.x + margin : margin;

    psx_host_hud_draw(ww, wh);
    if (psx_capture_active()) return;
    if (host_osd_image(&px, &w, &h) && px) {
        if (s_osd_in_band && s_band_px >= 10 && h > 0 && h <= 30) {
            int f = s_band_px * 9 / 10 / h;
            while (f > 1 && w * f > g.w) f--;
            if (f < 1) f = 1;
            const int gap = (s_band_px - h * f) / 2;
            band_used = 1;
            draw_image(px, w, h, w * f, h * f, g.x + (g.w - w * f) / 2, s_band_y + (gap > 0 ? gap : 0), ww, wh);
        } else {
            draw_image(px, w, h, w * k, h * k, osd_x, margin, ww, wh);
        }
    }
    if (s_osd_in_band && host_osd_status_image(&px, &w, &h) && px && w > 0 && h > 0)
        draw_status(px, w, h, k, osd_x, band_used, g, ww, wh);
    if (host_osd_volume_image(&px, &w, &h) && px)
        draw_image(px, w, h, w * k, h * k, ww > w * k + margin ? ww - w * k - margin : margin,
                   wh > h * k ? (wh - h * k) / 2 : margin, ww, wh);
    if (psx_rewind_overlay_image(&px, &w, &h) && px) {
        int dh = wh * h / 480;
        if (dh < 8) dh = h;
        draw_image(px, w, h, ww, dh, 0, wh - (int)((float)dh * psx_rewind_slide() + 0.5f), ww, wh);
    }
    if (psx_host_menu_overlay_image(&px, &w, &h) && px) draw_image(px, w, h, ww, wh, 0, 0, ww, wh);
    psx_host_overlay_draw(ww, wh);
}

/* La ventana en RGB, primera fila arriba. El que llama libera. */
static uint8_t *read_window(int ww, int wh)
{
    const size_t row = (size_t)ww * 3;
    uint8_t *up = malloc(row * (size_t)wh), *out = malloc(row * (size_t)wh);
    if (up && out) {
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, ww, wh, GL_RGB, GL_UNSIGNED_BYTE, up);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        for (int y = 0; y < wh; y++) memcpy(out + (size_t)y * row, up + (size_t)(wh - 1 - y) * row, row);
    } else {
        free(out);
        out = NULL;
    }
    free(up);
    return out;
}

static void swap_window(void)
{
    char path[512];
    int ww, wh;
    window_size(&ww, &wh);
    if (ww > 0 && wh > 0) draw_overlays(ww, wh);
    host_osd_present_done();
    if (present_shot_take(path, (int)sizeof path)) {
        uint8_t *rgb = ww > 0 && wh > 0 ? read_window(ww, wh) : NULL;
        FILE *f = rgb ? fopen(path, "wb") : NULL;
        const int ok = f && png_write_rgb(f, rgb, (uint32_t)ww, (uint32_t)wh);
        if (f) fclose(f);
        free(rgb);
        present_shot_done(ok);
    }
    if (psx_capture_wants_readback() && ww > 0 && wh > 0) {
        uint8_t *rgb = read_window(ww, wh);
        if (rgb) psx_capture_store_frame(rgb, ww, wh);
        free(rgb);
    }
    const Uint64 t0 = SDL_GetPerformanceCounter();
    SDL_GL_SwapWindow(s_win);
    const Uint64 freq = SDL_GetPerformanceFrequency();
    const Uint64 ms = freq ? (SDL_GetPerformanceCounter() - t0) * 1000u / freq : 0;
    /* Hay controladores que se traban esperando a la pantalla (ventana tapada). */
    if (ms > 250 && s_swap_interval != 0 && !psx_present_vsync_disabled() &&
        psx_present_note_slow() >= 3 && SDL_GL_SetSwapInterval(0) == 0) {
        psx_present_disable_vsync();
        fprintf(stderr, "[VIDEO] the display blocked repeatedly; VSync is now off\n");
    }
    s_swapped++;
    if (s_force > 0) s_force--;
}

/* Copia de la ventana antes de los textos, para repetirla mas tarde. */
static void keep_window(void)
{
    int ww, wh;
    window_size(&ww, &wh);
    if (ww < 1 || wh < 1) return;
    gl.ActiveTexture(GL_TEXTURE0);
    if (!s_hold_tex || s_hold_w != ww || s_hold_h != wh) {
        if (s_hold_tex) glDeleteTextures(1, &s_hold_tex);
        s_hold_tex = sfex_gl_texture(GL_RGBA8, ww, wh, GL_RGBA, GL_UNSIGNED_BYTE, GL_NEAREST);
        s_hold_w = ww;
        s_hold_h = wh;
    }
    glBindTexture(GL_TEXTURE_2D, s_hold_tex);
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, ww, wh);
    glBindTexture(GL_TEXTURE_2D, 0);
    s_hold_ok = 1;
}

/* ------------------------------------------------------------------------ */
/* Lo que muestra main.cpp                                                  */

void gl_renderer_present_vram(int x, int y, int w, int h, int linear, int force_4_3)
{
    const SfexGlVram *V = &sfex_gl_vram;
    int ww, wh;
    if (!V->ready) return;
    sfex_gl_flush();
    if (s_force <= 0 && s_last.on && s_last.x == x && s_last.y == y && s_last.w == w && s_last.h == h &&
        !sfex_gl_dirty(x, y, w, h) && !host_osd_needs_present() && !psx_present_vsync_owns_cadence()) {
        s_skipped++;
        sfex_gl_frame_shown();
        return;
    }
    s_last.on = 1; s_last.x = x; s_last.y = y; s_last.w = w; s_last.h = h;
    sfex_gl_clean(x, y, w, h);
    sfex_gl_frame_shown();

    window_size(&ww, &wh);
    Box b = force_4_3 ? fit(ww, wh, 4, 3) : game_box(ww, wh);
    window_begin(ww, wh);
    draw_bezel(ww, wh, b);
    /* Franja negra de arriba (el overscan): la imagen empieza mas abajo. */
    s_band_px = 0;
    if (s_shift_rows > 0 && h > s_shift_rows * 4 && b.h > 0) {
        const int cut = (int)((int64_t)b.h * s_shift_rows / h);
        s_band_px = cut;
        s_band_y = wh - b.y - cut;
        glEnable(GL_SCISSOR_TEST);
        glScissor(b.x, wh - (b.y + b.h), b.w, cut);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
        y += s_shift_rows;
        h -= s_shift_rows;
        b.h -= cut;
        b.y += cut;
    }
    if (b.w > 0 && b.h > 0) {
        const float in = 0.5f / (float)V->scale;
        const float rx = (float)(w * V->scale) / (float)b.w, ry = (float)(h * V->scale) / (float)b.h;
        const int area = V->scale > 1 && (rx > 1.25f || ry > 1.25f);
        quad_begin();
        if (area) {
            gl.Uniform1i(q.area, 1);
            gl.Uniform2f(q.tex_size, (float)(VRAM_W * V->scale), (float)(VRAM_H * V->scale));
            gl.Uniform2f(q.ratio, 1.0f / rx, 1.0f / ry);
        }
        quad(V->tex, b, ((float)x + in) / VRAM_W, ((float)y + in) / VRAM_H,
             ((float)(x + w) - in) / VRAM_W, ((float)(y + h) - in) / VRAM_H,
             linear || area, VRAM_H, h);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        if (s_bloom > 0.0f)
            bloom(b, x * V->scale, y * V->scale, (x + w) * V->scale, (y + h) * V->scale);
        if (s_aa) fxaa(b);
    }
    gl.UseProgram(0);
    keep_window();
    swap_window();
}

/* Imagen armada por la CPU (sin uso normal: queda para partidas en red sin GPU). */
void gl_renderer_present(const uint32_t *pixels, int w, int h, int linear, int force_4_3, int content_w,
                         uint64_t cycle, uint64_t frame, uint64_t epoch, uint64_t generation, int lba,
                         int delivered, uint32_t serial)
{
    (void)content_w; (void)cycle; (void)frame; (void)epoch; (void)generation; (void)lba; (void)delivered; (void)serial;
    int ww, wh;
    if (!sfex_gl_vram.ready || !pixels || w <= 0 || h <= 0) return;
    window_size(&ww, &wh);
    const Box b = force_4_3 ? fit(ww, wh, 4, 3) : game_box(ww, wh);
    window_begin(ww, wh);
    draw_bezel(ww, wh, b);
    gl.ActiveTexture(GL_TEXTURE0);
    if (!s_cpu_tex) s_cpu_tex = sfex_gl_texture(GL_RGBA8, 0, 0, 0, 0, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, s_cpu_tex);
    if (w != s_cpu_w || h != s_cpu_h)
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_BGRA, GL_UNSIGNED_BYTE, pixels);
    else
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_BGRA, GL_UNSIGNED_BYTE, pixels);
    s_cpu_w = w;
    s_cpu_h = h;
    const float iu = 0.5f / (float)w, iv = 0.5f / (float)h;
    quad_begin();
    quad(s_cpu_tex, b, iu, iv, 1.0f - iu, 1.0f - iv, linear, (float)h, h);
    gl.UseProgram(0);
    s_last.on = 0;
    keep_window();
    swap_window();
}

/* Sin imagen del juego: los paneles y el recuadro negro. */
void gl_renderer_present_blank(void)
{
    int ww, wh;
    if (!sfex_gl_vram.ready) return;
    window_size(&ww, &wh);
    window_begin(ww, wh);
    if (s_bezel) {
        const Box b = game_box(ww, wh);
        draw_bezel(ww, wh, b);
        gl.UseProgram(0);
        glEnable(GL_SCISSOR_TEST);
        glScissor(b.x, wh - b.y - b.h, b.w, b.h);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
    }
    s_last.on = 0;
    keep_window();
    swap_window();
}

/* Otra vez la ultima imagen, con los textos y menus de ahora. */
int gl_renderer_present_hold_last(void)
{
    int ww, wh;
    if (!sfex_gl_vram.ready || !s_hold_ok) return 0;
    window_size(&ww, &wh);
    if (ww < 1 || wh < 1) return 0;
    window_begin(ww, wh);
    Box b = { 0, 0, ww, wh };                 /* si la ventana cambio, sin deformar */
    if ((int64_t)ww * s_hold_h > (int64_t)wh * s_hold_w) b.w = (int)((int64_t)wh * s_hold_w / s_hold_h);
    else b.h = (int)((int64_t)ww * s_hold_h / s_hold_w);
    b.x = (ww - b.w) / 2;
    b.y = (wh - b.h) / 2;
    const float iu = 0.5f / (float)s_hold_w, iv = 0.5f / (float)s_hold_h;
    quad_begin();
    quad(s_hold_tex, b, iu, 1.0f - iv, 1.0f - iu, iv, 0, 0, 0);
    gl.UseProgram(0);
    swap_window();
    return 1;
}

void gl_renderer_invalidate_present(void)
{
    sfex_gl_dirty_all();
    s_last.on = 0;
    s_force = 8;
    s_hold_ok = 0;
}

int gl_renderer_present_rect_dirty(int x, int y, int w, int h)
{
    return sfex_gl_vram.ready && w > 0 && h > 0 && sfex_gl_dirty(x, y, w, h);
}
void gl_renderer_present_probe_reset(void) { s_skipped = s_swapped = 0; }
void gl_renderer_present_probe_take(uint64_t *skip, uint64_t *swap, uint64_t *marks, int *force)
{
    if (skip) *skip = s_skipped;
    if (swap) *swap = s_swapped;
    if (marks) *marks = 0;
    if (force) *force = s_force;
    s_skipped = s_swapped = 0;
}

/* ------------------------------------------------------------------------ */
/* Opciones                                                                 */

void gl_renderer_set_display_aspect(int num, int den)
{
    s_aspect[0] = num > 0 && den > 0 ? num : 4;
    s_aspect[1] = num > 0 && den > 0 ? den : 3;
}
void gl_renderer_set_picture_aspect(int num, int den) { s_picture[0] = num; s_picture[1] = den; }
void gl_renderer_set_present_shift_y(int rows) { s_shift_rows = rows > 0 ? rows : 0; }
void gl_renderer_set_osd_in_game(int on) { s_osd_in_game = on; }
void gl_renderer_set_osd_in_band(int on) { s_osd_in_band = on; }
void gl_renderer_set_scanlines(int on, float strength)
{
    s_scanlines = on != 0;
    s_scan_strength = strength < 0.0f ? 0.0f : strength > 1.0f ? 1.0f : strength;
}
int gl_renderer_set_post_aa(int mode)
{
    s_aa = mode == GL_POST_AA_FXAA || mode == GL_POST_AA_FXAA_HQ ? mode : GL_POST_AA_OFF;
    return 1;
}
void gl_renderer_set_bloom(float strength)
{
    s_bloom = strength > 0.0f ? strength : 0.0f;
    sfex_gl_want_glow(s_bloom > 0.0f);
}

int gl_renderer_set_bezel(const void *rgba, int w, int h)
{
    if (s_bezel) glDeleteTextures(1, &s_bezel);
    s_bezel = 0;
    if (!rgba || w <= 0 || h <= 0) return 1;
    if (!sfex_gl_vram.ready) return 0;
    gl.ActiveTexture(GL_TEXTURE0);
    s_bezel = sfex_gl_texture(GL_RGBA8, 0, 0, 0, 0, GL_LINEAR);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    return 1;
}

int psx_present_vsync_disabled(void) { return atomic_load(&s_vsync_off); }
void psx_present_disable_vsync(void) { atomic_store(&s_vsync_off, 1); }
uint32_t psx_present_note_slow(void) { return atomic_fetch_add(&s_slow_swaps, 1) + 1; }
uint32_t psx_present_slow_count(void) { return atomic_load(&s_slow_swaps); }

void gl_renderer_set_swap_interval(int interval)
{
    s_swap_interval = psx_present_vsync_disabled() ? 0 : interval;
    /* -1 (adaptativo) no esta en todos lados: queda el comun. */
    if (s_ctx && SDL_GL_SetSwapInterval(s_swap_interval) != 0 && s_swap_interval < 0) {
        SDL_GL_SetSwapInterval(1);
        s_swap_interval = 1;
    }
}

/* ------------------------------------------------------------------------ */
/* Inicio y cierre                                                          */

int gl_renderer_init_context(SDL_Window *win)
{
    s_win = win;
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    s_ctx = SDL_GL_CreateContext(win);
    if (!s_ctx || SDL_GL_MakeCurrent(win, s_ctx) != 0) {
        fprintf(stdout, "[VIDEO] OpenGL is not available: %s\n", SDL_GetError());
        if (s_ctx) SDL_GL_DeleteContext(s_ctx);
        s_ctx = NULL;
        return 0;
    }
    gl_renderer_set_swap_interval(s_swap_interval);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    int ok = sfex_gl_core_init();
    if (ok) {
        s_quad_prog = sfex_gl_program(QUAD_VS, QUAD_FS, 0);
#define LOC(name) q.name = gl.GetUniformLocation(s_quad_prog, "u_" #name)
        LOC(tex); LOC(uv_rect); LOC(area); LOC(tex_size); LOC(ratio); LOC(lines); LOC(strength); LOC(pitch);
#undef LOC
        ok = s_quad_prog != 0;
    }
    if (!ok) {
        fprintf(stdout, "[VIDEO] OpenGL could not start; drawing with the CPU\n");
        memset(&sfex_gl_vram, 0, sizeof sfex_gl_vram);
        SDL_GL_DeleteContext(s_ctx);
        s_ctx = NULL;
        return 0;
    }
    gl.UseProgram(s_quad_prog);
    gl.Uniform1i(q.tex, 0);
    gl.UseProgram(0);
    fprintf(stdout, "[VIDEO] OpenGL %s, %s, internal resolution x%d\n", (const char *)glGetString(GL_VERSION),
            (const char *)glGetString(GL_RENDERER), sfex_gl_vram.scale);
    return 1;
}

void gl_renderer_shutdown(void)
{
    psx_host_set_hud_draw_cb(NULL, NULL);
    if (!s_ctx) return;
    sfex_gl_core_shutdown();
    SDL_GL_DeleteContext(s_ctx);              /* se lleva texturas y programas */
    s_ctx = NULL;
    s_quad_prog = s_bezel = s_osd_tex = s_cpu_tex = s_hold_tex = s_marks_rb = 0;
    s_osd_w = s_osd_h = s_cpu_w = s_cpu_h = 0;
    s_hold_ok = 0;
    s_last.on = 0;
    Fx *fx[] = { &s_fxaa, &s_mark, &s_map, &s_bright, &s_blur, &s_glow };
    for (size_t i = 0; i < sizeof fx / sizeof fx[0]; i++) fx[i]->prog = 0;
    Target *t[] = { &s_copy, &s_marks, &s_mask, &s_small, &s_half[0], &s_half[1] };
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) memset(t[i], 0, sizeof *t[i]);
}
