/* sfex2p-port: savestates (sfex_state.c). Los pedidos van por savestate.h. */
#ifndef SFEX_STATE_H
#define SFEX_STATE_H
#include <stdint.h>

#include "cpu_state.h"

/* sfex_netbench.c: medir guardar y cargar en el mismo punto donde se haria de verdad. */
typedef struct {
    int  (*due)(void);
    void (*poll)(CPUState* cpu, uint32_t pc, int (*can_resume)(uint32_t));
} SfexStateProbe;
extern const SfexStateProbe* g_sfex_state_probe;
void sfex_state_wake(void);              /* hay algo que medir */
#endif
