/* sfex2p-port: interrupts.
 *
 * It replaces psxrecomp's interrupts.c (2,500 lines). At each end of frame the
 * console interrupts the game; the system (sfex_kernel.c) handles the notice and the
 * game goes on where it was. The generated code asks here at the start of each
 * block: about 85,000 times per frame, and there is almost never anything.
 *
 * The game never allows notices again inside one, nor changes threads there;
 * if it came back to another place, the scheduler (sfex_threads.c) takes over from it. */
#include <setjmp.h>
#include <stdint.h>
#include <string.h>

#include "sfex_rollback.h"
#include "sfex_cpu.h"
#include "sfex_console.h"
#include "sfex_game.h"
#include "sfex_state.h"
#include "sfex_log.h"

extern uint32_t i_stat, i_mask;          /* memory.c */
extern uint32_t psx_read_word(uint32_t addr);
extern int      psx_mod_function_entry_active(void);
extern int      g_psx_dispatch_depth, g_psx_call_bail;

enum { SR = 12, CAUSE = 13, EPC = 14, K0 = 26 };
enum { SR_ON = 1, SR_HARDWARE = 1 << 10, SOFTWARE = 0x300, SR_BOOT = 1 << 22 };
#define CURRENT_TASK   0x108u            /* pointer to the pointer to the current thread */
#define VECTOR         0x80000080u
#define REST_CLAIMED   128u              /* free cycles after a handled notice */
#define REST_UNCLAIMED 8192u             /* and after one nobody handled */

/* --- pending notices ------------------------------------------------------------------- */
static uint32_t* s_cause;                /* the processor's CAUSE: its bit 10 follows the notices */
void psx_irq_refresh_cause_ip2(void)
{
    if (!s_cause) return;
    *s_cause = (*s_cause & ~(uint32_t)SR_HARDWARE) | (i_stat & i_mask & 0x7FFu ? SR_HARDWARE : 0);
}
void psx_irq_set_cause_ptr(uint32_t* p) { s_cause = p; psx_irq_refresh_cause_ip2(); }
void psx_irq_raise(uint32_t bit, uint32_t detail)
{
    (void)detail;
    i_stat |= 1u << bit;
    psx_irq_refresh_cause_ip2();
}

/* --- end of frame -------------------------------------------------------------------------- */
static uint32_t s_frame;                 /* cycles since the last one */
static void   (*s_sound)(void);          /* the sound advances with the game's time */
void psx_set_midframe_audio_pump(void (*fn)(void)) { s_sound = fn; }

void interrupts_service_scheduled_events(void)
{
    while (psx_vblank_edge_due(s_frame)) {
        psx_vblank_consume_edge(&s_frame);
        psx_irq_raise(IRQ_VBLANK, 0);
        gpu_vblank_tick();
        if (s_sound && !g_sfex_resimulating) s_sound();
    }
}
void     interrupts_advance_cycles(uint32_t cycles) { s_frame += cycles; interrupts_service_scheduled_events(); }
uint32_t interrupts_cycles_to_vblank(void) { return psx_vblank_cycles_to_edge(s_frame); }
uint32_t interrupts_get_cycles_since_vblank(void) { return s_frame; }
void     interrupts_set_cycles_since_vblank(uint32_t v) { s_frame = v; }

/* --- state --------------------------------------------------------------------------------------- */
static int      s_inside;                /* handling a notice */
static uint32_t s_pc;                    /* block about to start */
static uint32_t s_checked_pc;
static uint64_t s_checked_at = UINT64_MAX;
static uint64_t s_rest_until;
static jmp_buf  s_back;                  /* where the system goes back to when it finishes handling */
static unsigned s_host_calls;
/* From the save state: given back as they came (sfex2p-port does not use them). */
static uint32_t s_sio_seq, s_kept;
static uint64_t s_sio_cycle;

int      g_rfe_escape_pending, g_exc_escape_reason = PSX_EXC_ESCAPE_NONE;

