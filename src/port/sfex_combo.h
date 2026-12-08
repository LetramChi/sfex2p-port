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
#define SFEX_ACT_BLOCK  0x16u  /* accion (+0x12) del que bloquea */
#define SFEX_THROW_WINDOW 60   /* cuadros tras el dano de un agarre en que un
                                  combo que empiece todavia lo suma */

typedef struct SfexCombo {
    int base_valid;     /* hay vida de referencia (antes del primer golpe) */
    uint8_t base_life;  /* vida del ultimo cuadro sin combo */
    uint8_t start_life; /* vida al empezar el combo en curso */
    uint8_t last_count;
    uint8_t prev_life;  /* vida del cuadro anterior (0 si KO) */
    int active;         /* combo en curso (contador del juego > 0) */
    uint8_t prev_action;
    int throw_active;   /* hubo dano de agarre hace poco (sin contador) */
    int throw_idle;     /* cuadros desde el ultimo dano del agarre */
    uint8_t throw_start;/* vida antes del agarre */
    int hits, dmg;      /* ultimo combo (se mantiene hasta que empiece otro) */
    uint32_t version;   /* sube cada vez que cambian hits/dmg */
} SfexCombo;

void sfex_combo_reset(SfexCombo* c);

/* Un cuadro: vida, contador de golpes recibidos (+0x20 del bloque de estado,
 * vuelve a 0 cuando se recupera) y accion (+0x12) del jugador que recibe. El
 * contador sigue subiendo despues del KO, la vida no. Los agarres no mueven el
 * contador: si la vida baja sin contador y sin bloquear, cuenta como 1 golpe. */
void sfex_combo_step(SfexCombo* c, uint8_t victim_life, uint8_t victim_count,
                     uint8_t victim_action);

/* Texto para la franja: "5 HITS 34 DMG" (vacio si aun no hubo golpes). */
void sfex_combo_text(const SfexCombo* c, char* out, int cap);
/* Dano en porcentaje de la vida (200 = 100%), entero: "17%" (vacio sin golpes). */
void sfex_combo_pct(const SfexCombo* c, char* out, int cap);

#ifdef __cplusplus
}
#endif

#endif
