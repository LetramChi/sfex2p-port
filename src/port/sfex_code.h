/* sfex2p-port: codigo del juego (sfex_code.c). */
#ifndef SFEX_CODE_H
#define SFEX_CODE_H
#include <stdint.h>

#include "sfex_cpu.h"

/* generated/SLUS_011.05_dispatch.c: si la direccion es del programa y si sigue como se tradujo. */
int psx_game_address_in_text(uint32_t addr);
int psx_game_text_native_ok(uint32_t addr);

int sfex_code_run(CPUState* cpu, uint32_t addr);

/* sfex_memory.c: escribir en codigo vigilado cambia la version de su pagina. */
void     sfex_code_watch(uint32_t phys, uint32_t len);
uint32_t sfex_code_version(uint32_t phys, uint32_t len);
#endif
