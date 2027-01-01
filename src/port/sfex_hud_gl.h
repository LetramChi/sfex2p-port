/* sfex_hud_gl.h - the port's own HUD layer (OpenGL). */
#ifndef SFEX_HUD_GL_H
#define SFEX_HUD_GL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    SFEX_HUD_LAYER_LEFT = 0,    /* panel P1 */
    SFEX_HUD_LAYER_RIGHT = 1,   /* panel P2 */
    SFEX_HUD_LAYER_BAND = 2,    /* bottom strip (information line) */
    SFEX_HUD_LAYER_METER = 3,   /* frame meter, over the picture */
    SFEX_HUD_LAYER_DIALOG = 4,  /* exit dialog, on top of everything */
    SFEX_HUD_LAYER_NOTE = 5,    /* "Loading..." on opening (x = -2: corner) */
    SFEX_HUD_LAYERS = 6
};

/* Main thread: publishes an RGBA layer. If x == -2 it goes at the bottom right of
 * the 4:3 picture (message), with a whole-number scale; if x < 0, centered with a whole-number
 * scale (dialog); if not, it is drawn in the rect (x, y, dw, dh) in window
 * pixels. The image is copied only if version or size changed. */
void sfex_hud_layer_publish(int layer, int visible, const uint8_t* rgba, int w, int h,
                            uint32_t version, int x, int y, int dw, int dh);

/* Spheres of the hit test over the picture, under the layers (sfex_boxes.h); rows: how many of the game's
 * 240 the picture shows, from the first one. n = 0: none. */
struct SfexBox;
void sfex_hud_boxes_publish(const struct SfexBox* boxes, int n, int rows);

/* Shortcut for the exit dialog. */
void sfex_hud_publish(int visible);

/* Last size of the drawing area (pixels) seen by the GL thread; 0 if no
 * frame has been drawn yet. */
void sfex_hud_drawable(int* w, int* h);

/* The game's SDL window (SDL_Window*), or NULL if not known yet. */
void* sfex_hud_window(void);

/* How many frames have been presented (goes up on each present of the GL thread). */
unsigned sfex_hud_present_count(void);

/* Callback for psx_host_set_hud_draw_cb (GL thread). */
void sfex_hud_draw(int width, int height, void* ctx);

#ifdef __cplusplus
}
#endif

#endif
