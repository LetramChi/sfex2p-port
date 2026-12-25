/* sfex2p-port: el despachador del juego: ir a la direccion que pide y volver.
 *
 * Es el bucle que psxrecomp genera junto con cada BIOS recompilada
 * (<BIOS>_dispatch.c, psx_dispatch_impl), sin su tabla de funciones: en su lugar
 * pregunta a sfex_kernel_run. Si psxrecomp cambia ese bucle, hay que traer el
 * cambio (docs/MANTENIMIENTO.md). */
#include <stdint.h>
#include <string.h>

#include "cpu_state.h"
#include "mod_plugins.h"
#include "psx_static_calls.h"
#include "sfex_code.h"
#include "sfex_kernel.h"

extern void psx_unknown_dispatch(CPUState* cpu, uint32_t addr, uint32_t phys);
extern void psx_check_interrupts(CPUState* cpu);
extern void psx_snapshot_host_call_begin(void), psx_snapshot_host_call_end(void);
extern int  dirty_ram_text_image_registered(void);
extern void dirty_ram_clear_image_baseline(void);
int g_psx_dispatch_depth;

/* --- el comienzo del juego ----------------------------------------------------------- */
static uint32_t s_entry;
static int      s_started;
void sfex_game_start_arm(uint32_t entry) { s_entry = entry & 0x1FFFFFFFu; s_started = 0; }
int  sfex_game_started(void) { return s_started; }
void sfex_game_started_restore(int started) { s_started = started != 0; }
static void look_for_start(uint32_t addr)
{
    /* Su primera direccion, o cualquiera de su programa si ya esta en la memoria. */
    if (!s_entry || ((addr & 0x1FFFFFFFu) != s_entry && !(dirty_ram_text_image_registered() &&
                     psx_game_address_in_text(addr) && psx_game_text_native_ok(addr)))) return;
    s_started = 1;
    dirty_ram_clear_image_baseline();
}

static void return_boundary(CPUState* cpu, uint32_t stop_addr)
{
    if (stop_addr != 0u) {
        PSX_BLOCK_EDGE(cpu, stop_addr);
        if (cpu->pc == stop_addr) cpu->pc = 0;
    } else {
        psx_check_interrupts(cpu);
    }
}

static void dispatch(CPUState* cpu, uint32_t addr, uint32_t stop_addr)
{
    const int outermost = g_psx_dispatch_depth++ == 0;
    /* La funcion llamada vuelve aqui solo con este $sp y con $ra == stop_addr. */
    const uint32_t sp_at_call = cpu->gpr[29];
    for (;;) {
        if (!s_started) look_for_start(addr);
        cpu->pc = 0;
        if (!sfex_kernel_run(cpu, addr) && !sfex_code_run(cpu, addr))
            psx_unknown_dispatch(cpu, addr, addr & 0x1FFFFFFFu);

        /* Vuelta de una interrupcion: sale directo a psx_check_interrupts. */
        psx_rfe_escape_check(cpu);
        if (g_psx_call_bail) {
            if (stop_addr != 0 && cpu->pc == stop_addr && cpu->gpr[29] == sp_at_call) {
                g_psx_call_bail = 0;
                g_psx_bail_resolved++;
                cpu->pc = 0;
                --g_psx_dispatch_depth;
                if (outermost) return_boundary(cpu, stop_addr);
                return;
            }
            if (!outermost) {
                --g_psx_dispatch_depth;
                return;                         /* que lo resuelva quien llamo */
            }
            g_psx_call_bail = 0;
            g_psx_bail_flattened++;
            addr = cpu->pc;
            continue;
        }
        if (cpu->pc == 0) {
            if (stop_addr != 0 && (cpu->gpr[29] != sp_at_call || cpu->gpr[31] != stop_addr)) {
                /* La funcion en C volvio, pero el juego se fue a otra parte. */
                g_psx_call_bail = 1;
                g_psx_bail_first++;
                cpu->pc = cpu->gpr[31];
                if (outermost) {
                    g_psx_call_bail = 0;
                    g_psx_bail_flattened++;
                    addr = cpu->pc;
                    continue;
                }
                --g_psx_dispatch_depth;
                return;
            }
            --g_psx_dispatch_depth;
            if (outermost) return_boundary(cpu, stop_addr);
            return;
        }
        if (stop_addr != 0 && cpu->pc == stop_addr) {
            /* Con otro $sp no es esta llamada la que vuelve, salvo que una
             * interrupcion haya cambiado entre la pila y el scratchpad. */
            const int was = sp_at_call - 0x1F800000u < 0x400u;
            const int is = cpu->gpr[29] - 0x1F800000u < 0x400u;
            if (cpu->gpr[29] != sp_at_call && !(cpu->gpr[31] == stop_addr && was != is)) {
                addr = cpu->pc;
                continue;
            }
            cpu->pc = 0;
            --g_psx_dispatch_depth;
            if (outermost) return_boundary(cpu, stop_addr);
            return;
        }
        addr = cpu->pc;
    }
}

void psx_dispatch(CPUState* cpu, uint32_t addr) { dispatch(cpu, addr, 0); }
void psx_dispatch_call(CPUState* cpu, uint32_t addr, uint32_t stop_addr) { dispatch(cpu, addr, stop_addr); }

/* Funciones del juego que psxrecomp podia responder sin correrlas: ninguna. */
int psx_vsync_query_hle_try(CPUState* cpu, uint32_t addr) { (void)cpu; (void)addr; return 0; }

/* --- llamar a una funcion del juego desde el port ------------------------------------ */
/* Como si el juego la llamara, y con sus registros como estaban al volver. */
uint32_t psx_mod_call_guest(CPUState* cpu, uint32_t fn, uint32_t ra, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3)
{
    uint32_t regs[32];
    const uint32_t pc = cpu->pc, hi = cpu->hi, lo = cpu->lo;
    memcpy(regs, cpu->gpr, sizeof regs);
    cpu->gpr[4] = a0;
    cpu->gpr[5] = a1;
    cpu->gpr[6] = a2;
    cpu->gpr[7] = a3;
    cpu->gpr[31] = ra;
    psx_snapshot_host_call_begin();                 /* sin guardar estados en el medio */
    dispatch(cpu, fn, ra);
    const uint32_t result = cpu->gpr[2];
    memcpy(cpu->gpr, regs, sizeof regs);
    cpu->pc = pc;
    cpu->hi = hi;
    cpu->lo = lo;
    psx_snapshot_host_call_end();
    return result;
}
