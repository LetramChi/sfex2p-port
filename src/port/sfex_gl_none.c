/* Lo que main.cpp y otras partes de psxrecomp le piden al dibujo con OpenGL y
 * este juego no usa. Cada una contesta "no hay" o no hace nada. Se va con la
 * base del programa (docs/NATIVO.md, etapa 6). */
#include <string.h>

#include "gpu_gl_renderer.h"
#include "mod_plugins.h"
#include "presentation_gpu.h"

#pragma GCC diagnostic ignored "-Wunused-parameter"

/* Solo la llama el codigo de Windows, para esquivar un problema de VSync al
 * dibujar en otro hilo. */

int g_ws_bd_stretch_on, g_ws_bd_stretch_pct;

/* El juego entero en una ventana mas ancha (native wide), que este port no usa. */

/* Dibujar en otro hilo y mostrar en otro mas. */

/* Cuadros inventados entre los del juego. */

/* Resolucion automatica. */
void gl_renderer_set_dynamic_resolution(int on) {}

/* Dibujar la escena dos veces: estereo, realidad virtual, dos vistas. */

/* Texturas y colores de reemplazo, video de peliculas, efectos externos. */
void gl_renderer_set_texture_window_batching(int on) {}
