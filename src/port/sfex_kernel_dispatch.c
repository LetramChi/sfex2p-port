/* sfex2p-port: el despachador del juego, sin BIOS.
 *
 * Es el bucle que psxrecomp genera junto con cada BIOS recompilada
 * (<BIOS>_dispatch.c, psx_dispatch_impl), sin su tabla de funciones: en su lugar
 * pregunta a sfex_kernel_run. Si psxrecomp cambia ese bucle, hay que traer el
 * cambio (docs/MANTENIMIENTO.md). */
#include <stdint.h>

#include "cpu_state.h"
#include "psx_bios_backend.h"
#include "psx_static_calls.h"
#include "sfex_kernel.h"

extern void psx_unknown_dispatch(CPUState* cpu, uint32_t addr, uint32_t phys);
extern void psx_check_interrupts(CPUState* cpu);
extern uint32_t g_psx_mod_guest_functions;
extern int psx_mod_dispatch_guest_function(CPUState*, uint32_t);
extern int (*g_psx_func_override_hook)(CPUState* cpu, uint32_t phys);
extern int psx_game_address_in_text(uint32_t addr);
extern int dirty_ram_dispatch_game_direct(CPUState*, uint32_t);
extern int dirty_ram_dispatch(CPUState* cpu, uint32_t addr, uint32_t stop_addr);
extern void fntrace_record(CPUState* cpu, uint32_t target);
extern int g_psx_dispatch_depth;
extern int g_psx_cps_mode;

static void return_boundary(CPUState* cpu, uint32_t stop_addr)
{
    if (stop_addr != 0u) {
        PSX_BLOCK_EDGE(cpu, stop_addr);
        if (cpu->pc == stop_addr) cpu->pc = 0;
    } else {
        psx_check_interrupts(cpu);
    }
}

/* Primero los mods, despues el nucleo, despues las funciones reemplazadas. */
static int hooks(CPUState* cpu, uint32_t addr)
{
    cpu->pc = 0;
    if (g_psx_mod_guest_functions && psx_mod_dispatch_guest_function(cpu, addr)) return 1;
    if (sfex_kernel_run(cpu, addr)) return 1;
    if (g_psx_func_override_hook && g_psx_func_override_hook(cpu, addr & 0x1FFFFFFFu)) {
        cpu->pc = cpu->gpr[31];
        return 1;
    }
    return 0;
}
#if defined(PSX_NATIVE_TAIL_CHAINS) && PSX_NATIVE_TAIL_CHAINS
extern void fntrace_record_tail(CPUState*, uint32_t);
static int chain_hooks(CPUState* cpu, uint32_t addr)
{
    fntrace_record_tail(cpu, addr);
    return hooks(cpu, addr);
}
#endif

static void dispatch(CPUState* cpu, uint32_t addr, uint32_t stop_addr)
{
    const int outermost = g_psx_dispatch_depth++ == 0;
    /* La funcion llamada vuelve aqui solo con este $sp y con $ra == stop_addr. */
    const uint32_t sp_at_call = cpu->gpr[29];
    for (;;) {
        fntrace_record(cpu, addr);
        int found = hooks(cpu, addr);
#if defined(PSX_NATIVE_STATIC_CALLS) && PSX_NATIVE_STATIC_CALLS
        if (!found && psx_game_address_in_text(addr))
#if defined(PSX_NATIVE_TAIL_CHAINS) && PSX_NATIVE_TAIL_CHAINS
            found = dirty_ram_dispatch_game_chain(cpu, addr, outermost && stop_addr == 0u, chain_hooks);
#else
            found = dirty_ram_dispatch_game_direct(cpu, addr);
#endif
#endif
        if (!found && !dirty_ram_dispatch(cpu, addr, stop_addr))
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

static void backend_dispatch(CPUState* cpu, uint32_t addr) { dispatch(cpu, addr, 0); }

/* image_size 0: no hay ROM (patch 0025). KERNEL_ID ("SFK1") va
 * en estados y repeticiones: subirlo cuando cambie lo que hace sfex_kernel.c o el
 * orden de su memoria, para que no se abran los hechos con otro nucleo. */
#define KERNEL_ID 0x53464B31u

static const PsxBiosImageInfo k_image = {
    .image_wordsum = KERNEL_ID,
    .image_crc32 = KERNEL_ID,
    .image_sha256 = "",
    .image_id = "SFEX-KERNEL",
    .image_bundled = 1,
};
static const PsxBiosBackend k_backend = {
    .image = &k_image,
    .dispatch = backend_dispatch,
    .dispatch_call = dispatch,
};
__attribute__((constructor)) static void sfex_kernel_register(void)
{
    g_psx_cps_mode = 1;
    psx_bios_register(&k_backend);
}
