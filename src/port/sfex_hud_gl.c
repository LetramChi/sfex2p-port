/* sfex_hud_gl.c - dibuja la imagen del dialogo en la capa HUD (OpenGL 3.3).
 *
 * Corre en el hilo dueno del contexto GL (callback de psx_host_set_hud_draw_cb).
 * Deja el estado GL como lo encontro. Funciones cargadas con
 * SDL_GL_GetProcAddress para no depender de un loader externo.
 */
#include "sfex_hud_gl.h"
#include "sfex_exit_dialog.h"
#include "sfex_panel.h"

#include "psx_sdl.h"
#if defined(PSX_SDL3)
#include <SDL3/SDL_opengl.h>
#else
#include <SDL_opengl.h>
#endif

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

/* --- capas compartidas entre hilos ------------------------------------------
 * El hilo principal publica cada capa (visible, version, pixeles, rect); el
 * hilo GL copia cuando cambia la version. Protegido por un spinlock minimo.
 * Capas: 0 = panel izquierdo, 1 = panel derecho, 2 = dialogo (encima). */
typedef struct HudLayer {
    int visible, w, h;          /* tamano de la imagen */
    int x, y, dw, dh;           /* rect destino en pixeles; x < 0 = centrado */
    uint32_t version;
    uint8_t* pix;               /* copia publicada */
    size_t cap;
} HudLayer;

static atomic_int s_lock;
static HudLayer s_pub[SFEX_HUD_LAYERS];
static atomic_int s_draw_w, s_draw_h;
static void* _Atomic s_window;
static atomic_uint s_presents;   /* cuadros presentados (hilo GL) */

static void lock(void)   { int z = 0; while (!atomic_compare_exchange_weak(&s_lock, &z, 1)) z = 0; }
static void unlock(void) { atomic_store(&s_lock, 0); }

static int ensure_cap(uint8_t** p, size_t* cap, size_t need)
{
    if (*cap >= need) return 1;
    uint8_t* n = (uint8_t*)realloc(*p, need);
    if (!n) return 0;
    *p = n; *cap = need;
    return 1;
}

void sfex_hud_layer_publish(int layer, int visible, const uint8_t* rgba, int w, int h,
                            uint32_t version, int x, int y, int dw, int dh)
{
    if (layer < 0 || layer >= SFEX_HUD_LAYERS) return;
    lock();
    HudLayer* L = &s_pub[layer];
    L->visible = visible;
    if (visible && rgba && w > 0 && h > 0 &&
        (version != L->version || w != L->w || h != L->h)) {
        if (ensure_cap(&L->pix, &L->cap, (size_t)w * h * 4)) {
            memcpy(L->pix, rgba, (size_t)w * h * 4);
            L->w = w; L->h = h; L->version = version;
        } else {
            L->visible = 0;
        }
    }
    L->x = x; L->y = y; L->dw = dw; L->dh = dh;
    unlock();
}

void sfex_hud_publish(int visible)
{
    sfex_hud_layer_publish(SFEX_HUD_LAYER_DIALOG, visible, sfex_dlg_image(),
                           SFEX_DLG_W, SFEX_DLG_H, sfex_dlg_image_version(), -1, -1, 0, 0);
}

void sfex_hud_drawable(int* w, int* h)
{
    *w = atomic_load(&s_draw_w);
    *h = atomic_load(&s_draw_h);
}

void* sfex_hud_window(void) { return atomic_load(&s_window); }

unsigned sfex_hud_present_count(void) { return atomic_load(&s_presents); }

/* --- GL ------------------------------------------------------------------ */
#define GLF(type, name) static type p_##name
GLF(PFNGLCREATESHADERPROC, glCreateShader);
GLF(PFNGLSHADERSOURCEPROC, glShaderSource);
GLF(PFNGLCOMPILESHADERPROC, glCompileShader);
GLF(PFNGLCREATEPROGRAMPROC, glCreateProgram);
GLF(PFNGLATTACHSHADERPROC, glAttachShader);
GLF(PFNGLLINKPROGRAMPROC, glLinkProgram);
GLF(PFNGLDELETESHADERPROC, glDeleteShader);
GLF(PFNGLUSEPROGRAMPROC, glUseProgram);
GLF(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation);
GLF(PFNGLUNIFORM4FPROC, glUniform4f);
GLF(PFNGLUNIFORM1IPROC, glUniform1i);
GLF(PFNGLGENVERTEXARRAYSPROC, glGenVertexArrays);
GLF(PFNGLBINDVERTEXARRAYPROC, glBindVertexArray);
GLF(PFNGLACTIVETEXTUREPROC, glActiveTexture);
GLF(PFNGLGETPROGRAMIVPROC, glGetProgramiv);

