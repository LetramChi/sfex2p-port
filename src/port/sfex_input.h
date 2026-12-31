/* sfex_input.h - the buttons the game sees (sfex_input.c). */
#ifndef SFEX_INPUT_H
#define SFEX_INPUT_H

#include <stdint.h>

/* What the controller on port 0 or 1 answers on this frame: identification
 * (0x41 digital, 0x73 with sticks) and data. Returns how many bytes, 0 = no controller. */
int sfex_input_read(uint32_t port, uint8_t out[7]);

#endif
