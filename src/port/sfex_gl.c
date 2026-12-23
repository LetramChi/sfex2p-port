/* La memoria de video de la consola dibujada en la GPU (OpenGL 3.3).
 *
 * El juego entrega ordenes sueltas (sfex_gpu.c las separa y llama a gr_*); aca
 * se juntan en lotes y se dibujan sobre una textura que hace de memoria de
 * video de 1024x512, agrandada segun "Internal resolution". Al lado hay otra
 * textura con los mismos datos en su formato original de 16 bits: de ahi salen
 * las texturas y las paletas. Lo que el juego dibuja y despues usa como textura
 * se pasa de una a la otra solo cuando hace falta (pack).
 *
 * Un solo formato de vertice y un solo programa para todo: los poligonos sin
 * textura van en el mismo lote que los que la tienen.
 *
 * Los programas de la GPU siguen el modelo de muestreo de gpu_gl_renderer.c de
 * psxrecomp (la imagen es la misma, ver tools/prueba/video/). */
#include "sfex_gl.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gl_scale_limits.h"
#include "gpu.h"
#include "gpu_gl_renderer.h"
#include "gpu_render.h"
#include "gpu_sw_renderer.h"

SfexGl gl;
SfexGlVram sfex_gl_vram;
#define V sfex_gl_vram

/* ------------------------------------------------------------------------ */
/* Programas                                                                */

static const char *DRAW_VS =
    "#version 330\n"
    "layout(location=0) in vec4 a_xyuv;\n"
    "layout(location=1) in vec4 a_rgbq;\n"  /* q: 1/z, 0 = sin perspectiva */
    "layout(location=2) in float a_z;\n"    /* profundidad del 3D, 0 = 2D */
    "layout(location=3) in uvec4 a_bits;\n"
    "uniform float u_shift;\n"
    "uniform float u_bias;\n"
    "noperspective out vec2 v_uv;  smooth out vec2 v_uvp;\n"
    "noperspective out vec3 v_col; smooth out vec3 v_colp;\n"
    "noperspective out vec2 v_pos;\n"
    "flat out uvec4 v_bits;\n"
    "flat out int v_persp;\n"
    "void main(){\n"
    "  v_uv = a_xyuv.zw; v_uvp = v_uv; v_col = a_rgbq.rgb; v_colp = v_col;\n"
    "  v_pos = a_xyuv.xy; v_bits = a_bits; v_persp = a_rgbq.a > 0.0 ? 1 : 0;\n"
    "  float w = 1.0, zn = 0.0;\n"
    "  if (a_z > 0.5) {\n"
    "    float z = a_z * (1.0 - u_bias) - (u_bias > 0.0 ? 48.0 : 0.0);\n"
    "    zn = 1.0 - 512.0 / (max(z, 1.0) + 256.0);\n"
    "    if ((a_bits.x & 0x1000u) != 0u) w = a_z / 1024.0;\n"
    "  }\n"
    "  if (a_rgbq.a > 0.0) w = 1.0 / a_rgbq.a;\n"
    "  vec2 p = (a_xyuv.xy + u_shift) / vec2(512.0, 256.0) - 1.0;\n"
    "  gl_Position = vec4(p * w, zn * w, w);\n"
    "}\n";

/* Bits de a_bits.x (los arma prim_bits): 0-3 pagina x/64, 4 pagina y/256,
 * 5-6 formato (0: 4 bits, 1: 8, 2: 15, 3: sin textura), 7 sin modular,
 * 8-10 transparencia (0 no, 1-4 modo+1), 11 trama, 12 color con perspectiva,
 * 13-14 filtro, 15 promedio al alejarse, 16 bit de mascara, 17 es 3D.
 * y: paleta (x 0-9, y 10-18). z: limites u0 v0 u1 v1. w: ventana de textura. */
static const char *DRAW_FS_1 =
    "#version 330\n"
    "noperspective in vec2 v_uv;  smooth in vec2 v_uvp;\n"
    "noperspective in vec3 v_col; smooth in vec3 v_colp;\n"
    "noperspective in vec2 v_pos;\n"
    "flat in uvec4 v_bits;\n"
    "flat in int v_persp;\n"
    "out vec4 frag; out vec4 blend_factor;\n"
    "uniform usampler2D u_vram;\n"
    "uniform float u_shift;\n"
    "uniform int u_pass;\n"      /* 0 todo, 1 solo lo opaco, 2 solo lo transparente */
    "uniform int u_dual;\n"      /* mezcla con dos salidas */
    "uniform int u_mark;\n"      /* solo marca el brillo */
    "uniform int u_dither;\n"
    "uniform int u_aniso;\n"
    "int BX, BY, FMT, SEMI, CX, CY; ivec4 LIM, TW;\n"
    "int vram(int x, int y){ return int(texelFetch(u_vram, ivec2(x & 1023, y & 511), 0).r); }\n"
    "int texel(int u, int v){\n"
    "  u &= 255; v &= 255;\n"
    "  if ((TW.x | TW.y) != 0) {\n"
    "    u = (u & ~(TW.x * 8)) | ((TW.z & TW.x) * 8);\n"
    "    v = (v & ~(TW.y * 8)) | ((TW.w & TW.y) * 8);\n"
    "  } else { u = clamp(u, LIM.x, LIM.z); v = clamp(v, LIM.y, LIM.w); }\n"
    "  if (FMT == 0) return vram(CX + ((vram(BX + (u >> 2), BY + v) >> ((u & 3) * 4)) & 15), CY);\n"
    "  if (FMT == 1) return vram(CX + ((vram(BX + (u >> 1), BY + v) >> ((u & 1) * 8)) & 255), CY);\n"
    "  return vram(BX + u, BY + v);\n"
    "}\n"
    /* Con los limites aplicados antes de dar la vuelta a la pagina. */
    "int texel_in(ivec2 p){\n"
    "  if ((TW.x | TW.y) == 0) p = clamp(p, LIM.xy, LIM.zw);\n"
    "  return texel(p.x, p.y);\n"
    "}\n"
    "int texel_near(ivec2 base, ivec2 p){\n"
    "  if ((TW.x | TW.y) == 0) { ivec2 pg = base & ivec2(~255); p = clamp(p, pg + LIM.xy, pg + LIM.zw); }\n"
    "  return texel(p.x, p.y);\n"
    "}\n"
    "vec3 rgb5(int c){ return vec3(float(c & 31), float((c >> 5) & 31), float((c >> 10) & 31)) * (8.0 / 255.0); }\n"
    "int semibit(int c){ return (c >> 15) & 1; }\n"
    "vec3 dither(vec3 c){\n"
    "  if (u_dither == 0 || (v_bits.x & 0x800u) == 0u) return c;\n"
    "  const float m[16] = float[16](-4.0, 0.0,-3.0, 1.0,  2.0,-2.0, 3.0,-1.0,\n"
    "                                -3.0, 1.0,-4.0, 0.0,  3.0,-1.0, 2.0,-2.0);\n"
    "  ivec2 p = (u_dither == 2 ? ivec2(gl_FragCoord.xy) : ivec2(floor(v_pos))) & 3;\n"
    "  return clamp(floor((c * 255.0 + m[p.y * 4 + p.x]) / 8.0), 0.0, 31.0) * (8.0 / 255.0);\n"
    "}\n"
    /* Suavizado en todo: promedio de los 4 vecinos visibles. */
    "vec3 smooth_all(vec2 uv, out int semi){\n"
    "  ivec2 b = ivec2(floor(uv)); vec2 f = uv - vec2(b) - 0.5;\n"
    "  ivec2 s = ivec2(f.x < 0.0 ? -1 : 1, f.y < 0.0 ? -1 : 1); f = abs(f);\n"
    "  int c0 = texel(b.x, b.y); if (c0 == 0) discard;\n"
    "  int c1 = texel_near(b, ivec2(b.x + s.x, b.y)), c2 = texel_near(b, ivec2(b.x, b.y + s.y)),\n"
    "      c3 = texel_near(b, b + s);\n"
    "  vec4 w = vec4((1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y)\n"
    "         * vec4(1.0, c1 == 0 ? 0.0 : 1.0, c2 == 0 ? 0.0 : 1.0, c3 == 0 ? 0.0 : 1.0);\n"
    "  float t = w.x + w.y + w.z + w.w;\n"
    "  float sb = (float(semibit(c0)) * w.x + float(semibit(c1)) * w.y + float(semibit(c2)) * w.z + float(semibit(c3)) * w.w) / t;\n"
    "  semi = sb >= 0.5 ? 1 : 0;\n"
    "  return (rgb5(c0) * w.x + rgb5(c1) * w.y + rgb5(c2) * w.z + rgb5(c3) * w.w) / t;\n"
    "}\n";
