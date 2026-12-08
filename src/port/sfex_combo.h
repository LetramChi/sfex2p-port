/* sfex_combo.h - golpes y dano del ultimo combo, con el contador de golpes del
 * propio juego y la vida del jugador que recibe (docs/RAM_MAP.md). Sin SDL ni GL: se prueba en
 * tests/port/combo_test.c. Solo usa RAM del juego, asi que en red da lo mismo
 * en ambos lados. */
#ifndef SFEX_COMBO_H
#define SFEX_COMBO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SFEX_LIFE_MAX   200u   /* mas que esto: KO (0xFF) o aun sin iniciar */

typedef struct SfexCombo {
    int base_valid;     /* hay vida de referencia (antes del primer golpe) */
    uint8_t base_life;  /* vida del ultimo cuadro sin combo */
    uint8_t start_life; /* vida al empezar el combo en curso */
    uint8_t last_count;
    uint8_t prev_life;  /* vida del cuadro anterior (0 si KO) */
    int active;         /* combo en curso (contador del juego > 0) */
    int hits, dmg;      /* ultimo combo (se mantiene hasta que empiece otro) */
    uint32_t version;   /* sube cada vez que cambian hits/dmg */
} SfexCombo;

void sfex_combo_reset(SfexCombo* c);

/* Un cuadro: vida y contador de golpes recibidos (+0x20 del bloque de estado,
 * vuelve a 0 cuando se recupera) del jugador que recibe. El contador sigue
 * subiendo despues del KO, la vida no. */
void sfex_combo_step(SfexCombo* c, uint8_t victim_life, uint8_t victim_count);

/* Texto para la franja: "5 HITS 34 DMG" (vacio si aun no hubo golpes). */
void sfex_combo_text(const SfexCombo* c, char* out, int cap);
/* Dano en porcentaje de la vida (200 = 100%), entero: "17%" (vacio sin golpes). */
void sfex_combo_pct(const SfexCombo* c, char* out, int cap);

#ifdef __cplusplus
}
#endif

#endif
