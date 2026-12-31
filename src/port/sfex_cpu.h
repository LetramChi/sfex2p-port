/* sfex2p-port: the processor and the memory, as used by the game translated to C.
 *
 * The translator writes one C function for each one of the game, which works on CPUState and
 * calls what is here; that is why the names are its own. Time is counted by stretches: each
 * one adds its cycles on entering. */
#ifndef SFEX_CPU_H
#define SFEX_CPU_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct CPUState {
    uint32_t gpr[32], pc, hi, lo, cop0[32];
    uint32_t gte_data[32], gte_ctrl[32];            /* the 3D math (sfex_gte.c) */
    uint32_t (*read_word)(uint32_t addr);           /* psx_read_word; the translator calls it this */
    uint64_t muldiv_ts_done, gte_ts_done;           /* cycle at which they end */
    /* Half-done reads; the translated game does not use them, but they go in the save states. */
    uint8_t  read_absorb[33], read_absorb_which, read_fudge, ld_which_t;
    uint32_t ld_absorb;
} CPUState;

/* --- memory (sfex_memory.c) ------------------------------------------------------------- */
#define PSX_MAIN_RAM_BYTES 0x00200000u
extern uint8_t *g_psx_ram;                          /* 2 MB, repeated up to 8 */
uint32_t psx_read_word(uint32_t addr);
uint16_t psx_read_half(uint32_t addr);
uint8_t  psx_read_byte(uint32_t addr);
void     psx_write_word(uint32_t addr, uint32_t value);
void     psx_write_half(uint32_t addr, uint16_t value);
void     psx_write_byte(uint32_t addr, uint8_t value);

static inline const uint8_t *sfex_ram_at(uint32_t addr)
{
    const uint32_t phys = addr & 0x1FFFFFFFu;
    return addr < 0xC0000000u && phys < 0x00800000u ? g_psx_ram + (phys & (PSX_MAIN_RAM_BYTES - 1u)) : NULL;
}
static inline uint32_t sfex_load_word(uint32_t addr)
{
    const uint8_t *const p = sfex_ram_at(addr);
    uint32_t v;
    if (!p || (addr & 3u)) return psx_read_word(addr);
    memcpy(&v, p, 4);
    return v;
}
static inline uint16_t sfex_load_half(uint32_t addr)
{
    const uint8_t *const p = sfex_ram_at(addr);
    uint16_t v;
    if (!p || (addr & 1u)) return psx_read_half(addr);
    memcpy(&v, p, 2);
    return v;
}
static inline uint8_t sfex_load_byte(uint32_t addr)
{
    const uint8_t *const p = sfex_ram_at(addr);
    return p ? *p : psx_read_byte(addr);
}
#define psx_cyc_load_word(cpu, addr, reg, uses) sfex_load_word(addr)
#define psx_cyc_load_half(cpu, addr, reg, uses) sfex_load_half(addr)
#define psx_cyc_load_byte(cpu, addr, reg, uses) sfex_load_byte(addr)
#define psx_cyc_lwc2_read(cpu, addr)            sfex_load_word(addr)
#define PSX_STORE_WORD(cpu, addr, value)        psx_write_word((addr), (value))
#define PSX_STORE_HALF(cpu, addr, value)        psx_write_half((addr), (value))
#define PSX_STORE_BYTE(cpu, addr, value)        psx_write_byte((addr), (value))

/* --- time (sfex_time.c) ------------------------------------------------------------------- */
extern uint64_t psx_cycle_count, psx_next_service_cycle;
extern int      psx_in_device_service;
void psx_devices_service_to_now(void);
static inline void psx_advance_cycles(uint32_t cycles)
{
    if (!cycles) return;
    psx_cycle_count += cycles;
    if (!psx_in_device_service && psx_cycle_count >= psx_next_service_cycle) psx_devices_service_to_now();
}
#define psx_native_span_charge psx_advance_cycles
void     psx_muldiv_set(CPUState *cpu, uint32_t cycles);
void     psx_muldiv_stall(CPUState *cpu);
uint32_t psx_mult_latency_s(uint32_t v);
uint32_t psx_mult_latency_u(uint32_t v);
void     psx_gte_set(CPUState *cpu, uint32_t cycles);
void     psx_gte_stall(CPUState *cpu);
void     psx_gte_read(CPUState *cpu, uint32_t reg);
uint32_t psx_gte_cmd_latency(uint32_t op);

