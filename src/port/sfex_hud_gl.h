/* sfex_hud_gl.h - capa HUD propia del port (OpenGL). */
#ifndef SFEX_HUD_GL_H
#define SFEX_HUD_GL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    SFEX_HUD_LAYER_LEFT = 0,    /* panel P1 */
    SFEX_HUD_LAYER_RIGHT = 1,   /* panel P2 */
    SFEX_HUD_LAYER_BAND = 2,    /* franja inferior (linea de informacion) */
    SFEX_HUD_LAYER_METER = 3,   /* medidor de cuadros, sobre la imagen */
    SFEX_HUD_LAYER_DIALOG = 4,  /* dialogo de salida, encima de todo */
    SFEX_HUD_LAYER_NOTE = 5,    /* "Loading..." al abrir (x = -2: esquina) */
    SFEX_HUD_LAYERS = 6
};

/* Hilo principal: publica una capa RGBA. Si x == -2 va abajo a la derecha de
 * la imagen 4:3 (aviso), con escala entera; si x < 0, centrada con escala
 * entera (dialogo); si no, se dibuja en el rect (x, y, dw, dh) en pixeles de
 * la ventana. La imagen se copia solo si cambio version o tamano. */
void sfex_hud_layer_publish(int layer, int visible, const uint8_t* rgba, int w, int h,
                            uint32_t version, int x, int y, int dw, int dh);

/* Atajo para el dialogo de salida. */
void sfex_hud_publish(int visible);

/* Ultimo tamano del area de dibujo (pixeles) visto por el hilo GL; 0 si aun
 * no se dibujo ningun cuadro. */
void sfex_hud_drawable(int* w, int* h);

/* Ventana SDL del juego (SDL_Window*), o NULL si aun no se conoce. */
void* sfex_hud_window(void);

/* Cuantos cuadros se han presentado (sube en cada present del hilo GL). */
unsigned sfex_hud_present_count(void);

/* Callback para psx_host_set_hud_draw_cb (hilo GL). */
void sfex_hud_draw(int width, int height, void* ctx);

#ifdef __cplusplus
}
#endif

#endif
