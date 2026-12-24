/* sfex2p-port: el juego en red de psxrecomp (rollback, salas, conexion directa y
 * sus bibliotecas recomp-net, rbengine y libjuice) no esta en este port. El que
 * viene es con GekkoNet (docs/NETPLAY_GEKKONET.md). Aqui, lo que el resto de
 * psxrecomp le pregunta: "no hay partida en red". Se va con la base. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cpu_state.h"
#include "mod_netplay.h"
#include "netplay_exit_reason.h"
#include "netplay_host_catalog.h"
#include "netplay_host_profile.h"
#include "psx_lobby_client.h"
#include "psx_netplay.h"
#include "psx_netplay_rb.h"
#include "psx_selfcheck.h"

#pragma GCC diagnostic ignored "-Wunused-parameter"

/* Traza de interrupts.c: -1 = apagada. */
int g_sc_trace_slot = -1;

/* Lo que los mods declaran para la red. */
int psx_mod_netplay_aspect(void) { return 0; }
int psx_mod_netplay_content_feature(const char *package_id, const char *feature_id) { return 0; }
int psx_mod_netplay_content_identity(const char *execution_content, char out[65])
{
    const char *s = execution_content ? execution_content : "";
    const size_t n = strlen(s);
    if (!out || (n != 0 && n != 64)) return 0;
    for (size_t i = 0; i <= n; i++) out[i] = (char)(s[i] >= 'A' && s[i] <= 'F' ? s[i] + 32 : s[i]);
    return 1;
}
int psx_mod_netplay_has_state_digest(void) { return 0; }
PSXModNetplayHostProfiles psx_mod_netplay_host_profiles(void) { return 0; }
int psx_mod_netplay_is_active(void) { return 0; }
int psx_mod_netplay_loading(void) { return 0; }
int psx_mod_netplay_loading_feature(const char *package_id, const char *feature_id) { return 0; }
const PSXModNetplayProfile *psx_mod_netplay_profile(void) { return NULL; }
int psx_mod_netplay_renderer_allowed(int renderer) { return 1; }
int psx_mod_netplay_requires_texture_banks(void) { return 0; }
int psx_mod_netplay_savestates_supported(void) { return 1; }
void psx_mod_netplay_set_active(int active) {}
int psx_mod_netplay_set_aspect(int index) { return 0; }
void psx_mod_netplay_set_loading(int enabled) {}
int psx_mod_netplay_set_options_identity(const char *identity) { return 1; }
uint32_t psx_mod_netplay_state_digest(void) { return 0; }

/* Mensajes. */
int netplay_boot_mismatch_final(uint32_t mismatch_since_ms, uint32_t now_ms, uint32_t grace_ms) { return 0; }
int netplay_boot_mode_settle(const NetplayBootMode *game, NetplayBootMode *mode) { return 0; }
const char *netplay_exit_reason_text(const char *origin) { return ""; }
void netplay_start_failure_text(int start_rc, int has_netplay, const char *bind_hostport, const char *peer_hostport, int bind_probe, int sys_error, const char *sys_text, char *out, size_t cap) { if (out && cap) snprintf(out, cap, "Online play is not available in this version"); }
void psx_host_cpu_detect_sdl3(PSXHostCPU *out) { if (out) memset(out, 0, sizeof *out); }

/* Equipo del anfitrion. */
int psx_host_caps_init(PSXHostCapabilities *a0, const PSXHostCPU *a1, uint32_t compiled, uint32_t available, const uint8_t build[32]) { return 0; }
int psx_host_caps_offer(PSXHostCapabilities *a0, const PSXHostProfileRule *a1, uint32_t backend) { return 0; }
int psx_host_caps_validate(const PSXHostCapabilities *a0, const PSXHostProfileCatalog *a1) { return 0; }
uint32_t psx_host_compiled_backend(void) { return 0; }

/* Las salas. */
void psx_lobby_clear_launch_pending(void) {}
void psx_lobby_disconnect(void) {}
int psx_lobby_handoff_active(void) { return 0; }
const PsxLobbyJoinInfo *psx_lobby_join_info(void) { static PsxLobbyJoinInfo none; return &none; }
const PsxLobbyMatchCaps *psx_lobby_match_caps(void) { static PsxLobbyMatchCaps none; return &none; }
void psx_lobby_pump(void) {}
void psx_lobby_set_disc_fp(const char *disc_fp) {}
void psx_lobby_set_last_error(const char *text) {}
int psx_lobby_set_ready(int ready) { return -1; }
void psx_netplay_normalize_pad(PsxNetPad *pad) {}

