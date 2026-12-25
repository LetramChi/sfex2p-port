/* sfex_training.h - grabar y reproducir al dummy en Practice.
 *
 * Con PARTNER ACTION en HUMAN el juego mueve al dummy con el control de P2.
 * El port maneja ese puerto, asi que no hace falta un
 * segundo control:
 *   L3 o F1  grabar / terminar: el control de P1 maneja a P2 (P1 queda quieto)
 *   R3 o F2  reproducir / parar: P2 repite lo grabado (una vez o en bucle)
 * Largo maximo: opcion "length" (15 / 30 / 60 s).
 * Solo en peleas de Practice.
 */
#ifndef SFEX_TRAINING_H
#define SFEX_TRAINING_H

#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

void sfex_training_activate(void);
void sfex_training_reset(void);
void sfex_training_vblank(void);
int  sfex_training_option_changed(const char* option_id, const char* value);

/* 1 = el port maneja a P2 y deja sus botones en *word (activo en bajo). */
int sfex_training_p2(uint16_t* word);

/* Desde el filtro de botones (sfex_port.c), por cada lectura del jugador (activo en alto).
 * stock = lo que entrega el runtime al juego (con la palanca ya en la cruz);
 * host = el control crudo (trae L3 / R3, que el pad digital no tiene).
 * Devuelve 1 si ese jugador debe quedar neutro (P1 mientras graba). */
int sfex_training_transform(int player, uint32_t stock, uint32_t host);

/* Teclado: F1 grabar, F2 reproducir. Devuelve 1 si consumio la tecla. */
int sfex_training_key(int keycode, int down, int repeat);

#ifdef __cplusplus
}
#endif
#endif