static const char *DRAW_FS_2 =
    /* Suavizado del 3D: varias muestras por pixel cuando la textura se achica. */
    "vec4 bilinear(vec2 uv, int semi){\n"
    "  vec2 p = uv - 0.5, f = fract(p); ivec2 b = ivec2(floor(p)); vec4 sum = vec4(0.0);\n"
    "  for (int i = 0; i < 4; ++i) {\n"
    "    ivec2 o = ivec2(i & 1, i >> 1); int c = texel_in(b + o);\n"
    "    float w = (o.x == 0 ? 1.0 - f.x : f.x) * (o.y == 0 ? 1.0 - f.y : f.y);\n"
    "    if (c != 0 && semibit(c) == semi) sum += vec4(rgb5(c), 1.0) * w;\n"
    "  }\n"
    "  return sum;\n"
    "}\n"
    "vec3 smooth_3d(vec2 uv, vec2 dx, vec2 dy, out int semi){\n"
    "  int c = texel_in(ivec2(floor(uv))); if (c == 0) discard;\n"
    "  semi = semibit(c);\n"
    "  float lx = length(dx), ly = length(dy);\n"
    "  dx *= min(1.0, 8.0 / max(lx, 0.001)); dy *= min(1.0, 8.0 / max(ly, 0.001));\n"
    "  int nx = clamp(int(ceil(lx)), 1, 4), ny = clamp(int(ceil(ly)), 1, 4);\n"
    "  vec4 sum = vec4(0.0);\n"
    "  for (int y = 0; y < ny; ++y) for (int x = 0; x < nx; ++x)\n"
    "    sum += bilinear(uv + dx * ((float(x) + 0.5) / float(nx) - 0.5) + dy * ((float(y) + 0.5) / float(ny) - 0.5), semi);\n"
    "  return sum.a > 0.00001 ? sum.rgb / sum.a : rgb5(c);\n"
    "}\n"
    /* Promedio a lo largo del eje que mas se achica (mipmaps y anisotropico). */
    "vec3 shrink(vec2 uv, vec2 dx, vec2 dy, int semi, vec3 base){\n"
    "  float lx = length(dx), ly = length(dy), major = max(lx, ly), minor = max(min(lx, ly), 1.0);\n"
    "  if (major <= 1.0) return base;\n"
    "  vec2 axis = lx >= ly ? dx : dy;\n"
    "  int n = clamp(int(ceil(major / minor)), 1, u_aniso);\n"
    "  float box = max(minor, major / float(n));\n"
    "  int k = clamp(int(ceil(box)), 1, 8);\n"
    "  while (k > 1 && n * k * k > 64) k--;\n"
    "  vec2 bx = lx < 1e-6 ? vec2(box, 0.0) : normalize(dx) * box;\n"
    "  vec2 by = ly < 1e-6 ? vec2(0.0, box) : normalize(dy) * box;\n"
    "  vec4 sum = vec4(0.0);\n"
    "  for (int t = 0; t < n; ++t) {\n"
    "    vec2 c = uv + axis * ((float(t) + 0.5) / float(n) - 0.5);\n"
    "    for (int j = 0; j < k; ++j) for (int i = 0; i < k; ++i) {\n"
    "      int r = texel_in(ivec2(floor(c + bx * ((float(i) + 0.5) / float(k) - 0.5) + by * ((float(j) + 0.5) / float(k) - 0.5))));\n"
    "      if (r != 0 && semibit(r) == semi) sum += vec4(rgb5(r), 1.0);\n"
    "    }\n"
    "  }\n"
    "  return sum.a > 0.0 ? sum.rgb / sum.a : base;\n"
    "}\n"
    /* xBR: redondea las diagonales de los dibujos. */
    "float xd(int a, int b){\n"
    "  vec3 d = rgb5(a) - rgb5(b);\n"
    "  return 48.0 * abs(dot(d, vec3(0.299, 0.587, 0.114))) + 7.0 * abs(dot(d, vec3(-0.169, -0.331, 0.5)))\n"
    "       + 6.0 * abs(dot(d, vec3(0.5, -0.419, -0.081))) + (((a == 0) != (b == 0)) ? 64.0 : 0.0);\n"
    "}\n"
    "vec3 xbr(vec2 uv, vec2 fw, out int semi){\n"
    "  ivec2 e = ivec2(floor(uv)); vec2 f = fract(uv);\n"
    "  int E = texel_in(e); if (E == 0) discard;\n"
    "  semi = semibit(E);\n"
    "  if (max(fw.x, fw.y) >= 0.5) return rgb5(E);\n"
    "  ivec2 s = ivec2(f.x < 0.5 ? -1 : 1, f.y < 0.5 ? -1 : 1);\n"
    "  vec2 l = vec2(s.x > 0 ? f.x : 1.0 - f.x, s.y > 0 ? f.y : 1.0 - f.y);\n"
    "#define AT(i, j) texel_in(e + ivec2(i, j) * s)\n"
    "  int F = AT(1, 0), H = AT(0, 1);\n"
    "  if (E == F || E == H) return rgb5(E);\n"
    "  int I = AT(1, 1), B = AT(0, -1), C = AT(1, -1), D = AT(-1, 0), G = AT(-1, 1);\n"
    "  int F4 = AT(2, 0), I4 = AT(2, 1), H5 = AT(0, 2), I5 = AT(1, 2);\n"
    "  float we = xd(E, C) + xd(E, G) + xd(I, H5) + xd(I, F4) + 4.0 * xd(H, F);\n"
    "  float wi = xd(H, D) + xd(H, I5) + xd(F, I4) + xd(F, B) + 4.0 * xd(E, I);\n"
    "  int px = xd(E, F) <= xd(E, H) ? F : H;\n"
    "  if (!(we < wi) || px == 0) return rgb5(E);\n"
    "  return mix(rgb5(E), rgb5(px), clamp((l.x + l.y - 1.5) / max(fw.x + fw.y, 1e-3) + 0.5, 0.0, 1.0));\n"
    "}\n"
    "void main(){\n"
    "  uint a = v_bits.x; int semi = 1; vec3 rgb;\n"
    "  FMT = int((a >> 5) & 3u); SEMI = int((a >> 8) & 7u);\n"
    "  vec3 col = (a & 0x1000u) != 0u ? v_colp : v_col;\n"
    "  if (FMT == 3) rgb = col;\n"
    "  else {\n"
    "    BX = int(a & 15u) * 64; BY = int((a >> 4) & 1u) * 256;\n"
    "    CX = int(v_bits.y & 1023u); CY = int(v_bits.y >> 10);\n"
    "    LIM = ivec4((uvec4(v_bits.z) >> uvec4(0u, 8u, 16u, 24u)) & 255u);\n"
    "    TW = ivec4((uvec4(v_bits.w) >> uvec4(0u, 5u, 10u, 15u)) & 31u);\n"
    "    vec2 uv = v_persp != 0 ? v_uvp : v_uv, dx = dFdx(uv), dy = dFdy(uv);\n"
    "    int mode = int((a >> 13) & 3u);\n"
    "    if (mode == 0) {\n"
    "      int c = texel(int(floor(uv.x)), int(floor(uv.y))); if (c == 0) discard;\n"
    "      rgb = rgb5(c); semi = semibit(c);\n"
    "    } else if (mode == 1) rgb = smooth_all(uv + u_shift, semi);\n"
    "    else if (mode == 2) rgb = smooth_3d(uv + u_shift, dx, dy, semi);\n"
    "    else rgb = xbr(uv, abs(dx) + abs(dy), semi);\n"
    "    if ((a & 0x8000u) != 0u) rgb = shrink(uv, dx, dy, semi, rgb);\n"
    "    if ((a & 0x80u) == 0u) rgb = clamp(rgb * col * (255.0 / 128.0), 0.0, 1.0);\n"
    "    if (u_pass == 1 && semi == 1) discard;\n"
    "    if (u_pass == 2 && semi == 0) discard;\n"
    "  }\n"
    "  if (u_mark != 0) {\n"
    "    if ((a & 0x20000u) == 0u && SEMI != 0 && semi == 0) discard;\n"
    "    frag = vec4(0.0); blend_factor = vec4(0.0); return;\n"
    "  }\n"
    "  rgb = dither(rgb);\n"
    "  float keep = 0.0;\n"   /* cuanto queda de lo que habia */
    "  if (u_dual != 0 && SEMI != 0 && semi == 1) {\n"
    "    keep = SEMI == 1 ? 0.5 : 1.0;\n"
    "    if (SEMI == 1) rgb *= 0.5; else if (SEMI == 4) rgb *= 0.25;\n"
    "  }\n"
    "  bool mask = (a & 0x10000u) != 0u || (FMT != 3 && semi == 1);\n"
    "  frag = vec4(rgb, mask ? 1.0 : 0.0);\n"
    "  blend_factor = vec4(0.0, 0.0, 0.0, keep);\n"
    "}\n";

static const char *FULL_VS =
    "#version 330\n"
    "void main(){ vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2); gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }\n";

/* Lleva un rectangulo a la memoria de video grande: desde los datos de 16 bits
 * (subidas) o desde la copia auxiliar (copias). */
static const char *BLIT_FS =
    "#version 330\n"
    "uniform sampler2D u_src; uniform usampler2D u_raw;\n"
    "uniform int u_from_raw, u_scale, u_mask, u_pass; uniform ivec2 u_off;\n"
    "out vec4 frag;\n"
    "void main(){\n"
    "  ivec2 p = ivec2(gl_FragCoord.xy); vec4 c;\n"
    "  if (u_from_raw != 0) {\n"
    "    int r = int(texelFetch(u_raw, p / u_scale, 0).r);\n"
    "    c = vec4(vec3(float(r & 31), float((r >> 5) & 31), float((r >> 10) & 31)) * (8.0 / 255.0), float(r >> 15));\n"
    "  } else c = texelFetch(u_src, p + u_off, 0);\n"
    "  bool m = c.a >= 0.5;\n"
    "  if (u_pass == 1 && m) discard;\n"
    "  if (u_pass == 2 && !m) discard;\n"
    "  frag = vec4(c.rgb, (m || u_mask != 0) ? 1.0 : 0.0);\n"
    "}\n";

static const char *PACK_FS =
    "#version 330\n"
    "uniform sampler2D u_src; uniform int u_scale; out uint o;\n"
    "void main(){\n"
    "  vec4 c = texelFetch(u_src, ivec2(gl_FragCoord.xy) * u_scale, 0);\n"
    "  uvec3 k = uvec3(c.rgb * 255.0 + 0.5) >> 3;\n"
    "  o = k.r | (k.g << 5) | (k.b << 10) | (c.a >= 0.5 ? 0x8000u : 0u);\n"
    "}\n";

GLuint sfex_gl_program(const char *vs, const char *fs, int dual_source)
{
    const char *src[2] = { vs, fs };
    GLuint p = gl.CreateProgram(), sh[2];
    char log[1024] = "";
    GLint ok = 0;
    for (int i = 0; i < 2; i++) {
        sh[i] = gl.CreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
        gl.ShaderSource(sh[i], 1, &src[i], NULL);
        gl.CompileShader(sh[i]);
        gl.GetShaderiv(sh[i], GL_COMPILE_STATUS, &ok);
        if (!ok) {
            gl.GetShaderInfoLog(sh[i], sizeof log, NULL, log);
            fprintf(stdout, "[VIDEO] shader: %s\n", log);
            return 0;
        }
        gl.AttachShader(p, sh[i]);
    }
    if (dual_source) {
        gl.BindFragDataLocationIndexed(p, 0, 0, "frag");
        gl.BindFragDataLocationIndexed(p, 0, 1, "blend_factor");
    }
    gl.LinkProgram(p);
    gl.DeleteShader(sh[0]);
    gl.DeleteShader(sh[1]);
    gl.GetProgramiv(p, GL_LINK_STATUS, &ok);
    if (ok) return p;
    gl.GetProgramInfoLog(p, sizeof log, NULL, log);
    fprintf(stdout, "[VIDEO] program: %s\n", log);
    return 0;
}

