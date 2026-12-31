/* sfex_combo.h - hits and damage of the last combo, with the game's own hit
 * counter and the health of the player being hit (docs/RAM_MAP.md). Without SDL or GL: tested in
 * tests/port/combo_test.c. It only uses the game's RAM, so online it is the same
 * on both sides. */
#ifndef SFEX_COMBO_H
#define SFEX_COMBO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SFEX_LIFE_MAX   200u   /* more than this: KO (0xFF) or not started yet */
#define SFEX_ACT_BLOCK  0x16u  /* action (+0x12) of the one blocking */
#define SFEX_THROW_WINDOW 60   /* frames after a throw's damage in which a
                                  combo that starts still adds it */

typedef struct SfexCombo {
    int base_valid;     /* there is a reference health (before the first hit) */
    uint8_t base_life;  /* health of the last frame without a combo */
    uint8_t start_life; /* health when the current combo started */
    uint8_t last_count;
    uint8_t prev_life;  /* health of the previous frame (0 if KO) */
    int active;         /* combo in progress (the game's counter > 0) */
    uint8_t prev_action;
    int throw_active;   /* there was throw damage a short while ago (without the counter) */
    int throw_idle;     /* frames since the last throw damage */
    uint8_t throw_start;/* health before the throw */
    int hits, dmg;      /* last combo (stays until another one starts) */
    uint32_t version;   /* goes up each time hits/dmg change */
} SfexCombo;

void sfex_combo_reset(SfexCombo* c);

/* One frame: health, counter of hits received (+0x20 of the state block,
 * goes back to 0 on recovering) and action (+0x12) of the player being hit. The
 * counter keeps going up after the KO, health does not. Throws do not move the
 * counter: if health goes down without the counter and without blocking, it counts as 1 hit. */
void sfex_combo_step(SfexCombo* c, uint8_t victim_life, uint8_t victim_count,
                     uint8_t victim_action);

/* Text for the strip: "5 HITS 34 DMG" (empty if there are no hits yet). */
void sfex_combo_text(const SfexCombo* c, char* out, int cap);
/* Damage as a percentage of the health (200 = 100%), whole: "17%" (empty without hits). */
void sfex_combo_pct(const SfexCombo* c, char* out, int cap);

#ifdef __cplusplus
}
#endif

#endif
