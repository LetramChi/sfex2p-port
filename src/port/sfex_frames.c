/* sfex_frames.c - ver sfex_frames.h */
#include "sfex_frames.h"

#include <stdio.h>
#include <string.h>

#define ACT_NORMAL  0x12
#define ACT_SPECIAL 0x13
#define ACT_BLOCK   0x16
#define ACT_HURT    0x1C
#define ACT_PREJUMP 0x07
#define ACT_AIR     0x0A
#define ACT_LANDING 0x0C
#define FLAG_ACTIVE 0x08
#define IDLE_CLEAR  30      /* cuadros libres que separan una secuencia de otra */

static int is_attack(int a) { return a == ACT_NORMAL || a == ACT_SPECIAL; }
static int is_stun(int a)   { return a == ACT_BLOCK || a == ACT_HURT; }

void sfex_fm_reset(SfexFrameMeter* m)
{
    uint32_t v = m->version;
    memset(m, 0, sizeof(*m));
    for (int p = 0; p < 2; p++) {
        m->p[p].prev_action = m->p[p].prev_counter = -1;
        m->p[p].t_att = m->p[p].t_def = -1;
    }
    m->version = v + 1;
}

static int classify(const SfexFmPlayer* s, const SfexFmIn* in)
{
    int a = in->action;
    if (a == ACT_SPECIAL) {
        if (in->phase <= 1 && !s->seen_active) return SFEX_FM_STARTUP;
        if (in->phase == 2 && (in->flags & FLAG_ACTIVE)) return SFEX_FM_ACTIVE;
        return s->seen_active ? SFEX_FM_RECOVERY : SFEX_FM_STARTUP;
    }
    if (a == ACT_NORMAL) {
        if (in->flags & FLAG_ACTIVE) return SFEX_FM_ACTIVE;
        return s->seen_active ? SFEX_FM_RECOVERY : SFEX_FM_STARTUP;
    }
    if (a == ACT_LANDING && s->after_air) return SFEX_FM_RECOVERY;
    if (a == ACT_HURT) return SFEX_FM_HIT;
    if (a == ACT_BLOCK) return SFEX_FM_BLOCK;
    if (a == ACT_PREJUMP || a == ACT_AIR || a == ACT_LANDING) return SFEX_FM_MOVE;
    return SFEX_FM_IDLE;
}

static void push(SfexFrameMeter* m, int c0, int c1, int frozen)
{
    int busy = c0 != SFEX_FM_IDLE || c1 != SFEX_FM_IDLE;
    if (!busy) {
        m->idle_run++;
        if (m->len == 0) return;                   /* nada que mostrar todavia */
    } else {
        if (m->idle_run >= IDLE_CLEAR) m->len = 0; /* secuencia nueva */
        m->idle_run = 0;
    }
    if (m->idle_run > IDLE_CLEAR) return;          /* deja de avanzar en reposo */
    if (m->len == SFEX_FM_CELLS) {
        memmove(m->cells[0], m->cells[0] + 1, SFEX_FM_CELLS - 1);
        memmove(m->cells[1], m->cells[1] + 1, SFEX_FM_CELLS - 1);
        m->len--;
    }
    uint8_t f = frozen ? SFEX_FM_FROZEN : 0;
    m->cells[0][m->len] = (uint8_t)(c0 | f);
    m->cells[1][m->len] = (uint8_t)(c1 | f);
    m->len++;
    m->version++;
}

/* ventaja del golpe de p: cuando estan los dos tiempos */
static void try_advantage(SfexFrameMeter* m, int p)
{
    SfexFmPlayer* s = &m->p[p];
    if (!s->pending || !s->result || s->t_att < 0 || s->t_def < 0) return;
    m->sum[p].has_adv = 1;
    m->sum[p].adv = s->t_def - s->t_att;
    s->pending = 0;
    m->version++;
}