GLuint sfex_gl_texture(GLenum internal, int w, int h, GLenum format, GLenum type, GLint filter)
{
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (w > 0) glTexImage2D(GL_TEXTURE_2D, 0, (GLint)internal, w, h, 0, format, type, NULL);
    return t;
}

int sfex_gl_target(GLuint *fbo, GLuint tex, GLuint depth_stencil)
{
    if (!*fbo) gl.GenFramebuffers(1, fbo);
    gl.BindFramebuffer(GL_FRAMEBUFFER, *fbo);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    if (depth_stencil)
        gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depth_stencil);
    GLenum st = gl.CheckFramebufferStatus(GL_FRAMEBUFFER);
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    return st == GL_FRAMEBUFFER_COMPLETE;
}

/* ------------------------------------------------------------------------ */
/* Estado                                                                   */

typedef struct Vertex {
    float x, y, u, v;
    float r, g, b, q;
    float z;
    uint32_t bits[4];
} Vertex;

typedef struct Rect { int x0, y0, x1, y1, set; } Rect;   /* x1, y1 incluidos */

enum { TEX_NONE = 3 };                       /* formato "sin textura" */
enum { MARK_NONE, MARK_GLOW, MARK_CLEAR };   /* que hace un lote con la marca de brillo */

/* Lo que tiene que coincidir para que dos dibujos vayan en el mismo lote. */
typedef struct Kind {
    int8_t blend;    /* BL_* */
    int8_t semi;     /* modo de transparencia, -1 = no */
    int8_t mask;     /* con prueba de mascara: el valor que deja */
    int8_t depth;    /* usa el buffer de profundidad */
    int8_t mark;     /* MARK_* */
    int8_t lines;
} Kind;
enum {
    BL_DUAL,         /* una pasada con dos salidas: opaco, mitad, suma, cuarto */
    BL_FLAT,         /* sin textura, con la mezcla fija del modo */
    BL_TEX2,         /* con textura, resta: primero lo opaco y despues lo transparente */
    BL_MASK_OPAQUE,  /* con prueba de mascara, opaco */
};

#define BATCH_MAX 8190
static Vertex s_batch[BATCH_MAX];
static int    s_n;
static Kind   s_kind;

static uint16_t *s_mem;                      /* la memoria de video del juego (CPU) */
static int s_want_scale = 1, s_max_dim;
static uint64_t s_budget;
static int s_dual_cpu;                       /* la CPU tambien dibuja (partida en red) */

static GLuint s_raw_tex, s_raw_fbo;          /* 16 bits, 1024x512 */
static GLuint s_aux_tex, s_aux_fbo;          /* copia auxiliar, crece si hace falta */
static int    s_aux_w, s_aux_h;
static GLuint s_draw_prog, s_blit_prog, s_pack_prog, s_vao, s_vbo;
static struct { GLint shift, bias, pass, dual, mark, dither, aniso, vram; } u;
static struct { GLint src, raw, from_raw, scale, mask, pass, off; } ub;
static struct { GLint src, scale; } up;

static int s_area[4] = { 0, 0, VRAM_W - 1, VRAM_H - 1 };
static int s_semi_on, s_semi_mode;
static int s_mask_set, s_mask_check;
static uint32_t s_window;
static int s_mod[3] = { 128, 128, 128 }, s_mod_raw;
static int s_dither_bit, s_shaded, s_is_rect;

static int s_filter, s_lod, s_aniso = 1, s_dither = 1, s_glow;
static int s_pgxp_depth, s_pgxp_color, s_pgxp_seam;
static float s_depth_jump = 4096.0f;

static int   s_xy_ok, s_q_ok, s_z_ok;        /* datos precisos del proximo triangulo */
static float s_px[3], s_py[3], s_q[3], s_z[3];
static int   s_depth_stale = 1, s_depth_used;
static float s_depth_last;

static Rect s_up[16];                        /* subidas pendientes */
static int  s_nup;
static Rect s_pack;                          /* dibujado y todavia no pasado a 16 bits */
static Rect s_read;                          /* dibujado y todavia no leido por la CPU */
static Rect s_stale_mask;                    /* zona cuya plantilla de mascara no esta al dia */
static uint64_t s_tiles[VRAM_H / 16];

static void draw_batch(void);
static void upload(void);

/* ------------------------------------------------------------------------ */
/* Rectangulos                                                              */

static int clip(int *x0, int *y0, int *x1, int *y1)
{
    if (*x0 < 0) *x0 = 0;
    if (*y0 < 0) *y0 = 0;
    if (*x1 >= VRAM_W) *x1 = VRAM_W - 1;
    if (*y1 >= VRAM_H) *y1 = VRAM_H - 1;
    return *x0 <= *x1 && *y0 <= *y1;
}

static void rect_add(Rect *r, int x0, int y0, int x1, int y1)
{
    if (!clip(&x0, &y0, &x1, &y1)) return;
    if (!r->set) { *r = (Rect){ x0, y0, x1, y1, 1 }; return; }
    if (x0 < r->x0) r->x0 = x0;
    if (y0 < r->y0) r->y0 = y0;
    if (x1 > r->x1) r->x1 = x1;
    if (y1 > r->y1) r->y1 = y1;
}

static int rect_hits(const Rect *r, int x0, int y0, int x1, int y1)
{
    return r->set && x1 >= r->x0 && x0 <= r->x1 && y1 >= r->y0 && y0 <= r->y1;
}

static uint64_t tile_mask(int x0, int x1)
{
    return (~0ull << (x0 / 16)) & (~0ull >> (63 - x1 / 16));
}

static void tiles_mark(int x0, int y0, int x1, int y1)
{
    if (!clip(&x0, &y0, &x1, &y1)) return;
    uint64_t m = tile_mask(x0, x1);
    for (int y = y0 / 16; y <= y1 / 16; y++) s_tiles[y] |= m;
}

int sfex_gl_dirty(int x, int y, int w, int h)
{
    int x1 = x + w - 1, y1 = y + h - 1;
    if (!clip(&x, &y, &x1, &y1)) return 0;
    uint64_t m = tile_mask(x, x1);
    for (int i = y / 16; i <= y1 / 16; i++)
        if (s_tiles[i] & m) return 1;
    return 0;
}

void sfex_gl_clean(int x, int y, int w, int h)
{
    int x1 = x + w - 1, y1 = y + h - 1;
    if (!clip(&x, &y, &x1, &y1)) return;
    uint64_t m = tile_mask(x, x1);
    for (int i = y / 16; i <= y1 / 16; i++) s_tiles[i] &= ~m;
}

void sfex_gl_dirty_all(void) { memset(s_tiles, 0xFF, sizeof s_tiles); }

/* La GPU escribio aca: habra que pasarlo a 16 bits, leerlo y mostrarlo. */
static void touched(int x0, int y0, int x1, int y1)
{
    rect_add(&s_pack, x0, y0, x1, y1);
    if (!s_dual_cpu) rect_add(&s_read, x0, y0, x1, y1);
    if (!s_mask_check) rect_add(&s_stale_mask, x0, y0, x1, y1);
    tiles_mark(x0, y0, x1, y1);
}

/* ------------------------------------------------------------------------ */
/* Estado de OpenGL                                                         */

static void scissor(int x, int y, int w, int h)
{
    glScissor(x * V.scale, y * V.scale, (w > 0 ? w : 0) * V.scale, (h > 0 ? h : 0) * V.scale);
}

static void begin_vram(void)
{
    gl.BindFramebuffer(GL_FRAMEBUFFER, V.fbo);
    glViewport(0, 0, VRAM_W * V.scale, VRAM_H * V.scale);
    glEnable(GL_SCISSOR_TEST);
}

static void end_vram(void)
{
    glDisable(GL_BLEND);
    gl.BlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_SCISSOR_TEST);
    gl.BindVertexArray(0);
    gl.UseProgram(0);
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
}

static void color_write(int on)
{
    GLboolean b = on ? GL_TRUE : GL_FALSE;
    glColorMask(b, b, b, b);
}

/* Bit 0 de la plantilla = bit de mascara de la consola. Solo se mantiene
 * mientras el juego pide la prueba; si no, manda el alfa. */
static void mask_test(int write)
{
    glEnable(GL_STENCIL_TEST);
    glStencilMask(1);
    glStencilFunc(GL_EQUAL, 0, 1);
    glStencilOp(GL_KEEP, GL_KEEP, write ? GL_INVERT : GL_KEEP);
}

static void mask_write(int value)
{
    glEnable(GL_STENCIL_TEST);
    glStencilMask(1);
    glStencilFunc(GL_ALWAYS, value, 1);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
}

/* Las cuatro transparencias de la consola, con sus valores de 8 bits. */
static void blend_mode(int semi)
{
    const float half = 128.0f / 255.0f, quarter = 64.0f / 255.0f;
    if (semi < 0) { glDisable(GL_BLEND); return; }
    glEnable(GL_BLEND);
    gl.BlendEquationSeparate(semi == 2 ? GL_FUNC_REVERSE_SUBTRACT : GL_FUNC_ADD, GL_FUNC_ADD);
    if (semi == 0) {
        gl.BlendColor(half, half, half, half);
        gl.BlendFuncSeparate(GL_CONSTANT_ALPHA, GL_CONSTANT_ALPHA, GL_ONE, GL_ZERO);
    } else if (semi == 3) {
        gl.BlendColor(quarter, quarter, quarter, quarter);
        gl.BlendFuncSeparate(GL_CONSTANT_ALPHA, GL_ONE, GL_ONE, GL_ZERO);
    } else {
        gl.BlendFuncSeparate(GL_ONE, GL_ONE, GL_ONE, GL_ZERO);
    }
}

/* ------------------------------------------------------------------------ */
/* Lotes                                                                    */

static void pass(GLenum mode, int n, int which)
{
    gl.Uniform1i(u.pass, which);
    glDrawArrays(mode, 0, n);
}

