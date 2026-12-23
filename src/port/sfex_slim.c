/* sfex2p-port: lo que el port quita de psxrecomp porque este juego no lo usa
 * (docs/NATIVO.md, "Limpieza"). CMakeLists.txt saca del build los archivos de
 * SFEX_SLIM_OUT y aqui queda lo minimo que el resto del runtime les pide:
 *
 *   debug_server.c, tas_checkpoint.c  servidor TCP, historiales, pausas remotas
 *   autocompile.c                     compilar overlays mientras se juega
 *   psx_openxr.c                      realidad virtual
 *   gpu_hd_textures.cpp y sus packs   texturas HD
 *   gpu_fmv_hd.c, mdec.c              video de PS1 (ningun archivo del juego toca
 *                                     0x1F801820/4; comprobado en exe y overlays)
 *   text_xlate.cpp                    traduccion de textos
 *   cosim.c, mod_builtin_hd_textures.c
 *   overlay_capture.c, data_shards.c  guardar overlays para compilarlos aparte
 *   frame_trace, audio_trace, parity_trace, device_trace, event_ring,
 *   host_span_ring, host_sampler, headroom_counters, bios_phase_report,
 *   card_read_summary                 trazas de desarrollo
 *   spu_shadow.c, audio_shadow.c     la opcion "Enhanced audio"
 *   live_commands.c                   ordenes por un archivo
 *   mouse y volante JogCon            sfex_slim_host.cpp
 *
 * Cada respuesta es la que da psxrecomp con esa funcion apagada. */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "audio_trace.h"
#include "autocompile.h"
#include "bios_phase_report.h"
#include "card_read_summary.h"
#include "cpu_state.h"
#include "data_shards.h"
#include "debug_server.h"
#include "device_trace.h"
#include "event_ring.h"
#include "frame_trace.h"
#include "gpu_fmv_hd.h"
#include "gpu_hd_textures.h"
#include "headroom_counters.h"
#include "host_sampler.h"
#include "host_span_ring.h"
#include "live_commands.h"
#include "mdec.h"
#include "overlay_capture.h"
#include "parity_trace.h"
#include "psx_openxr.h"
#include "spu_shadow.h"
#include "text_xlate.h"

#if PSX_HAS_TCP_DEBUG || PSX_HAS_DIAGNOSTIC_RINGS
#error "sfex_slim.c necesita PSX_HAS_TCP_DEBUG=0 y PSX_HAS_DIAGNOSTIC_RINGS=0"
#endif

/* --- depurador ------------------------------------------------------------ */

/* Estado que el runtime y el codigo generado siguen escribiendo. El contador de
 * cuadros es real: lo avanza el bucle principal. */
uint64_t          s_frame_count = 0;
uint32_t          g_debug_current_func_addr = 0;
uint32_t          g_debug_last_store_pc = 0;
uint64_t          g_dispatch_static_hits = 0;
int               g_event_hook_armed = 0;
int               g_ram_read_watch_active = 0;
volatile uint32_t g_psx_last_fn_entry = 0;
volatile uint32_t g_psx_last_block = 0;
uint32_t          g_psx_recent_fn[64];
uint32_t          g_psx_recent_fn_i = 0;
uint32_t          g_psx_recursion_func = 0;
CPUState*         debug_cpu_ptr = NULL;          /* informes de cierre */

uint32_t debug_guest_ra(void) { return debug_cpu_ptr ? debug_cpu_ptr->gpr[31] : 0; }
uint32_t debug_guest_sp(void) { return debug_cpu_ptr ? debug_cpu_ptr->gpr[29] : 0; }
void debug_server_set_cpu(CPUState* cpu) { debug_cpu_ptr = cpu; }

void debug_server_poll(void)
{
    /* El vigilante de cuelgues cuenta con este latido. */
    extern void starvation_watchdog_heartbeat(void);
    starvation_watchdog_heartbeat();
}