void sfex_fm_step(SfexFrameMeter* m, const SfexFmIn in[2])
{
    /* pausa del impacto: el atacante no avanza su cuadro y el otro esta
     * aturdido; se dibuja oscura y no cuenta en arranque / recuperacion */
    int frozen = 0;
    for (int p = 0; p < 2; p++) {
        const SfexFmPlayer* s = &m->p[p];
        if (is_attack(in[p].action) && s->prev_action == in[p].action &&
            s->prev_counter == (in[p].counter & 0x7F) && is_stun(in[p ^ 1].action))
            frozen = 1;
    }
    int cell[2];
    for (int p = 0; p < 2; p++) {
        SfexFmPlayer* s = &m->p[p];
        SfexFmPlayer* o = &m->p[p ^ 1];
        int a = in[p].action;
        if (!frozen && is_attack(a) && !s->attacking) {      /* golpe nuevo */
            s->attacking = 1;
            s->seen_active = 0;
            s->after_air = 0;
            s->start = m->idx;
            s->startup = s->active = 0;
            s->result = is_stun(in[p ^ 1].action)
                            ? (in[p ^ 1].action == ACT_BLOCK ? SFEX_FM_RES_BLOCK : SFEX_FM_RES_HIT)
                            : SFEX_FM_RES_NONE;
            s->t_att = s->t_def = -1;
            s->pending = 1;
        }
        cell[p] = classify(s, &in[p]);
        if (!frozen) {
            if (cell[p] == SFEX_FM_ACTIVE && s->attacking) {
                if (!s->seen_active) {
                    s->seen_active = 1;
                    s->startup = m->idx - s->start + 1;
                }
                s->active++;
            }
            if (s->attacking && a == ACT_LANDING) s->after_air = 1;
            if (s->attacking && !is_attack(a) && a != ACT_LANDING) {   /* termino */
                s->attacking = 0;
                int total = m->idx - s->start;
                SfexFmSummary* r = &m->sum[p];
                r->valid = 1;
                r->startup = s->startup;
                r->active = s->active;
                r->recovery = s->seen_active ? total - (s->startup - 1) - s->active : total;
                r->result = s->result;
                r->has_adv = 0;
                s->t_att = m->idx;
                m->version++;
                try_advantage(m, p);
            }
            /* el otro sale del aturdimiento: tiempo del defensor para el golpe de p^1 */
            if (!is_stun(a) && is_stun(s->prev_action) && o->pending) {
                o->t_def = m->idx;
                try_advantage(m, p ^ 1);
            }
        }
        /* el impacto puede caer en un cuadro de pausa: se mira siempre */
        if (is_stun(a) && !is_stun(s->prev_action) && o->attacking) {
            o->result = a == ACT_BLOCK ? SFEX_FM_RES_BLOCK : SFEX_FM_RES_HIT;
            o->t_def = -1;
        }
        s->prev_action = a;
        s->prev_counter = in[p].counter & 0x7F;
    }
    push(m, cell[0], cell[1], frozen);
    if (!frozen) m->idx++;
}

void sfex_fm_text(const SfexFrameMeter* m, int side, char* out, int cap)
{
    if (cap <= 0) return;
    out[0] = '\0';
    const SfexFmSummary* r = &m->sum[side & 1];
    if (!r->valid) return;
    if (!r->startup) { snprintf(out, (size_t)cap, "NO HITBOX"); return; }
    snprintf(out, (size_t)cap, "STARTUP %d  ACTIVE %d  RECOVERY %d",
             r->startup, r->active, r->recovery);
}

void sfex_fm_adv_text(const SfexFrameMeter* m, int side, char* out, int cap, int* sign)
{
    if (sign) *sign = 0;
    if (cap <= 0) return;
    out[0] = '\0';
    const SfexFmSummary* r = &m->sum[side & 1];
    if (!r->valid || r->result == SFEX_FM_RES_NONE) return;
    const char* what = r->result == SFEX_FM_RES_BLOCK ? "ON BLOCK" : "ON HIT";
    if (!r->has_adv) { snprintf(out, (size_t)cap, "%s --", what); return; }
    snprintf(out, (size_t)cap, "%s %+d", what, r->adv);
    if (sign) *sign = r->adv > 0 ? 1 : r->adv < 0 ? -1 : 0;
}
