/* sfex_combo.h - golpes y dano del ultimo combo, calculados con la vida y la
 * accion del jugador que recibe (docs/RAM_MAP.md). Sin SDL ni GL: se prueba en
 * tests/port/combo_test.c. Solo usa RAM del juego, asi que en red da lo mismo
 * en ambos lados. */
#ifndef SFEX_COMBO_H
#define SFEX_COMBO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Acciones (offset +0x12 del bloque de estado de cada jugador). */
#define SFEX_ACT_STAND  0x00u
#define SFEX_ACT_CROUCH 0x01u
#define SFEX_ACT_BLOCK  0x16u
#define SFEX_ACT_HURT   0x1Cu

/* Cuadros seguidos fuera de "recibiendo golpe" que cierran el combo (la vida
 * baja un cuadro antes o despues de que cambie la accion). */
#define SFEX_COMBO_GRACE 3

typedef struct SfexCombo {
    int valid;          /* ya se leyo una vida */
    uint8_t prev_life;
    int active;         /* combo en curso */
    int idle;           /* cuadros seguidos sin estar recibiendo golpe */
    int hits, dmg;      /* ultimo combo (se mantiene hasta que empiece otro) */
    uint32_t version;   /* sube cada vez que cambian hits/dmg */
} SfexCombo;

void sfex_combo_reset(SfexCombo* c);

/* Un cuadro: vida y accion del jugador que recibe los golpes. */
void sfex_combo_step(SfexCombo* c, uint8_t victim_life, uint8_t victim_action);

/* Texto para la franja: "5 HITS  34 DMG" (vacio si aun no hubo golpes). */
void sfex_combo_text(const SfexCombo* c, char* out, int cap);

#ifdef __cplusplus
}
#endif

#endif