static void draw_batch(void)
{
    const int n = s_n;
    const Kind k = s_kind;
    const GLenum mode = k.lines ? GL_LINES : GL_TRIANGLES;
    if (!n) return;
    s_n = 0;

    begin_vram();
    scissor(s_area[0], s_area[1], s_area[2] - s_area[0] + 1, s_area[3] - s_area[1] + 1);
    gl.UseProgram(s_draw_prog);
    gl.ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_raw_tex);
    gl.BindVertexArray(s_vao);
    gl.BindBuffer(GL_ARRAY_BUFFER, s_vbo);
    gl.BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(n * sizeof(Vertex)), s_batch, GL_STREAM_DRAW);
    gl.Uniform1i(u.dual, k.blend == BL_DUAL);
    if (k.depth) {
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_LEQUAL);
        gl.Uniform1f(u.bias, 0.02f);
    }

    switch (k.blend) {
    case BL_DUAL:
        glEnable(GL_BLEND);
        gl.BlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
        gl.BlendFuncSeparate(GL_ONE, GL_SRC1_ALPHA, GL_ONE, GL_ZERO);
        glDisable(GL_STENCIL_TEST);
        pass(mode, n, 0);
        break;
    case BL_FLAT:
        blend_mode(k.semi);
        if (s_mask_check) mask_test(k.mask); else glDisable(GL_STENCIL_TEST);
        pass(mode, n, 0);
        break;
    case BL_TEX2:
        glDisable(GL_BLEND);
        if (s_mask_check) mask_test(k.mask); else glDisable(GL_STENCIL_TEST);
        pass(mode, n, 1);
        blend_mode(k.semi);
        if (s_mask_check) mask_test(1);
        pass(mode, n, 2);
        break;
    case BL_MASK_OPAQUE:
        glDisable(GL_BLEND);
        mask_test(k.mask);
        pass(mode, n, 0);
        color_write(0);              /* los puntos con el bit puesto quedan protegidos */
        mask_test(1);
        pass(mode, n, 2);
        color_write(1);
        break;
    }

    if (k.mark != MARK_NONE) {       /* bit 1 de la plantilla, para el bloom */
        color_write(0);
        glDisable(GL_BLEND);
        glEnable(GL_STENCIL_TEST);
        glStencilMask(2);
        glStencilFunc(GL_ALWAYS, k.mark == MARK_GLOW ? 2 : 0, 0xFF);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        gl.Uniform1i(u.mark, 1);
        pass(mode, n, 0);
        gl.Uniform1i(u.mark, 0);
        color_write(1);
    }
    if (k.depth) {                   /* y recien ahora su profundidad */
        gl.Uniform1f(u.bias, 0.0f);
        glDisable(GL_STENCIL_TEST);
        glDisable(GL_BLEND);
        color_write(0);
        glDepthMask(GL_TRUE);
        pass(mode, n, 0);
        color_write(1);
        glDisable(GL_DEPTH_TEST);
    }
    end_vram();
}

void sfex_gl_flush(void)
{
    if (!V.ready) return;
    draw_batch();
    upload();
}

void sfex_gl_frame_shown(void) { if (s_depth_used) s_depth_stale = 1; }
void sfex_gl_want_glow(int on) { s_glow = on; }

/* Sitio para n vertices de esta clase; los anteriores se dibujan si no van juntos. */
static Vertex *room(Kind k, int n)
{
    if (s_n && (memcmp(&k, &s_kind, sizeof k) != 0 || s_n + n > BATCH_MAX)) draw_batch();
    s_kind = k;
    Vertex *v = &s_batch[s_n];
    s_n += n;
    return v;
}

static Kind kind_of(int textured, int semi, int is_3d, int depth)
{
    Kind k = { .semi = (int8_t)semi, .depth = (int8_t)depth };
    if (s_mask_check) {
        k.blend = !textured ? BL_FLAT : semi < 0 ? BL_MASK_OPAQUE : BL_TEX2;
        k.mask = (int8_t)s_mask_set;
    } else if (textured ? semi != 2 : (semi < 0 || semi == 1)) {
        k.blend = BL_DUAL;
        k.semi = 0;                  /* va en cada vertice */
    } else {
        k.blend = textured ? BL_TEX2 : BL_FLAT;
    }
    if (s_glow)
        k.mark = is_3d || semi == 1 || semi == 3 ? MARK_GLOW : semi < 0 ? MARK_CLEAR : MARK_NONE;
    return k;
}

static uint32_t prim_bits(int fmt, int semi, int dither, int is_3d)
{
    return (uint32_t)fmt << 5 | (uint32_t)(semi + 1) << 8 | (uint32_t)(dither != 0) << 11 |
           (uint32_t)(is_3d && s_pgxp_color) << 12 | (uint32_t)s_mask_set << 16 |
           (uint32_t)is_3d << 17;
}

/* ------------------------------------------------------------------------ */
/* Subidas, paso a 16 bits y lectura                                        */

static void full_triangle(void)
{
    gl.BindVertexArray(V.vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

/* Un rectangulo de la memoria grande con el programa de copia ya puesto. */
static void blit(int x, int y, int w, int h, int obey_mask)
{
    scissor(x, y, w, h);
    if (!s_mask_check) {
        glDisable(GL_STENCIL_TEST);
        gl.Uniform1i(ub.pass, 0);
        full_triangle();
        return;
    }
    for (int bit = 0; bit < 2; bit++) {
        if (obey_mask) mask_test(bit || s_mask_set); else mask_write(bit);
        gl.Uniform1i(ub.pass, bit + 1);
        full_triangle();
    }
}

static void upload(void)
{
    const int n = s_nup;
    if (!n) return;
    draw_batch();                    /* lo anterior se dibuja con los datos viejos */
    s_nup = 0;
    gl.ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_raw_tex);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, VRAM_W);
    for (int i = 0; i < n; i++) {
        const Rect *r = &s_up[i];
        glTexSubImage2D(GL_TEXTURE_2D, 0, r->x0, r->y0, r->x1 - r->x0 + 1, r->y1 - r->y0 + 1,
                        GL_RED_INTEGER, GL_UNSIGNED_SHORT, s_mem + (size_t)r->y0 * VRAM_W + r->x0);
    }
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    gl.ActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, s_raw_tex);
    gl.ActiveTexture(GL_TEXTURE0);
    begin_vram();
    gl.UseProgram(s_blit_prog);
    gl.Uniform1i(ub.from_raw, 1);
    gl.Uniform1i(ub.scale, V.scale);
    gl.Uniform1i(ub.mask, 0);
    for (int i = 0; i < n; i++) {
        const Rect *r = &s_up[i];
        blit(r->x0, r->y0, r->x1 - r->x0 + 1, r->y1 - r->y0 + 1, 0);
        if (!s_mask_check) rect_add(&s_stale_mask, r->x0, r->y0, r->x1, r->y1);
        tiles_mark(r->x0, r->y0, r->x1, r->y1);
    }
    end_vram();
}

static void upload_add_one(int x0, int y0, int x1, int y1)
{
    if (!clip(&x0, &y0, &x1, &y1)) return;
    for (int i = 0; i < s_nup; i++) {
        Rect *r = &s_up[i];
        int in_x = x0 >= r->x0 && x1 <= r->x1, in_y = y0 >= r->y0 && y1 <= r->y1;
        int same_x = x0 == r->x0 && x1 == r->x1, same_y = y0 == r->y0 && y1 == r->y1;
        if (in_x && in_y) return;
        if ((x0 <= r->x0 && x1 >= r->x1 && y0 <= r->y0 && y1 >= r->y1) ||
            (same_y && x0 <= r->x1 + 1 && x1 >= r->x0 - 1) ||
            (same_x && y0 <= r->y1 + 1 && y1 >= r->y0 - 1)) {
            rect_add(r, x0, y0, x1, y1);
            return;
        }
    }
    if (s_nup == (int)(sizeof s_up / sizeof s_up[0])) {
        if (V.ready) upload();
        else {                       /* sin ventana todavia: uno solo que cubra todo */
            for (int i = 1; i < s_nup; i++) rect_add(&s_up[0], s_up[i].x0, s_up[i].y0, s_up[i].x1, s_up[i].y1);
            rect_add(&s_up[0], x0, y0, x1, y1);
            s_nup = 1;
            return;
        }
    }
    s_up[s_nup++] = (Rect){ x0, y0, x1, y1, 1 };
}

/* La memoria de video da la vuelta en los bordes: hasta cuatro pedazos. */
typedef void (*PieceFn)(int x, int y, int w, int h);
static void wrapped(int x, int y, int w, int h, PieceFn fn)
{
    if (w <= 0 || h <= 0) return;
    x &= VRAM_W - 1;
    y &= VRAM_H - 1;
    if (w > VRAM_W) w = VRAM_W;
    if (h > VRAM_H) h = VRAM_H;
    int w1 = x + w > VRAM_W ? VRAM_W - x : w, h1 = y + h > VRAM_H ? VRAM_H - y : h;
    fn(x, y, w1, h1);
    if (w > w1) fn(0, y, w - w1, h1);
    if (h > h1) fn(x, 0, w1, h - h1);
    if (w > w1 && h > h1) fn(0, 0, w - w1, h - h1);
}
static void upload_piece(int x, int y, int w, int h) { upload_add_one(x, y, x + w - 1, y + h - 1); }

/* Lo dibujado por la GPU, a la textura de 16 bits de la que salen las texturas. */
static void pack(void)
{
    if (!s_pack.set) return;
    gl.BindFramebuffer(GL_FRAMEBUFFER, s_raw_fbo);
    glViewport(0, 0, VRAM_W, VRAM_H);
    glEnable(GL_SCISSOR_TEST);
    glScissor(s_pack.x0, s_pack.y0, s_pack.x1 - s_pack.x0 + 1, s_pack.y1 - s_pack.y0 + 1);
    gl.UseProgram(s_pack_prog);
    gl.ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, V.tex);
    gl.Uniform1i(up.scale, V.scale);
    full_triangle();
    end_vram();
    s_pack.set = 0;
}

static void pack_if_used(int page_x, int page_y, int fmt, int clut_x, int clut_y)
{
    if (!s_pack.set) return;
    if (rect_hits(&s_pack, page_x, page_y, page_x + (64 << fmt) - 1, page_y + 255) ||
        (fmt < 2 && rect_hits(&s_pack, clut_x, clut_y, clut_x + (fmt ? 256 : 16) - 1, clut_y))) {
        draw_batch();
        pack();
    }
}

