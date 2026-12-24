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
const PSXDrawDistanceClampSite *psx_draw_distance_clamp_find(uint32_t pc, uint32_t insn) { return NULL; }
int psx_draw_distance_set_clamp_sites(const PSXDrawDistanceClampSite *sites, int count) { return 0; }
int psx_mod_set_draw_distance_clamp(int enabled) { return 0; }

/* Resolucion automatica. */
void dynres_default_params(DynresParams *p) { if (p) memset(p, 0, sizeof *p); }
int dynres_force(DynresController *c, int level) { return 0; }
void dynres_hold(DynresController *c, double now_s, double tail_s) {}
void dynres_init(DynresController *c, const DynresParams *p, int floor_level, int ceiling, int level) {}
void dynres_note_step_cost(DynresController *c, double seconds) {}
int dynres_sample(DynresController *c, double now_s, const DynresSample *s) { return 0; }
double dynres_up_blocked_s(const DynresController *c, int level, double now_s) { return 0; }
void dynrt_arm_descent(DynrtController *c) {}
void dynrt_default_params(DynrtParams *p) { if (p) memset(p, 0, sizeof *p); }
int dynrt_force(DynrtController *c, int level) { return 0; }
void dynrt_hold(DynrtController *c, double now_s, double tail_s) {}
void dynrt_init(DynrtController *c, const DynrtParams *p, int floor_level, int ceiling, int level) {}
int dynrt_sample(DynrtController *c, double now_s, const DynrtSample *s) { return 0; }
double dynrt_up_blocked_s(const DynrtController *c, int level, double now_s) { return 0; }

/* Opciones en la memoria del juego. */
void game_options_configure(const char *state_path, const uint32_t *addrs, const uint8_t *sizes, const char *const *names, const int32_t *vmins, const int32_t *vmaxs, int count) {}
void game_options_save_now(void) {}

/* Medidores. */
void gpu_timeline_note(uint8_t kind, uint32_t a, uint32_t b) {}

/* Vulkan. */
uint64_t g_diag_vk_tex_flushes_total;
uint64_t g_diag_vk_wait_us_total;
int gpu_vk_onepass_live_set(int on, char *msg, size_t cap) { return 0; }
int gpu_vk_semi_batch_live_set(int on, char *msg, size_t cap) { return 0; }
int gpu_vk_texmix_live_set(int on, char *msg, size_t cap) { return 0; }
const GpuRenderBackend *vk_backend_get(void) { return NULL; }
void vk_renderer_geometry_alias(uint64_t from, uint64_t to) {}
uint64_t vk_renderer_geometry_output(void) { return 0; }
int vk_renderer_geometry_wait(uint64_t timeout_ns) { return 0; }
int vk_renderer_init_context(struct SDL_Window *win) { return 0; }
uint64_t vk_renderer_last_generated_version(void) { return 0; }
int vk_renderer_last_present_generated(void) { return 0; }
void vk_renderer_present_blank(void) {}
void vk_renderer_present_cpu(const uint32_t *pixels, int src_w, int src_h, int linear, int force_4_3) {}
int vk_renderer_present_geometry_extra(uint64_t version) { return 0; }
int vk_renderer_present_thread_live_set(int on, char *msg, size_t cap) { return 0; }
int vk_renderer_present_vram(int disp_x, int disp_y, int w, int h, int linear, int force_4_3) { return 0; }
int vk_renderer_present_wide(int disp_x, int disp_y, int disp_h, int linear) { return 0; }
void vk_renderer_restage_vram_after_savestate(void) {}
void vk_renderer_set_display_aspect(int num, int den) {}
void vk_renderer_set_present_mode(int mode) {}
void vk_renderer_set_present_target(uint64_t qpc_deadline) {}
void vk_renderer_set_refresh_hz(double hz) {}
void vk_renderer_shutdown(void) {}
void vk_renderer_sync_cpu(void) {}
int vk_renderer_ut_active(void) { return 0; }
int vk_renderer_ut_dump_request(int n, char *msg, size_t cap) { return 0; }
void vk_renderer_ut_note_guest_deadline(uint64_t deadline, uint64_t period_ticks) {}

