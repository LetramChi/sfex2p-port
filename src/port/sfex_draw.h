/* sfex2p-port: quien dibuja. sfex_gpu.c traduce las ordenes del juego a estas funciones y las
 * hace OpenGL (sfex_gl.c) o la CPU (sfex_soft.c). La memoria de video tiene 1024 x 512 pixeles
 * de 15 bits y los dos la dejan igual, salvo la resolucion interna. */
#ifndef SFEX_DRAW_H
#define SFEX_DRAW_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define SFEX_GL_MAX_SCALE   32      /* sfex_gl.c la baja a lo que pueda la tarjeta */
#define SFEX_SOFT_MAX_SCALE 4

typedef struct SfexDraw {
    void (*init)(uint16_t *vram);
    void (*set_scale)(int scale);               /* resolucion interna: 1, 2, 3... */
    int  (*scale)(void);
    void (*set_filter)(int filter);             /* de texturas; la CPU no filtra */
    /* ajustes de las ordenes E1 a E6 */
    void (*set_semi)(int on, int mode);
    void (*set_mask)(int set, int check);
    void (*set_window)(uint32_t raw);
    void (*set_area)(int x0, int y0, int x1, int y1);
    void (*set_dither)(int on);
    /* PGXP, solo para el triangulo que sigue. NULL = no hay. */
    void (*set_exact)(const int32_t *x16, const int32_t *y16);   /* puntas en 16.16 */
    void (*set_q)(const float *q);              /* 1 / profundidad */
    void (*set_z)(const float *z);
    /* dibujos; los colores son de 15 bits y los de una textura, de 24 */
    void (*fill)(int x, int y, int w, int h, uint16_t color);
    void (*copy)(int sx, int sy, int dx, int dy, int w, int h);
    void (*triangle)(const int *x, const int *y, const uint16_t *color, int shaded);
    void (*tex_triangle)(const int *x, const int *y, const int *u, const int *v, const uint32_t *color,
                         uint16_t clut_x, uint16_t clut_y, uint16_t page, int raw);
    void (*rect)(int x, int y, int w, int h, uint16_t color);
    void (*tex_rect)(int x, int y, int w, int h, int u0, int v0, int u1, int v1, uint32_t color,
                     uint16_t clut_x, uint16_t clut_y, uint16_t page, int raw);
    void (*line)(int x0, int y0, uint16_t c0, int x1, int y1, uint16_t c1, int shaded);
    /* memoria de video */
    uint16_t (*read)(int x, int y);
    void (*put)(int x, int y, int w, int h, const uint16_t *pixels);
    void (*get_all)(uint16_t *pixels);
} SfexDraw;

extern const SfexDraw SFEX_DRAW_GL, SFEX_DRAW_SOFT;
extern const SfexDraw *sfex_draw;               /* el elegido */

/* --- la ventana con OpenGL (sfex_gl.c y sfex_gl_present.c) --- */
/* Filtro de texturas (set_filter). STABLE_WORLD: solo en el escenario y los personajes. */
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
void gl_renderer_present_vram(int disp_x, int disp_y, int w, int h, int linear,
                              int force_4_3);
void gl_renderer_set_display_aspect(int num, int den);
void gl_renderer_set_scanlines(int on, float strength);
void gl_renderer_set_pgxp_depth(int on);
void gl_renderer_set_texture_lod(int mode, int aniso);
void gl_renderer_set_dithering(int mode);
int  gl_renderer_dithering(void);
void gl_renderer_set_pgxp_color_perspective(int on);
void gl_renderer_set_pgxp_seam(int mode);
void gl_renderer_set_pgxp_depth_threshold(float sz);
int  gl_renderer_set_internal_scale_live(int scale);
int  gl_renderer_internal_scale_live_capable(void);
void gl_renderer_shutdown(void);

/* La pantalla que dejo la CPU, ampliada por su resolucion interna. */
void sfex_soft_picture(uint32_t *argb, int pitch, int x, int y, int w, int h);

#ifdef __cplusplus
}
#endif
#endif