/* Lo dibujado por la GPU, a la memoria del juego. */
static void read_back(void)
{
    if (!V.ready || !s_read.set) return;
    if (!s_dual_cpu) {
        sfex_gl_flush();
        pack();
        gl.BindFramebuffer(GL_READ_FRAMEBUFFER, s_raw_fbo);
        glPixelStorei(GL_PACK_ROW_LENGTH, VRAM_W);
        glReadPixels(s_read.x0, s_read.y0, s_read.x1 - s_read.x0 + 1, s_read.y1 - s_read.y0 + 1,
                     GL_RED_INTEGER, GL_UNSIGNED_SHORT, s_mem + (size_t)s_read.y0 * VRAM_W + s_read.x0);
        glPixelStorei(GL_PACK_ROW_LENGTH, 0);
        gl.BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    }
    s_read.set = 0;
}

/* ------------------------------------------------------------------------ */
/* Dibujos                                                                  */

static void note_draw(const int *x, const int *y, int n)
{
    int x0 = x[0], x1 = x[0], y0 = y[0], y1 = y[0];
    for (int i = 1; i < n; i++) {
        if (x[i] < x0) x0 = x[i];
        if (x[i] > x1) x1 = x[i];
        if (y[i] < y0) y0 = y[i];
        if (y[i] > y1) y1 = y[i];
    }
    if (s_xy_ok) { x1++; y1++; }
    if (x0 < s_area[0]) x0 = s_area[0];
    if (y0 < s_area[1]) y0 = s_area[1];
    if (x1 > s_area[2]) x1 = s_area[2];
    if (y1 > s_area[3]) y1 = s_area[3];
    if (x0 <= x1 && y0 <= y1) touched(x0, y0, x1, y1);
}

/* Que texels toca un dibujo. La consola no llega al ultimo de cada eje cuando
 * la textura avanza junto con la pantalla; la GPU muestrea en el centro del
 * pixel, y sin limites tomaria el vecino. dir: hacia donde avanza (0 = no se
 * sabe, por ejemplo girada). lim = u0 v0 u1 v1, incluidos. */
static void uv_axis(int lo, int hi, long dir, int *lim_lo, int *lim_hi)
{
    if (hi > lo) { if (dir > 0) hi--; else if (dir < 0) lo++; }
    const int same_page = (lo >> 8) == (hi >> 8);
    *lim_lo = same_page ? lo & 255 : 0;
    *lim_hi = same_page ? hi & 255 : 255;
}

static void uv_tri(const int *x, const int *y, int *t, int persp, int *lim_lo, int *lim_hi)
{
    int lo = t[0], hi = t[0];
    long dir = 0;
    for (int i = 1; i < 3; i++) {
        if (t[i] < lo) lo = t[i];
        if (t[i] > hi) hi = t[i];
    }
    if (!persp) {
        const long area = (long)(x[1] - x[0]) * (y[2] - y[0]) - (long)(x[2] - x[0]) * (y[1] - y[0]);
        const long dx = -(long)(y[1] - y[0]) * t[2] - (long)(y[2] - y[1]) * t[0] - (long)(y[0] - y[2]) * t[1];
        const long dy = (long)(x[1] - x[0]) * t[2] + (long)(x[2] - x[1]) * t[0] + (long)(x[0] - x[2]) * t[1];
        if (area) dir = dx == 0 ? dy : dy == 0 ? dx : 0;
        if (area < 0) dir = -dir;
    }
    uv_axis(lo, hi, dir, lim_lo, lim_hi);
    if (dir < 0) { t[0]++; t[1]++; t[2]++; }     /* espejado: el centro cae un texel antes */
}

/* El 3D cercano usa profundidad real (opcion "Depth buffer" de PGXP). Se borra
 * cuando empieza otra escena: cuadro nuevo, otra zona, relleno, o un salto
 * grande hacia atras en el orden de dibujo. */
static int use_depth(int semi, int is_3d)
{
    if (!s_pgxp_depth || semi >= 0 || !is_3d) return 0;
    if (fminf(s_z[0], fminf(s_z[1], s_z[2])) < 1024.0f) return 0;
    float mean = (s_z[0] + s_z[1] + s_z[2]) * (1.0f / 3.0f);
    if (s_depth_used && s_depth_jump > 0.0f && mean - s_depth_last >= s_depth_jump) s_depth_stale = 1;
    s_depth_last = mean;
    if (s_depth_stale) {
        draw_batch();
        begin_vram();
        scissor(s_area[0], s_area[1], s_area[2] - s_area[0] + 1, s_area[3] - s_area[1] + 1);
        glDepthMask(GL_TRUE);
        glClearDepth(1.0);
        glClear(GL_DEPTH_BUFFER_BIT);
        end_vram();
        s_depth_stale = 0;
    }
    s_depth_used = 1;
    return 1;
}

/* "Seam fix" de PGXP: agranda el triangulo una fraccion de pixel hacia afuera
 * para tapar las rendijas entre vecinos, siguiendo sus propios valores. */
static void widen(Vertex *v, int textured)
{
    if (!s_pgxp_seam || V.scale < 2) return;
    const float e = s_pgxp_seam == 1 ? 1.0f / (float)V.scale : 0.5f;
    const float area = (v[1].x - v[0].x) * (v[2].y - v[0].y) - (v[1].y - v[0].y) * (v[2].x - v[0].x);
    if (fabsf(area) < 1e-4f) return;
    float nx[3], ny[3], ox[3], oy[3], w[3][3];
    for (int i = 0; i < 3; i++) {
        const Vertex *a = &v[i], *b = &v[(i + 1) % 3];
        float dx = b->x - a->x, dy = b->y - a->y, len = sqrtf(dx * dx + dy * dy);
        if (len < 1e-5f) return;
        if (area < 0.0f) len = -len;
        nx[i] = dy / len;
        ny[i] = -dx / len;
    }
    for (int i = 0; i < 3; i++) {
        const int p = (i + 2) % 3;
        float mx = nx[p] + nx[i], my = ny[p] + ny[i], d = 1.0f + nx[p] * nx[i] + ny[p] * ny[i];
        if (d < 0.25f) {             /* esquina muy aguda: con tope */
            float len = sqrtf(mx * mx + my * my);
            if (len > 1e-6f) { mx *= 2.0f / len; my *= 2.0f / len; }
        } else { mx /= d; my /= d; }
        ox[i] = v[i].x + e * mx;
        oy[i] = v[i].y + e * my;
    }
    for (int k = 0; k < 3; k++)
        for (int i = 0; i < 3; i++) {
            const Vertex *a = &v[(i + 1) % 3], *b = &v[(i + 2) % 3];
            w[k][i] = ((b->x - a->x) * (oy[k] - a->y) - (b->y - a->y) * (ox[k] - a->x)) / area;
        }
    const Vertex o[3] = { v[0], v[1], v[2] };
    const int persp = o[0].q > 0.0f;
    const float zmax = fmaxf(o[0].z, fmaxf(o[1].z, o[2].z)) > 65535.0f ? 2147483648.0f : 65535.0f;
    for (int k = 0; k < 3; k++) {
        /* pesos: en pantalla, y con perspectiva para uv y para el color */
        float uvw[3], cw[3], us = 0.0f, cs = 0.0f, iz = 0.0f;
        for (int i = 0; i < 3; i++) {
            uvw[i] = persp ? w[k][i] * o[i].q : w[k][i];
            cw[i] = !s_pgxp_color ? w[k][i] : persp && textured ? w[k][i] * o[i].q : w[k][i] / o[i].z;
            us += uvw[i];
            cs += cw[i];
            iz += w[k][i] / o[i].z;
        }
        int uv_ok = persp && us > 1e-12f, c_ok = s_pgxp_color && cs > 1e-12f;
        float acc[5] = { 0 };
        for (int i = 0; i < 3; i++) {
            float a = uv_ok ? uvw[i] / us : w[k][i], c = c_ok ? cw[i] / cs : w[k][i];
            acc[0] += a * o[i].u;
            acc[1] += a * o[i].v;
            acc[2] += c * o[i].r;
            acc[3] += c * o[i].g;
            acc[4] += c * o[i].b;
        }
        v[k].x = ox[k];
        v[k].y = oy[k];
        v[k].u = acc[0];
        v[k].v = acc[1];
        v[k].r = acc[2];
        v[k].g = acc[3];
        v[k].b = acc[4];
        if (persp && us > 1e-9f) v[k].q = us;
        float z = iz > 1e-9f ? 1.0f / iz : o[k].z;
        v[k].z = fminf(fmaxf(z, 1.0f), zmax);
    }
}

static void set_color(Vertex *v, uint16_t c)
{
    v->r = (float)((c & 31) << 3) / 255.0f;
    v->g = (float)(((c >> 5) & 31) << 3) / 255.0f;
    v->b = (float)(((c >> 10) & 31) << 3) / 255.0f;
}

static int semi_now(void) { return s_semi_on ? s_semi_mode : -1; }

static void flat_triangle(const int *x, const int *y, const uint16_t *c)
{
    const int semi = semi_now(), is_3d = s_xy_ok && s_z_ok;
    upload();
    note_draw(x, y, 3);
    const int depth = use_depth(semi, is_3d);
    const uint32_t bits = prim_bits(TEX_NONE, semi, s_dither_bit && s_shaded, is_3d);
    Vertex *v = room(kind_of(0, semi, is_3d, depth), 3);
    for (int i = 0; i < 3; i++) {
        v[i] = (Vertex){ .x = s_xy_ok ? s_px[i] : (float)x[i], .y = s_xy_ok ? s_py[i] : (float)y[i],
                         .z = is_3d ? s_z[i] : 0.0f, .bits = { bits } };
        set_color(&v[i], c[i]);
    }
    if (depth) widen(v, 0);
}

/* Una linea es un rectangulo fino de un pixel de la consola; a la resolucion
 * original se usa la linea de OpenGL. */
