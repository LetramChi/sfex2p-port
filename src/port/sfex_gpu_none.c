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
void gpu_depth24_on_savestate_loaded(void) {}
void gpu_depth24_upload_span_reset(void) {}
void gpu_pass_checkpoint_restore(void) {}
void gpu_render_projective_end(void) {}
void gpu_set_gp0_linked_list_node(uint32_t addr, uint32_t word_count) { (void)addr; (void)word_count; }
void gpu_set_screen_kind(int kind) { (void)kind; }
void gpu_ws_begin_linked_list(void) {}
void gpu_ws_bg2d_configure(uint32_t layer_base, uint32_t ring_base, uint32_t map_size_addr, uint32_t
    layer_stride_addr, uint32_t ring_cols, uint32_t layer_count, uint32_t layer_struct_stride, uint32_t
    packet_cap) { (void)layer_base; (void)ring_base; (void)map_size_addr; (void)layer_stride_addr;
    (void)ring_cols; (void)layer_count; (void)layer_struct_stride; (void)packet_cap; }
void gpu_ws_configure(int aspect_num, int aspect_den, uint32_t sprite_anchor_addr, int hud_sprt_squash, int
    mode) { (void)aspect_num; (void)aspect_den; (void)sprite_anchor_addr; (void)hud_sprt_squash; (void)mode; }
void gpu_ws_end_linked_list(void) {}
void gpu_ws_native_list_begin(void) {}
void gpu_ws_native_list_end(void) {}
void gpu_ws_native_list_node(uint32_t addr, uint32_t header, const uint32_t *payload) { (void)addr;
    (void)header; (void)payload; }
void gpu_ws_note_gte_sxy(int32_t x, int32_t y) { (void)x; (void)y; }
void gpu_ws_prepass_linked_list(uint32_t start_addr) { (void)start_addr; }
void gpu_ws_restore_linked_list_rank(uint32_t rank) { (void)rank; }
void gpu_ws_set_activation_guard_pixels(int pixels) { (void)pixels; }
void gpu_ws_set_adaptive_backdrop_preload(int enabled) { (void)enabled; }
void gpu_ws_set_angle_sites(const uint32_t *addresses, const uint32_t *expected, int nsites) { (void)addresses;
    (void)expected; (void)nsites; }
void gpu_ws_set_aspect_cone(const uint32_t *addresses, const uint32_t *expected, const uint32_t
    *cosine_thresholds, const uint32_t *object_regs, const uint32_t *x_regs, const uint32_t *z_regs, const
    uint32_t *y_regs, const uint32_t *queue_guards, int nsites, uint32_t forward_addr, const uint32_t
    forward_offsets[3], uint32_t object_type_offset, uint32_t hysteresis_pixels, uint32_t queue_reserve, const
    uint32_t queue_count_addrs[3], const uint32_t queue_capacities[3], const uint32_t queue_type_masks[3]) {
    (void)addresses; (void)expected; (void)cosine_thresholds; (void)object_regs; (void)x_regs; (void)z_regs;
    (void)y_regs; (void)queue_guards; (void)nsites; (void)forward_addr; (void)forward_offsets;
    (void)object_type_offset; (void)hysteresis_pixels; (void)queue_reserve; (void)queue_count_addrs;
    (void)queue_capacities; (void)queue_type_masks; }
void gpu_ws_set_auto_hooks(int cull_on, int backdrop_on) { (void)cull_on; (void)backdrop_on; }
void gpu_ws_set_auto_ui_in_place(int on) { (void)on; }
void gpu_ws_set_auto_ui_proportional(int on) { (void)on; }
void gpu_ws_set_auto_ui_squash(int on) { (void)on; }
void gpu_ws_set_bias_lower_cull_sites(const uint32_t *sites, int nsites) { (void)sites; (void)nsites; }
void gpu_ws_set_branch_cull_sites(const uint32_t *bltz, int nbltz, const uint32_t *bgez, int nbgez, const
    uint32_t *keep, int nkeep) { (void)bltz; (void)nbltz; (void)bgez; (void)nbgez; (void)keep; (void)nkeep; }
