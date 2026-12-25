/* sfex_gpu_none.c - lo de gpu.c que este port no usa.
 *
 * psxrecomp consulta y configura por aqui su pantalla ancha (mover el HUD, ampliar los
 * margenes de cada juego), las peliculas de 24 bits y la vista por jugador. Nada de eso
 * existe en este juego: configurar no hace nada y cada consulta responde "sin cambios".
 * Se va junto con la base de psxrecomp (docs/NATIVO.md, etapa 6). */
#include "gpu.h"

#include "cpu_state.h"
#include "mod_plugins.h"

int      g_psx_ws_sxy_cull_n, g_ws_bd_from_interp, g_ws_tex_edge_pct;
uint32_t g_ws_backdrop_lo, g_ws_backdrop_hi;

/* --- ajustes --- */

/* --- consultas --- */
int gpu_ws_local_split_source_width(void) { return 0; }
int gpu_ws_netplay_local_viewport_base_x(void) { return 0; }
int gpu_ws_netplay_local_viewport_width(void) { return 0; }
int psx_ws_prim_in_backdrop(void) { return 0; }
int ws_nw_extra(void) { return 0; }
