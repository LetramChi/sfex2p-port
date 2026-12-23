/* sfex_input.h - los botones que ve el juego (sfex_input.c). */
#ifndef SFEX_INPUT_H
#define SFEX_INPUT_H

#include <stdint.h>

/* Lo que el control del puerto 0 o 1 contesta en este cuadro: identificacion
 * (0x41 digital, 0x73 con palancas) y datos. Devuelve cuantos bytes, 0 = sin control. */
int sfex_input_read(uint32_t port, uint8_t out[7]);

#endif