void gpu_ws_set_clear_reveal(int on) { (void)on; }
void gpu_ws_set_clip_edge_x_load_sites(const uint32_t *sites, int nsites, uint32_t width) { (void)sites;
    (void)nsites; (void)width; }
void gpu_ws_set_cull_guard_pixels(int pixels) { (void)pixels; }
void gpu_ws_set_cull_imms(const uint32_t *w, int nw, const uint32_t *h, int nh) { (void)w; (void)nw; (void)h;
    (void)nh; }
void gpu_ws_set_cull_keep_sites(const uint32_t *addresses, const uint32_t *expected, const uint32_t *results,
    int nsites) { (void)addresses; (void)expected; (void)results; (void)nsites; }
void gpu_ws_set_cull_scale_sites(const uint32_t *addresses, const uint32_t *expected, const uint32_t *operands,
    const uint32_t *half_extents, int nsites) { (void)addresses; (void)expected; (void)operands;
    (void)half_extents; (void)nsites; }
void gpu_ws_set_cull_screen_x_sites(const uint32_t *sites, int nsites) { (void)sites; (void)nsites; }
void gpu_ws_set_depth_cull_sites(const uint32_t *sites, int nsites) { (void)sites; (void)nsites; }
void gpu_ws_set_explicit_cull_sites(const uint32_t *bias, int nbias, const uint32_t *slti, int nslti, const
    uint32_t *range, int nrange) { (void)bias; (void)nbias; (void)slti; (void)nslti; (void)range; (void)nrange;
    }
void gpu_ws_set_full_2d(int on) { (void)on; }
void gpu_ws_set_gameplay_state_gate(uint32_t addr, const uint32_t *values, int nvalues) { (void)addr;
    (void)values; (void)nvalues; }
void gpu_ws_set_gte_game_mode(int on) { (void)on; }
void gpu_ws_set_gte_sxy_tracking(int on) { (void)on; }
void gpu_ws_set_local_view_only(int on) { (void)on; }
void gpu_ws_set_local_view_scope(int on) { (void)on; }
void gpu_ws_set_local_viewport_native_wide(int enabled) { (void)enabled; }
void gpu_ws_set_local_viewport_state_gate(uint32_t addr, const uint32_t *values, int nvalues) { (void)addr;
    (void)values; (void)nvalues; }
void gpu_ws_set_local_viewport_width_sites(const uint32_t *sites, int count) { (void)sites; (void)count; }
void gpu_ws_set_manual_view_anchor(int enabled, int shift) { (void)enabled; (void)shift; }
void gpu_ws_set_masked_reject_sites(const uint32_t *addresses, const uint32_t *expected, const uint32_t *masks,
    int count) { (void)addresses; (void)expected; (void)masks; (void)count; }
void gpu_ws_set_native_scene_predicate(int (*predicate)(void)) { (void)predicate; }
void gpu_ws_set_negsub_cull_sites(const uint32_t *sites, int nsites) { (void)sites; (void)nsites; }
void gpu_ws_set_netplay_local_viewport(int enabled, int slot) { (void)enabled; (void)slot; }
void gpu_ws_set_nw_backdrop(int on) { (void)on; }
void gpu_ws_set_nw_flat_backdrop(int on) { (void)on; }
void gpu_ws_set_nw_hud_corners(int on) { (void)on; }
void gpu_ws_set_nw_left_hud_packet_range(uint32_t lo, uint32_t hi) { (void)lo; (void)hi; }
void gpu_ws_set_nw_phase_backdrop(int on) { (void)on; }
void gpu_ws_set_nw_textured_edges(int on, int scale_pct) { (void)on; (void)scale_pct; }
void gpu_ws_set_packed_x_sites(const uint32_t *addresses, const uint32_t *expected, int count) {
    (void)addresses; (void)expected; (void)count; }