static int s_gl_ready, s_gl_failed;
static GLuint s_prog, s_vao, s_tex[SFEX_HUD_LAYERS];
static GLint s_u_rect, s_u_tex;
static uint32_t s_tex_version[SFEX_HUD_LAYERS];
static int s_tex_w[SFEX_HUD_LAYERS], s_tex_h[SFEX_HUD_LAYERS];

static const char* VS =
    "#version 330 core\n"
    "uniform vec4 u_rect;\n" /* x0,y0,x1,y1 en NDC */
    "out vec2 v_uv;\n"
    "void main(){\n"
    "  vec2 c = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
    "  v_uv = vec2(c.x, 1.0 - c.y);\n"
    "  gl_Position = vec4(mix(u_rect.xy, u_rect.zw, c), 0.0, 1.0);\n"
    "}\n";
static const char* FS =
    "#version 330 core\n"
    "uniform sampler2D u_tex;\n"
    "in vec2 v_uv; out vec4 o;\n"
    "void main(){ o = texture(u_tex, v_uv); }\n";

static int load_gl(void)
{
#define L(name) if (!(p_##name = (void*)SDL_GL_GetProcAddress(#name))) return 0
    L(glCreateShader); L(glShaderSource); L(glCompileShader); L(glCreateProgram);
    L(glAttachShader); L(glLinkProgram); L(glDeleteShader); L(glUseProgram);
    L(glGetUniformLocation); L(glUniform4f); L(glUniform1i);
    L(glGenVertexArrays); L(glBindVertexArray); L(glActiveTexture); L(glGetProgramiv);
#undef L
    return 1;
}

static GLuint compile(GLenum type, const char* src)
{
    GLuint s = p_glCreateShader(type);
    p_glShaderSource(s, 1, &src, NULL);
    p_glCompileShader(s);
    return s;
}

static int init_gl(void)
{
    if (!load_gl()) return 0;
    GLuint vs = compile(GL_VERTEX_SHADER, VS), fs = compile(GL_FRAGMENT_SHADER, FS);
    s_prog = p_glCreateProgram();
    p_glAttachShader(s_prog, vs);
    p_glAttachShader(s_prog, fs);
    p_glLinkProgram(s_prog);
    p_glDeleteShader(vs);
    p_glDeleteShader(fs);
    GLint ok = 0;
    p_glGetProgramiv(s_prog, GL_LINK_STATUS, &ok);
    if (!ok) return 0;
    s_u_rect = p_glGetUniformLocation(s_prog, "u_rect");
    s_u_tex = p_glGetUniformLocation(s_prog, "u_tex");
    p_glGenVertexArrays(1, &s_vao);
    glGenTextures(SFEX_HUD_LAYERS, s_tex);
    for (int i = 0; i < SFEX_HUD_LAYERS; i++) s_tex_version[i] = 0xFFFFFFFFu;
    return 1;
}

/* Rect destino de una capa: el dialogo va centrado con escala entera. */
static void layer_rect(const HudLayer* L, int width, int height, int* x, int* y, int* w, int* h)
{
    if (L->x >= 0) { *x = L->x; *y = L->y; *w = L->dw; *h = L->dh; return; }
    if (L->x == -2) {   /* aviso: abajo a la derecha de la imagen */
        int s = height / (L->h * 30);
        if (s < 1) s = 1;
        int gw = sfex_game_width(height);
        if (gw > width) gw = width;
        const int margin = height / 30;
        *w = L->w * s; *h = L->h * s;
        *x = (width + gw) / 2 - *w - margin;
        *y = height - *h - margin;
        if (*x < 0) *x = 0;
        return;
    }
    int scale = (width * 2 / 5) / L->w;
    if (scale < 1) scale = 1;
    if (L->h * scale > height * 3 / 5) scale = (height * 3 / 5) / L->h;
    if (scale < 1) scale = 1;
    *w = L->w * scale; *h = L->h * scale;
    *x = (width - *w) / 2; *y = (height - *h) / 2;
}

