/* sfex_combo.c - ver sfex_combo.h */
#include "sfex_combo.h"

#include <stdio.h>
#include <string.h>

void sfex_combo_reset(SfexCombo* c)
{
    memset(c, 0, sizeof(*c));
}

void sfex_combo_step(SfexCombo* c, uint8_t life, uint8_t count)
{
    if (count == 0) {
        c->active = 0;
        c->last_count = 0;
        /* 0xFF al iniciar el round o tras el KO: no sirve de referencia */
        c->base_valid = life <= SFEX_LIFE_MAX;
        if (c->base_valid) c->base_life = life;
        c->prev_life = c->base_valid ? life : 0;
        return;
    }

    /* contador > 0 sin haberlo visto antes en 0 con una vida valida: no es un
     * combo (pantallas fuera de pelea, como el ranking del inicio, dejan basura
     * en estas direcciones). */
    if (!c->active && !c->base_valid) return;

    /* contador > 0: combo en curso. Si baja sin pasar por 0 es un combo nuevo. */
    int now = life <= SFEX_LIFE_MAX ? life : 0;          /* 0xFF = KO */
    if (!c->active) {
        c->active = 1;
        c->start_life = c->base_life;
    } else if (count < c->last_count) {
        c->start_life = c->prev_life;
    }
    c->last_count = count;
    c->prev_life = (uint8_t)now;
    int dmg = c->start_life - now;
    if (dmg < 0) dmg = 0;
    if (count != c->hits || dmg != c->dmg) {
        c->hits = count;
        c->dmg = dmg;
        c->version++;
    }
}

void sfex_combo_text(const SfexCombo* c, char* out, int cap)
{
    if (cap <= 0) return;
    if (c->hits <= 0) { out[0] = '\0'; return; }
    snprintf(out, (size_t)cap, "%d HIT%s %d DMG", c->hits, c->hits == 1 ? "" : "S", c->dmg);
}

void sfex_combo_pct(const SfexCombo* c, char* out, int cap)
{
    if (cap <= 0) return;
    if (c->hits <= 0) { out[0] = '\0'; return; }
    int pct = (c->dmg * 100 + (int)SFEX_LIFE_MAX / 2) / (int)SFEX_LIFE_MAX;
    if (pct > 100) pct = 100;
    snprintf(out, (size_t)cap, "%d%%", pct);
}
