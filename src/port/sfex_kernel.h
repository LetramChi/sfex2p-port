/* sfex2p-port: el nucleo del juego, sin BIOS (sfex_kernel.c). */
#ifndef SFEX_KERNEL_H
#define SFEX_KERNEL_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
struct CPUState;
/* 1 = la direccion es del nucleo y se atendio; cpu->pc dice donde sigue. */
int sfex_kernel_run(struct CPUState* cpu, uint32_t address);

/* Va en estados y repeticiones ("SFK1"): subirlo cuando cambie lo que hace
 * sfex_kernel.c o el orden de su memoria, para que no se abran los hechos con otro. */
#define SFEX_KERNEL_ID 0x53464B31u

/* El programa del juego ya empezo? Antes corre el arranque (sfex_kernel_dispatch.c). */
void sfex_game_start_arm(uint32_t entry);
int  sfex_game_started(void);
void sfex_game_started_restore(int started);
#ifdef __cplusplus
}
#endif
#endif