int      psx_get_in_exception(void) { return s_inside; }
void psx_irq_arm_compiled_resume_pc(uint32_t pc) { if (pc && !(pc & 3u)) s_pc = s_checked_pc = pc; }

/* --- handling ---------------------------------------------------------------------------------------- */
static uint32_t current_task(void)
{
    const uint32_t at = psx_read_word(CURRENT_TASK);
    return at ? psx_read_word(at & 0x1FFFFFFFu) : 0;
}
static int same_pc(uint32_t a, uint32_t b) { return !((a ^ b) & 0x1FFFFFFFu); }

/* The system's routine: lui / addiu / jr left in the vector. */
static uint32_t handler(CPUState* cpu, uint32_t sr)
{
    if (sr & SR_BOOT) return 0xBFC00180u;
    const uint32_t low = psx_read_word(VECTOR + 4u), reg = low >> 16 & 31u;
    const uint32_t target = (psx_read_word(VECTOR) << 16) + (uint32_t)(int32_t)(int16_t)low;
    if (reg) cpu->gpr[reg] = target;
    return target;
}

static void deliver(CPUState* cpu, uint32_t pc, uint32_t sr)
{
    uint32_t gpr[32];
    const uint32_t stat = i_stat, task = current_task(), hi = cpu->hi, lo = cpu->lo;
    const int depth = g_psx_dispatch_depth;
    const unsigned host_calls = s_host_calls;
    ModFunctionEntryContext mods;

    s_inside = 1;
    cpu->cop0[CAUSE] &= ~0x7Cu;
    psx_irq_refresh_cause_ip2();
    cpu->cop0[SR] = (sr & ~0x3Fu) | (sr & 0x0Fu) << 2;
    cpu->cop0[EPC] = pc;
    g_rfe_escape_pending = 0;
    g_exc_escape_reason = PSX_EXC_ESCAPE_NONE;
    memcpy(gpr, cpu->gpr, sizeof gpr);
    const uint32_t target = handler(cpu, sr);

    g_psx_call_bail = 0;
    g_psx_dispatch_depth = 0;
    mod_runtime_function_entry_context_save(&mods);
    for (;;) {                           /* 1 = it ended; 2 = the system goes on at another point */
        const int how = setjmp(s_back);
        if (how) {
            mod_runtime_function_entry_context_restore(&mods);
            s_host_calls = host_calls;
            g_psx_dispatch_depth = 0;
        }
        if (how == 1) break;
        psx_dispatch(cpu, how == 2 ? cpu->pc : target);
        break;
    }
    g_psx_dispatch_depth = depth;

    const int back = same_pc(cpu->pc, pc);
    if (back) {                          /* the game goes on as if nothing happened (k0 stays as the system left it) */
        const int keep = g_exc_escape_reason == PSX_EXC_ESCAPE_RFE_RETURN && task && task == current_task();
        if (keep) gpr[K0] = cpu->gpr[K0];
        memcpy(cpu->gpr, gpr, sizeof gpr);
        cpu->hi = hi;
        cpu->lo = lo;
    }
    g_rfe_escape_pending = 0;
    g_exc_escape_reason = PSX_EXC_ESCAPE_NONE;
    if (!(cpu->cop0[SR] & SR_ON)) cpu->cop0[SR] = (cpu->cop0[SR] & ~0x0Fu) | (cpu->cop0[SR] >> 2 & 0x0Fu);
    s_inside = 0;
    s_rest_until = psx_get_cycle_count() + ((i_stat & i_mask) && i_stat == stat ? REST_UNCLAIMED : REST_CLAIMED);
    if (back) return;

    static int told;
    if (told++ < 8) sfex_logf("sfex: notice handled at %08X comes back to %08X\n", (unsigned)pc, (unsigned)cpu->pc);
    if (psx_scheduler_can_resume_at(cpu->pc)) {
        s_pc = 0;
        psx_scheduler_rfe_resume(cpu, cpu->pc, current_task());     /* no vuelve */
    }
}

