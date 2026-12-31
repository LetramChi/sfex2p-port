/* sfex_statelog.h - state log for research (SFEX_STATE_LOG=1). */
#ifndef SFEX_STATELOG_H
#define SFEX_STATELOG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Once per vblank. pad1/pad2: raw buttons of each player. */
void sfex_statelog_frame(int in_fight, uint16_t pad1, uint16_t pad2);
void sfex_statelog_close(void);
/* current frame of the log (0 if not active), to mark the log */
uint32_t sfex_statelog_current(void);

#ifdef __cplusplus
}
#endif

#endif