void debug_server_set_shutdown_callback(void (*fn)(void)) { (void)fn; }
void debug_server_get_status(int* listening, int* port, int* error)
{
    if (listening) *listening = 0;
    if (port) *port = 0;
    if (error) *error = 0;
}
void debug_server_history_init(void) {}
void debug_server_history_frame(void) {}
void debug_server_init(int port) { (void)port; }
void debug_server_shutdown(void) {}
int  debug_server_is_connected(void) { return 0; }
void debug_server_set_fmv_quiet(int quiet) { (void)quiet; }
int  debug_server_fmv_quiet(void) { return 0; }
uint64_t debug_server_get_tcp_stall_ms(void) { return 0; }
uint32_t debug_server_get_tcp_drops(void) { return 0; }
void debug_server_record_frame(void) { s_frame_count++; }
void debug_server_record_display_frame(void) {}
void debug_server_capture_mark(void) {}
void debug_server_wait_if_paused(void) {}
void debug_server_pause_gate_vblank(void) {}
void debug_server_check_watchpoints(void) {}
void debug_server_note_savestate_loaded(void) {}
int  debug_server_turbo_enabled(void) { return 0; }
void debug_server_send_line(const char* json) { (void)json; }
void debug_server_send_fmt(const char* fmt, ...) { (void)fmt; }

void debug_server_trace_write_check(uint32_t p, uint32_t o, uint32_t n, uint8_t w)
{ (void)p; (void)o; (void)n; (void)w; }
void debug_server_trace_mmio_write(uint32_t a, uint32_t v, uint8_t w) { (void)a; (void)v; (void)w; }
void debug_server_trace_mmio_read(uint32_t a, uint32_t v, uint8_t w) { (void)a; (void)v; (void)w; }
void debug_server_trace_ram_read_watch(uint32_t p, uint32_t v) { (void)p; (void)v; }
void debug_server_trace_dispatch(uint32_t f) { (void)f; }
void debug_server_log_call_entry_cpu(uint32_t f, CPUState* cpu) { (void)f; (void)cpu; }
void debug_server_log_call_entry_fn(uint32_t f) { (void)f; }
void debug_server_log_sio_write(uint32_t a, uint32_t v, uint8_t w) { (void)a; (void)v; (void)w; }
void debug_server_log_probe(uint32_t pc, CPUState* cpu) { (void)pc; (void)cpu; }
void debug_server_log_restore_event(uint32_t k, uint32_t pc, uint32_t v) { (void)k; (void)pc; (void)v; }
void debug_server_log_thread_event(uint32_t k, CPUState* cpu, uint32_t c, uint32_t t, uint32_t pc)
{ (void)k; (void)cpu; (void)c; (void)t; (void)pc; }
void debug_server_cyc_observe(uint32_t block) { (void)block; }
int  debug_server_dirty_break_maybe_pause(uint32_t t, CPUState* cpu) { (void)t; (void)cpu; return 0; }
void psx_bioscall_record(uint32_t t, uint32_t i, uint32_t f, uint32_t a0, uint32_t a1,
                         uint32_t a2, uint32_t a3, uint32_t ra)
{ (void)t; (void)i; (void)f; (void)a0; (void)a1; (void)a2; (void)a3; (void)ra; }
void psx_unknown_dispatch_record(uint32_t a, uint32_t p, uint32_t ra, uint32_t a0, uint32_t a1)
{ (void)a; (void)p; (void)ra; (void)a0; (void)a1; }

/* Mandos: nadie los maneja desde fuera. */
int debug_server_get_input_override(void) { return -1; }
int debug_server_input_override_active(void) { return 0; }
int debug_server_get_input_override_port2(void) { return -1; }
int debug_server_get_axis_override(unsigned char st[4]) { (void)st; return 0; }
int debug_server_get_pad_type_override(void) { return -1; }
int debug_server_get_pad_connected_override(int slot) { (void)slot; return -1; }
int debug_server_get_trigger_override(uint32_t* lt, uint32_t* rt) { (void)lt; (void)rt; return 0; }
int debug_server_get_host_pad(uint16_t* b, uint8_t st[4], uint8_t* lt, uint8_t* rt)
{ (void)b; (void)st; (void)lt; (void)rt; return 0; }

