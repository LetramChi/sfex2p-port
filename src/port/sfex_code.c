/* sfex2p-port: which C function corresponds to each address of the game.
 *
 * It replaces psxrecomp's interpreter (dirty_ram_interp.c) and module loader
 * (overlay_loader.c), and what hung from them. The program and the
 * disc's modules are fully translated (aot/overlays.json;
 * tools/prueba/entradas_modulos.py checks that nothing is missing), including those the port
 * changes in memory: Camera Edit with 19 stages and the Practice stages
 * ("prepared_files"). An address without a translation is an error, and it says which one.
 *
 * Several modules use the same memory (each character, each screen): the generated
 * code brings the possible versions of each address with the ranges and the checksum of
 * their bytes, and here it is checked which one is loaded. */
#include <stdint.h>
#include <string.h>

#include "sfex_hash.h"
#include "sfex_cpu.h"
#include "sfex_code.h"
#include "sfex_log.h"

#define RAM_BYTES 0x200000u

extern void psx_unknown_dispatch(CPUState* cpu, uint32_t addr, uint32_t phys);
extern int  psx_dispatch_game_compiled(CPUState* cpu, uint32_t addr);
extern int  psx_overlay_dispatch(CPUState* cpu, uint32_t addr);
extern uint8_t* memory_get_ram_ptr(void);

/* 1 = it was run. */
int sfex_code_run(CPUState* cpu, uint32_t addr)
{
    if (psx_game_text_native_ok(addr) && psx_dispatch_game_compiled(cpu, addr)) return 1;
    return psx_overlay_dispatch(cpu, addr);
}

/* --- which version is loaded --------------------------------------------------------------- */
#define SEEN 16384u                      /* answers kept while the code does not change */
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
        sfex_code_watch(at, len);        /* from now on, writing there changes the version */
        sum = crc32_update(sum, ram + at, len);
    }
    s_seen[slot].ranges = ranges;
    s_seen[slot].crc = crc;
    s_seen[slot].version = version;
    return s_seen[slot].same = (sum ^ 0xFFFFFFFFu) == crc;
}
/* A translated function someone tried to enter at a point it does not know. */
void psx_native_bad_entry(CPUState* cpu, uint32_t function, uint32_t pc)
{
    sfex_logf("sfex: code: %08X is not an entry of function %08X\n", (unsigned)pc, (unsigned)function);
    psx_unknown_dispatch(cpu, pc, pc & 0x1FFFFFFFu);
}

/* where the program starts and ends; main.cpp sets them on loading it */
uint32_t g_overlay_region_floor = 0x98000u, g_text_image_lo = 0xFFFFFFFFu;
