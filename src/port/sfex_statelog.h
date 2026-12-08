/* sfex_statelog.h - registro de estado para investigar (SFEX_STATE_LOG=1). */
#ifndef SFEX_STATELOG_H
#define SFEX_STATELOG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Una vez por vblank. pad1/pad2: botones crudos de cada jugador. */
void sfex_statelog_frame(int in_fight, uint16_t pad1, uint16_t pad2);
void sfex_statelog_close(void);
/* cuadro actual del registro (0 si no esta activo), para marcar el log */
uint32_t sfex_statelog_current(void);

#ifdef __cplusplus
}
#endif

#endif