/* Lo que piden los informes de cierre y de cuelgue. */
typedef struct { uint64_t seq; uint32_t addr, phys, ra, a0, a1, frame; } UnknownDispatchEntry;
UnknownDispatchEntry crash_trace_unknown_get(uint64_t seq)
{ UnknownDispatchEntry e; (void)seq; memset(&e, 0, sizeof e); return e; }
uint64_t crash_trace_unknown_seq_get(void) { return 0; }
uint32_t crash_trace_dispatch_ring_get(int idx) { (void)idx; return 0; }
uint64_t crash_trace_dispatch_seq_get(void) { return 0; }
int ce_profile_json(char* out, int cap) { return out && cap > 2 ? snprintf(out, (size_t)cap, "{}") : 0; }
#define NO_HISTORY(name) void name(FILE* f, uint32_t n) { (void)n; if (f) fputs("[]", f); }
NO_HISTORY(debug_server_freeze_dump_wtrace_all_json)
NO_HISTORY(debug_server_freeze_dump_wtrace_json)
NO_HISTORY(debug_server_freeze_dump_frame_history_json)
NO_HISTORY(debug_server_freeze_dump_sio_pc_json)
NO_HISTORY(debug_server_freeze_dump_thread_trace_json)
NO_HISTORY(debug_server_freeze_dump_restore_trace_json)
NO_HISTORY(debug_server_freeze_dump_fn_entry_json)
NO_HISTORY(debug_server_freeze_dump_dirty_block_json)

/* --- compilador de overlays ----------------------------------------------- */
/* game.toml nunca lo configuro (overlay_autocompile_cmd): respondia lo mismo. */
static int s_interpreted;
void autocompile_configure(const char* cmd, const char* cwd) { (void)cmd; (void)cwd; }
int  autocompile_configured(void) { return 0; }
void autocompile_set_cache_paths(const char* dir, const char* cap) { (void)dir; (void)cap; }
int  autocompile_check_toolchain_hash(const char* dir, uint32_t hash) { (void)dir; (void)hash; return 0; }
int  autocompile_toolchain_available(void) { return 0; }
int  autocompile_busy(void) { return 0; }
int  autocompile_session_set_interpreted(int sealed) { s_interpreted = sealed != 0; return 1; }
int  autocompile_session_interpreted_sealed(void) { return s_interpreted; }
int  autocompile_request(void) { return 0; }
uint32_t autocompile_failure_count(void) { return 0; }
void autocompile_poll_main(void) {}
void autocompile_shutdown(void) {}
int  autocompile_report_json(char* out, int cap) { return out && cap > 2 ? snprintf(out, (size_t)cap, "{}") : 0; }
const char* autocompile_degraded_reason(void) { return NULL; }

/* --- captura de overlays --------------------------------------------------- */
/* overlay_cache = false en game.toml: ya estaba apagada. */
void overlay_capture_set_enabled(int on) { (void)on; }
int  overlay_capture_set_path(const char* path) { (void)path; return 1; }
void overlay_capture_configure_history(int on, const char* dir, const char* id) { (void)on; (void)dir; (void)id; }
void overlay_capture_on_dma(uint32_t a, uint32_t n, const uint8_t* b) { (void)a; (void)n; (void)b; }
void overlay_capture_before_dma(uint32_t a, uint32_t n) { (void)a; (void)n; }
void overlay_capture_write_json(void) {}
void overlay_capture_wait_pending(void) {}
int  overlay_capture_count(void) { return 0; }
void overlay_autocapture_set_enabled(int on) { (void)on; }
void overlay_autocapture_tick(void) {}
void overlay_autocapture_watch(void (*observer)(void)) { (void)observer; }
void overlay_autocapture_replay_set(int paced) { (void)paced; }
int  overlay_autocapture_replay_capture(void) { return 0; }
int  overlay_autocapture_replay_has_work(void) { return 0; }
void overlay_autocapture_shutdown(void) {}
void overlay_autocapture_get_status(int* enabled, uint32_t* triggers, uint64_t* last)
{
    if (enabled) *enabled = 0;
    if (triggers) *triggers = 0;
    if (last) *last = 0;
}
volatile int g_ds_recording = 0;
void ds_init(const char* dir, const char* id) { (void)dir; (void)id; }
void ds_note_dma_write(void) {}
void ds_note_thread_switch(void) {}
void ds_note_read(uint32_t a, uint32_t n) { (void)a; (void)n; }
void ds_note_write(uint32_t a, uint32_t n) { (void)a; (void)n; }

