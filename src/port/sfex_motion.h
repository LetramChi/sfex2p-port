/* sfex_motion.h - el paso mas lento del movimiento de los super y Meteor.
 *
 * Mide los dobles cuartos de circulo (236236 y 214214, relativos a donde mira
 * el personaje) que terminan con un boton. Cada paso del movimiento (entrar a
 * una direccion hasta entrar a la siguiente, y la ultima hasta el boton) tiene
 * que durar 10 cuadros o menos: medido en Practice con Ryu (docs/RAM_MAP.md),
 * con el paso mas lento en 10 o menos el super sale casi siempre, con 11 o mas
 * nunca. El total no importa (sale con 29 cuadros si ningun paso pasa de 10).
 * Los especiales, la carga y los giros no se miden (otras reglas).
 *
 * Sin RAM ni SDL: recibe por cuadro la direccion relativa y los botones. */
#ifndef SFEX_MOTION_H
#define SFEX_MOTION_H

#include <stdint.h>

#define SFEX_MOTION_HIST 96   /* cuadros que se miran hacia atras */
#define SFEX_MOTION_GOOD 9    /* hasta aqui: verde */
#define SFEX_MOTION_EDGE 10   /* hasta aqui: amarillo (sale casi siempre); despues rojo */

typedef struct SfexMotion {
    uint8_t dir[SFEX_MOTION_HIST];   /* anillo: direccion relativa 1..9 */
    int pos, count;
    uint16_t prev_buttons;
    int button_age;                  /* cuadros desde el ultimo boton (-1 = no se busca) */
    int frames;                      /* ultima medida: paso mas lento (0 = ninguna) */
    uint32_t version;                /* cambia con cada medida nueva */
} SfexMotion;

void sfex_motion_reset(SfexMotion* m);
/* Direccion numerica de pantalla (1..9) a relativa: mirando a la izquierda se
 * invierten adelante y atras. */
uint8_t sfex_motion_relative(uint8_t screen_dir, int facing_right);
/* Un cuadro. buttons: cualquier mascara de botones de ataque (se mira el
 * flanco de subida). Devuelve 1 si hubo una medida nueva (m->frames). */
int sfex_motion_step(SfexMotion* m, uint8_t rel_dir, uint16_t buttons);

#endif
