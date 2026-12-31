/* sfex2p-port: who draws. sfex_gpu.c translates the game's commands to these functions and they are
 * done by OpenGL (sfex_gl.c) or the CPU (sfex_soft.c). Video memory has 1024 x 512 pixels
 * of 15 bits and both leave it the same, except for the internal resolution. */
#ifndef SFEX_DRAW_H
#define SFEX_DRAW_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define SFEX_GL_MAX_SCALE   32      /* sfex_gl.c lowers it to what the card can do */
#define SFEX_SOFT_MAX_SCALE 4

typedef struct SfexDraw {
    void (*init)(uint16_t *vram);
    void (*set_scale)(int scale);               /* internal resolution: 1, 2, 3... */
    int  (*scale)(void);
    void (*set_filter)(int filter);             /* of textures; the CPU does not filter */
    /* settings of commands E1 to E6 */
    void (*set_semi)(int on, int mode);
    void (*set_mask)(int set, int check);
    void (*set_window)(uint32_t raw);
    void (*set_area)(int x0, int y0, int x1, int y1);
    void (*set_dither)(int on);
    /* PGXP, only for the next triangle. NULL = none. */
    void (*set_exact)(const int32_t *x16, const int32_t *y16);   /* corners in 16.16 */
    void (*set_q)(const float *q);              /* 1 / depth */
    void (*set_z)(const float *z);
    /* drawings; colors are 15-bit and those of a texture, 24 */
    void (*fill)(int x, int y, int w, int h, uint16_t color);
    void (*copy)(int sx, int sy, int dx, int dy, int w, int h);
    void (*triangle)(const int *x, const int *y, const uint16_t *color, int shaded);
    void (*tex_triangle)(const int *x, const int *y, const int *u, const int *v, const uint32_t *color,
                         uint16_t clut_x, uint16_t clut_y, uint16_t page, int raw);
    void (*rect)(int x, int y, int w, int h, uint16_t color);
    void (*tex_rect)(int x, int y, int w, int h, int u0, int v0, int u1, int v1, uint32_t color,
                     uint16_t clut_x, uint16_t clut_y, uint16_t page, int raw);
    void (*line)(int x0, int y0, uint16_t c0, int x1, int y1, uint16_t c1, int shaded);
    /* video memory */
    uint16_t (*read)(int x, int y);
    void (*put)(int x, int y, int w, int h, const uint16_t *pixels);
    void (*get_all)(uint16_t *pixels);
} SfexDraw;

extern const SfexDraw SFEX_DRAW_GL, SFEX_DRAW_SOFT;
extern const SfexDraw *sfex_draw;               /* the chosen one */

/* --- the window with OpenGL (sfex_gl.c and sfex_gl_present.c) --- */
/* Texture filter (set_filter). STABLE_WORLD: only on the stage and the characters. */
#define PSX_TEXTURE_FILTER_NEAREST      0
#define PSX_TEXTURE_FILTER_BILINEAR     1
#define PSX_TEXTURE_FILTER_STABLE_WORLD 2
#define PSX_TEXTURE_FILTER_XBR          3
struct SDL_Window;
int  gl_renderer_init_context(struct SDL_Window *win);
void gl_renderer_set_swap_interval(int interval);
int  gl_renderer_set_bezel(const void *rgba, int w, int h);
void gl_renderer_set_present_shift_y(int rows);
void gl_renderer_set_picture_aspect(int num, int den);
void gl_renderer_set_osd_in_game(int on);
void gl_renderer_set_osd_in_band(int on);
enum { GL_POST_AA_OFF = 0, GL_POST_AA_FXAA = 1, GL_POST_AA_FXAA_HQ = 2 };
void  gl_renderer_set_bloom(float strength);
int  gl_renderer_set_post_aa(int mode);
void gl_renderer_present_blank(void);
int gl_renderer_present_hold_last(void);
void gl_renderer_flush_cpu_uploads(void);
void gl_renderer_invalidate_present(void);
void gl_renderer_restage_vram_after_savestate(void);
void gl_renderer_present_vram(int disp_x, int disp_y, int w, int h, int linear);
void gl_renderer_set_display_aspect(int num, int den);
void gl_renderer_set_scanlines(int on, float strength);
void gl_renderer_set_crt(int on);
void gl_renderer_show_again(int linear);
void gl_renderer_set_pgxp_depth(int on);
void gl_renderer_set_texture_lod(int mode, int aniso);
void gl_renderer_set_dithering(int mode);
void gl_renderer_set_pgxp_color_perspective(int on);
void gl_renderer_set_pgxp_seam(int mode);
void gl_renderer_set_pgxp_depth_threshold(float sz);
int  gl_renderer_set_internal_scale_live(int scale);
int  gl_renderer_internal_scale_live_capable(void);
void gl_renderer_shutdown(void);

/* The screen the CPU left, enlarged by its internal resolution. */
void sfex_soft_picture(uint32_t *argb, int pitch, int x, int y, int w, int h);

#ifdef __cplusplus
}
#endif
#endif
