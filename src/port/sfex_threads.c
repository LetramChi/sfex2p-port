/* sfex2p-port: los hilos del juego y lo que el procesador le pide al sistema.
 *
 * Reemplaza traps.c de psxrecomp. El juego reparte su trabajo en hilos que se
 * pasan el turno a mano (ChangeThread), unas cuatro veces por cuadro. Todo lo
 * de un hilo esta en la memoria del juego (su ficha, TCB), asi que cambiar es
 * guardar los registros en una, soltar lo que habia en marcha y empezar desde
 * la otra. Cargar un estado usa el mismo camino. */
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cpu_state.h"
#include "interrupts.h"
#include "mod_runtime.h"
#include "psx_cycles.h"
#include "psx_runtime.h"
#include "psx_scheduler.h"
#include "sfex_log.h"

extern void psx_exception_longjmp(void);
extern void psx_irq_refresh_cause_ip2(void);
extern void psx_irq_arm_compiled_resume_pc(uint32_t pc);
extern void psx_check_interrupts_dispatch_entry(CPUState* cpu, uint32_t pc);
extern void psx_snapshot_host_call_reset(void);
extern void psx_crash_trace_dump(const char* reason, void* info);
extern void psx_fatal_halt(const char* reason);
extern int  g_psx_dispatch_depth, g_call_unit_depth;

enum { SR = 12, CAUSE = 13, EPC = 14, K0 = 26 };
/* Ficha de un hilo: estado, 32 registros desde +8, y despues: */
enum { T_REGS = 0x08, T_PC = 0x88, T_HI = 0x8C, T_LO = 0x90, T_SR = 0x94, T_CAUSE = 0x98, T_BYTES = 0xC0 };
enum { READY = 0x4000, CLOSED = 0x1000 };
#define CURRENT      0x108u              /* donde esta el puntero al hilo actual */
#define TABLE        0x110u
#define SYSCALL_CODE (8u << 2)

static jmp_buf s_loop;                   /* el planificador */
static struct { psx_run_reason_t why; uint32_t pc; } s_next;
static int      s_running, s_leave, s_resumed, s_check_edge, s_armed;
static uint32_t s_return_to;             /* quien paso el turno, por si el otro termina */

/* Contrato de llamadas del codigo generado (cpu_state.h). */
int      g_psx_call_bail;
uint64_t g_psx_bail_first, g_psx_bail_resolved, g_psx_bail_flattened, g_psx_bail_anomaly;
void psx_bail_record(uint32_t site, uint32_t site_sp, uint32_t pc, uint32_t sp) { (void)site; (void)site_sp; (void)pc; (void)sp; }

static void stop(const char* what, uint32_t a, uint32_t b)
{
    char text[160];
    snprintf(text, sizeof text, "%s (%08X, %08X)", what, (unsigned)a, (unsigned)b);
    sfex_logf("sfex: fatal: %s\n", text);
    psx_crash_trace_dump(text, NULL);
    psx_fatal_halt(text);
}

/* --- fichas ------------------------------------------------------------------------------ */
static uint32_t task_now(CPUState* cpu)
{
    const uint32_t at = cpu->read_word(CURRENT);
    return at ? cpu->read_word(at) : 0;
}
uint32_t psx_sched_current_tcb(CPUState* cpu) { return task_now(cpu); }
static void set_task(CPUState* cpu, uint32_t task)
{
    const uint32_t at = cpu->read_word(CURRENT);
    if (at) cpu->write_word(at, task);
}
static int is_task(CPUState* cpu, uint32_t task)
{
    const uint32_t base = cpu->read_word(TABLE), size = cpu->read_word(TABLE + 4u);
    return base && size && task - base < size && (task - base) % T_BYTES == 0;
}
static void save_task(CPUState* cpu, uint32_t task, uint32_t pc)
{
    const uint32_t sr = cpu->cop0[SR];
    for (uint32_t i = 1; i < 32u; i++) if (i != K0) cpu->write_word(task + T_REGS + i * 4u, cpu->gpr[i]);
    cpu->write_word(task + T_PC, pc);
    cpu->write_word(task + T_HI, cpu->hi);
    cpu->write_word(task + T_LO, cpu->lo);
    cpu->write_word(task + T_SR, (sr & ~0x3Fu) | (sr & 0x0Fu) << 2);
    cpu->write_word(task + T_CAUSE, cpu->cop0[CAUSE]);
}
static uint32_t load_task(CPUState* cpu, uint32_t task)
{
    for (uint32_t i = 1; i < 32u; i++) if (i != K0) cpu->gpr[i] = cpu->read_word(task + T_REGS + i * 4u);
    cpu->hi = cpu->read_word(task + T_HI);
    cpu->lo = cpu->read_word(task + T_LO);
    const uint32_t sr = cpu->read_word(task + T_SR);
    cpu->cop0[SR] = (sr & ~0x0Fu) | (sr >> 2 & 0x0Fu);
    cpu->cop0[CAUSE] = cpu->read_word(task + T_CAUSE);
    psx_irq_refresh_cause_ip2();
    return cpu->gpr[K0] = cpu->read_word(task + T_PC);
}