/* Grabacion de controles para pruebas (las repeticiones son otra cosa). */
int g_input_replay_on;
void input_replay_init(void) {}
void input_replay_on_state_loaded(int slot, const char *path) {}
void input_replay_on_state_saved(int slot, const char *path) {}
int input_replay_playing(uint8_t *type) { return 0; }
int input_replay_recording(void) { return 0; }
void input_replay_set_quit_handler(void (*quit)(void)) {}
void input_replay_shutdown(void) {}
void latency_ring_frame_begin(void) {}
void latency_ring_mark(LatencyStage stage) {}
void latency_ring_restamp_input(void) {}
void latency_ring_set_backend(const char *name) {}
void latency_ring_set_present_mode(int mode) {}

/* Texturas de mods. */
int mod_texture_banks_begin_session(int session_owned) { return 1; }
void psx_mod_set_texture_bank_batching(int enabled) {}
void psx_mod_set_texture_bank_resolver(PSXModTextureBankResolver resolver) {}

/* Captura de cuadros y sonido por linea de comandos. */
int psx_capture_active(void) { return 0; }
void psx_capture_audio(const int16_t *stereo, uint32_t frames) {}
void psx_capture_begin(void) {}
int psx_capture_failed(void) { return 0; }
void psx_capture_finish(void) {}
int psx_capture_input(int *p1, int *p2) { return 0; }
const char *psx_capture_load_state_path(void) { return NULL; }
int psx_capture_parse_arg(int argc, char **argv, int *i) { return 0; }
int psx_capture_requested(void) { return 0; }
void psx_capture_size(int *w, int *h) { if (w) *w = 0; if (h) *h = 0; }
void psx_capture_store_frame(const uint8_t *rgb_top_down, int w, int h) {}
int psx_capture_vblank(void) { return 0; }
int psx_capture_wants_readback(void) { return 0; }

/* Segunda pasada de la escena. */
int psx_mod_local_view_scope(void) { return 0; }
void render_pass_get_stats(RenderPassStats *out) { if (out) memset(out, 0, sizeof *out); }
int render_pass_mmio_read_allowed(uint32_t phys, uint32_t width) { return 1; }
void render_pass_reset_session(void) {}
void render_stereo_get_stats(RenderStereoStats *out) { if (out) memset(out, 0, sizeof *out); }
int render_pass_store_to(const RenderPassStoreTarget *t, uint32_t addr, uint32_t val, uint32_t width) { return -1; }

/* Hilo de dibujo. */
void rt_acquire(const char *reason) {}
void rt_get_stats(RtStats *out) { if (out) memset(out, 0, sizeof *out); }
int rt_held(void) { return 0; }
void rt_kick(void) {}
uint64_t rt_now_ns(void) { return 0; }
void rt_release(void) {}

/* --- retroceder jugando ---------------------------------------------------- */
#include "gpu_vram_dirty.h"
#include "psx_rewind.h"
const PsxNetbenchHooks* g_psx_netbench;
void  psx_rewind_configure(uint32_t kernel, uint32_t entry) { if (g_psx_netbench && g_psx_netbench->configure) g_psx_netbench->configure(kernel, entry); }
void  psx_rewind_set_depth(uint32_t n) { (void)n; }
void  psx_rewind_set_interval(uint32_t n) { (void)n; }
void  psx_rewind_set_enabled(int on) { (void)on; }
void  psx_rewind_set_title_blocked(int blocked) { (void)blocked; }
int   psx_rewind_title_blocked(void) { return 0; }
void  psx_rewind_shutdown(void) {}
uint32_t psx_rewind_discard_history(void) { return 0; }
int   psx_rewind_is_open(void) { return 0; }
int   psx_rewind_needs_present(void) { return 0; }
void  psx_rewind_note_frame(void) {}
int   psx_rewind_toggle(void) { return 0; }
void  psx_rewind_nav_held(int left, int right, int ok, int back, uint32_t now) { (void)left; (void)right; (void)ok; (void)back; (void)now; }
void  psx_rewind_present_tick(uint32_t now) { (void)now; }
int   psx_rewind_overlay_image(const uint32_t** px, int* w, int* h) { (void)px; (void)w; (void)h; return 0; }
float psx_rewind_slide(void) { return 0.0f; }
int  g_psx_vram_dirty_tracking;
void gpu_vram_dirty_mark_row_impl(uint32_t y) { (void)y; }
void gpu_vram_dirty_mark_rect(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
void gpu_vram_dirty_mark_all(void) {}
