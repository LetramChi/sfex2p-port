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
#undef g_dirty_ram_pc_table
#undef g_dirty_ram_block_log
#include "overlay_api.h"
#include "overlay_loader.h"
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
 * sueltos. Lo piden el codigo generado y sfex_host.cpp. */
/* codigo generado */
int g_ls_mode, g_ls_replay_active, g_psx_precise_slice;
int psx_slice_block_impl(CPUState* cpu, uint32_t pc, uint32_t cycles, int effects) { (void)cpu; (void)pc; (void)cycles; (void)effects; return 0; }
int g_psx_cps_mode = 1, g_call_unit_depth, g_exec_phase, g_precise_mode, g_insn_log_frozen;
/* donde empieza y termina el programa; main.cpp los pone al cargarlo */
uint32_t g_overlay_region_floor = 0x98000u, g_text_image_lo = 0xFFFFFFFFu;

/* Los estados guardan una lectura a medias del interprete: en el codigo traducido no hay. */

/* compilar modulos mientras se juega */
static const CodeProvider s_none = { .name = "none" };