static void line(int x0, int y0, uint16_t c0, int x1, int y1, uint16_t c1)
{
    const int semi = semi_now(), x[2] = { x0, x1 }, y[2] = { y0, y1 };
    upload();
    note_draw(x, y, 2);
    const uint32_t bits = prim_bits(TEX_NONE, semi, s_dither_bit && s_shaded, 0);
    Kind k = kind_of(0, semi, 0, 0);
    if (V.scale == 1) {
        k.lines = 1;
        Vertex *v = room(k, 2);
        v[0] = (Vertex){ .x = (float)x0, .y = (float)y0, .bits = { bits } };
        v[1] = (Vertex){ .x = (float)x1, .y = (float)y1, .bits = { bits } };
        set_color(&v[0], c0);
        set_color(&v[1], c1);
        return;
    }
    float ax = (float)x0 + 0.5f, ay = (float)y0 + 0.5f, bx = (float)x1 + 0.5f, by = (float)y1 + 0.5f;
    float dx = bx - ax, dy = by - ay, ex, ey, nx = 0.0f, ny = 0.0f;
    if (fabsf(dx) >= fabsf(dy)) {
        ex = dx < 0.0f ? -0.5f : 0.5f;
        ey = dx != 0.0f ? ex * dy / dx : 0.0f;
        ny = 0.5f;
    } else {
        ey = dy < 0.0f ? -0.5f : 0.5f;
        ex = ey * dx / dy;
        nx = 0.5f;
    }
    ax -= ex; ay -= ey; bx += ex; by += ey;
    const float px[6] = { ax - nx, bx - nx, ax + nx, bx - nx, ax + nx, bx + nx };
    const float py[6] = { ay - ny, by - ny, ay + ny, by - ny, ay + ny, by + ny };
    Vertex *v = room(k, 6);
    for (int i = 0; i < 6; i++) {
        v[i] = (Vertex){ .x = px[i], .y = py[i], .bits = { bits } };
        set_color(&v[i], i == 1 || i == 3 || i == 5 ? c1 : c0);
    }
}

static void tex_triangle(const int *x, const int *y, const int *tu, const int *tv, const float *rgb,
                         uint16_t page, uint16_t clut_x, uint16_t clut_y, int raw, const int *limits)
{
    const int semi = semi_now(), is_3d = s_xy_ok && s_z_ok;
    const int dither = s_dither_bit && !raw && !s_is_rect;
    /* "Texture filtering" en modo 3D y los promedios no tocan los dibujos 2D. */
    const int in_world = !limits && (s_xy_ok || s_q_ok);
    const int filter = s_filter == 2 && !in_world ? 0 : s_filter;
    int uu[3] = { tu[0], tu[1], tu[2] }, vv[3] = { tv[0], tv[1], tv[2] }, lim[4];
    if (limits) memcpy(lim, limits, sizeof lim);
    else {
        uv_tri(x, y, uu, s_q_ok, &lim[0], &lim[2]);
        uv_tri(x, y, vv, s_q_ok, &lim[1], &lim[3]);
    }
    int fmt = (page >> 7) & 3;
    if (fmt > 2) fmt = 2;
    upload();
    pack_if_used((page & 15) * 64, ((page >> 4) & 1) * 256, fmt, clut_x, clut_y);
    note_draw(x, y, 3);
    const int depth = use_depth(semi, is_3d);
    const uint32_t bits[4] = {
        prim_bits(fmt, semi, dither, is_3d) | (page & 31u) | (uint32_t)(raw != 0) << 7 |
            (uint32_t)filter << 13 | (uint32_t)(s_lod && in_world) << 15,
        (uint32_t)clut_x | (uint32_t)clut_y << 10,
        (uint32_t)lim[0] | (uint32_t)lim[1] << 8 | (uint32_t)lim[2] << 16 | (uint32_t)lim[3] << 24,
        s_window,
    };
    const Kind k = kind_of(1, semi, is_3d, depth);
    /* Dos pasadas por lote: si dos dibujos se tapan quedaria mal, van de a uno. */
    if (k.blend == BL_TEX2) draw_batch();
    Vertex *v = room(k, 3);
    for (int i = 0; i < 3; i++) {
        v[i] = (Vertex){ s_xy_ok ? s_px[i] : (float)x[i], s_xy_ok ? s_py[i] : (float)y[i],
                         (float)uu[i], (float)vv[i], rgb[i * 3], rgb[i * 3 + 1], rgb[i * 3 + 2],
                         s_q_ok ? s_q[i] : 0.0f, is_3d ? s_z[i] : 0.0f,
                         { bits[0], bits[1], bits[2], bits[3] } };
    }
    if (depth) widen(v, 1);
    if (k.blend == BL_TEX2) draw_batch();
}

static void tex_rect(int x, int y, int w, int h, int u0, int v0, int u1, int v1,
                     uint16_t clut_x, uint16_t clut_y, uint16_t page)
{
    if (w <= 0 || h <= 0) return;
    float rgb[9];
    int lim[4];
    for (int i = 0; i < 9; i++) rgb[i] = (float)s_mod[i % 3] / 255.0f;
    uv_axis(u0 < u1 ? u0 : u1, u0 < u1 ? u1 : u0, u1 - u0, &lim[0], &lim[2]);
    uv_axis(v0 < v1 ? v0 : v1, v0 < v1 ? v1 : v0, v1 - v0, &lim[1], &lim[3]);
    if (u1 < u0) { u0++; u1++; }
    if (v1 < v0) { v0++; v1++; }
    const int xa[3] = { x, x + w, x }, ya[3] = { y, y, y + h }, ua[3] = { u0, u1, u0 }, va[3] = { v0, v0, v1 };
    const int xb[3] = { x + w, x, x + w }, yb[3] = { y, y + h, y + h }, ub_[3] = { u1, u0, u1 }, vb[3] = { v0, v1, v1 };
    s_is_rect = 1;
    tex_triangle(xa, ya, ua, va, rgb, page, clut_x, clut_y, s_mod_raw, lim);
    tex_triangle(xb, yb, ub_, vb, rgb, page, clut_x, clut_y, s_mod_raw, lim);
    s_is_rect = 0;
}

static void fill_piece(int x, int y, int w, int h)
{
    scissor(x, y, w, h);
    glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    touched(x, y, x + w - 1, y + h - 1);
}

static void copy_vram(int sx, int sy, int dx, int dy, int w, int h)
{
    if (sx < 0) sx = 0;
    if (sy < 0) sy = 0;
    if (dx < 0) dx = 0;
    if (dy < 0) dy = 0;
    if (w > VRAM_W - sx) w = VRAM_W - sx;
    if (w > VRAM_W - dx) w = VRAM_W - dx;
    if (h > VRAM_H - sy) h = VRAM_H - sy;
    if (h > VRAM_H - dy) h = VRAM_H - dy;
    if (w <= 0 || h <= 0) return;
    sfex_gl_flush();
    const int S = V.scale;
    if (w * S > s_aux_w || h * S > s_aux_h) {
        if (w * S > s_aux_w) s_aux_w = w * S;
        if (h * S > s_aux_h) s_aux_h = h * S;
        glBindTexture(GL_TEXTURE_2D, s_aux_tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, s_aux_w, s_aux_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    }
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER, V.fbo);
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, s_aux_fbo);
    gl.BlitFramebuffer(sx * S, sy * S, (sx + w) * S, (sy + h) * S, 0, 0, w * S, h * S,
                       GL_COLOR_BUFFER_BIT, GL_NEAREST);
    begin_vram();
    gl.UseProgram(s_blit_prog);
    gl.ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_aux_tex);
    gl.Uniform1i(ub.from_raw, 0);
    gl.Uniform1i(ub.mask, s_mask_set);
    gl.Uniform2i(ub.off, -dx * S, -dy * S);
    blit(dx, dy, w, h, 1);
    end_vram();
    touched(dx, dy, dx + w - 1, dy + h - 1);
}

/* El juego empezo a pedir la prueba de mascara: la plantilla se arma desde el
 * alfa en la zona escrita mientras no la pedia. */
static void mask_from_alpha(void)
{
    const Rect r = s_stale_mask;
    if (!r.set) return;
    s_stale_mask.set = 0;
    const int S = V.scale, w = (r.x1 - r.x0 + 1) * S, h = (r.y1 - r.y0 + 1) * S;
    if (w > s_aux_w || h > s_aux_h) {
        if (w > s_aux_w) s_aux_w = w;
        if (h > s_aux_h) s_aux_h = h;
        glBindTexture(GL_TEXTURE_2D, s_aux_tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, s_aux_w, s_aux_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    }
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER, V.fbo);
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, s_aux_fbo);
    gl.BlitFramebuffer(r.x0 * S, r.y0 * S, r.x0 * S + w, r.y0 * S + h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    begin_vram();
    glScissor(r.x0 * S, r.y0 * S, w, h);
    glStencilMask(1);
    glClearStencil(0);
    glClear(GL_STENCIL_BUFFER_BIT);
    mask_write(1);
    color_write(0);
    gl.UseProgram(s_blit_prog);
    gl.ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_aux_tex);
    gl.Uniform1i(ub.from_raw, 0);
    gl.Uniform1i(ub.pass, 2);
    gl.Uniform2i(ub.off, -r.x0 * S, -r.y0 * S);
    full_triangle();
    color_write(1);
    end_vram();
}

/* ------------------------------------------------------------------------ */
/* Lo que llama gpu_render.c                                                */

/* El estado tambien va al dibujo por CPU: en red dibujan los dos. */
#define CPU_TOO(call) do { if (!V.ready || s_dual_cpu) call; } while (0)

static void done(void) { s_xy_ok = s_q_ok = s_z_ok = 0; }