/* --- 3D math (sfex_gte.c) ------------------------------------------------------------------- */
void     gte_execute(CPUState *cpu, uint32_t op);
uint32_t gte_read_data(CPUState *cpu, uint8_t reg);
uint32_t gte_read_ctrl(CPUState *cpu, uint8_t reg);
void     gte_write_data(CPUState *cpu, uint8_t reg, uint32_t value);
void     gte_write_ctrl(CPUState *cpu, uint8_t reg, uint32_t value);
void     gte_canonicalize_cpu_state(CPUState *cpu);
void     gte_precision_store_word(uint32_t addr, uint8_t reg);      /* sfex_exact.c */

/* --- going from one function to another, notices and exits ------------------------------------ */
void psx_dispatch(CPUState *cpu, uint32_t addr);
void psx_dispatch_call(CPUState *cpu, uint32_t addr, uint32_t back);
static inline void call_by_address(CPUState *cpu, uint32_t addr) { psx_dispatch_call(cpu, addr, cpu->gpr[31]); }
void psx_native_bad_entry(CPUState *cpu, uint32_t function, uint32_t pc);
int  dirty_ram_text_native_ok_ranges_from(const uint32_t *ranges, uint32_t count, uint32_t pc);
#define PSX_STATIC_CODE_VALID(state, ranges, count, pc) dirty_ram_text_native_ok_ranges_from((ranges), (count), (pc))
int  psx_syscall(CPUState *cpu, uint32_t code);
/* Between one stretch and the next the devices' notices are handled (sfex_irq.c). */
void psx_check_interrupts_at(CPUState *cpu, uint32_t pc);
void psx_restore_state_escape(void);              /* go back to the saved moment: does not return */
#define PSX_BLOCK_EDGE(cpu, pc) psx_check_interrupts_at((cpu), (pc))
/* Coming back from a notice, or changing tasks, in the middle of a call. */
enum { PSX_EXC_ESCAPE_NONE, PSX_EXC_ESCAPE_RFE_RETURN, PSX_EXC_ESCAPE_SYSCALL_RETURN, PSX_EXC_ESCAPE_LEGACY_SENTINEL };
#define PSX_EXC_SENTINEL_PC 0x80000048u
extern int      g_rfe_escape_pending, g_exc_escape_reason, g_psx_call_bail;
extern uint64_t g_psx_bail_first, g_psx_bail_resolved, g_psx_bail_flattened;
void psx_rfe_mark_escape(void);
void psx_rfe_escape_check(CPUState *cpu);
extern volatile uint32_t g_psx_last_fn_entry;       /* for sfex_crash.txt */
static inline void debug_server_log_call_entry(uint32_t function) { g_psx_last_fn_entry = function; }

/* --- what the translator can do and this port does not use ------------------------------------ */
typedef struct PsxStaticCodeValidity { int unused; } PsxStaticCodeValidity;
#define psx_cyc_bb_defer_begin()         ((void)0)
#define psx_cyc_bb_defer_flush()         ((void)0)
static inline void psx_cyc_bb_defer_cleanup(int *guard) { (void)guard; }
#define psx_store_cycle_barrier()        ((void)0)
#define psx_cyc_step(cpu, uses)          ((void)(cpu))
#define psx_icache_fetch(cpu, pc)        ((void)(cpu))
#define psx_slice_block(cpu, pc, cycles, effects) 0
#define PSX_TRY_NATIVE_TAIL(cpu, pc, caller, body) do { } while (0)
#define PGXP_LOAD(op, addr, v)           ((void)0)
#define PGXP_STORE(op, addr, v)          ((void)0)
#define PGXP_ALU(op, v, a, b)            ((void)0)
#define PGXP_PLAIN_ALU(d, op, v, a, b)   ((void)0)
#define PGXP_FLOW_DEAD_ALU(d, op, v, a, b)   ((void)0)
#define PGXP_FLOW_ELIDED_ALU(d, op, v, a, b) ((void)0)
#define PGXP_MULDIV(op, hi, lo, a, b)    ((void)0)
#define PGXP_COP2(op, v, addr)           ((void)0)

#ifdef __cplusplus
}
#endif
#endif