/* --- planificador --------------------------------------------------------------------------- */
int psx_is_dispatchable(uint32_t pc) { return pc != 0 && pc != PSX_EXC_SENTINEL_PC; }

/* 1: seguir en el mismo hilo; 0: no se puede. Si cambia, no vuelve. */
static int change_task(CPUState* cpu, uint32_t to)
{
    const uint32_t from = task_now(cpu);
    if (!is_task(cpu, from) || !is_task(cpu, to)) return 0;
    if (from == to) return 1;
    if (cpu->read_word(to) != READY) return 0;
    const uint32_t state = cpu->read_word(from);
    if (state == READY || state == CLOSED) save_task(cpu, from, cpu->gpr[31]);
    set_task(cpu, to);
    s_return_to = from;
    s_next.why = PSX_RUN_YIELD_TO_TCB;
    longjmp(s_loop, 1);
}

static void resume_soon(uint32_t pc)
{
    s_next.why = PSX_RUN_RESUME_CURRENT;
    s_next.pc = pc;
    s_resumed = s_check_edge = 1;
    psx_irq_arm_compiled_resume_pc(pc);
}
/* Estado cargado con el juego en marcha: se suelta todo y se sigue en pc. */
void psx_scheduler_resume_at(uint32_t pc)
{
    if (!psx_is_dispatchable(pc)) { stop("savestate restore: bad resume PC", pc, 0); return; }
    resume_soon(pc);
    longjmp(s_loop, 1);
}
/* Lo mismo, antes de arrancar. */
int psx_scheduler_arm_resume(uint32_t pc)
{
    if (!psx_is_dispatchable(pc)) return 0;
    resume_soon(pc);
    s_armed = 1;
    return 1;
}
int psx_scheduler_can_resume_at(uint32_t pc) { return s_running && psx_is_dispatchable(pc); }
void psx_scheduler_rfe_resume(CPUState* cpu, uint32_t pc, uint32_t task)
{
    (void)cpu; (void)task;
    s_next.why = PSX_RUN_RESUME_CURRENT;
    s_next.pc = pc;
    longjmp(s_loop, 1);
}

void psx_scheduler_run(CPUState* cpu)
{
    s_running = 1;
    if (!s_armed) s_next.why = PSX_RUN_CONTINUE;
    s_armed = 0;
    for (;;) {
        if (setjmp(s_loop)) {            /* lo que habia en marcha quedo sin cerrar */
            const ModFunctionEntryContext none = {0};
            psx_snapshot_host_call_reset();
            mod_runtime_function_entry_context_restore(&none);
            g_psx_dispatch_depth = g_psx_call_bail = g_call_unit_depth = 0;
            psx_in_device_service = 0;
            if (g_psx_cyc_local_acc) *g_psx_cyc_local_acc = 0;
            g_psx_cyc_local_acc = NULL;
            g_psx_cyc_bb_defer = 0;
            g_psx_cyc_batch = 0;
        }
        if (s_next.why == PSX_RUN_RETURN_TO_LOBBY) break;

        const int resumed = s_next.why == PSX_RUN_RESUME_CURRENT && s_next.pc;
        uint32_t pc = cpu->pc;
        if (resumed) pc = s_next.pc;
        else if (is_task(cpu, task_now(cpu))) {
            pc = load_task(cpu, task_now(cpu));
            if (!psx_is_dispatchable(pc)) { stop("scheduler: bad thread PC", task_now(cpu), pc); break; }
        }
        cpu->pc = pc;
        s_next.why = PSX_RUN_CONTINUE;
        if (resumed) {
            psx_irq_arm_compiled_resume_pc(pc);
            if (s_check_edge) {          /* el estado se guardo justo antes de esta pregunta */
                s_check_edge = 0;
                psx_check_interrupts_dispatch_entry(cpu, pc);
            }
        }
        psx_dispatch(cpu, pc);

        /* El hilo termino. Si alguien le habia pasado el turno, vuelve a el. */
        if (!is_task(cpu, s_return_to) || s_return_to == task_now(cpu)) break;
        set_task(cpu, s_return_to);
        s_return_to = 0;
        s_next.why = PSX_RUN_YIELD_TO_TCB;
    }
    s_running = 0;
}

/* Salir del juego en marcha: reiniciar o volver al menu del port. */
void psx_request_return_to_lobby(void)
{
    s_leave = 1;
    if (!s_running) return;
    s_next.why = PSX_RUN_RETURN_TO_LOBBY;
    longjmp(s_loop, 1);
}
int  psx_return_to_lobby_requested(void) { return s_leave; }
void psx_clear_return_to_lobby(void) { s_leave = 0; }
int  psx_scheduler_top_level_resume_active(void) { return s_resumed; }
void psx_scheduler_top_level_resume_clear(void) { s_resumed = 0; }
void psx_scheduler_set_return_tcb(uint32_t task) { s_return_to = task; }
uint32_t psx_scheduler_return_tcb(void) { return s_return_to; }
void psx_hle_scheduler_set_default(int on) { (void)on; }
int  psx_hle_scheduler_enabled(void) { return 1; }

