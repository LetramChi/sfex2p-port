#ifndef SFEX_NETBENCH_H
#define SFEX_NETBENCH_H

/* Prueba de factibilidad del rollback: con SFEX_NET_BENCH=1 instala los
 * ganchos de sfex_host.cpp y mide simulacion, guardado y
 * carga por cuadro en sfex_port.log. */
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef int (*PsxNetbenchAccept)(uint32_t pc);
typedef struct PsxNetbenchHooks {
    void (*configure)(uint32_t kernel, uint32_t entry_pc);
    void (*frame_begin)(void);
    void (*frame_end)(void);
} PsxNetbenchHooks;
extern const PsxNetbenchHooks* g_psx_netbench;          /* NULL = no se mide */
void sfex_netbench_install(void);

#ifdef __cplusplus
}
#endif

#endif