void sfex_hud_draw(int width, int height, void* ctx)
{
    (void)ctx;
    atomic_fetch_add(&s_presents, 1u);
    atomic_store(&s_draw_w, width);
    atomic_store(&s_draw_h, height);
    /* Ventana nueva (se paso por el launcher): los objetos GL eran de la otra. El
     * numero de ventana no se repite; los punteros si pueden repetirse. */
    static uint32_t s_window_id;
    SDL_Window* const win = SDL_GL_GetCurrentWindow();
    const uint32_t id = win ? (uint32_t)SDL_GetWindowID(win) : 0;
    if (id && id != s_window_id) {
        s_window_id = id;
        atomic_store(&s_window, (void*)win);
        s_gl_ready = s_gl_failed = 0;
        for (int i = 0; i < SFEX_HUD_LAYERS; i++) s_tex_w[i] = s_tex_h[i] = 0;
    }
    if (s_gl_failed || width <= 0 || height <= 0) return;

    /* Copia local de lo publicado (solo pixeles de capas que cambiaron). */
    static HudLayer local[SFEX_HUD_LAYERS];
    int any = 0, changed[SFEX_HUD_LAYERS] = {0};
    lock();
    for (int i = 0; i < SFEX_HUD_LAYERS; i++) {
        HudLayer* P = &s_pub[i];
        HudLayer* L = &local[i];
        L->visible = P->visible && P->w > 0;
        L->x = P->x; L->y = P->y; L->dw = P->dw; L->dh = P->dh;
        if (!L->visible) continue;
        any = 1;
        if (P->version != s_tex_version[i] || P->w != s_tex_w[i] || P->h != s_tex_h[i]) {
            if (ensure_cap(&L->pix, &L->cap, (size_t)P->w * P->h * 4)) {
                memcpy(L->pix, P->pix, (size_t)P->w * P->h * 4);
                L->w = P->w; L->h = P->h; L->version = P->version;
                changed[i] = 1;
            } else {
                L->visible = 0;
            }
        }
    }
    unlock();
    if (!any) return;

    if (!s_gl_ready) {
        if (!init_gl()) { s_gl_failed = 1; return; }
        s_gl_ready = 1;
    }

    /* Guardar estado */
    GLint prev_prog, prev_vao, prev_tex, prev_active, prev_vp[4], prev_unpack;
    GLboolean prev_blend = glIsEnabled(GL_BLEND), prev_depth = glIsEnabled(GL_DEPTH_TEST);
    GLboolean prev_scissor = glIsEnabled(GL_SCISSOR_TEST), prev_cull = glIsEnabled(GL_CULL_FACE);
    GLint prev_src_rgb, prev_dst_rgb, prev_src_a, prev_dst_a;
    glGetIntegerv(GL_CURRENT_PROGRAM, &prev_prog);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prev_vao);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &prev_active);
    p_glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex);
    glGetIntegerv(GL_VIEWPORT, prev_vp);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prev_unpack);
    glGetIntegerv(GL_BLEND_SRC_RGB, &prev_src_rgb);
    glGetIntegerv(GL_BLEND_DST_RGB, &prev_dst_rgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &prev_src_a);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &prev_dst_a);

    glViewport(0, 0, width, height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    p_glUseProgram(s_prog);
    p_glUniform1i(s_u_tex, 0);
    p_glBindVertexArray(s_vao);

    for (int i = 0; i < SFEX_HUD_LAYERS; i++) {
        HudLayer* L = &local[i];
        if (!L->visible) continue;
        glBindTexture(GL_TEXTURE_2D, s_tex[i]);
        if (changed[i]) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, L->w, L->h, 0,
                         GL_RGBA, GL_UNSIGNED_BYTE, L->pix);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            s_tex_version[i] = L->version;
            s_tex_w[i] = L->w; s_tex_h[i] = L->h;
        }
        int x, y, w, h;
        layer_rect(L, width, height, &x, &y, &w, &h);
        if (w <= 0 || h <= 0) continue;
        float x0 = (float)x / width * 2.f - 1.f, x1 = (float)(x + w) / width * 2.f - 1.f;
        float y0 = 1.f - (float)(y + h) / height * 2.f, y1 = 1.f - (float)y / height * 2.f;
        p_glUniform4f(s_u_rect, x0, y0, x1, y1);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }

    /* Restaurar estado */
    p_glBindVertexArray((GLuint)prev_vao);
    p_glUseProgram((GLuint)prev_prog);
    glBindTexture(GL_TEXTURE_2D, (GLuint)prev_tex);
    p_glActiveTexture((GLenum)prev_active);
    glViewport(prev_vp[0], prev_vp[1], prev_vp[2], prev_vp[3]);
    glPixelStorei(GL_UNPACK_ALIGNMENT, prev_unpack);
    {
        typedef void (APIENTRYP BFS)(GLenum, GLenum, GLenum, GLenum);
        static BFS p_bfs;
        if (!p_bfs) p_bfs = (BFS)SDL_GL_GetProcAddress("glBlendFuncSeparate");
        if (p_bfs) p_bfs((GLenum)prev_src_rgb, (GLenum)prev_dst_rgb,
                         (GLenum)prev_src_a, (GLenum)prev_dst_a);
    }
    if (!prev_blend) glDisable(GL_BLEND);
    if (prev_depth) glEnable(GL_DEPTH_TEST);
    if (prev_scissor) glEnable(GL_SCISSOR_TEST);
    if (prev_cull) glEnable(GL_CULL_FACE);
}
