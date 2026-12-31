/* sfex_combo.c - ver sfex_combo.h */
#include "sfex_combo.h"

#include <stdio.h>
#include <string.h>

void sfex_combo_reset(SfexCombo* c)
{
    memset(c, 0, sizeof(*c));
}

static void set_result(SfexCombo* c, int hits, int dmg)
{
    if (dmg < 0) dmg = 0;
    if (hits != c->hits || dmg != c->dmg) {
        c->hits = hits;
        c->dmg = dmg;
        c->version++;
    }
}

void sfex_combo_step(SfexCombo* c, uint8_t life, uint8_t count, uint8_t action)
{
    /* on the frame in which health goes down from blocking, the action may already change
     * (KO by block damage): it is enough for one of the two to be blocking */
    int blocking = action == SFEX_ACT_BLOCK || c->prev_action == SFEX_ACT_BLOCK;
    c->prev_action = action;

    if (count == 0) {
        c->active = 0;
        c->last_count = 0;
        int valid = life <= SFEX_LIFE_MAX;
        int now = valid ? life : 0;             /* 0xFF after a valid health = KO */
        if (c->base_valid && now < c->base_life && !blocking) {
            /* damage without the counter and without blocking: throw */
            if (!c->throw_active) {
                c->throw_active = 1;
                c->throw_start = c->base_life;
            }
            c->throw_idle = 0;
            set_result(c, 1, c->throw_start - now);
        } else if (c->throw_active && ++c->throw_idle > SFEX_THROW_WINDOW) {
            c->throw_active = 0;
        }
        /* 0xFF at the start of the round or after the KO: no use as a reference */
        c->base_valid = valid;
        if (valid) c->base_life = life;
        c->prev_life = valid ? life : 0;
        if (!valid) c->throw_active = 0;
        return;
    }

    /* counter > 0 without having seen it at 0 before with a valid health: it is not a
     * combo (screens outside a fight, like the ranking at the start, leave garbage
     * at these addresses). */
    if (!c->active && !c->base_valid) return;

    /* counter > 0: combo in progress. If it goes down without passing through 0 it is a new combo. */
    int now = life <= SFEX_LIFE_MAX ? life : 0;          /* 0xFF = KO */
    if (!c->active) {
        c->active = 1;
        /* combo right after a throw: adds the throw's damage */
        c->start_life = c->throw_active ? c->throw_start : c->base_life;
        c->throw_active = 0;
    } else if (count < c->last_count) {
        c->start_life = c->prev_life;
    }
    c->last_count = count;
    c->prev_life = (uint8_t)now;
    /* reference up to date: when the counter goes back to 0 there is no "drop" in health */
    c->base_valid = life <= SFEX_LIFE_MAX;
    if (c->base_valid) c->base_life = life;
    set_result(c, count, c->start_life - now);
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
