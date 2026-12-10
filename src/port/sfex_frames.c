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
#define ACT_RISE    0x11    /* levantarse / volver a la guardia */
#define ACT_FALL    0x1A    /* derribado, en el aire */
#define ACT_DOWN    0x1B    /* derribado, en el suelo */
#define ACT_EXCEL1  0x21    /* activacion del Excel (37 cuadros, juego detenido) */
#define ACT_EXCEL3  0x23
#define FLAG_ACTIVE 0x08
#define IDLE_CLEAR  30      /* cuadros libres que separan una secuencia de otra */

static int is_attack(int a) { return a == ACT_NORMAL || a == ACT_SPECIAL; }
static int is_stun(int a)   { return a == ACT_BLOCK || a == ACT_HURT || a == ACT_FALL || a == ACT_DOWN; }
static int is_excel(int a)  { return a >= ACT_EXCEL1 && a <= ACT_EXCEL3; }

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
        if (in->flags & FLAG_ACTIVE) return SFEX_FM_ACTIVE;   /* fase 1: en duda */
        return s->seen_active ? SFEX_FM_RECOVERY : SFEX_FM_STARTUP;
    }
    if (a == ACT_NORMAL) {
        if (in->flags & FLAG_ACTIVE) return SFEX_FM_ACTIVE;
        return s->seen_active ? SFEX_FM_RECOVERY : SFEX_FM_STARTUP;
    }
    if (a == ACT_LANDING && s->after_air) return SFEX_FM_RECOVERY;
    if (a == ACT_HURT || a == ACT_FALL || a == ACT_DOWN) return SFEX_FM_HIT;
    if (a == ACT_RISE && s->stunned) return SFEX_FM_HIT;   /* levantandose tras un derribo */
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

/* termina el golpe de p; keep = 0 lo descarta (un cuadro de golpe sin parte
 * activa antes de otro golpe o del Excel: es el boton que inicia lo siguiente) */
static void finish_attack(SfexFrameMeter* m, int p, int keep)
{
    SfexFmPlayer* s = &m->p[p];
    s->attacking = 0;
    int total = m->idx - s->start;
    if (!keep && !s->seen_active && total <= 1) { s->pending = 0; return; }
    SfexFmSummary* r = &m->sum[p];
    r->valid = 1;
    r->startup = s->startup;
    r->active = s->active;
    r->recovery = s->seen_active ? total - (s->startup - 1) - s->active : total;
    if (r->recovery < 0) r->recovery = 0;
    r->result = s->result;
    r->has_adv = 0;
    m->version++;
}

static void start_attack(SfexFrameMeter* m, int p, int other_action)
{
    SfexFmPlayer* s = &m->p[p];
    s->attacking = 1;
    s->seen_active = 0;
    s->after_air = 0;
    s->start = m->idx;
    s->startup = s->active = 0;
    s->result = other_action == ACT_BLOCK ? SFEX_FM_RES_BLOCK
              : (other_action == ACT_FALL || other_action == ACT_DOWN) ? SFEX_FM_RES_KD
              : is_stun(other_action) ? SFEX_FM_RES_HIT : SFEX_FM_RES_NONE;
    s->t_att = s->t_def = -1;
    s->pending = 1;
    s->tent = 0;
}

/* los cuadros activos en duda de p eran la carga de un proyectil: arranque */
static void reject_tentative(SfexFrameMeter* m, int p)
{
    SfexFmPlayer* s = &m->p[p];
    int n = s->tent;
    for (int i = m->len - 1; i >= 0 && n > 0; i--) {
        uint8_t c = m->cells[p][i];
        if ((c & 0x7F) != SFEX_FM_ACTIVE) continue;
        m->cells[p][i] = (uint8_t)(SFEX_FM_STARTUP | (c & SFEX_FM_FROZEN));
        if (!(c & SFEX_FM_FROZEN)) n--;
    }
    s->active -= s->tent;
    if (s->active <= 0) { s->active = 0; s->seen_active = 0; s->startup = 0; }
    s->tent = 0;
    m->version++;
}

