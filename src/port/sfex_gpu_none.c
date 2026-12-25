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
void gpu_ws_set_adaptive_backdrop_preload(int enabled) { (void)enabled; }
void gpu_ws_set_gte_sxy_tracking(int on) { (void)on; }
void gpu_ws_set_manual_view_anchor(int enabled, int shift) { (void)enabled; (void)shift; }
void gpu_ws_set_native_scene_predicate(int (*predicate)(void)) { (void)predicate; }
void gpu_ws_tag_feedback_rect(uint32_t prim) { (void)prim; }
void gpu_ws_tag_hud_prim(uint32_t prim, int anchor) { (void)prim; (void)anchor; }
void gpu_ws_tag_hud_prim_projected(uint32_t prim, int anchor) { (void)prim; (void)anchor; }
void gpu_ws_tag_hud_primitive(uint32_t primitive, int edge) { (void)primitive; (void)edge; }
void gpu_ws_tag_radial_screen_mask_quad(uint32_t prim, float scale) { (void)prim; (void)scale; }
void gpu_ws_tag_reveal_edge_quad(uint32_t prim, int edges) { (void)prim; (void)edges; }
void gpu_ws_tag_screen_mask_quad(uint32_t prim) { (void)prim; }
void gpu_ws_tag_world_primitive(uint32_t primitive, int is_world) { (void)primitive; (void)is_world; }

/* --- consultas --- */
int gpu_ws_configured_x_reveal(void) { return 0; }
int gpu_ws_gte_sxy_recent(int32_t x, int32_t y) { (void)x; (void)y; return 0; }
int gpu_ws_local_split_source_width(void) { return 0; }
int gpu_ws_netplay_local_viewport_base_x(void) { return 0; }
int gpu_ws_netplay_local_viewport_width(void) { return 0; }
int psx_ws_prim_in_backdrop(void) { return 0; }
int psx_ws_x_margin(void) { return 0; }
int ws_nw_extra(void) { return 0; }
