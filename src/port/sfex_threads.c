/* sfex2p-port: the game's threads and what the processor asks of the system.
 *
 * It replaces psxrecomp's traps.c. The game splits its work in threads that
 * pass the turn by hand (ChangeThread), about four times per frame. Everything of
 * a thread is in the game's memory (its record, TCB), so switching is
 * saving the registers in one, letting go of what was running and starting from
 * the other. Loading a state uses the same path. */
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "sfex_cpu.h"
#include "sfex_console.h"
#include "sfex_game.h"
#include "sfex_crash.h"

extern void psx_exception_longjmp(void);
extern void psx_irq_refresh_cause_ip2(void);
extern void psx_irq_arm_compiled_resume_pc(uint32_t pc);
extern void psx_check_interrupts_dispatch_entry(CPUState* cpu, uint32_t pc);
extern void psx_snapshot_host_call_reset(void);
extern int  g_psx_dispatch_depth;

enum { SR = 12, CAUSE = 13, EPC = 14, K0 = 26 };
/* A thread's record: state, 32 registers from +8, and then: */
enum { T_REGS = 0x08, T_PC = 0x88, T_HI = 0x8C, T_LO = 0x90, T_SR = 0x94, T_CAUSE = 0x98, T_BYTES = 0xC0 };
enum { READY = 0x4000, CLOSED = 0x1000 };
#define CURRENT      0x108u              /* where the pointer to the current thread is */
#define TABLE        0x110u
#define SYSCALL_CODE (8u << 2)

static jmp_buf s_loop;                   /* the scheduler */
static struct { psx_run_reason_t why; uint32_t pc; } s_next;
static int      s_running, s_leave, s_resumed, s_check_edge, s_armed;
static uint32_t s_return_to;             /* who passed the turn, in case the other one ends */

/* Calling contract of the generated code (cpu_state.h). */
int      g_psx_call_bail;
uint64_t g_psx_bail_first, g_psx_bail_resolved, g_psx_bail_flattened;

static void stop(const char* what, uint32_t a, uint32_t b)
{
    char text[160];
    snprintf(text, sizeof text, "%s (%08X, %08X)", what, (unsigned)a, (unsigned)b);
    psx_fatal_halt(text);
}

/* --- thread records ---------------------------------------------------------------------- */
static uint32_t task_now(CPUState* cpu)
{
    const uint32_t at = psx_read_word(CURRENT);
    return at ? psx_read_word(at) : 0;
}
static void set_task(CPUState* cpu, uint32_t task)
{
    const uint32_t at = psx_read_word(CURRENT);
    if (at) psx_write_word(at, task);
}
static int is_task(CPUState* cpu, uint32_t task)
{
    const uint32_t base = psx_read_word(TABLE), size = psx_read_word(TABLE + 4u);
    return base && size && task - base < size && (task - base) % T_BYTES == 0;
}
static void save_task(CPUState* cpu, uint32_t task, uint32_t pc)
{
    const uint32_t sr = cpu->cop0[SR];
    for (uint32_t i = 1; i < 32u; i++) if (i != K0) psx_write_word(task + T_REGS + i * 4u, cpu->gpr[i]);
    psx_write_word(task + T_PC, pc);
    psx_write_word(task + T_HI, cpu->hi);
    psx_write_word(task + T_LO, cpu->lo);
    psx_write_word(task + T_SR, (sr & ~0x3Fu) | (sr & 0x0Fu) << 2);
    psx_write_word(task + T_CAUSE, cpu->cop0[CAUSE]);
}
static uint32_t load_task(CPUState* cpu, uint32_t task)
{
    for (uint32_t i = 1; i < 32u; i++) if (i != K0) cpu->gpr[i] = psx_read_word(task + T_REGS + i * 4u);
    cpu->hi = psx_read_word(task + T_HI);
    cpu->lo = psx_read_word(task + T_LO);
    const uint32_t sr = psx_read_word(task + T_SR);
    cpu->cop0[SR] = (sr & ~0x0Fu) | (sr >> 2 & 0x0Fu);
    cpu->cop0[CAUSE] = psx_read_word(task + T_CAUSE);
    psx_irq_refresh_cause_ip2();
    return cpu->gpr[K0] = psx_read_word(task + T_PC);
}

