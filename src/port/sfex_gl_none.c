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
int gl_renderer_vendor_is_nvidia(void) { return 0; }

int g_ws_bd_stretch_on, g_ws_bd_stretch_pct;

/* El juego entero en una ventana mas ancha (native wide), que este port no usa. */
void gl_renderer_draw_projected_triangle(const PSXProjectedVertex vertices[3], uint16_t texpage, uint16_t clut_x, uint16_t clut_y, int raw, int semi, int perspective) {}
int gl_renderer_fit_wide_aspect(int disp_w, int *num, int *den) { return 0; }
void gl_renderer_note_wide_triangle_recovery(int enabled) {}
int gl_renderer_present_wide_fbo(int disp_x, int disp_y, int disp_h, int linear) { return 0; }
int gl_renderer_projective_supported(void) { return 0; }
void gl_renderer_set_wide_fast(int on) {}

/* Dibujar en otro hilo y mostrar en otro mas. */
void gl_renderer_host_ledger(GlHostLedger *out) { if (out) memset(out, 0, sizeof *out); }
void gl_renderer_invalidate_display_rate(void) {}
int gl_renderer_native_present_phase(uint64_t *phase_ns, uint64_t *period_ns, uint64_t *seq) { return 0; }
int gl_renderer_render_thread_active(void) { return 0; }
void gl_renderer_render_thread_costs(GlRthCosts *out) { if (out) memset(out, 0, sizeof *out); }
void gl_renderer_render_thread_frame_boundary(void) {}
void gl_renderer_render_thread_measure(int on) {}
int gl_renderer_render_thread_start(int max_frames) { return 0; }
void gl_renderer_render_thread_stop(void) {}
void gl_renderer_set_display_rate_timing(uint64_t midpoint_ns, uint64_t native_ns, uint64_t display_interval_ns) {}
void gl_renderer_set_present_deadline(uint64_t deadline_ns) {}
void gl_renderer_set_present_thread(int on, int slots) {}
int psx_presentation_gpu_display_rate_requested(void) { return 0; }
int psx_presentation_vk_available(void) { return 0; }
uint64_t psx_presentation_vk_prepare(double alpha) { return 0; }

/* Cuadros inventados entre los del juego. */
void gl_renderer_frame_gen_configure(double refresh_hz, double guest_hz) {}
void gl_renderer_frame_gen_costs(uint64_t *generated, uint64_t *measured, uint64_t *cost_ns) { if (generated) memset(generated, 0, sizeof *generated); if (measured) memset(measured, 0, sizeof *measured); if (cost_ns) memset(cost_ns, 0, sizeof *cost_ns); }
void gl_renderer_frame_gen_counts(uint64_t *generated, uint64_t *real_presents) { if (generated) memset(generated, 0, sizeof *generated); if (real_presents) memset(real_presents, 0, sizeof *real_presents); }
void gl_renderer_frame_gen_hold(GlFgHold kind, double secs) {}
int gl_renderer_interpolation_owns_cadence(void) { return 0; }
void gl_renderer_set_frame_generation(int on) {}
void gl_renderer_set_frame_generation_method(int method) {}
void gl_renderer_set_interpolation(int enabled, double host_hz, double target_hz, double source_hz, int blend_mode) {}
void gl_renderer_set_interpolation_source(int source) {}
void gl_renderer_set_interpolation_suspended(int suspended) {}

/* Resolucion automatica. */
int gl_renderer_dynamic_resolution_ceiling(void) { return 0; }
void gl_renderer_dynres_stats(GlDynresStats *out) { if (out) memset(out, 0, sizeof *out); }
void gl_renderer_set_dynamic_resolution(int on) {}
int gl_renderer_step_internal_scale_now(int scale) { return 0; }

