/* sfex2p-port: interrupciones.
 *
 * Reemplaza interrupts.c de psxrecomp (2.500 lineas). Cada fin de cuadro la
 * consola interrumpe al juego; el sistema (sfex_kernel.c) atiende el aviso y el
 * juego sigue donde estaba. El codigo generado pregunta aca al empezar cada
 * bloque: son unas 85.000 veces por cuadro, y casi siempre no hay nada.
 *
 * El juego nunca vuelve a permitir avisos dentro de uno, ni cambia de hilo ahi;
 * si volviera a otro lugar, el planificador (sfex_threads.c) retoma en el. */
#include <setjmp.h>
#include <stdint.h>
#include <string.h>

#include "cpu_state.h"
#include "gpu.h"
#include "interrupts.h"
#include "mod_runtime.h"
#include "psx_cycles.h"
#include "psx_runtime.h"
#include "psx_scheduler.h"
#include "psx_video_timing.h"
#include "savestate.h"
#include "sfex_log.h"

extern uint32_t i_stat, i_mask;          /* memory.c */
extern uint32_t psx_read_word(uint32_t addr);
extern void     dirty_ram_ld_delay_flush(CPUState* cpu);
extern int      psx_mod_function_entry_active(void);
extern uint32_t g_dirty_safe_resume_pc;
extern int      g_dirty_interp_active, g_cosim_dirty_pump_site, g_exec_phase, g_psx_dispatch_depth, g_psx_call_bail;

enum { SR = 12, CAUSE = 13, EPC = 14, K0 = 26 };
enum { SR_ON = 1, SR_HARDWARE = 1 << 10, SOFTWARE = 0x300, SR_BOOT = 1 << 22 };
#define CURRENT_TASK   0x108u            /* puntero al puntero del hilo actual */
#define VECTOR         0x80000080u
#define REST_CLAIMED   128u              /* ciclos libres despues de un aviso atendido */
#define REST_UNCLAIMED 8192u             /* y de uno que nadie atendio */

/* --- avisos pendientes ----------------------------------------------------------------- */
static uint32_t* s_cause;                /* CAUSE del procesador: su bit 10 sigue a los avisos */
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

/* --- fin de cuadro ------------------------------------------------------------------------- */
uint64_t g_vblank_raise_count, g_vblank_deliver_count, g_irq_deliver_count;
static uint32_t s_frame;                 /* ciclos desde el ultimo */
static void   (*s_sound)(void);          /* el sonido avanza con el tiempo del juego */
void psx_set_midframe_audio_pump(void (*fn)(void)) { s_sound = fn; }

void interrupts_service_scheduled_events(void)
{
    while (psx_vblank_edge_due(s_frame)) {
        psx_vblank_consume_edge(&s_frame);
        psx_irq_raise(IRQ_VBLANK, 0);
        g_vblank_raise_count++;
        gpu_vblank_tick();
        if (s_sound) s_sound();
    }
}
void     interrupts_advance_cycles(uint32_t cycles) { s_frame += cycles; interrupts_service_scheduled_events(); }
uint32_t interrupts_cycles_to_vblank(void) { return psx_vblank_cycles_to_edge(s_frame); }
uint32_t interrupts_get_cycles_since_vblank(void) { return s_frame; }
void     interrupts_set_cycles_since_vblank(uint32_t v) { s_frame = v; }

/* --- estado -------------------------------------------------------------------------------------- */
static int      s_inside;                /* atendiendo un aviso */
static uint32_t s_pc;                    /* bloque que esta por empezar */
static uint32_t s_checked_pc;
static uint64_t s_checked_at = UINT64_MAX;
static uint64_t s_rest_until, s_entries;
static jmp_buf  s_back;                  /* adonde vuelve el sistema al terminar de atender */
static unsigned s_host_calls;
/* Del estado guardado: se devuelven como vinieron (sfex2p-port no los usa). */
static uint32_t s_sio_seq, s_kept;
static uint64_t s_sio_cycle;

int      g_rfe_escape_pending, g_exc_escape_reason = PSX_EXC_ESCAPE_NONE;
uint32_t g_exception_real_epc;

int      psx_get_in_exception(void) { return s_inside; }
uint32_t psx_last_irq_check_pc(void) { return s_checked_pc; }
uint32_t psx_compiled_irq_resume_pc(void) { return s_pc; }
void psx_irq_arm_compiled_resume_pc(uint32_t pc) { if (pc && !(pc & 3u)) s_pc = s_checked_pc = pc; }