static void b_init(uint16_t *vram) { s_mem = vram; sw_renderer_init(vram); }
static void b_set_scale(int s)
{
    s_want_scale = s < 1 ? 1 : s > GL_MAX_INTERNAL_SCALE ? GL_MAX_INTERNAL_SCALE : s;
    sw_renderer_set_scale(1);
}
static int  b_scale(void) { return V.ready ? V.scale : s_want_scale; }
static void b_set_filter(int f) { s_filter = f >= 0 && f <= 3 ? f : 0; sw_set_texture_filter(f != 0); }
static int  b_filter(void) { return s_filter; }
static void b_set_semi(int on, int mode) { s_semi_on = on; s_semi_mode = mode & 3; sw_set_semi_transparency(on, mode); }
static void b_set_mask(int set, int check)
{
    if (V.ready && !check != !s_mask_check) {
        sfex_gl_flush();
        if (check) mask_from_alpha();
    }
    s_mask_set = set != 0;
    s_mask_check = check != 0;
    sw_set_mask_bits(set, check);
}
static void b_set_window(uint32_t raw) { s_window = raw & 0xFFFFF; sw_set_texture_window(raw); }
static void b_set_mod(int r, int g, int b, int raw)
{
    s_mod[0] = r; s_mod[1] = g; s_mod[2] = b; s_mod_raw = raw;
    sw_set_color_modulation(r, g, b, raw);
}
static void b_set_precise(int on, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2)
{
    s_xy_ok = on != 0;
    if (on) {
        s_px[0] = (float)x0 / 65536.0f; s_py[0] = (float)y0 / 65536.0f;
        s_px[1] = (float)x1 / 65536.0f; s_py[1] = (float)y1 / 65536.0f;
        s_px[2] = (float)x2 / 65536.0f; s_py[2] = (float)y2 / 65536.0f;
    }
    sw_set_precise_triangle(on, x0, y0, x1, y1, x2, y2);
}
static void b_set_perspective(int on, float a, float b, float c)
{
    s_q_ok = on && a > 0.0f && b > 0.0f && c > 0.0f;
    s_q[0] = a; s_q[1] = b; s_q[2] = c;
    sw_set_perspective_triangle(on, a, b, c);
}
static void b_set_depth(int on, float a, float b, float c)
{
    s_z_ok = on && a > 0.0f && b > 0.0f && c > 0.0f;
    s_z[0] = a; s_z[1] = b; s_z[2] = c;
}
static void b_set_dither(int on) { s_dither_bit = on != 0; }

static void b_fill(int x, int y, int w, int h, uint16_t c)
{
    if (s_depth_used) s_depth_stale = 1;
    CPU_TOO(sw_fill_rect(x, y, w, h, c));
    if (!V.ready || w <= 0 || h <= 0) return;
    sfex_gl_flush();
    begin_vram();
    glClearColor((float)((c & 31) << 3) / 255.0f, (float)(((c >> 5) & 31) << 3) / 255.0f,
                 (float)(((c >> 10) & 31) << 3) / 255.0f, 0.0f);
    glClearStencil(0);
    glStencilMask(0xFF);
    wrapped(x, y, w, h, fill_piece);
    end_vram();
}
static void b_copy(int sx, int sy, int dx, int dy, int w, int h)
{
    CPU_TOO(sw_copy_rect(sx, sy, dx, dy, w, h));
    if (V.ready && w > 0 && h > 0) copy_vram(sx, sy, dx, dy, w, h);
}
static void b_flat_tri(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c)
{
    CPU_TOO(sw_draw_flat_triangle(x0, y0, x1, y1, x2, y2, c));
    if (!V.ready) return;
    flat_triangle((int[]){ x0, x1, x2 }, (int[]){ y0, y1, y2 }, (uint16_t[]){ c, c, c });
    done();
}
static void b_gouraud_tri(int x0, int y0, uint16_t c0, int x1, int y1, uint16_t c1, int x2, int y2, uint16_t c2)
{
    CPU_TOO(sw_draw_gouraud_triangle(x0, y0, c0, x1, y1, c1, x2, y2, c2));
    if (!V.ready) return;
    s_shaded = 1;
    flat_triangle((int[]){ x0, x1, x2 }, (int[]){ y0, y1, y2 }, (uint16_t[]){ c0, c1, c2 });
    s_shaded = 0;
    done();
}
static void b_tex_tri(int x0, int y0, int u0, int v0, int x1, int y1, int u1, int v1,
                      int x2, int y2, int u2, int v2, uint16_t cx, uint16_t cy, uint16_t page)
{
    CPU_TOO(sw_draw_textured_triangle(x0, y0, u0, v0, x1, y1, u1, v1, x2, y2, u2, v2, cx, cy, page));
    if (V.ready) {
        float rgb[9];
        for (int i = 0; i < 9; i++) rgb[i] = (float)s_mod[i % 3] / 255.0f;
        tex_triangle((int[]){ x0, x1, x2 }, (int[]){ y0, y1, y2 }, (int[]){ u0, u1, u2 },
                     (int[]){ v0, v1, v2 }, rgb, page, cx, cy, s_mod_raw, NULL);
    }
    done();
}
static void b_shaded_tex_tri(int x0, int y0, int u0, int v0, uint32_t c0, int x1, int y1, int u1, int v1,
                             uint32_t c1, int x2, int y2, int u2, int v2, uint32_t c2,
                             uint16_t cx, uint16_t cy, uint16_t page, int raw)
{
    CPU_TOO(sw_draw_shaded_textured_triangle(x0, y0, u0, v0, c0, x1, y1, u1, v1, c1, x2, y2, u2, v2, c2,
                                             cx, cy, page, raw));
    if (V.ready) {
        const uint32_t c[3] = { c0, c1, c2 };
        float rgb[9];
        for (int i = 0; i < 9; i++) rgb[i] = (float)((c[i / 3] >> (i % 3 * 8)) & 255) / 255.0f;
        tex_triangle((int[]){ x0, x1, x2 }, (int[]){ y0, y1, y2 }, (int[]){ u0, u1, u2 },
                     (int[]){ v0, v1, v2 }, rgb, page, cx, cy, raw, NULL);
    }
    done();
}
static void b_flat_rect(int x, int y, int w, int h, uint16_t c)
{
    CPU_TOO(sw_draw_flat_rect(x, y, w, h, c));
    if (!V.ready || w <= 0 || h <= 0) return;
    flat_triangle((int[]){ x, x + w, x }, (int[]){ y, y, y + h }, (uint16_t[]){ c, c, c });
    flat_triangle((int[]){ x + w, x, x + w }, (int[]){ y, y + h, y + h }, (uint16_t[]){ c, c, c });
}
static void b_tex_rect(int x, int y, int w, int h, int tu, int tv, uint16_t cx, uint16_t cy, uint16_t page)
{
    CPU_TOO(sw_draw_textured_rect(x, y, w, h, tu, tv, cx, cy, page));
    if (V.ready) tex_rect(x, y, w, h, tu, tv, tu + w, tv + h, cx, cy, page);
}
static void b_tex_rect_scaled(int x, int y, int w, int h, int u0, int v0, int u1, int v1,
                              uint16_t cx, uint16_t cy, uint16_t page)
{
    CPU_TOO(sw_draw_textured_rect_scaled(x, y, w, h, u0, v0, u1, v1, cx, cy, page));
    if (V.ready) tex_rect(x, y, w, h, u0, v0, u1, v1, cx, cy, page);
}
static void b_line(int x0, int y0, int x1, int y1, uint16_t c)
{
    CPU_TOO(sw_draw_line(x0, y0, x1, y1, c));
    if (V.ready) line(x0, y0, c, x1, y1, c);
}
static void b_shaded_line(int x0, int y0, uint16_t c0, int x1, int y1, uint16_t c1)
{
    CPU_TOO(sw_draw_shaded_line(x0, y0, c0, x1, y1, c1));
    if (!V.ready) return;
    s_shaded = 1;
    line(x0, y0, c0, x1, y1, c1);
    s_shaded = 0;
}
static int b_display(uint32_t *out, int pitch, int x, int y, int w, int h)
{
    read_back();
    return sw_render_display(out, pitch, x, y, w, h);
}
static int b_display_hires(uint32_t *out, int pitch, int x, int y, int w, int h)
{
    read_back();
    return sw_render_display_hires(out, pitch, x, y, w, h);
}
static void b_write(int x, int y, uint16_t c)
{
    read_back();
    sw_vram_write(x, y, c);
    wrapped(x, y, 1, 1, upload_piece);
}
static uint16_t b_read(int x, int y) { read_back(); return sw_vram_read(x, y); }
static void b_in(int x, int y, int w, int h, const uint16_t *d)
{
    sw_vram_transfer_in(x, y, w, h, d);
    wrapped(x, y, w, h, upload_piece);
}
static void b_out(int x, int y, int w, int h, uint16_t *d) { read_back(); sw_vram_transfer_out(x, y, w, h, d); }
static void b_set_area(int x1, int y1, int x2, int y2)
{
    if (s_area[0] != x1 || s_area[1] != y1 || s_area[2] != x2 || s_area[3] != y2) {
        if (s_depth_used) s_depth_stale = 1;
        if (V.ready) draw_batch();
        s_area[0] = x1; s_area[1] = y1; s_area[2] = x2; s_area[3] = y2;
    }
    sw_set_draw_area(x1, y1, x2, y2);
}
static void b_set_offset(int x, int y) { sw_set_draw_offset(x, y); }

static const GpuRenderBackend BACKEND = {
    .name = "opengl",
    .init = b_init, .set_scale = b_set_scale, .scale = b_scale,
    .set_texture_filter = b_set_filter, .texture_filter = b_filter,
    .set_semi_transparency = b_set_semi, .set_mask_bits = b_set_mask,
    .set_texture_window = b_set_window, .set_color_modulation = b_set_mod,
    .set_precise_triangle = b_set_precise, .set_perspective_triangle = b_set_perspective,
    .set_depth_triangle = b_set_depth, .set_dither = b_set_dither,
    .fill_rect = b_fill, .copy_rect = b_copy,
    .draw_flat_triangle = b_flat_tri, .draw_gouraud_triangle = b_gouraud_tri,
    .draw_textured_triangle = b_tex_tri, .draw_shaded_textured_triangle = b_shaded_tex_tri,
    .draw_flat_rect = b_flat_rect, .draw_textured_rect = b_tex_rect,
    .draw_textured_rect_scaled = b_tex_rect_scaled,
    .draw_line = b_line, .draw_shaded_line = b_shaded_line,
    .render_display = b_display, .render_display_hires = b_display_hires,
    .vram_write = b_write, .vram_read = b_read,
    .vram_transfer_in = b_in, .vram_transfer_out = b_out,
    .set_draw_area = b_set_area, .get_draw_area = sw_get_draw_area, .set_draw_offset = b_set_offset,
};
const GpuRenderBackend *gl_backend_get(void) { return &BACKEND; }

/* ------------------------------------------------------------------------ */
/* Opciones                                                                 */