void sfex_fm_step(SfexFrameMeter* m, const SfexFmIn in[2])
{
    /* pausa del impacto: el atacante no avanza su cuadro y el otro esta
     * aturdido; la activacion del Excel detiene el juego. Esos cuadros se
     * dibujan oscuros y no cuentan en arranque / recuperacion */
    int frozen = 0;
    for (int p = 0; p < 2; p++) {
        const SfexFmPlayer* s = &m->p[p];
        /* pausa del impacto: el golpe no avanza y el otro esta aturdido. En
         * un especial el cuadro tampoco avanza durante la pausa de un super
         * (el destello: ~35 cuadros con el rival congelado), sin aturdido */
        if (is_attack(in[p].action) && s->prev_action == in[p].action &&
            s->prev_counter == (in[p].counter & 0x7F) &&
            (is_stun(in[p ^ 1].action) || in[p].action == ACT_SPECIAL))
            frozen = 1;
        if (is_excel(in[p].action)) frozen = 1;
    }
    int cell[2];
    for (int p = 0; p < 2; p++) {
        SfexFmPlayer* s = &m->p[p];
        SfexFmPlayer* o = &m->p[p ^ 1];
        int a = in[p].action;
        int c = in[p].counter & 0x7F;
        if (s->attacking && is_excel(a)) {
            /* el boton que activa el Excel aparece como un golpe de 1 cuadro
             * y se descarta; un golpe que ya pego (salto profundo y Excel al
             * caer) se guarda, sin ventaja */
            if (s->seen_active) finish_attack(m, p, 1);
            s->attacking = 0;
            s->pending = 0;
        }
        if (!frozen && is_attack(a)) {
            if (!s->attacking) start_attack(m, p, in[p ^ 1].action);
            else if (a != s->prev_action || (s->prev_counter >= 0 && c < s->prev_counter)) {
                /* cadena, cancelacion o Excel: termina uno y empieza otro */
                finish_attack(m, p, 0);
                start_attack(m, p, in[p ^ 1].action);
            }
        }
        if (!frozen && s->tent && a == ACT_SPECIAL) {
            if (in[p].phase >= 2 && (in[p].flags & FLAG_ACTIVE))
                reject_tentative(m, p);                 /* sale el proyectil */
            else if (!(in[p].flags & FLAG_ACTIVE))
                s->tent = 0;                            /* golpe de cuerpo */
        }
        /* intercambio: le pegan en el mismo cuadro en que su golpe se activa */
        if (!frozen && s->attacking && !s->seen_active && is_stun(a) &&
            (in[p].flags & FLAG_ACTIVE)) {
            s->seen_active = 1;
            s->startup = m->idx - s->start + 1;
            s->active = 1;
            if (is_stun(in[p ^ 1].action))
                s->result = in[p ^ 1].action == ACT_BLOCK ? SFEX_FM_RES_BLOCK : SFEX_FM_RES_HIT;
        }
        cell[p] = classify(s, &in[p]);
        if (!frozen) {
            if (cell[p] == SFEX_FM_ACTIVE && s->attacking) {
                if (!s->seen_active) {
                    s->seen_active = 1;
                    s->startup = m->idx - s->start + 1;
                }
                s->active++;
                if (a == ACT_SPECIAL && in[p].phase <= 1) s->tent++;
            }
            if (s->attacking && a == ACT_LANDING) s->after_air = 1;
            if (s->attacking && !is_attack(a) && a != ACT_LANDING) {
                s->tent = 0;
                finish_attack(m, p, !is_excel(a));      /* termino (o paso al Excel) */
                s->t_att = m->idx;
                /* le pegaron antes de quedar libre: no hay ventaja que medir */
                if (is_stun(a)) s->pending = 0;
                try_advantage(m, p);
            }
        }
        int stun_now = is_stun(a) || (a == ACT_RISE && s->stunned);
        if (!frozen && !stun_now && s->stunned && o->pending) {
            o->t_def = m->idx;                          /* el otro ya puede actuar */
            try_advantage(m, p ^ 1);
        }
        /* el impacto puede caer en un cuadro de pausa: se mira siempre */
        /* el combo se corta: paso de golpeado a bloquear (se recupero y
         * bloqueo) o al reves; cuenta como un impacto nuevo */
        int switched = stun_now && s->stunned && a != s->prev_action &&
                       (a == ACT_BLOCK || s->prev_action == ACT_BLOCK);
        if (stun_now && (!s->stunned || switched) && o->attacking) {
            o->tent = 0;                                /* lo toco con el cuerpo */
            o->result = a == ACT_BLOCK ? SFEX_FM_RES_BLOCK : SFEX_FM_RES_HIT;
            o->t_def = -1;
        }
        /* derribado por el golpe del otro (en curso o recien terminado) */
        if ((a == ACT_FALL || a == ACT_DOWN) && o->pending && o->result == SFEX_FM_RES_HIT) {
            o->result = SFEX_FM_RES_KD;
            if (!o->attacking) m->sum[p ^ 1].result = SFEX_FM_RES_KD;
            m->version++;
        }
        s->stunned = stun_now;
        s->prev_action = a;
        s->prev_counter = c;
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
    const char* what = r->result == SFEX_FM_RES_BLOCK ? "ON BLOCK"
                     : r->result == SFEX_FM_RES_KD ? "KNOCKDOWN" : "ON HIT";
    if (!r->has_adv) { snprintf(out, (size_t)cap, "%s --", what); return; }
    snprintf(out, (size_t)cap, "%s %+d", what, r->adv);
    if (sign) *sign = r->adv > 0 ? 1 : r->adv < 0 ? -1 : 0;
}