void gpu_ws_set_plane_nx_sites(const uint32_t *sites, int nsites) { (void)sites; (void)nsites; }
void gpu_ws_set_precise_nclip(int on) { (void)on; }
void gpu_ws_set_signed_x_bound_sites(const uint32_t *addresses, const uint32_t *expected, int count) {
    (void)addresses; (void)expected; (void)count; }
void gpu_ws_set_slti_lower_cull_sites(const uint32_t *sites, int nsites) { (void)sites; (void)nsites; }
void gpu_ws_set_sxy_cull_sites(const uint32_t *vertices, const uint32_t *fold_addresses, const uint32_t
    *fold_expected, const uint32_t *vertex_regs, const uint32_t *consumer_addresses, const uint32_t
    *consumer_expected, int nsites) { (void)vertices; (void)fold_addresses; (void)fold_expected;
    (void)vertex_regs; (void)consumer_addresses; (void)consumer_expected; (void)nsites; }
void gpu_ws_set_vxrange_cull_sites(const uint32_t *sites, int nsites) { (void)sites; (void)nsites; }
void gpu_ws_set_xclip_load_sites(const uint32_t *sites, int nsites) { (void)sites; (void)nsites; }
void gpu_ws_tag_feedback_rect(uint32_t prim) { (void)prim; }
void gpu_ws_tag_hud_prim(uint32_t prim, int anchor) { (void)prim; (void)anchor; }
void gpu_ws_tag_hud_prim_projected(uint32_t prim, int anchor) { (void)prim; (void)anchor; }
void gpu_ws_tag_hud_primitive(uint32_t primitive, int edge) { (void)primitive; (void)edge; }
void gpu_ws_tag_radial_screen_mask_quad(uint32_t prim, float scale) { (void)prim; (void)scale; }
void gpu_ws_tag_reveal_edge_quad(uint32_t prim, int edges) { (void)prim; (void)edges; }
void gpu_ws_tag_screen_mask_quad(uint32_t prim) { (void)prim; }
void gpu_ws_tag_world_primitive(uint32_t primitive, int is_world) { (void)primitive; (void)is_world; }
void gpu_ws_validate_linked_list_header(uint32_t addr, uint32_t header) { (void)addr; (void)header; }
void gpu_ws_validate_linked_list_node(uint32_t addr, uint32_t num_words) { (void)addr; (void)num_words; }
void psx_mod_set_native_wide_projection_correction(int enabled) { (void)enabled; }
void psx_mod_set_render_projective(int enabled) { (void)enabled; }
void psx_mod_set_retained_scene_predicate(PSXModRetainedScenePredicate predicate) { (void)predicate; }
void psx_mod_set_world_scene_predicate(PSXModWorldScenePredicate predicate) { (void)predicate; }
void psx_ws_backdrop_ring_note(uint32_t pc, int kind, int wcols, uint32_t orig, uint32_t finalv, int extent,
    int camx, int count, uint32_t base, uint32_t dl) { (void)pc; (void)kind; (void)wcols; (void)orig;
    (void)finalv; (void)extent; (void)camx; (void)count; (void)base; (void)dl; }
void psx_ws_dbg_gate_frame_snapshot(void) {}
void psx_ws_note_gte_project(int nverts) { (void)nverts; }
void psx_ws_set_backdrop_sites(const uint32_t* pcs, int n) { (void)pcs; (void)n; }
void psx_ws_sprite_tag(CPUState* cpu) { (void)cpu; }

/* --- consultas --- */
int gpu_depth24_present_hold_tick(void) { return 0; }
uint32_t gpu_depth24_stage_scanout(const GpuDisplayInfo *di, uint32_t *buf, uint32_t w, uint32_t margin) {
    (void)di; (void)buf; (void)w; (void)margin; return 0; }
