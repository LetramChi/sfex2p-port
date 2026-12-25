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

void debug_server_set_cpu(CPUState* cpu) { debug_cpu_ptr = cpu; }

void debug_server_poll(void)
{
    /* El vigilante de cuelgues cuenta con este latido. */
    extern void starvation_watchdog_heartbeat(void);
    starvation_watchdog_heartbeat();
}

void debug_server_get_status(int* listening, int* port, int* error)
{
    if (listening) *listening = 0;
    if (port) *port = 0;
    if (error) *error = 0;
}
uint64_t debug_server_get_tcp_stall_ms(void) { return 0; }
uint32_t debug_server_get_tcp_drops(void) { return 0; }

void debug_server_trace_write_check(uint32_t p, uint32_t o, uint32_t n, uint8_t w)
{ (void)p; (void)o; (void)n; (void)w; }

/* Mandos: nadie los maneja desde fuera. */
int debug_server_get_input_override(void) { return -1; }
int debug_server_get_input_override_port2(void) { return -1; }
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
int  autocompile_report_json(char* out, int cap) { return out && cap > 2 ? snprintf(out, (size_t)cap, "{}") : 0; }
const char* autocompile_degraded_reason(void) { return NULL; }

/* --- captura de overlays --------------------------------------------------- */
/* overlay_cache = false en game.toml: ya estaba apagada. */
volatile int g_ds_recording = 0;

/* --- trazas ---------------------------------------------------------------- */

/* "Enhanced audio": otro mezclador, que se apagaba con musica (docs/MENU.md). */

uint32_t g_parity_trace_armed = 0;
int  parity_trace_is_armed(void) { return 0; }
void parity_trace_record(parity_kind_t k, uint32_t pc, uint32_t ra, uint32_t sp, uint32_t t,
                         parity_read_word_fn rd, void* ctx)
{ (void)k; (void)pc; (void)ra; (void)sp; (void)t; (void)rd; (void)ctx; }

uint64_t host_span_begin(void) { return 0; }
void host_span_end(HostSpanKind k, uint64_t t0, uint32_t a) { (void)k; (void)t0; (void)a; }

/* --- realidad virtual ------------------------------------------------------ */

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
int  gpu_hd_textures_dump_enabled(void) { return 0; }
int  gpu_hd_textures_active(void) { return 0; }
void gpu_hd_textures_get_diag(GpuHdTextureDiag* out)
{
    if (!out) return;
    memset(out, 0, sizeof *out);
    out->root = out->diagnostic = "";
}
void gpu_hd_textures_observe_draw(uint16_t tp, uint16_t cx, uint16_t cy, const int l[4], uint32_t w, int s)
{ (void)tp; (void)cx; (void)cy; (void)l; (void)w; (void)s; }
void gpu_hd_textures_set_vram(const uint16_t* v) { (void)v; }
void gpu_hd_textures_track_upload(int x, int y, int w, int h, const uint16_t* d)
{ (void)x; (void)y; (void)w; (void)h; (void)d; }
void gpu_hd_textures_begin_upload(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
void gpu_hd_textures_begin_copy(int sx, int sy, int dx, int dy, int w, int h)
{ (void)sx; (void)sy; (void)dx; (void)dy; (void)w; (void)h; }
void gpu_hd_textures_end_copy(void) {}
void gpu_hd_textures_invalidate(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }

/* --- video HD -------------------------------------------------------------- */

/* --- traduccion ------------------------------------------------------------ */
void text_xlate_init(const char* root, const char* lang) { (void)root; (void)lang; }
void text_xlate_on_dispatch(struct CPUState* cpu, uint32_t target) { (void)cpu; (void)target; }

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
int      mdec_recently_active(uint32_t frames) { (void)frames; return 0; }
uint32_t mdec_get_decode_count(void) { return 0; }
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

/* Perfil del juego (guest_cycle_profile.c): freeze_heartbeat.c lo pregunta en Windows. */
#include "guest_cycle_profile.h"
uint64_t guest_cycle_profile_total(void) { return 0; }
uint64_t guest_cycle_profile_oldest(void) { return 0; }
int guest_cycle_profile_get(uint64_t seq, GcpSample *out) { return 0; }
