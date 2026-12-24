/* sfex2p-port: que funcion en C corresponde a cada direccion del juego.
 *
 * Reemplaza al interprete (dirty_ram_interp.c) y al cargador de modulos
 * (overlay_loader.c) de psxrecomp, y a lo que colgaba de ellos. El programa y los
 * modulos del disco estan traducidos completos (aot/overlays.json;
 * tools/prueba/entradas_modulos.py revisa que no falte nada), tambien los que el port
 * cambia en memoria: Camera Edit con 19 escenarios y los escenarios de Practice
 * ("prepared_files"). Una direccion sin traducir es un error y se dice cual.
 *
 * Varios modulos usan la misma memoria (cada personaje, cada pantalla): el codigo
 * generado trae las versiones posibles de cada direccion con los rangos y la suma de
 * sus bytes, y aca se comprueba cual es la que esta cargada. */
#include <stdint.h>
#include <string.h>

#include "code_provider.h"
#include "crc32.h"
#include "cpu_state.h"
/* Las tablas del interprete no existen: aca abajo quedan solo los nombres. */
#define g_dirty_ram_pc_table  undefined_pc_table
#define g_dirty_ram_block_log undefined_block_log
#include "interp_report.h"
#undef g_dirty_ram_pc_table
#undef g_dirty_ram_block_log
#include "overlay_api.h"
#include "overlay_loader.h"
#include "psx_segment_miss.h"
#include "sfex_code.h"
#include "sfex_log.h"

#define RAM_BYTES 0x200000u

extern void psx_unknown_dispatch(CPUState* cpu, uint32_t addr, uint32_t phys);
extern int  psx_game_text_native_ok(uint32_t addr);
extern int  psx_dispatch_game_compiled(CPUState* cpu, uint32_t addr);
extern int  psx_overlay_dispatch(CPUState* cpu, uint32_t addr);
extern uint8_t* memory_get_ram_ptr(void);

/* 1 = se ejecuto. */
int sfex_code_run(CPUState* cpu, uint32_t addr)
{
    if (psx_game_text_native_ok(addr) && psx_dispatch_game_compiled(cpu, addr)) return 1;
    return psx_overlay_dispatch(cpu, addr);
}

/* --- que version esta cargada ------------------------------------------------------------- */
#define SEEN 16384u                      /* respuestas guardadas mientras el codigo no cambie */
static struct { const uint32_t* ranges; uint32_t crc, version; int same; } s_seen[SEEN];

int psx_overlay_static_code_matches(const uint32_t* ranges, uint32_t count, uint32_t crc)
{
    const uint8_t* const ram = memory_get_ram_ptr();
    uint32_t version = 0, sum = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < count; i++) version += sfex_code_version(ranges[i * 2u] & (RAM_BYTES - 1u), ranges[i * 2u + 1u]);

    const uintptr_t key = (uintptr_t)ranges;
    const uint32_t slot = (uint32_t)(key >> 3 ^ key >> 17 ^ crc) & (SEEN - 1u);
    if (s_seen[slot].ranges == ranges && s_seen[slot].crc == crc && s_seen[slot].version == version) return s_seen[slot].same;

    for (uint32_t i = 0; i < count; i++) {
        const uint32_t at = ranges[i * 2u] & (RAM_BYTES - 1u), len = ranges[i * 2u + 1u];
        if (len > RAM_BYTES - at) return 0;
        sfex_code_watch(at, len);        /* desde ahora, escribir ahi cambia la version */
        sum = crc32_update(sum, ram + at, len);
    }
    s_seen[slot].ranges = ranges;
    s_seen[slot].crc = crc;
    s_seen[slot].version = version;
    return s_seen[slot].same = (sum ^ 0xFFFFFFFFu) == crc;
}
/* Una funcion traducida a la que se quiso entrar por un punto que no conoce. */
void psx_native_bad_entry(CPUState* cpu, uint32_t function, uint32_t pc)
{
    sfex_logf("sfex: codigo: %08X no es una entrada de la funcion %08X\n", (unsigned)pc, (unsigned)function);
    psx_unknown_dispatch(cpu, pc, pc & 0x1FFFFFFFu);
}