/* --- pedidos al sistema (SYSCALL) --------------------------------------------------------------- */
/* EnterCriticalSection (1) y ExitCriticalSection (2). La consola deja en la
 * ficha del hilo una copia de los registros; el juego puede leerla. */
static void critical(CPUState* cpu, uint32_t what)
{
    const uint32_t sr = cpu->cop0[SR], task = task_now(cpu);
    if (task && is_task(cpu, task)) {
        save_task(cpu, task, cpu->pc + 4u);
        const uint32_t saved = cpu->read_word(task + T_SR), on = 1u << 2 | 1u << 10;
        cpu->write_word(task + T_SR, what == 1u ? saved & ~on : saved | on);
        if (what == 1u) cpu->write_word(task + T_REGS + 2u * 4u, (sr & 0x401u) == 0x401u);
        cpu->write_word(task + T_CAUSE, (cpu->cop0[CAUSE] & ~(0x80000000u | 0x7Cu)) | SYSCALL_CODE);
    }
    if (what == 1u) {
        cpu->cop0[SR] = sr & ~1u;
        cpu->gpr[2] = sr & 1u;
    } else cpu->cop0[SR] = sr | 0x401u;
    cpu->pc = 0;
}
int psx_syscall(CPUState* cpu, uint32_t code)
{
    const uint32_t what = cpu->gpr[4], sr = cpu->cop0[SR];
    (void)code;
    if (what == 1u || what == 2u) { critical(cpu, what); return 0; }
    if (what == 3u) {
        if (!psx_get_in_exception() && change_task(cpu, cpu->gpr[5])) { cpu->pc = 0; return 0; }
        const uint32_t task = task_now(cpu);
        if (!task) {
            cpu->cop0[SR] = (sr & ~0x0Fu) | (sr >> 2 & 0x0Fu);
            cpu->pc = cpu->cop0[EPC];
            return 1;
        }
        /* Volver de un aviso: el hilo de la ficha sigue donde quedo. */
        const uint32_t k0 = cpu->read_word(task + T_REGS + K0 * 4u), cause = cpu->cop0[CAUSE];
        cpu->pc = load_task(cpu, task);
        cpu->gpr[K0] = k0;
        cpu->cop0[CAUSE] = cause;
        psx_irq_refresh_cause_ip2();
        if (psx_get_in_exception()) {
            g_exc_escape_reason = PSX_EXC_ESCAPE_SYSCALL_RETURN;
            g_rfe_escape_pending = 0;
            psx_exception_longjmp();
        }
        return 1;
    }
    if (!cpu->read_word(0x80000080u)) { stop("SYSCALL without a handler", what, cpu->pc); return 1; }
    cpu->cop0[EPC] = cpu->pc;
    cpu->cop0[CAUSE] = (cpu->cop0[CAUSE] & ~0x7Cu) | SYSCALL_CODE;
    cpu->cop0[SR] = (sr & ~0x3Fu) | (sr & 0x0Fu) << 2;
    psx_dispatch(cpu, sr & 0x00400000u ? 0xBFC00180u : 0x80000080u);
    return 1;
}

/* --- lo que no deberia pasar ------------------------------------------------------------------------ */
void psx_unknown_dispatch(CPUState* cpu, uint32_t addr, uint32_t phys)
{
    (void)phys;
    if (addr == 0) { cpu->pc = 0; return; }
    stop("unknown code address", addr, cpu->gpr[31]);
}
void psx_break(CPUState* cpu, uint32_t code, uint32_t pc) { (void)cpu; stop("BREAK", pc, code); }
int  psx_break_enter_guest_vector(CPUState* cpu, uint32_t pc) { (void)cpu; (void)pc; return 0; }
void psx_arith_overflow(CPUState* cpu) { stop("OVERFLOW", cpu->pc, 0); }
void psx_unaligned_access(CPUState* cpu, uint32_t addr, uint32_t pc)
{
    static int told;
    (void)cpu;
    if (told++ < 3) sfex_logf("sfex: direccion mal alineada %08X en %08X\n", (unsigned)addr, (unsigned)pc);
}
void psx_break_guest_vector_stats(uint32_t out[3]) { memset(out, 0, 3 * sizeof *out); }
void psx_changethread_in_handler_stats(uint32_t out[6]) { memset(out, 0, 6 * sizeof *out); }
/* El informe de cuelgue de Windows (freeze_heartbeat.c) escribe estos datos. */
uint32_t g_bail_first_site_ra, g_bail_first_wild_pc, g_bail_first_frame, g_bail_first_in_exc;
uint32_t g_ra_tw_latched, g_ra_tw_site, g_ra_tw_pc, g_ra_tw_prev_ra, g_ra_tw_frame, g_ra_tw_in_exc, g_ra_tw_sp;
void psx_bail_ledger_top(uint32_t* ra, uint32_t* pc, uint32_t* site_sp, uint32_t* sp, uint64_t* count, uint32_t* unique)
{
    uint32_t* const all[5] = { ra, pc, site_sp, sp, unique };
    for (int i = 0; i < 5; i++) if (all[i]) *all[i] = 0;
    if (count) *count = 0;
}