int gpu_display_is_depth24(void) { return 0; }
int gpu_last_frame_vertical_split_screen(void) { return 0; }
int gpu_pass_checkpoint_save(void) { return 0; }
uint64_t gpu_pass_state_hash(void) { return 0; }
int gpu_render_projective_begin(void) { return 1; }
int gpu_render_projective_enabled(void) { return 0; }
int gpu_ws_background_requires_full_composite(void) { return 0; }
int gpu_ws_configured_x_reveal(void) { return 0; }
int gpu_ws_gte_sxy_recent(int32_t x, int32_t y) { (void)x; (void)y; return 0; }
int gpu_ws_local_split_source_width(void) { return 0; }
int gpu_ws_local_view_only(void) { return 0; }
int gpu_ws_netplay_local_viewport_base_x(void) { return 0; }
int gpu_ws_netplay_local_viewport_width(void) { return 0; }
int gpu_ws_nw_flat_backdrop_enabled(void) { return 0; }
int gpu_ws_precise_nclip_enabled(void) { return 0; }
int gpu_ws_present_native_43(void) { return 0; }
int gpu_ws_projective_clipping_supported(void) { return 0; }
int psx_mod_texture_banks_supported(void) { return 0; }
int psx_ws_activation_margin(void) { return 0; }
int psx_ws_angle_site(uint32_t pc, uint32_t instr, uint32_t *out) { (void)pc; (void)instr; (void)out; return 0;
    }
uint32_t psx_ws_angle_widen(uint32_t vanilla) { return vanilla; }
uint32_t psx_ws_aspect_cone_result(uint32_t site_address, uint32_t vanilla, uint32_t object, int32_t x, int32_t
    z, int32_t y) { (void)site_address; (void)object; (void)x; (void)z; (void)y; return vanilla; }
int psx_ws_aspect_cone_site(CPUState *cpu, uint32_t pc, uint32_t instr, uint32_t vanilla, uint32_t *out) {
    (void)cpu; (void)pc; (void)instr; (void)vanilla; (void)out; return 0; }
int psx_ws_auto_cull_on(void) { return 0; }
int psx_ws_backdrop_preload(void) { return 0; }
uint32_t psx_ws_backdrop_value(uint32_t orig, int is_end, int window_cols) { (void)is_end; (void)window_cols;
    return orig; }
int psx_ws_backdrop_x(int x) { return x; }
uint32_t psx_ws_clip_edge_width(void) { return 0; }
uint32_t psx_ws_clip_edge_x(uint32_t v, uint32_t w) { (void)w; return v; }
int psx_ws_cull_bgez(uint32_t v) { return (int32_t)v >= 0; }
int psx_ws_cull_bgez_hi(uint32_t v) { return (int32_t)v >= 0; }
int psx_ws_cull_bltz(uint32_t v) { return (int32_t)v < 0; }
int psx_ws_cull_bltz_at(const uint32_t *words, int n, int idx) { (void)words; (void)n; (void)idx; return 0; }
int psx_ws_cull_bltz_hi(uint32_t v) { return (int32_t)v < 0; }
uint32_t psx_ws_cull_keep_result(uint32_t vanilla, uint32_t forced) { (void)forced; return vanilla; }
int psx_ws_cull_keep_site(uint32_t pc, uint32_t instr, uint32_t vanilla, uint32_t *out) { (void)pc;
    (void)instr; (void)vanilla; (void)out; return 0; }
uint32_t psx_ws_cull_lui_hi(uint32_t imm) { return imm << 16; }
int psx_ws_cull_packed_x_site(uint32_t pc, uint32_t instr, uint32_t x, uint32_t width, uint32_t *out) {
    (void)pc; (void)instr; (void)x; (void)width; (void)out; return 0; }
int32_t psx_ws_cull_scale(int32_t bound, int32_t half_extent) { (void)half_extent; return bound; }
int psx_ws_cull_scale_site(uint32_t pc, uint32_t instr, uint32_t rs_value, uint32_t rt_value, uint32_t *out) {
    (void)pc; (void)instr; (void)rs_value; (void)rt_value; (void)out; return 0; }
