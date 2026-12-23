/* Dibujo con OpenGL propio del port: lo que comparten sus dos archivos.
 *   sfex_gl.c          la memoria de video de la consola en la GPU: triangulos,
 *                      rectangulos, lineas, rellenos, copias y subidas
 *   sfex_gl_present.c  la imagen en la ventana: tamano, filtros, efectos,
 *                      paneles laterales, textos, capturas
 * Reemplazan a gpu_gl_renderer.c de psxrecomp; ver docs/NATIVO.md. */
#pragma once
#include <stdint.h>

#include "psx_sdl.h"
#if defined(PSX_SDL3)
#include <SDL3/SDL_opengl.h>
#else
#include <SDL_opengl.h>
#endif

/* Funciones de OpenGL 3.3 que se piden al controlador (las de 1.1 las da el sistema). */
#define SFEX_GL_FUNCS(X)                                             \
    X(PFNGLACTIVETEXTUREPROC, ActiveTexture)                         \
    X(PFNGLATTACHSHADERPROC, AttachShader)                           \
    X(PFNGLBINDBUFFERPROC, BindBuffer)                               \
    X(PFNGLBINDFRAGDATALOCATIONINDEXEDPROC, BindFragDataLocationIndexed) \
    X(PFNGLBINDFRAMEBUFFERPROC, BindFramebuffer)                     \
    X(PFNGLBINDRENDERBUFFERPROC, BindRenderbuffer)                   \
    X(PFNGLBINDVERTEXARRAYPROC, BindVertexArray)                     \
    X(PFNGLBLENDCOLORPROC, BlendColor)                               \
    X(PFNGLBLENDEQUATIONSEPARATEPROC, BlendEquationSeparate)         \
    X(PFNGLBLENDFUNCSEPARATEPROC, BlendFuncSeparate)                 \
    X(PFNGLBLITFRAMEBUFFERPROC, BlitFramebuffer)                     \
    X(PFNGLBUFFERDATAPROC, BufferData)                               \
    X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, CheckFramebufferStatus)       \
    X(PFNGLCOMPILESHADERPROC, CompileShader)                         \
    X(PFNGLCREATEPROGRAMPROC, CreateProgram)                         \
    X(PFNGLCREATESHADERPROC, CreateShader)                           \
    X(PFNGLDELETEFRAMEBUFFERSPROC, DeleteFramebuffers)               \
    X(PFNGLDELETERENDERBUFFERSPROC, DeleteRenderbuffers)             \
    X(PFNGLDELETESHADERPROC, DeleteShader)                           \
    X(PFNGLENABLEVERTEXATTRIBARRAYPROC, EnableVertexAttribArray)     \
    X(PFNGLFRAMEBUFFERRENDERBUFFERPROC, FramebufferRenderbuffer)     \
    X(PFNGLFRAMEBUFFERTEXTURE2DPROC, FramebufferTexture2D)           \
    X(PFNGLGENBUFFERSPROC, GenBuffers)                               \
    X(PFNGLGENFRAMEBUFFERSPROC, GenFramebuffers)                     \
    X(PFNGLGENRENDERBUFFERSPROC, GenRenderbuffers)                   \
    X(PFNGLGENVERTEXARRAYSPROC, GenVertexArrays)                     \
    X(PFNGLGETPROGRAMINFOLOGPROC, GetProgramInfoLog)                 \
    X(PFNGLGETPROGRAMIVPROC, GetProgramiv)                           \
    X(PFNGLGETSHADERINFOLOGPROC, GetShaderInfoLog)                   \
    X(PFNGLGETSHADERIVPROC, GetShaderiv)                             \
    X(PFNGLGETUNIFORMLOCATIONPROC, GetUniformLocation)               \
    X(PFNGLLINKPROGRAMPROC, LinkProgram)                             \
    X(PFNGLRENDERBUFFERSTORAGEPROC, RenderbufferStorage)             \
    X(PFNGLSHADERSOURCEPROC, ShaderSource)                           \
    X(PFNGLUNIFORM1FPROC, Uniform1f)                                 \
    X(PFNGLUNIFORM1IPROC, Uniform1i)                                 \
    X(PFNGLUNIFORM2FPROC, Uniform2f)                                 \
    X(PFNGLUNIFORM2IPROC, Uniform2i)                                 \
    X(PFNGLUNIFORM4FPROC, Uniform4f)                                 \
    X(PFNGLUNIFORM4IPROC, Uniform4i)                                 \
    X(PFNGLUSEPROGRAMPROC, UseProgram)                               \
    X(PFNGLVERTEXATTRIBIPOINTERPROC, VertexAttribIPointer)           \
    X(PFNGLVERTEXATTRIBPOINTERPROC, VertexAttribPointer)

typedef struct SfexGl {
#define X(type, name) type name;
    SFEX_GL_FUNCS(X)
#undef X
} SfexGl;
extern SfexGl gl;

#define VRAM_W 1024
#define VRAM_H 512

/* La memoria de video a la resolucion interna elegida. */
typedef struct SfexGlVram {
    int    ready;
    int    scale;       /* 1 = la resolucion de la consola */
    GLuint tex, fbo;    /* color RGBA8; alfa = bit de mascara */
    GLuint rb;          /* profundidad y plantilla: bit 0 mascara, bit 1 brillo */
    GLuint vao;         /* sin atributos, para triangulos de pantalla completa */
} SfexGlVram;
extern SfexGlVram sfex_gl_vram;

GLuint sfex_gl_program(const char *vs, const char *fs, int dual_source);
GLuint sfex_gl_texture(GLenum internal, int w, int h, GLenum format, GLenum type, GLint filter);
int    sfex_gl_target(GLuint *fbo, GLuint tex, GLuint depth_stencil);

/* Todo lo pedido hasta ahora queda dibujado en sfex_gl_vram. */
void sfex_gl_flush(void);
/* Fin de un cuadro mostrado: el buffer de profundidad empieza de nuevo. */
void sfex_gl_frame_shown(void);
/* Que los dibujos marquen lo que puede brillar (3D y aditivo), para el bloom. */
void sfex_gl_want_glow(int on);

/* Baldosas de 16x16 tocadas desde la ultima vez que se mostro esa zona. */
int  sfex_gl_dirty(int x, int y, int w, int h);
void sfex_gl_clean(int x, int y, int w, int h);
void sfex_gl_dirty_all(void);

int  sfex_gl_core_init(void);       /* con el contexto ya activo */
void sfex_gl_core_shutdown(void);