static void uniform(GLint loc, int value)
{
    if (!V.ready) return;
    gl.UseProgram(s_draw_prog);
    gl.Uniform1i(loc, value);
    gl.UseProgram(0);
}
void gl_renderer_set_dithering(int mode)
{
    if (V.ready) draw_batch();
    s_dither = mode == 1 || mode == 2 ? mode : 0;
    uniform(u.dither, s_dither);
}
int gl_renderer_dithering(void) { return s_dither; }
void gl_renderer_set_texture_lod(int mode, int aniso)
{
    if (V.ready) draw_batch();
    s_lod = mode != 0;
    s_aniso = aniso < 1 ? 1 : aniso > 16 ? 16 : aniso;
    uniform(u.aniso, s_aniso);
}
void gl_renderer_set_pgxp_depth(int on) { s_pgxp_depth = on != 0; s_depth_stale = 1; s_z_ok = 0; }
void gl_renderer_set_pgxp_color_perspective(int on) { s_pgxp_color = on != 0; }
void gl_renderer_set_pgxp_seam(int mode) { s_pgxp_seam = mode < 0 ? 0 : mode > 2 ? 2 : mode; }
void gl_renderer_set_pgxp_depth_threshold(float z) { s_depth_jump = z; }
int  gl_renderer_get_pgxp_depth(void) { return s_pgxp_depth; }
int  gl_renderer_get_pgxp_color_perspective(void) { return s_pgxp_color; }
int  gl_renderer_get_pgxp_seam(void) { return s_pgxp_seam; }
/* sfex_gpu.c manda la profundidad de cada vertice solo si alguien la usa. */
int  gl_renderer_pgxp_render_wanted(void) { return s_pgxp_depth || s_pgxp_color || s_pgxp_seam || s_glow; }

void gl_renderer_set_cpu_auth_dual(int on) { s_dual_cpu = on != 0; if (on) s_read.set = 0; }
int  gl_renderer_cpu_auth_dual(void) { return s_dual_cpu; }
void gl_renderer_sync_cpu(void) { read_back(); }
void gl_renderer_flush_cpu_uploads(void) { sfex_gl_flush(); }
/* La memoria de video entera cambio (partida cargada, repeticion). */
void gl_renderer_restage_vram_after_savestate(void)
{
    if (!V.ready || !s_mem) return;
    s_n = 0;
    s_read.set = s_pack.set = 0;
    s_nup = 0;
    upload_add_one(0, 0, VRAM_W - 1, VRAM_H - 1);
    upload();
}

/* ------------------------------------------------------------------------ */
/* Inicio, cambio de resolucion y cierre                                    */

static int make_vram(int scale, GLuint *tex, GLuint *fbo, GLuint *rb)
{
    while (glGetError() != GL_NO_ERROR) {}
    *fbo = 0;
    *tex = sfex_gl_texture(GL_RGBA8, VRAM_W * scale, VRAM_H * scale, GL_RGBA, GL_UNSIGNED_BYTE, GL_NEAREST);
    gl.GenRenderbuffers(1, rb);
    gl.BindRenderbuffer(GL_RENDERBUFFER, *rb);
    gl.RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, VRAM_W * scale, VRAM_H * scale);
    gl.BindRenderbuffer(GL_RENDERBUFFER, 0);
    int ok = glGetError() == GL_NO_ERROR && sfex_gl_target(fbo, *tex, *rb) && glGetError() == GL_NO_ERROR;
    if (ok) {
        gl.BindFramebuffer(GL_FRAMEBUFFER, *fbo);
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0, 0, 0, 0);
        glClearStencil(0);
        glStencilMask(0xFF);
        glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        return 1;
    }
    if (*fbo) gl.DeleteFramebuffers(1, fbo);
    gl.DeleteRenderbuffers(1, rb);
    glDeleteTextures(1, tex);
    return 0;
}

static int fit_scale(int scale)
{
    int why = 0;
    return psx_gl_clamp_full_vram_scale(scale, GL_MAX_INTERNAL_SCALE, s_max_dim, s_budget, &why);
}

static void use_scale(int scale)
{
    V.scale = scale;
    gl.UseProgram(s_draw_prog);
    gl.Uniform1f(u.shift, 0.5f / (float)scale - 1.0f / 64.0f);
    gl.UseProgram(0);
}

int gl_renderer_set_internal_scale_live(int scale)
{
    GLuint tex, fbo, rb;
    if (!V.ready) return 0;
    s_want_scale = scale < 1 ? 1 : scale;
    scale = fit_scale(s_want_scale);
    if (scale == V.scale) return scale;
    sfex_gl_flush();
    pack();
    if (!make_vram(scale, &tex, &fbo, &rb)) return 0;
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER, V.fbo);
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
    gl.BlitFramebuffer(0, 0, VRAM_W * V.scale, VRAM_H * V.scale, 0, 0, VRAM_W * scale, VRAM_H * scale,
                       GL_COLOR_BUFFER_BIT, GL_NEAREST);
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    gl.DeleteFramebuffers(1, &V.fbo);
    gl.DeleteRenderbuffers(1, &V.rb);
    glDeleteTextures(1, &V.tex);
    V.tex = tex;
    V.fbo = fbo;
    V.rb = rb;
    use_scale(scale);
    s_depth_stale = 1;
    rect_add(&s_stale_mask, 0, 0, VRAM_W - 1, VRAM_H - 1);
    if (s_mask_check) mask_from_alpha();
    sfex_gl_dirty_all();
    return scale;
}
int gl_renderer_internal_scale_live_capable(void) { return V.ready; }

static int load_functions(void)
{
#define X(type, name) if (!(gl.name = (type)SDL_GL_GetProcAddress("gl" #name))) { \
        fprintf(stdout, "[VIDEO] OpenGL 3.3 is needed: gl" #name " is missing\n"); return 0; }
    SFEX_GL_FUNCS(X)
#undef X
    return 1;
}

int sfex_gl_core_init(void)
{
    GLint tex = 0, rb = 0, vp[2] = { 0, 0 };
    if (!load_functions()) return 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &tex);
    glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &rb);
    glGetIntegerv(GL_MAX_VIEWPORT_DIMS, vp);
    s_max_dim = tex;
    if (rb < s_max_dim) s_max_dim = rb;
    if (vp[0] < s_max_dim) s_max_dim = vp[0];
    s_budget = psx_gl_budget_bytes_from_env(getenv("PSX_GL_VRAM_BUDGET_MB"));

    char *fs = malloc(strlen(DRAW_FS_1) + strlen(DRAW_FS_2) + 1);
    if (!fs) return 0;
    strcat(strcpy(fs, DRAW_FS_1), DRAW_FS_2);
    s_draw_prog = sfex_gl_program(DRAW_VS, fs, 1);
    free(fs);
    s_blit_prog = sfex_gl_program(FULL_VS, BLIT_FS, 0);
    s_pack_prog = sfex_gl_program(FULL_VS, PACK_FS, 0);
    if (!s_draw_prog || !s_blit_prog || !s_pack_prog) return 0;
#define LOC(set, prog, name) set.name = gl.GetUniformLocation(prog, "u_" #name)
    LOC(u, s_draw_prog, shift); LOC(u, s_draw_prog, bias); LOC(u, s_draw_prog, pass);
    LOC(u, s_draw_prog, dual); LOC(u, s_draw_prog, mark); LOC(u, s_draw_prog, dither);
    LOC(u, s_draw_prog, aniso); LOC(u, s_draw_prog, vram);
    LOC(ub, s_blit_prog, src); LOC(ub, s_blit_prog, raw); LOC(ub, s_blit_prog, from_raw);
    LOC(ub, s_blit_prog, scale); LOC(ub, s_blit_prog, mask); LOC(ub, s_blit_prog, pass);
    LOC(ub, s_blit_prog, off);
    LOC(up, s_pack_prog, src); LOC(up, s_pack_prog, scale);
#undef LOC
    gl.UseProgram(s_draw_prog);
    gl.Uniform1i(u.vram, 0);
    gl.Uniform1i(u.dither, s_dither);
    gl.Uniform1i(u.aniso, s_aniso);
    gl.UseProgram(s_blit_prog);
    gl.Uniform1i(ub.src, 0);
    gl.Uniform1i(ub.raw, 1);
    gl.UseProgram(s_pack_prog);
    gl.Uniform1i(up.src, 0);
    gl.UseProgram(0);

    gl.GenVertexArrays(1, &V.vao);
    gl.GenVertexArrays(1, &s_vao);
    gl.GenBuffers(1, &s_vbo);
    gl.BindVertexArray(s_vao);
    gl.BindBuffer(GL_ARRAY_BUFFER, s_vbo);
#define AT(i, n, field) gl.VertexAttribPointer(i, n, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *)offsetof(Vertex, field))
    AT(0, 4, x);
    AT(1, 4, r);
    AT(2, 1, z);
#undef AT
    gl.VertexAttribIPointer(3, 4, GL_UNSIGNED_INT, sizeof(Vertex), (void *)offsetof(Vertex, bits));
    for (GLuint i = 0; i < 4; i++) gl.EnableVertexAttribArray(i);
    gl.BindVertexArray(0);

    s_raw_fbo = s_aux_fbo = 0;
    s_raw_tex = sfex_gl_texture(GL_R16UI, VRAM_W, VRAM_H, GL_RED_INTEGER, GL_UNSIGNED_SHORT, GL_NEAREST);
    s_aux_w = s_aux_h = 256;
    s_aux_tex = sfex_gl_texture(GL_RGBA8, s_aux_w, s_aux_h, GL_RGBA, GL_UNSIGNED_BYTE, GL_NEAREST);
    if (!sfex_gl_target(&s_raw_fbo, s_raw_tex, 0) || !sfex_gl_target(&s_aux_fbo, s_aux_tex, 0)) return 0;
    int scale = fit_scale(s_want_scale);
    while (!make_vram(scale, &V.tex, &V.fbo, &V.rb))
        if (--scale < 1) return 0;
    use_scale(scale);
    s_n = s_nup = 0;
    s_pack.set = s_read.set = s_stale_mask.set = 0;
    s_depth_stale = 1;
    s_depth_used = 0;
    V.ready = 1;
    if (s_mem) upload_add_one(0, 0, VRAM_W - 1, VRAM_H - 1);
    sfex_gl_dirty_all();
    return 1;
}

void sfex_gl_core_shutdown(void)
{
    read_back();                     /* lo demas se va con el contexto */
    memset(&V, 0, sizeof V);
}