/* --- trazas ---------------------------------------------------------------- */
void psx_frame_trace_configure_from_env(void) {}
void psx_frame_trace_set_clock(PSXFrameTraceClock fn) { (void)fn; }
void psx_frame_trace_set_enabled(int on) { (void)on; }
int  psx_frame_trace_enabled(void) { return 0; }
int  psx_frame_trace_open(void) { return 0; }
void psx_frame_trace_add(uint32_t s, uint64_t us) { (void)s; (void)us; }
void psx_frame_trace_attempt(uint64_t a, uint32_t b, uint32_t c) { (void)a; (void)b; (void)c; }
void psx_frame_trace_commit(void) {}
void psx_frame_trace_draw(int e, uint32_t p, uint32_t t) { (void)e; (void)p; (void)t; }
void psx_frame_trace_eye_cycles(int e, uint32_t c) { (void)e; (void)c; }
void psx_frame_trace_flag(uint32_t f) { (void)f; }
void psx_frame_trace_gpu(uint64_t b, uint32_t l) { (void)b; (void)l; }
void psx_frame_trace_gpu_sample(uint32_t a, uint32_t b, uint32_t c) { (void)a; (void)b; (void)c; }
void psx_frame_trace_note(const char* t) { (void)t; }
void psx_frame_trace_reset(void) {}
void psx_frame_trace_result(int p, uint64_t id, int eye, const char* why) { (void)p; (void)id; (void)eye; (void)why; }

void audio_trace_init(void) {}
void audio_trace_event(uint16_t k, uint32_t a, uint32_t b) { (void)k; (void)a; (void)b; }
void audio_trace_note_frame(uint32_t f) { (void)f; }
void audio_trace_pcm(int t, const int16_t* s, int n) { (void)t; (void)s; (void)n; }
void audio_trace_set_tap_rate(int t, uint32_t r) { (void)t; (void)r; }
void audio_trace_get_stats(AudioTraceStats* out) { if (out) memset(out, 0, sizeof *out); }

/* "Enhanced audio": otro mezclador, que se apagaba con musica (docs/MENU.md). */
bool spu_shadow_enabled(void) { return false; }
void spu_shadow_set_enabled(int on) { (void)on; }
void spu_shadow_reset(void) {}
void spu_shadow_process(int16_t* mix, int frames) { (void)mix; (void)frames; }
void spu_shadow_get_info(SpuShadowInfo* out) { if (out) memset(out, 0, sizeof *out); }

uint32_t g_parity_trace_armed = 0;
void parity_trace_arm(int on) { (void)on; }
int  parity_trace_is_armed(void) { return 0; }
void parity_trace_config(uint32_t tcb, uint32_t t, uint32_t e, uint32_t s, const uint32_t* w, int n)
{ (void)tcb; (void)t; (void)e; (void)s; (void)w; (void)n; }
void parity_trace_note_write(uint32_t a, uint32_t w, uint32_t pc) { (void)a; (void)w; (void)pc; }
void parity_trace_record(parity_kind_t k, uint32_t pc, uint32_t ra, uint32_t sp, uint32_t t,
                         parity_read_word_fn rd, void* ctx)
{ (void)k; (void)pc; (void)ra; (void)sp; (void)t; (void)rd; (void)ctx; }