/* --- atender ----------------------------------------------------------------------------------------- */
static uint32_t current_task(void)
{
    const uint32_t at = psx_read_word(CURRENT_TASK);
    return at ? psx_read_word(at & 0x1FFFFFFFu) : 0;
}
static int same_pc(uint32_t a, uint32_t b) { return !((a ^ b) & 0x1FFFFFFFu); }

/* La rutina del sistema: lui / addiu / jr que dejo en el vector. */
static uint32_t handler(CPUState* cpu, uint32_t sr)
{
    if (sr & SR_BOOT) return 0xBFC00180u;
    const uint32_t low = cpu->read_word(VECTOR + 4u), reg = low >> 16 & 31u;
    const uint32_t target = (cpu->read_word(VECTOR) << 16) + (uint32_t)(int32_t)(int16_t)low;
    if (reg) cpu->gpr[reg] = target;
    return target;
}

static void deliver(CPUState* cpu, uint32_t pc, uint32_t sr)
{
    uint32_t gpr[32];
    const uint32_t stat = i_stat, task = current_task(), hi = cpu->hi, lo = cpu->lo;
    const int depth = g_psx_dispatch_depth, interp = g_dirty_interp_active, phase = g_exec_phase;
    const uint32_t dirty_pc = g_dirty_safe_resume_pc;
    const unsigned host_calls = s_host_calls;
    ModFunctionEntryContext mods;

    s_entries++;
    g_irq_deliver_count++;               /* informe de cuelgue de Windows */
    if (i_stat & i_mask & 1u << IRQ_VBLANK) g_vblank_deliver_count++;
    s_inside = 1;
    cpu->cop0[CAUSE] &= ~0x7Cu;
    psx_irq_refresh_cause_ip2();
    cpu->cop0[SR] = (sr & ~0x3Fu) | (sr & 0x0Fu) << 2;
    cpu->cop0[EPC] = g_exception_real_epc = pc;
    g_rfe_escape_pending = 0;
    g_exc_escape_reason = PSX_EXC_ESCAPE_NONE;
    memcpy(gpr, cpu->gpr, sizeof gpr);
    const uint32_t target = handler(cpu, sr);

    g_psx_call_bail = 0;
    g_dirty_interp_active = 0;
    g_dirty_safe_resume_pc = 0;
    g_exec_phase = 3;
    g_psx_dispatch_depth = 0;
    mod_runtime_function_entry_context_save(&mods);
    for (;;) {                           /* 1 = termino; 2 = el sistema sigue en otro punto */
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
    g_dirty_interp_active = interp;
    g_dirty_safe_resume_pc = dirty_pc;
    g_exec_phase = phase;
    g_psx_dispatch_depth = depth;

    const int back = same_pc(cpu->pc, pc);
    if (back) {                          /* el juego sigue como si nada (k0 queda como lo dejo el sistema) */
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
    if (told++ < 8) sfex_logf("sfex: aviso atendido en %08X vuelve a %08X\n", (unsigned)pc, (unsigned)cpu->pc);
    if (psx_scheduler_can_resume_at(cpu->pc)) {
        psx_cyc_batch_flush();
        s_pc = 0;
        g_dirty_interp_active = 0;
        psx_scheduler_rfe_resume(cpu, cpu->pc, current_task());     /* no vuelve */
    }
}

static void look(CPUState* cpu)
{
    const uint32_t pc = g_dirty_safe_resume_pc ? g_dirty_safe_resume_pc : s_pc;
    const uint32_t sr = cpu->cop0[SR], waiting = i_stat & i_mask;
    if (g_psx_savestate_pending) savestate_poll(cpu, pc);
    if (!(sr & SR_ON) || !((waiting && (sr & SR_HARDWARE)) || (cpu->cop0[CAUSE] & sr & SOFTWARE))) return;
    if (!pc || (pc & 3u)) return;        /* sin saber donde volver, se atiende en el proximo bloque */
    s_checked_pc = pc;
    s_checked_at = psx_get_cycle_count();
    if (s_rest_until) {
        if (s_checked_at < s_rest_until) return;
        s_rest_until = 0;
    }
    dirty_ram_ld_delay_flush(cpu);
    deliver(cpu, pc, sr);
}
void psx_check_interrupts(CPUState* cpu)
{
    psx_cyc_batch_flush();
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

/* --- volver ---------------------------------------------------------------------------------------------- */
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

/* --- arranque y estados --------------------------------------------------------------------------------------- */
static void forget(void)
{
    s_inside = 0;
    s_rest_until = 0;
    s_pc = s_checked_pc = 0;
    s_checked_at = UINT64_MAX;
    s_sio_seq = 0;
    s_sio_cycle = psx_get_cycle_count();
    g_exception_real_epc = 0;
    g_rfe_escape_pending = 0;
    g_exc_escape_reason = PSX_EXC_ESCAPE_NONE;
    g_dirty_safe_resume_pc = 0;
    g_cosim_dirty_pump_site = 0;
}
void interrupts_init(void)
{
    g_psx_dispatch_depth = 0;
    s_frame = 0;
    s_entries = g_vblank_raise_count = 0;
    s_kept = 0;
    i_stat = i_mask = 0;
    forget();
}
void interrupts_resync_after_restore(void)
{
    const uint64_t rest = s_rest_until, sio = s_sio_cycle;
    const uint32_t seq = s_sio_seq;
    forget();
    gpu_vblank_clear_deferred_present();
    if (s_kept) { s_rest_until = rest; s_sio_cycle = sio; s_sio_seq = seq; }
    s_kept = 0;
}
void interrupts_resume_timing_get(PsxIrqResumeTiming* out)
{
    if (out) *out = (PsxIrqResumeTiming){ .cooldown_until = s_rest_until, .sio_seq_seen = s_sio_seq, .sio_progress_cycle = s_sio_cycle };
}
void interrupts_resume_timing_set(const PsxIrqResumeTiming* in)
{
    if (!in) return;
    s_rest_until = in->cooldown_until;
    s_sio_seq = in->sio_seq_seen;
    s_sio_cycle = in->sio_progress_cycle;
    s_kept = 1;
}

/* Un estado solo se guarda entre bloques, sin una llamada del port a medias. */
void     psx_snapshot_host_call_begin(void) { s_host_calls++; }
void     psx_snapshot_host_call_end(void) { if (s_host_calls) s_host_calls--; }
void     psx_snapshot_host_call_reset(void) { s_host_calls = 0; }
unsigned psx_snapshot_host_call_depth(void) { return s_host_calls; }
int      psx_irq_resume_context_snapshot_site(void) { return g_cosim_dirty_pump_site; }
uint32_t psx_irq_resume_context_snapshot_pc(void) { return g_dirty_safe_resume_pc; }
int psx_irq_resume_context_snapshot_safe_at(uint32_t pc)
{
    (void)pc;
    return !psx_mod_function_entry_active() && !s_host_calls && !g_cosim_dirty_pump_site;
}

/* --- lo que pregunta psxrecomp ------------------------------------------------------------------------------------ */
uint64_t psx_exception_setjmp_epoch(void) { return s_entries; }
int psx_deferred_switch_is_pending(void) { return 0; }
int psx_interrupt_delivery_needed(const CPUState* cpu)
{
    const uint32_t sr = cpu->cop0[SR];
    return !s_inside && (i_stat & i_mask) && (sr & SR_ON) && (sr & SR_HARDWARE) && psx_get_cycle_count() >= s_rest_until;
}
uint32_t cycles_to_next_event(void)
{
    extern uint32_t timers_cycles_to_irq(uint32_t), cdrom_cycles_to_irq(uint32_t), dma_cycles_to_irq(uint32_t);
    uint32_t best = i_mask & 1u << IRQ_VBLANK ? interrupts_cycles_to_vblank() : 0xFFFFFFFFu, n;
    if ((n = timers_cycles_to_irq(i_mask)) < best) best = n;
    if ((n = cdrom_cycles_to_irq(i_mask)) < best) best = n;
    if ((n = dma_cycles_to_irq(i_mask)) < best) best = n;
    return best;
}
/* Para el informe de cuelgue. */
void psx_get_freeze_diag(uint64_t* checks, uint32_t* dispatches, int* inside, int* rest, uint64_t* entries, uint64_t* again)
{
    const uint64_t now = psx_get_cycle_count();
    if (checks) *checks = s_entries;
    if (dispatches) *dispatches = 0;
    if (inside) *inside = s_inside;
    if (rest) *rest = s_rest_until > now ? (int)(s_rest_until - now) : 0;
    if (entries) *entries = s_entries;
    if (again) *again = 0;
}
void psx_interrupt_check_path_diag(uint64_t* a, uint64_t* b, uint64_t* c, uint64_t* d, uint64_t* e, uint64_t* f)
{
    uint64_t* const all[6] = { a, b, c, d, e, f };
    for (int i = 0; i < 6; i++) if (all[i]) *all[i] = 0;
}
