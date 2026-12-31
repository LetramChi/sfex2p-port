/* The port's own drawing with OpenGL: what its two files share.
 *   sfex_gl.c          the console's video memory on the GPU: triangles,
 *                      rectangles, lines, fills, copies and uploads
 *   sfex_gl_present.c  the picture in the window: size, filters, effects,
 *                      side panels, texts, screenshots
 * They replace psxrecomp's gpu_gl_renderer.c; see docs/NATIVE.md. */
#pragma once
#include <stdint.h>

#include "sfex_sdl.h"
#include <SDL3/SDL_opengl.h>

/* OpenGL 3.3 functions requested from the driver (those of 1.1 come from the system). */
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

/* The video memory at the chosen internal resolution. */
typedef struct SfexGlVram {
    int    ready;
    int    scale;       /* 1 = the console's resolution */
    GLuint tex, fbo;    /* RGBA8 color; alpha = mask bit */
    GLuint rb;          /* depth and stencil: bit 0 mask, bit 1 glow */
    GLuint vao;         /* without attributes, for full-screen triangles */
} SfexGlVram;
extern SfexGlVram sfex_gl_vram;

GLuint sfex_gl_program(const char *vs, const char *fs, int dual_source);
GLuint sfex_gl_texture(GLenum internal, int w, int h, GLenum format, GLenum type, GLint filter);
int    sfex_gl_target(GLuint *fbo, GLuint tex, GLuint depth_stencil);

/* Everything requested so far ends up drawn in sfex_gl_vram. */
void sfex_gl_flush(void);
/* End of a shown frame: the depth buffer starts again. */
void sfex_gl_frame_shown(void);
/* Drawings should mark what can glow (3D and additive), for the bloom. */
void sfex_gl_want_glow(int on);

/* 16x16 tiles touched since the last time that area was shown. */
int  sfex_gl_dirty(int x, int y, int w, int h);
void sfex_gl_clean(int x, int y, int w, int h);
void sfex_gl_dirty_all(void);

int  sfex_gl_core_init(void);       /* with the context already active */
void sfex_gl_core_shutdown(void);
