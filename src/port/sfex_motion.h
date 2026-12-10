/* sfex_motion.h - duracion del movimiento de los super y Meteor.
 *
 * Mide los dobles cuartos de circulo (236236 y 214214, relativos a donde mira
 * el personaje) que terminan con un boton: cuadros desde que se deja el
 * primer abajo hasta el boton. Medido en Practice con Ryu (docs/RAM_MAP.md):
 * con 20 o menos el super sale casi siempre, con 21-22 a veces, desde 23 casi
 * nunca. Los especiales, la carga y los giros no se miden (otras reglas).
 *
 * Sin RAM ni SDL: recibe por cuadro la direccion relativa y los botones. */
#ifndef SFEX_MOTION_H
#define SFEX_MOTION_H

#include <stdint.h>

#define SFEX_MOTION_HIST 96   /* cuadros que se miran hacia atras */
#define SFEX_MOTION_GOOD 20   /* hasta aqui: verde */
#define SFEX_MOTION_EDGE 22   /* hasta aqui: amarillo; despues rojo */

typedef struct SfexMotion {
    uint8_t dir[SFEX_MOTION_HIST];   /* anillo: direccion relativa 1..9 */
    int pos, count;
    uint16_t prev_buttons;
    int frames;                      /* ultima medida (0 = ninguna) */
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