/* La sesion. */
int psx_netplay_active(void) { return 0; }
void psx_netplay_admit_wait_info(char *stall_out, size_t stall_cap, uint32_t *sim_tick_out, int *lead_out)
{
    if (stall_out && stall_cap) snprintf(stall_out, stall_cap, "off");
    if (sim_tick_out) *sim_tick_out = 0;
    if (lead_out) *lead_out = 0;
}
void psx_netplay_apply_env(PsxNetplayConfig *cfg) {}
void psx_netplay_bind_cpu(struct CPUState *cpu) {}
void psx_netplay_bind_guest_saves(void) {}
int psx_netplay_catchup_budget(void) { return 0; }
void psx_netplay_catchup_consume_frame(void) {}
void psx_netplay_cold_reset(void) {}
void psx_netplay_config_defaults(PsxNetplayConfig *cfg)
{
    if (!cfg) return;
    memset(cfg, 0, sizeof *cfg);
    cfg->slot_count = 2;
    cfg->input_player = -1;
    cfg->input_delay = 2;
    cfg->input_prediction = 4;
    cfg->session_id = 1;
}
int psx_netplay_consume_load_apply_failed(void) { return 0; }
int psx_netplay_direct_loopback_scope(const PsxNetplayConfig *a0) { return 0; }
void psx_netplay_finish_frame(void) {}
int psx_netplay_host_profile_failed(void) { return 0; }
int psx_netplay_host_profile_initial_settlement(uint64_t *cycles, uint32_t *tick) { return 0; }
int psx_netplay_host_profile_ready(void) { return 0; }
int psx_netplay_host_profile_register(const PSXHostCapabilities *a0, const PSXHostProfileCatalog *a1) { return 0; }
int psx_netplay_host_profile_selection(PSXHostSelection *out) { return 0; }
int psx_netplay_in_load_barrier(void) { return 0; }
int psx_netplay_input_desync(uint32_t *tick, uint32_t *local_hash, uint32_t *remote_hash) { return 0; }
int psx_netplay_input_player(void) { return 0; }
int psx_netplay_is_host(void) { return 0; }
int psx_netplay_is_resimulating(void) { return 0; }
int psx_netplay_is_running(void) { return 0; }
int psx_netplay_is_spectator(void) { return 0; }
void psx_netplay_link_diag(char *out, size_t cap) { if (out && cap) snprintf(out, cap, "off"); }
int psx_netplay_local_port(void) { return -1; }
int psx_netplay_local_slot(void) { return -1; }
int psx_netplay_local_view(uint32_t display_w, uint32_t display_h, uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h) { return 0; }
int psx_netplay_needs_local_sample(void) { return 0; }
void psx_netplay_on_rb_snap_loaded(void) {}
void psx_netplay_pad_trace_dev(int card, int fallback, int sdl_start, uint16_t buttons) {}
int psx_netplay_peer_disconnected(uint32_t timeout_ms) { return 0; }
int psx_netplay_poll_admit(void) { return 1; }
void psx_netplay_poll_snap(struct CPUState *cpu, uint32_t resume_pc) {}
void psx_netplay_pump(void) {}
int psx_netplay_request_load(int slot) { return 0; }
int psx_netplay_request_save(int slot) { return 0; }
uint32_t psx_netplay_running_liveness_timeout_ms(void) { return 1500; }
void psx_netplay_shutdown(void) {}
uint32_t psx_netplay_sim_tick(void) { return 0; }
void psx_netplay_stage_local(const PsxNetPad *pad) {}
int psx_netplay_start(const PsxNetplayConfig *cfg) { return -1; }
void psx_netplay_touch_peer_liveness(void) {}
void psx_netplay_wait_recv(int timeout_ms) {}
int psx_start_bisect_enabled(void) { return 0; }
void psx_start_bisect_log(const char *path, uint32_t sim, int sdl_start, int cap_start, int deb_start, int sio_start, int latched, int tip_hold, int resim) {}
int psx_start_bisect_no_gc_update_in_admit(void) { return 0; }
int psx_start_bisect_no_tiphold_capture(void) { return 0; }
int psx_start_bisect_spin_log(void) { return 0; }
int psx_start_consumer_enabled(void) { return 0; }
void psx_start_consumer_note(int slot, uint32_t sim, uint16_t buttons) {}
uint32_t psx_start_consumer_offline_frame(void) { return 0; }

/* El rollback. */
int psx_netplay_rb_active(void) { return 0; }
uint32_t psx_netplay_rb_boot_dig0_mismatch_since_ms(void) { return 0; }
uint32_t psx_netplay_rb_confirmed_remaining(void) { return 0; }
uint32_t psx_netplay_rb_episode_target(void) { return 0; }
void psx_netplay_rb_flush_resume(void) {}
int psx_netplay_rb_fmv_media_active(void) { return 0; }
int psx_netplay_rb_is_resimulating(void) { return 0; }
int psx_netplay_rb_media_kf_busy(void) { return 0; }
int psx_netplay_rb_recover_null_pc(struct CPUState *cpu, uint32_t *out_pc) { return 0; }
uint32_t psx_netplay_rb_sticky_bb_pc(void) { return 0; }
uint64_t psx_netplay_rb_take_replay_ticks(void) { return 0; }
int psx_netplay_rb_tip_holding(void) { return 0; }

/* La prueba de rollback de psxrecomp (PSX_RB_SELFCHECK). */
int psx_selfcheck_enabled(void) { return 0; }
void psx_selfcheck_finish_frame(int defer_window) {}
void psx_selfcheck_flush_load(void) {}
void psx_selfcheck_init(struct CPUState *cpu, uint32_t bios_checksum, uint32_t entry_pc) {}
int psx_selfcheck_input_locked(void) { return 0; }
int psx_selfcheck_mash_override(uint16_t *out_buttons) { return 0; }
void psx_selfcheck_note_pad(int slot, uint16_t buttons, uint8_t lx, uint8_t ly, uint8_t rx, uint8_t ry, uint8_t analog) {}
void psx_selfcheck_poll(struct CPUState *cpu, uint32_t resume_pc) {}
int psx_selfcheck_replay_input(void) { return 0; }
int psx_selfcheck_resim_active(void) { return 0; }
void psx_sc_trace_note(CPUState *cpu, uint32_t rpc, uint32_t dpc, uint32_t istat, uint32_t imask, uint32_t flags) {}
/* Solo la llama el informe de cuelgues de Windows (starvation_ring.c). */
int psx_netplay_diag_snapshot(char *arch_out, size_t arch_cap, int *max_players_out, int *player_count_out) { return 0; }