/* --- lo que preguntan otras partes de psxrecomp y el port no usa ---------------------------------
 * Lo que contestaban el interprete sin nada que interpretar y el cargador sin modulos
 * sueltos. Lo pide el codigo generado, main.cpp y los informes de cierre. */
/* codigo generado */
int g_ls_mode, g_ls_replay_active, g_psx_precise_slice;
int psx_slice_block_impl(CPUState* cpu, uint32_t pc, uint32_t cycles, int effects) { (void)cpu; (void)pc; (void)cycles; (void)effects; return 0; }
void psx_precise_slice_init_from_env(void) {}
int g_psx_cps_mode = 1, g_call_unit_depth, g_exec_phase, g_precise_mode, g_insn_log_frozen;
/* donde empieza y termina el programa; main.cpp los pone al cargarlo */
uint32_t g_overlay_region_floor = 0x98000u, g_text_image_lo = 0xFFFFFFFFu;

/* contadores: cero */
uint64_t g_dirty_ram_blocks_run, g_dirty_ram_insns_run, g_dirty_window_dispatches, g_dirty_ram_aborts, g_dirty_ram_guard_yields;
uint64_t g_dirty_ram_native_handoffs, g_dirty_ram_unsupported_midblock, g_dirty_pump_count, g_dirty_pump_max_gap_insns;
uint64_t g_dirty_ram_block_log_seq, g_dirty_ram_block_log[8], g_dirty_ram_pc_table[8];
uint32_t g_dirty_ram_last_unsupported_entry, g_dirty_ram_last_unsupported_entry_ra, g_dirty_ram_last_unsupported_entry_sp;
uint32_t g_dirty_ram_last_unsupported_insns, g_dirty_ram_last_unsupported_pc, g_dirty_ram_last_unsupported_insn;
const char* g_dirty_ram_last_unsupported_reason;
uint64_t g_slice_fired, g_slice_irq_taken;
uint32_t g_slice_exit_pc, g_slice_exit_reason, g_slice_exit_iter, g_slice_exit_want;
uint32_t g_slice_exit_dispatchable, g_slice_exit_dirty, g_slice_exit_in_text;
void dirty_ram_pc_table_game_load(void) {}
void dirty_ram_pc_table_preload(PsxInterpPreload* out) { memset(out, 0, sizeof *out); }
int  dirty_ram_re954_json(char* out, int room) { (void)out; (void)room; return 0; }
int  dirty_ram_xprobe_json(char* out, int room) { (void)out; (void)room; return 0; }
int  psx_interp_report_json(char* out, int room, const PsxInterpReportInput* in) { (void)out; (void)room; (void)in; return 0; }
uint64_t psx_interp_after_entry(uint64_t total, uint64_t before, int started) { (void)total; (void)before; (void)started; return 0; }

/* Los estados guardan una lectura a medias del interprete: en el codigo traducido no hay. */
void dirty_ram_ld_delay_save(DirtyRamLoadDelay* out) { memset(out, 0, sizeof *out); }
void dirty_ram_ld_delay_restore_from_state(const DirtyRamLoadDelay* in) { (void)in; }

uint64_t    psx_segment_miss_total(void) { return 0; }
uint32_t    psx_segment_miss_unique(void) { return 0; }
const char* psx_segment_miss_kind_name(uint32_t kind) { (void)kind; return "game"; }
uint32_t    psx_segment_miss_summary(uint32_t* a, uint32_t* b, uint64_t* c, uint32_t* d, uint32_t most) { (void)a; (void)b; (void)c; (void)d; (void)most; return 0; }

