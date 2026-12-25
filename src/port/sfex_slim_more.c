/* sfex2p-port: segunda tanda de lo que se quita de psxrecomp (la primera, en
 * sfex_slim.c; ver docs/NATIVO.md, "Base del programa"). CMakeLists.txt saca del
 * build los archivos y aqui queda la respuesta "apagado" de cada uno:
 *
 *   gpu_vk_renderer.c          dibujo con Vulkan
 *   render_thread.c            dibujar en otro hilo
 *   render_pass*.c, stereo_shed_policy.c   dibujar la escena dos veces (estereo)
 *   dynamic_resolution.c       "Automatic resolution"
 *   draw_distance.c, ws_*.c    distancia de dibujo y pantalla ancha
 *   mod_texture_banks.c, native_text.cpp, mod_media.cpp, mod_resident.cpp
 *                              reemplazos de texturas, textos y archivos de mods
 *   psx_capture.c, input_replay*.c, gpu_render_record.c   grabaciones de prueba
 *   latency_ring.c, gpu_timeline.c, host_vblank.c, guest_tty.c   medidores
 *   game_options.c             opciones leidas de la memoria del juego
 *   color_lut.c, static_code_validity.c, stub_interpreter.c   sin uso
 *   psx_rewind.c   retroceder jugando; sus ganchos de medicion los usa sfex_netbench.c
 *   gpu_vram_dirty.c   que filas de la imagen cambiaron, para copiar menos */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "draw_distance.h"
#include "dynamic_resolution.h"
#include "game_options.h"
#include "gpu_render.h"
#include "gpu_timeline.h"
#include "gpu_vk_renderer.h"
#include "input_replay.h"
#include "latency_ring.h"
#include "mod_plugins.h"
#include "mod_texture_banks.h"
#include "psx_capture.h"
#include "render_pass.h"
#include "render_pass_plan.h"
#include "render_thread.h"

#pragma GCC diagnostic ignored "-Wunused-parameter"

/* Distancia de dibujo. */
int g_psx_draw_distance_clamp_live;

/* Resolucion automatica. */

/* Opciones en la memoria del juego. */
void game_options_save_now(void) {}

/* Medidores. */

/* Vulkan. */
uint64_t g_diag_vk_tex_flushes_total;
uint64_t g_diag_vk_wait_us_total;
const GpuRenderBackend *vk_backend_get(void) { return NULL; }

/* Grabacion de controles para pruebas (las repeticiones son otra cosa). */
int g_input_replay_on;
void latency_ring_set_present_mode(int mode) {}

/* Texturas de mods. */

/* Captura de cuadros y sonido por linea de comandos. */
int psx_capture_active(void) { return 0; }
void psx_capture_store_frame(const uint8_t *rgb_top_down, int w, int h) {}
int psx_capture_wants_readback(void) { return 0; }

/* Segunda pasada de la escena. */
int psx_mod_local_view_scope(void) { return 0; }

/* Hilo de dibujo. */

/* --- retroceder jugando ---------------------------------------------------- */
#include "gpu_vram_dirty.h"
#include "psx_rewind.h"
const PsxNetbenchHooks* g_psx_netbench;
void  psx_rewind_configure(uint32_t kernel, uint32_t entry) { if (g_psx_netbench && g_psx_netbench->configure) g_psx_netbench->configure(kernel, entry); }
int   psx_rewind_title_blocked(void) { return 0; }
uint32_t psx_rewind_discard_history(void) { return 0; }
int   psx_rewind_is_open(void) { return 0; }
int   psx_rewind_needs_present(void) { return 0; }
void  psx_rewind_present_tick(uint32_t now) { (void)now; }
int   psx_rewind_overlay_image(const uint32_t** px, int* w, int* h) { (void)px; (void)w; (void)h; return 0; }
float psx_rewind_slide(void) { return 0.0f; }
int  g_psx_vram_dirty_tracking;
void gpu_vram_dirty_mark_row_impl(uint32_t y) { (void)y; }
void gpu_vram_dirty_mark_rect(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
void gpu_vram_dirty_mark_all(void) {}