void device_trace_arm(int on) { (void)on; }
void device_trace_note(uint32_t s, uint32_t d) { (void)s; (void)d; }
void event_ring_record(uint16_t k, uint8_t d) { (void)k; (void)d; }
void event_ring_record_aux(uint16_t k, uint8_t d, uint32_t a) { (void)k; (void)d; (void)a; }
void host_frame_stamp(uint32_t f, uint32_t i, uint32_t c) { (void)f; (void)i; (void)c; }
uint64_t host_span_begin(void) { return 0; }
void host_span_end(HostSpanKind k, uint64_t t0, uint32_t a) { (void)k; (void)t0; (void)a; }
void host_sampler_start(void) {}
void psx_headroom_record_frame(void) {}
void bios_phase_report_install(void) {}
void card_read_summary_record(uint8_t sl, uint8_t c, uint16_t se, uint8_t ck, uint8_t i, const uint8_t* d)
{ (void)sl; (void)c; (void)se; (void)ck; (void)i; (void)d; }

int  psx_live_parse_bool(const char* v)
{
    if (!v) return -1;
    if (!strcmp(v, "1") || !strcmp(v, "on") || !strcmp(v, "ON") || !strcmp(v, "true")) return 1;
    if (!strcmp(v, "0") || !strcmp(v, "off") || !strcmp(v, "OFF") || !strcmp(v, "false")) return 0;
    return -1;
}
void psx_live_poll(uint64_t now) { (void)now; }
int  psx_live_register(const char* key, psx_live_handler h) { (void)key; (void)h; return 0; }
void psx_live_set_quit_handler(void (*quit)(void)) { (void)quit; }

/* --- realidad virtual ------------------------------------------------------ */
int  psx_openxr_enable(int enabled) { return !enabled; }
int  psx_openxr_begin(int w, int h, double u) { (void)w; (void)h; (void)u; return 0; }
int  psx_openxr_view(uint32_t eye, PSXModRenderView* out) { (void)eye; (void)out; return 0; }
int  psx_openxr_end(int keep, PSXOpenXRCopy copy) { (void)keep; (void)copy; return 0; }
int  psx_openxr_quad(double d, double w, double h) { (void)d; (void)w; (void)h; return 0; }
int  psx_openxr_surface(const PSXModOpenXRSurface* s) { (void)s; return 0; }
int  psx_openxr_surface_get(uint32_t id, PSXModOpenXRSurface* out) { (void)id; (void)out; return 0; }
void psx_openxr_pair_metadata(uint64_t id, uint64_t cycle) { (void)id; (void)cycle; }
void psx_openxr_native_metadata(uint64_t frame) { (void)frame; }
int  psx_openxr_session_active(void) { return 0; }
void psx_openxr_shutdown(void) {}
void psx_openxr_recenter(void) {}
void psx_openxr_stats(PSXOpenXRStats* out)
{
    if (!out) return;
    memset(out, 0, sizeof *out);
    out->stage = "not_compiled";
}
int  psx_openxr_input(PSXModOpenXRInput* out) { (void)out; return 0; }
int  psx_openxr_hands(PSXModOpenXRHands* out) { (void)out; return 0; }