/* cargador */
void     overlay_loader_init(const char* dir, const char* id, uint32_t config) { (void)dir; (void)id; (void)config; }
int      overlay_loader_native_block_add(uint32_t addr) { (void)addr; return 0; }
unsigned overlay_loader_codegen_hash(void) { return PSX_OVERLAY_CODEGEN_HASH; }
char*    overlay_loader_code_set_lines(unsigned* count) { if (count) *count = 0; return NULL; }
void     overlay_loader_set_code_observer(OverlayCodeObserver fn) { (void)fn; }
void     overlay_loader_admit_begin(void) {}
void     overlay_loader_admit_end(void) {}
void     overlay_loader_admit_rescan(void) {}
int      overlay_loader_admit(const char* unit) { (void)unit; return 1; }
int      overlay_loader_unit_present(const char* unit) { (void)unit; return 0; }
int      overlay_loader_load_unit(const char* unit) { (void)unit; return 0; }
int      overlay_loader_load_frozen(void) { return 0; }
int      overlay_loader_registered_count(void) { return 0; }
int      overlay_loader_call_unit_depth(void) { return 0; }
uint32_t overlay_loader_get_inprogress(void) { return 0; }
void overlay_loader_get_counters(uint32_t* loads, uint32_t* invalid, uint32_t* gone, uint64_t* native, uint64_t* interp, uint64_t* stale,
                                 uint32_t* pc, uint32_t* addr, uint32_t* size, int* regions, uint32_t* again)
{
    uint32_t* const words[] = { loads, invalid, gone, pc, addr, size, again };
    uint64_t* const longs[] = { native, interp, stale };
    for (int i = 0; i < 7; i++) if (words[i]) *words[i] = 0;
    for (int i = 0; i < 3; i++) if (longs[i]) *longs[i] = 0;
    if (regions) *regions = 0;
}
void overlay_loader_get_ci_skip_diag(uint64_t* a, uint64_t* b, uint64_t* c, uint64_t* d, uint64_t* e, uint64_t* f)
{
    uint64_t* const all[] = { a, b, c, d, e, f };
    for (int i = 0; i < 6; i++) if (all[i]) *all[i] = 0;
}
void overlay_loader_get_load_timing(uint64_t* total, uint64_t* most, uint64_t* last) { overlay_loader_get_ci_skip_diag(total, most, last, 0, 0, 0); }
void overlay_loader_take_hot_native(uint32_t* pc, uint64_t* calls) { if (pc) *pc = 0; if (calls) *calls = 0; }
void overlay_loader_get_shadow_summary(uint64_t* calls, uint64_t* wrong, uint32_t* pc) { overlay_loader_get_ci_skip_diag(calls, wrong, 0, 0, 0, 0); if (pc) *pc = 0; }
void overlay_loader_get_miss_reasons(uint64_t* a, uint64_t* b) { memset(a, 0, PSX_INTERP_MISS_REASONS * sizeof *a); memset(b, 0, PSX_INTERP_MISS_REASONS * sizeof *b); }
void overlay_loader_get_status(int* active, int* registered, int* regions, char* dir, int dir_room, char* id, int id_room,
                               uint32_t* checked, int most, int* written, uint32_t* crc, int* found)
{
    int* const all[] = { active, registered, regions, written, found };
    for (int i = 0; i < 5; i++) if (all[i]) *all[i] = 0;
    if (dir && dir_room > 0) *dir = 0;
    if (id && id_room > 0) *id = 0;
    if (crc) *crc = 0;
    (void)checked; (void)most;
}
/* informe de cuelgue de Windows (guest_cycle_profile.c) */
uint32_t overlay_loader_native_inprogress(void) { return 0; }
int      psx_exec_phase(void) { return 0; }
/* compilar modulos mientras se juega */
static const CodeProvider s_none = { .name = "none" };
const CodeProvider* code_provider_active(void) { return &s_none; }
void code_provider_init(const char* name, int ready) { (void)name; (void)ready; }
int  code_provider_session_seal_interpreted(void) { return 0; }
int  code_provider_session_end_interpreted(void) { return 1; }
int  code_provider_session_interpreted_sealed(void) { return 0; }