static void look(CPUState* cpu)
{
    const uint32_t pc = s_pc;
    const uint32_t sr = cpu->cop0[SR], waiting = i_stat & i_mask;
    if (g_psx_savestate_pending) savestate_poll(cpu, pc);
    if (!(sr & SR_ON) || !((waiting && (sr & SR_HARDWARE)) || (cpu->cop0[CAUSE] & sr & SOFTWARE))) return;
    if (!pc || (pc & 3u)) return;        /* without knowing where to go back, it is handled at the next block */
    s_checked_pc = pc;
    s_checked_at = psx_get_cycle_count();
    if (s_rest_until) {
        if (s_checked_at < s_rest_until) return;
        s_rest_until = 0;
    }
    /* Not in front of a GTE command: the console would have done it already, and the system comes back after it
     * (sfex_kernel.c), in the middle of a block. The notice waits for the block that follows. */
    if ((psx_read_word(pc) >> 24 & 0xFEu) == 0x4Au) return;
    deliver(cpu, pc, sr);
}
void psx_check_interrupts(CPUState* cpu)
{
    if (!s_inside && ((i_stat & i_mask) || g_psx_savestate_pending || (cpu->cop0[CAUSE] & cpu->cop0[SR] & SOFTWARE)))
        look(cpu);
}
void psx_check_interrupts_at(CPUState* cpu, uint32_t pc)
{
    const uint32_t before = s_pc;
    s_pc = pc;
    psx_check_interrupts(cpu);
    s_pc = before;
}
int psx_interrupts_checked_at_current_cycle(uint32_t pc)
{
    return s_checked_at == psx_get_cycle_count() && same_pc(s_checked_pc, pc);
}
void psx_check_interrupts_dispatch_entry(CPUState* cpu, uint32_t pc)
{
    if (!psx_interrupts_checked_at_current_cycle(pc)) psx_check_interrupts_at(cpu, pc);
}

/* --- coming back ----------------------------------------------------------------------------------------- */
void psx_rfe_mark_escape(void)
{
    if (!s_inside) return;
    g_rfe_escape_pending = 1;
    g_exc_escape_reason = PSX_EXC_ESCAPE_RFE_RETURN;
}
void psx_rfe_escape_check(CPUState* cpu)
{
    (void)cpu;
    if (!g_rfe_escape_pending) return;
    g_rfe_escape_pending = 0;
    if (s_inside) longjmp(s_back, 1);
}
void psx_exception_longjmp(void) { longjmp(s_back, 1); }
void psx_restore_state_escape(void) { if (s_inside) longjmp(s_back, 2); }

/* --- start and states ----------------------------------------------------------------------------------------- */
static void forget(void)
{
    s_inside = 0;
    s_rest_until = 0;
    s_pc = s_checked_pc = 0;
    s_checked_at = UINT64_MAX;
    s_sio_seq = 0;
    s_sio_cycle = psx_get_cycle_count();
    g_rfe_escape_pending = 0;
    g_exc_escape_reason = PSX_EXC_ESCAPE_NONE;
}
void interrupts_init(void)
{
    g_psx_dispatch_depth = 0;
    s_frame = 0;
    s_kept = 0;
    i_stat = i_mask = 0;
    forget();
}
void interrupts_resync_after_restore(void)
{
    const uint64_t rest = s_rest_until, sio = s_sio_cycle;
    const uint32_t seq = s_sio_seq;
    forget();
    if (s_kept) { s_rest_until = rest; s_sio_cycle = sio; s_sio_seq = seq; }
    s_kept = 0;
}

/* A state is only saved between blocks, without one of the port's calls half done. */
void     psx_snapshot_host_call_begin(void) { s_host_calls++; }
void     psx_snapshot_host_call_end(void) { if (s_host_calls) s_host_calls--; }
void     psx_snapshot_host_call_reset(void) { s_host_calls = 0; }
unsigned psx_snapshot_host_call_depth(void) { return s_host_calls; }
