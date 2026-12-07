/* sfex_combo.c - ver sfex_combo.h */
#include "sfex_combo.h"

#include <stdio.h>
#include <string.h>

void sfex_combo_reset(SfexCombo* c)
{
    memset(c, 0, sizeof(*c));
}

void sfex_combo_step(SfexCombo* c, uint8_t life, uint8_t action)
{
    if (!c->valid) {
        c->valid = 1;
        c->prev_life = life;
        return;
    }
    uint8_t prev = c->prev_life;
    c->prev_life = life;

    if (life > prev) {          /* round nuevo o vida recuperada (Practice) */
        c->active = 0;
        c->idle = 0;
        return;
    }

    if (life < prev) {
        int d = prev - life;
        if (action == SFEX_ACT_BLOCK) {     /* dano por bloqueo: no es un golpe */
            c->active = 0;
            return;
        }
        if (c->active) {
            c->hits++;
            c->dmg += d;
        } else {
            c->active = 1;
            c->hits = 1;
            c->dmg = d;
        }
        c->idle = 0;
        c->version++;
        return;
    }

    if (!c->active) return;
    if (action == SFEX_ACT_HURT) {
        c->idle = 0;
    } else if (++c->idle >= SFEX_COMBO_GRACE) {
        c->active = 0;
    }
}

void sfex_combo_text(const SfexCombo* c, char* out, int cap)
{
    if (cap <= 0) return;
    if (c->hits <= 0) { out[0] = '\0'; return; }
    snprintf(out, (size_t)cap, "%d HIT%s  %d DMG", c->hits, c->hits == 1 ? "" : "S", c->dmg);
}
