/* sfex2p-port: the game's core, without a BIOS (sfex_kernel.c). */
#ifndef SFEX_KERNEL_H
#define SFEX_KERNEL_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
struct CPUState;
/* 1 = the address belongs to the core and was handled; cpu->pc says where it goes on. */
int sfex_kernel_run(struct CPUState* cpu, uint32_t address);

/* Goes in states and replays ("SFK1"): raise it when what sfex_kernel.c does
 * or the order of its memory changes, so that those made with another one are not opened. */
#define SFEX_KERNEL_ID 0x53464B31u

/* Has the game's program started? Before that the start runs (sfex_kernel_dispatch.c). */
void sfex_game_start_arm(uint32_t entry);
int  sfex_game_started(void);
void sfex_game_started_restore(int started);
#ifdef __cplusplus
}
#endif
#endif