/* Dibujar la escena dos veces: estereo, realidad virtual, dos vistas. */
int gl_renderer_local_pair_begin(int x, int y, int w, int h, int reuse_backup) { return 0; }
int gl_renderer_local_pair_presentation_active(void) { return 0; }
int gl_renderer_local_pair_set_presentation(int layout) { return 0; }
uint32_t gl_renderer_local_pair_unavailable(void) { return PSX_MOD_RENDER_PASS_BACKEND; }
int gl_renderer_local_view_begin(int x, int y, int w, int h) { return 0; }
int gl_renderer_local_view_end(int keep) { return 0; }
uint32_t gl_renderer_local_view_unavailable(void) { return PSX_MOD_RENDER_PASS_BACKEND; }
int gl_renderer_pass_begin(int x, int y, int w, int h, int open_gen, uint32_t period_vblanks, int reuse_backup) { return 0; }
void gl_renderer_pass_begin_diag(GLRenderPassBeginDiag *out) { if (out) memset(out, 0, sizeof *out); }
void gl_renderer_pass_end(uint32_t alpha_q16, int keep) {}
uint32_t gl_renderer_pass_leaks(void) { return 0; }
void gl_renderer_pass_note_cost(uint64_t ticks) {}
void gl_renderer_pass_service_presents(void) {}
void gl_renderer_pass_set_flip_shown(int shown) {}
uint32_t gl_renderer_pass_unavailable(void) { return PSX_MOD_RENDER_PASS_BACKEND; }
int gl_renderer_pass_verify_vram(void) { return 0; }
uint64_t gl_renderer_perf_frequency(void) { return 0; }
int gl_renderer_perf_latest_gpu(double *scene_ms, double *present_ms, uint32_t *age_frames) { return 0; }
uint64_t gl_renderer_perf_ticks(void) { return 0; }
void gl_renderer_scene_prim_counts(uint64_t *prims, uint64_t *textured) { if (prims) memset(prims, 0, sizeof *prims); if (textured) memset(textured, 0, sizeof *textured); }
int gl_renderer_stereo_begin(int x, int y, int w, int h, int reuse_backup) { return 0; }
int gl_renderer_stereo_end(uint32_t eye, int keep) { return 0; }
void gl_renderer_stereo_parked_cancel(uint64_t lease) {}
int gl_renderer_stereo_parked_publish(uint64_t lease,uint64_t pair_id, uint64_t guest_cycle,const int32_t view[2][3]) { return 0; }
int gl_renderer_stereo_publish(uint64_t pair_id, uint64_t guest_cycle, const int32_t eye_view[2][3]) { return 0; }
void gl_renderer_stereo_reset(void) {}
int gl_renderer_stereo_set_presentation(uint32_t mode) { return 0; }
uint64_t gl_renderer_stereo_stage_park(void) { return 0; }
int gl_renderer_stereo_stage_readback_pair(uint32_t width,uint32_t height,uint8_t *rgba) { return 0; }
void gl_renderer_stereo_stage_reset(void) {}
uint32_t gl_renderer_stereo_unavailable(void) { return PSX_MOD_RENDER_PASS_BACKEND; }

/* Texturas y colores de reemplazo, video de peliculas, efectos externos. */
void gl_renderer_forget_texture_bank_range(uint16_t first, uint32_t count) {}
void gl_renderer_note_present_depth24(int d24) {}
void gl_renderer_runtime_diag(uint64_t out[6]) { memset(out, 0, 6 * sizeof *out); }
int gl_renderer_select_texture_bank(uint16_t id) { return 0; }
int gl_renderer_select_texture_bank_live_clut(uint16_t id) { return 0; }
void gl_renderer_set_accurate_blending(int on) {}
void gl_renderer_set_fmv_chroma_smoothing(int on) {}
void gl_renderer_set_fmv_filter(int cfg_value) {}
void gl_renderer_set_post_shader(const char *path) {}
void gl_renderer_set_texture_window_batching(int on) {}
void gl_renderer_swap_timing_json(char *out, int cap) { if (out && cap > 0) out[0] = 0; }
int gl_renderer_texture_banks_supported(void) { return 0; }
