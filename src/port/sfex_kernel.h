/* sfex2p-port: el nucleo del juego, sin BIOS (sfex_kernel.c). */
#ifndef SFEX_KERNEL_H
#define SFEX_KERNEL_H
#include <stdint.h>
struct CPUState;
/* 1 = la direccion es del nucleo y se atendio; cpu->pc dice donde sigue. */
int sfex_kernel_run(struct CPUState* cpu, uint32_t address);
#endif
