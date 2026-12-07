/* sfex_frames.c - ver sfex_frames.h */
#include "sfex_frames.h"

#include <stdio.h>
#include <string.h>

#define ACT_NORMAL  0x12
#define ACT_SPECIAL 0x13
#define ACT_BLOCK   0x16
#define ACT_HURT    0x1C
#define ACT_LANDING 0x0C
#define FLAG_ACTIVE 0x08
#define IDLE_CLEAR  30      /* cuadros libres que separan una secuencia de otra */

static int is_attack(int a) { return a == ACT_NORMAL || a == ACT_SPECIAL; }
static int is_stun(int a)   { return a == ACT_BLOCK || a == ACT_HURT; }

void sfex_fm_reset(SfexFrameMeter* m)
{
    uint32_t v = m->version;
    memset(m, 0, sizeof(*m));
    m->attacker = -1;
    m->t_att = m->t_def = -1;
    for (int p = 0; p < 2; p++) m->p[p].prev_action = m->p[p].prev_counter = -1;
    m->version = v + 1;
}

static int classify(const SfexFmPlayer* s, const SfexFmIn* in)
{
    if (in->action == ACT_SPECIAL) {
        if (in->phase <= 1 && !s->seen_active) return SFEX_FM_STARTUP;
        if (in->phase == 2 && (in->flags & FLAG_ACTIVE)) return SFEX_FM_ACTIVE;
        return s->seen_active ? SFEX_FM_RECOVERY : SFEX_FM_STARTUP;
    }
    if (is_attack(in->action)) {
        if (in->flags & FLAG_ACTIVE) return SFEX_FM_ACTIVE;
        return s->seen_active ? SFEX_FM_RECOVERY : SFEX_FM_STARTUP;
    }
    if (in->action == ACT_LANDING && s->after_air) return SFEX_FM_RECOVERY;
    if (is_stun(in->action)) return SFEX_FM_STUN;
    return SFEX_FM_IDLE;
}

static void push(SfexFrameMeter* m, int c0, int c1)
{
    int busy = c0 != SFEX_FM_IDLE || c1 != SFEX_FM_IDLE;
    if (!busy) {
        m->idle_run++;
        if (m->len == 0) return;               /* nada que mostrar todavia */
    } else {
        if (m->idle_run >= IDLE_CLEAR) m->len = 0;   /* secuencia nueva */
        m->idle_run = 0;
    }
    if (m->idle_run > IDLE_CLEAR) return;      /* deja de avanzar en reposo */
    if (m->len == SFEX_FM_CELLS) {
        memmove(m->cells[0], m->cells[0] + 1, SFEX_FM_CELLS - 1);
        memmove(m->cells[1], m->cells[1] + 1, SFEX_FM_CELLS - 1);
        m->len--;
    }
    m->cells[0][m->len] = (uint8_t)c0;
    m->cells[1][m->len] = (uint8_t)c1;
    m->len++;
    m->version++;
}

static void show(SfexFrameMeter* m)
{
    m->shown = 1;
    m->show_startup = m->startup;
    m->show_active = m->active;
    m->show_recovery = m->recovery;
    m->show_adv = m->adv;
    m->show_has_adv = m->has_adv;
    m->show_attacker = m->attacker;
    m->version++;
}

static void try_advantage(SfexFrameMeter* m)
{
    if (m->has_adv || !m->connected || m->t_att < 0 || m->t_def < 0) return;
    m->adv = m->t_def - m->t_att;
    m->has_adv = 1;
    if (m->done) show(m);
}

void sfex_fm_step(SfexFrameMeter* m, const SfexFmIn in[2])
{
    /* pausa del impacto: el atacante no avanza su cuadro y el otro esta en
     * aturdimiento; esos cuadros no cuentan (como en SF6) */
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
        int a = in[p].action;
        if (!frozen) {
            if (is_attack(a) && !s->attacking) {          /* golpe nuevo */
                s->attacking = 1;
                s->seen_active = 0;
                s->after_air = 0;
                s->start = m->idx;
                s->startup = s->active = 0;
                m->attacker = p;
                m->startup = m->active = m->recovery = m->total = m->done = 0;
                m->connected = is_stun(in[p ^ 1].action);
                m->t_att = m->t_def = -1;
                m->has_adv = 0;
                m->version++;
            }
            cell[p] = classify(s, &in[p]);
            if (cell[p] == SFEX_FM_ACTIVE) {
                if (!s->seen_active) {
                    s->seen_active = 1;
                    s->startup = m->idx - s->start + 1;
                }
                s->active++;
            }
            if (s->attacking && a == ACT_LANDING) s->after_air = 1;
            if (s->attacking && !is_attack(a) && a != ACT_LANDING) {   /* termino */
                s->attacking = 0;
                if (m->attacker == p) {
                    m->total = m->idx - s->start;
                    m->startup = s->startup;
                    m->active = s->active;
                    m->recovery = s->seen_active ? m->total - (s->startup - 1) - s->active
                                                 : m->total;
                    m->done = 1;
                    m->t_att = m->idx;
                    show(m);
                    try_advantage(m);
                }
            }
            if (m->attacker == (p ^ 1) && !is_stun(a) && is_stun(s->prev_action)) {
                m->t_def = m->idx;
                try_advantage(m);
            }
        }
        /* el impacto puede caer en un cuadro de pausa: se mira siempre */
        if (m->attacker == (p ^ 1) && is_stun(a) && !is_stun(s->prev_action)) {
            m->connected = 1;
            m->t_def = -1;
        }
        s->prev_action = a;
        s->prev_counter = in[p].counter & 0x7F;
    }
    if (frozen) return;
    push(m, cell[0], cell[1]);
    m->idx++;
}

void sfex_fm_text(const SfexFrameMeter* m, char* out, int cap)
{
    if (cap <= 0) return;
    out[0] = '\0';
    if (!m->shown) return;
    int n = snprintf(out, (size_t)cap, "STARTUP %d  ACTIVE %d  RECOVERY %d",
                     m->show_startup, m->show_active, m->show_recovery);
    if (m->show_has_adv && n > 0 && n < cap)
        snprintf(out + n, (size_t)(cap - n), "  %+d", m->show_adv);
}