/* --- texturas HD ----------------------------------------------------------- */
int gpu_hd_textures_configure(const char* root, int on, int dump, char* error, size_t cap)
{
    (void)root;
    if (!on && !dump) return 1;
    if (error && cap) snprintf(error, cap, "HD textures are not part of this build.");
    return 0;
}
int gpu_hd_textures_validate_install(const char* input, const char* game_id, char* resolved,
                                     size_t rcap, char* message, size_t cap)
{
    (void)input; (void)game_id;
    if (resolved && rcap) resolved[0] = 0;
    if (message && cap) snprintf(message, cap, "HD textures are not part of this build.");
    return 0;
}
void gpu_hd_textures_shutdown(void) {}
int  gpu_hd_textures_reload(char* error, size_t cap) { if (error && cap) error[0] = 0; return 0; }
void gpu_hd_textures_set_dump_enabled(int on) { (void)on; }
int  gpu_hd_textures_replacements_enabled(void) { return 0; }
int  gpu_hd_textures_dump_enabled(void) { return 0; }
int  gpu_hd_textures_active(void) { return 0; }
void gpu_hd_textures_get_diag(GpuHdTextureDiag* out)
{
    if (!out) return;
    memset(out, 0, sizeof *out);
    out->root = out->diagnostic = "";
}
void gpu_hd_textures_note_applied(void) {}
void gpu_hd_textures_note_gl_cache(int eviction) { (void)eviction; }
void gpu_hd_textures_observe_draw(uint16_t tp, uint16_t cx, uint16_t cy, const int l[4], uint32_t w, int s)
{ (void)tp; (void)cx; (void)cy; (void)l; (void)w; (void)s; }
void gpu_hd_textures_set_vram(const uint16_t* v) { (void)v; }
void gpu_hd_textures_bind_vram(const uint16_t* v) { (void)v; }
void gpu_hd_textures_suppress_dumps(int on) { (void)on; }
void gpu_hd_textures_track_upload(int x, int y, int w, int h, const uint16_t* d)
{ (void)x; (void)y; (void)w; (void)h; (void)d; }
void gpu_hd_textures_begin_upload(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
void gpu_hd_textures_begin_copy(int sx, int sy, int dx, int dy, int w, int h)
{ (void)sx; (void)sy; (void)dx; (void)dy; (void)w; (void)h; }
void gpu_hd_textures_end_copy(void) {}
void gpu_hd_textures_invalidate(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
void gpu_hd_textures_reset_tracking(void) {}
void gpu_hd_textures_restage(void) {}
int  gpu_hd_textures_residency_save(uint8_t** data, size_t* size)
{ if (data) *data = NULL; if (size) *size = 0; return 0; }
int  gpu_hd_textures_residency_load(const uint8_t* data, size_t size) { (void)data; (void)size; return 0; }
int  gpu_hd_textures_acquire_draw(uint16_t tp, uint16_t cx, uint16_t cy, const int l[4], uint32_t w,
                                  int s, GpuHdTextureImage* image)
{ (void)tp; (void)cx; (void)cy; (void)l; (void)w; (void)s; (void)image; return 0; }
int  gpu_hd_textures_acquire_gl_draw(uint16_t tp, uint16_t cx, uint16_t cy, const int l[4], uint32_t w,
                                     int s, GpuHdTextureImage* image)
{ (void)tp; (void)cx; (void)cy; (void)l; (void)w; (void)s; (void)image; return 0; }
void gpu_hd_textures_release_image(GpuHdTextureImage* image) { if (image) memset(image, 0, sizeof *image); }

/* --- video HD -------------------------------------------------------------- */
int  gpu_fmv_hd_lookup(const uint32_t* p, int w, int h, int c, FmvHdTimeline t, FmvHdImage* out)
{ (void)p; (void)w; (void)h; (void)c; (void)t; (void)out; return 0; }
void gpu_fmv_hd_reset_tracking(void) {}
void gpu_fmv_hd_shutdown(void) {}
int  gpu_fmv_hd_debug_json(char* out, size_t cap) { return out && cap > 2 ? snprintf(out, cap, "{}") : 0; }

/* --- traduccion ------------------------------------------------------------ */
void text_xlate_init(const char* root, const char* lang) { (void)root; (void)lang; }
void text_xlate_set_language(const char* lang) { (void)lang; }
void text_xlate_on_dispatch(struct CPUState* cpu, uint32_t target) { (void)cpu; (void)target; }
void text_xlate_vram_upload(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }

/* --- MDEC ------------------------------------------------------------------ */
/* El chip en reposo. Su seccion en savestates, repeticiones y comprobaciones de
 * red se conserva igual, byte por byte: los archivos anteriores siguen sirviendo
 * y los nuevos abren en una version anterior. */
enum {
    MD_BYTES = 4 + 14 * 4 + 8 + 64 + 64 + 128 + 4 + 4 + 8,
    MD_STATUS = 4 + 2 * 4,              /* last_status */
    MD_FLAGS = 4 + 14 * 4,              /* bit15, signed, depth, block, busy, full, in, out */
    MD_QUANT = MD_FLAGS + 8,
    MD_COUNTS = MD_BYTES - 16,
    MD_AGE = MD_BYTES - 8
};
static uint8_t s_md[MD_BYTES];

static void md_put(uint32_t at, uint32_t v) { for (int i = 0; i < 4; i++) s_md[at + i] = (uint8_t)(v >> (8 * i)); }
static uint32_t md_get(const uint8_t* p, uint32_t at)
{ return p[at] | (uint32_t)p[at + 1] << 8 | (uint32_t)p[at + 2] << 16 | (uint32_t)p[at + 3] << 24; }

static void md_idle(void)
{
    memset(s_md, 0, MD_QUANT);
    md_put(0, 2);                       /* version */
    s_md[MD_FLAGS + 2] = 3;
    s_md[MD_FLAGS + 3] = 4;
    md_put(MD_COUNTS, 0);
    md_put(MD_COUNTS + 4, 0);
}
void mdec_init(void)
{
    memset(s_md, 0, sizeof s_md);
    md_idle();
    memset(s_md + MD_QUANT, 1, 128);
    memset(s_md + MD_AGE, 0xFF, 8);     /* nunca decodifico */
}
uint32_t mdec_read(uint32_t addr)
{
    if (!(addr & 4u)) return 0;
    uint32_t st = 0xFFFFu | (s_md[MD_FLAGS + 3] & 7u) << 16 | (s_md[MD_FLAGS] & 1u) << 23 |
                  (s_md[MD_FLAGS + 1] & 1u) << 24 | (s_md[MD_FLAGS + 2] & 3u) << 25 | 1u << 31;
    if (s_md[MD_FLAGS + 6]) st |= 1u << 28;
    md_put(MD_STATUS, st);
    return st;
}
void mdec_write(uint32_t addr, uint32_t value)
{
    if (!(addr & 4u)) return;
    if (value & 0x80000000u) md_idle();
    s_md[MD_FLAGS + 6] = (value >> 30) & 1u;
    s_md[MD_FLAGS + 7] = (value >> 29) & 1u;
}
void     mdec_dma_write_word(uint32_t value) { (void)value; }
uint32_t mdec_dma_read_word(void) { return 0; }
uint32_t mdec_dma_write_words(const uint32_t* src, uint32_t n) { (void)src; return n; }
uint32_t mdec_dma_read_words(uint32_t* dst, uint32_t n) { (void)dst; (void)n; return 0; }
int      mdec_dma_write_ready(void) { return 1; }
int      mdec_dma_read_ready(void) { return 0; }
int      mdec_recently_active(uint32_t frames) { (void)frames; return 0; }
uint64_t mdec_color_age_cycles(void) { return UINT64_MAX; }
uint32_t mdec_get_decode_count(void) { return 0; }
void     mdec_debug_get_state(MDECDebugState* out) { if (out) memset(out, 0, sizeof *out); }
uint64_t mdec_debug_get_event_total(void) { return 0; }
uint32_t mdec_debug_copy_events(uint64_t lo, uint64_t hi, MDECDebugEvent* out, uint32_t n)
{ (void)lo; (void)hi; (void)out; (void)n; return 0; }
void     mdec_debug_clear(void) {}
void     mdec_debug_dma_in_start(uint32_t a, uint32_t w) { (void)a; (void)w; }
void     mdec_debug_dma_in_end(uint32_t a, uint32_t w) { (void)a; (void)w; }
void     mdec_debug_dma_out_start(uint32_t a, uint32_t w) { (void)a; (void)w; }
void     mdec_debug_dma_out_end(uint32_t a, uint32_t w) { (void)a; (void)w; }
uint32_t mdec_snapshot_bytes(void) { return MD_BYTES; }
void     mdec_snapshot_write(uint8_t* p) { if (p) memcpy(p, s_md, MD_BYTES); }
int mdec_snapshot_validate(const uint8_t* p, uint32_t len)
{
    /* Sin datos en transito: este juego nunca los tiene. */
    return p && len >= MD_BYTES && (md_get(p, 0) == 2u || md_get(p, 0) == 1u) &&
           !md_get(p, MD_COUNTS) && !md_get(p, MD_COUNTS + 4);
}
int mdec_snapshot_read(const uint8_t* p, uint32_t len)
{
    if (!mdec_snapshot_validate(p, len)) return 0;
    memcpy(s_md, p, MD_BYTES);
    md_put(0, 2);
    memset(s_md + MD_AGE, 0xFF, 8);
    return 1;
}