/* --- scheduler ------------------------------------------------------------------------------ */
int psx_is_dispatchable(uint32_t pc) { return pc != 0 && pc != PSX_EXC_SENTINEL_PC; }

/* 1: go on in the same thread; 0: not possible. If it switches, it does not come back. */
static int change_task(CPUState* cpu, uint32_t to)
{
    const uint32_t from = task_now(cpu);
    if (!is_task(cpu, from) || !is_task(cpu, to)) return 0;
    if (from == to) return 1;
    if (psx_read_word(to) != READY) return 0;
    const uint32_t state = psx_read_word(from);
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
/* State loaded with the game running: let go of everything and go on at pc. */
void psx_scheduler_resume_at(uint32_t pc)
{
    if (!psx_is_dispatchable(pc)) { stop("savestate restore: bad resume PC", pc, 0); return; }
    resume_soon(pc);
    longjmp(s_loop, 1);
}
/* The same, before starting. */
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
        if (setjmp(s_loop)) {            /* what was running was left unclosed */
            const ModFunctionEntryContext none = {0};
            psx_snapshot_host_call_reset();
            mod_runtime_function_entry_context_restore(&none);
            g_psx_dispatch_depth = g_psx_call_bail = 0;
            psx_in_device_service = 0;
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
            if (s_check_edge) {          /* the state was saved right before this question */
                s_check_edge = 0;
                psx_check_interrupts_dispatch_entry(cpu, pc);
            }
        }
        psx_dispatch(cpu, pc);

        /* The thread ended. If someone had passed it the turn, it goes back to them. */
        if (!is_task(cpu, s_return_to) || s_return_to == task_now(cpu)) break;
        set_task(cpu, s_return_to);
        s_return_to = 0;
        s_next.why = PSX_RUN_YIELD_TO_TCB;
    }
    s_running = 0;
}

/* Leaving the running game: restarting or going back to the port's menu. */
int  psx_return_to_lobby_requested(void) { return s_leave; }
void psx_scheduler_top_level_resume_clear(void) { s_resumed = 0; }
int  psx_hle_scheduler_enabled(void) { return 1; }

/* --- requests to the system (SYSCALL) ----------------------------------------------------------- */
/* EnterCriticalSection (1) and ExitCriticalSection (2). The console leaves a copy
 * of the registers in the thread's record; the game can read it. */
static void critical(CPUState* cpu, uint32_t what)
{
    const uint32_t sr = cpu->cop0[SR], task = task_now(cpu);
    if (task && is_task(cpu, task)) {
        save_task(cpu, task, cpu->pc + 4u);
        const uint32_t saved = psx_read_word(task + T_SR), on = 1u << 2 | 1u << 10;
        psx_write_word(task + T_SR, what == 1u ? saved & ~on : saved | on);
        if (what == 1u) psx_write_word(task + T_REGS + 2u * 4u, (sr & 0x401u) == 0x401u);
        psx_write_word(task + T_CAUSE, (cpu->cop0[CAUSE] & ~(0x80000000u | 0x7Cu)) | SYSCALL_CODE);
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
        /* Coming back from a notice: the record's thread goes on where it was. */
        const uint32_t k0 = psx_read_word(task + T_REGS + K0 * 4u), cause = cpu->cop0[CAUSE];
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
    if (!psx_read_word(0x80000080u)) { stop("SYSCALL without a handler", what, cpu->pc); return 1; }
    cpu->cop0[EPC] = cpu->pc;
    cpu->cop0[CAUSE] = (cpu->cop0[CAUSE] & ~0x7Cu) | SYSCALL_CODE;
    cpu->cop0[SR] = (sr & ~0x3Fu) | (sr & 0x0Fu) << 2;
    psx_dispatch(cpu, sr & 0x00400000u ? 0xBFC00180u : 0x80000080u);
    return 1;
}

/* --- what should not happen -------------------------------------------------------------------------- */
void psx_unknown_dispatch(CPUState* cpu, uint32_t addr, uint32_t phys)
{
    (void)phys;
    if (addr == 0) { cpu->pc = 0; return; }
    stop("unknown code address", addr, cpu->gpr[31]);
}
