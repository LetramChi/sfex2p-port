/* sfex_training.h - funciones de entrenamiento para el modo Practice.
 *
 * Reiniciar la posicion: al empezar el round de Practice el port guarda la
 * maquina en memoria justo antes de que los jugadores tengan control (los dos
 * en su posicion de inicio); tocar SELECT en un control, o Backspace en el
 * teclado, la vuelve a cargar. Fuera de Practice no hace nada.
 */
#ifndef SFEX_TRAINING_H
#define SFEX_TRAINING_H

void sfex_training_activate(void);
void sfex_training_reset(void);
void sfex_training_vblank(void);

/* SELECT tocado (o Backspace): pide reiniciar en el proximo vblank. */
void sfex_training_request_reset(int player);
/* 1 cuando Backspace debe reiniciar (funcion activa, en una pelea de
 * Practice): solo entonces el port se lo quita al juego. */
int sfex_training_key_armed(void);

#endif
