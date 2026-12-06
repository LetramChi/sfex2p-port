/* sfex_hud_gl.c - dibuja la imagen del dialogo en la capa HUD (OpenGL 3.3).
 *
 * Corre en el hilo dueno del contexto GL (callback de psx_host_set_hud_draw_cb).
 * Deja el estado GL como lo encontro. Funciones cargadas con
 * SDL_GL_GetProcAddress para no depender de un loader externo.
 */
#include "sfex_hud_gl.h"
#include "sfex_exit_dialog.h"

#include "psx_sdl.h"
#if defined(PSX_SDL3)
#include <SDL3/SDL_opengl.h>
#else
#include <SDL_opengl.h>
#endif

#include <stdatomic.h>
#include <string.h>

/* --- imagen compartida entre hilos ----------------------------------------
 * El hilo principal publica (visible, version, pixeles); el hilo GL copia
 * cuando cambia la version. Protegido por un spinlock minimo. */
static atomic_int s_lock;
static int s_visible;
static uint32_t s_pub_version;
static uint8_t s_pub[SFEX_DLG_W * SFEX_DLG_H * 4];

static void lock(void)   { int z = 0; while (!atomic_compare_exchange_weak(&s_lock, &z, 1)) z = 0; }
static void unlock(void) { atomic_store(&s_lock, 0); }

void sfex_hud_publish(int visible)
{
    lock();
    s_visible = visible;
    if (visible && s_pub_version != sfex_dlg_image_version()) {
        memcpy(s_pub, sfex_dlg_image(), sizeof(s_pub));
        s_pub_version = sfex_dlg_image_version();
    }
    unlock();
}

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
static GLuint s_prog, s_vao, s_tex;
static GLint s_u_rect, s_u_tex;
static uint32_t s_tex_version = 0xFFFFFFFFu;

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
    glGenTextures(1, &s_tex);
    return 1;
}

void sfex_hud_draw(int width, int height, void* ctx)
{
    (void)ctx;
    if (s_gl_failed || width <= 0 || height <= 0) return;

    lock();
    int visible = s_visible;
    uint32_t ver = s_pub_version;
    static uint8_t local[SFEX_DLG_W * SFEX_DLG_H * 4];
    int changed = visible && ver != s_tex_version;
    if (changed) memcpy(local, s_pub, sizeof(local));
    unlock();
    if (!visible) return;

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

    glBindTexture(GL_TEXTURE_2D, s_tex);
    if (changed) {
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, SFEX_DLG_W, SFEX_DLG_H, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, local);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        s_tex_version = ver;
    }

    /* Escala entera: el dialogo ocupa ~40% del ancho, minimo x1. */
    int scale = (width * 2 / 5) / SFEX_DLG_W;
    if (scale < 1) scale = 1;
    if (SFEX_DLG_H * scale > height * 3 / 5) scale = (height * 3 / 5) / SFEX_DLG_H;
    if (scale < 1) scale = 1;
    int w = SFEX_DLG_W * scale, h = SFEX_DLG_H * scale;
    int x = (width - w) / 2, y = (height - h) / 2;
    float x0 = (float)x / width * 2.f - 1.f, x1 = (float)(x + w) / width * 2.f - 1.f;
    float y0 = 1.f - (float)(y + h) / height * 2.f, y1 = 1.f - (float)y / height * 2.f;

    glViewport(0, 0, width, height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    p_glUseProgram(s_prog);
    p_glUniform4f(s_u_rect, x0, y0, x1, y1);
    p_glUniform1i(s_u_tex, 0);
    p_glBindVertexArray(s_vao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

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