int psx_ws_cull_slti(uint32_t sx, uint32_t imm) { return (int32_t)sx < (int32_t)imm; }
int psx_ws_cull_slti_lower(uint32_t sx, uint32_t imm) { return (int32_t)sx < (int16_t)imm; }
int psx_ws_cull_sltiu(uint32_t sx, uint32_t imm) { return (uint32_t)(int16_t)sx < imm; }
int psx_ws_cull_sltu_band(uint32_t sx, uint32_t bound) { return sx < bound; }
uint32_t psx_ws_cull_sxy_and(uint32_t acc, uint32_t sxy) { return acc & sxy; }
int psx_ws_cull_vxrange(uint32_t x, uint32_t imm) { return (x & 0xFFFFu) < (uint32_t)(int16_t)imm; }
int32_t psx_ws_depth_bound(int32_t imm) { return imm; }
int psx_ws_func_has_screen_cull(const uint32_t *words, int n) { (void)words; (void)n; return 0; }
int psx_ws_is_backdrop_site(uint32_t pc) { (void)pc; return 0; }
int psx_ws_is_cull_bgez_site(uint32_t pc) { (void)pc; return 0; }
int psx_ws_is_cull_bias_lower_site(uint32_t pc) { (void)pc; return 0; }
int psx_ws_is_cull_bias_site(uint32_t pc) { (void)pc; return 0; }
int psx_ws_is_cull_bltz_site(uint32_t pc) { (void)pc; return 0; }
int psx_ws_is_cull_branch_keep_site(uint32_t pc) { (void)pc; return 0; }
int psx_ws_is_cull_clip_edge_x_load_site(uint32_t pc) { (void)pc; return 0; }
int psx_ws_is_cull_depth_site(uint32_t pc) { (void)pc; return 0; }
int psx_ws_is_cull_negsub_site(uint32_t pc) { (void)pc; return 0; }
int psx_ws_is_cull_plane_nx_site(uint32_t pc) { (void)pc; return 0; }
int psx_ws_is_cull_range_site(uint32_t pc) { (void)pc; return 0; }
int psx_ws_is_cull_screen_x_site(uint32_t pc) { (void)pc; return 0; }
int psx_ws_is_cull_slti_lower_site(uint32_t pc) { (void)pc; return 0; }
int psx_ws_is_cull_slti_site(uint32_t pc) { (void)pc; return 0; }
int psx_ws_is_cull_vxrange_site(uint32_t pc) { (void)pc; return 0; }
int psx_ws_is_cull_w_imm(uint32_t imm) { (void)imm; return 0; }
int psx_ws_is_cull_xclip_load_site(uint32_t pc) { (void)pc; return 0; }
int psx_ws_is_local_viewport_width_site(uint32_t pc) { (void)pc; return 0; }
int psx_ws_is_signed_x_bound_site(uint32_t pc, uint32_t instr) { (void)pc; (void)instr; return 0; }
int32_t psx_ws_local_viewport_width(int32_t vanilla) { return vanilla; }
int psx_ws_masked_reject(uint32_t flags, uint32_t mask) { return (flags & mask) != 0; }
int psx_ws_masked_reject_site(uint32_t pc, uint32_t instr, uint32_t flags, int vanilla) { (void)pc;
    (void)instr; (void)flags; return vanilla; }
int psx_ws_nclip_branch(uint32_t pc, uint32_t instr, int32_t mac0, int vanilla) { (void)pc; (void)instr;
    (void)mac0; return vanilla; }
int32_t psx_ws_plane_nx(int32_t nx) { return nx; }
int32_t psx_ws_player_x_bound(int32_t vanilla) { return vanilla; }
int psx_ws_prim_in_backdrop(void) { return 0; }
int psx_ws_prim_is_tagged(void) { return 0; }
int32_t psx_ws_screen_x_bound(int32_t vanilla) { return vanilla; }
uint32_t psx_ws_sxy_cull_vertex_reg(uint32_t pc, uint32_t instr, uint32_t (*read_word)(uint32_t phys)) {
    (void)pc; (void)instr; (void)read_word; return 0; }
int psx_ws_x_margin(void) { return 0; }
uint32_t psx_ws_xclip_bound(uint32_t vanilla) { return vanilla; }
int ws_native_wide_active(void) { return 0; }
int ws_nw_extra(void) { return 0; }
