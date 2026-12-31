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
#define ACT_RISE    0x11    /* getting up / going back to guard */
#define ACT_FALL    0x1A    /* knocked down, in the air */
#define ACT_DOWN    0x1B    /* knocked down, on the ground */
#define ACT_EXCEL1  0x21    /* Excel activation (37 frames, game stopped) */
#define ACT_EXCEL3  0x23
#define FLAG_ACTIVE 0x08
#define IDLE_CLEAR  20      /* free frames that separate one sequence from another */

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
        if (in->flags & FLAG_ACTIVE) return SFEX_FM_ACTIVE;   /* phase 1: in doubt */
        return s->hits ? SFEX_FM_RECOVERY : SFEX_FM_STARTUP;
    }
    if (a == ACT_NORMAL) {
        if (in->flags & FLAG_ACTIVE) return SFEX_FM_ACTIVE;
        return s->hits ? SFEX_FM_RECOVERY : SFEX_FM_STARTUP;
    }
    if (a == ACT_LANDING && s->after_air) return SFEX_FM_RECOVERY;
    if (a == ACT_HURT || a == ACT_FALL || a == ACT_DOWN) return SFEX_FM_HIT;
    if (a == ACT_RISE && s->stunned) return SFEX_FM_HIT;   /* getting up after a knockdown */
    if (a == ACT_BLOCK) return SFEX_FM_BLOCK;
    if (a == ACT_PREJUMP || a == ACT_AIR || a == ACT_LANDING) return SFEX_FM_MOVE;
    return SFEX_FM_IDLE;
}

static void push(SfexFrameMeter* m, int c0, int c1)
{
    if (c0 == SFEX_FM_IDLE && c1 == SFEX_FM_IDLE) {
        if (m->len == 0 || m->idle_run >= IDLE_CLEAR) return;    /* waits for what comes next */
        if (++m->idle_run == IDLE_CLEAR) {                       /* it ended: only the attacks stay */
            m->len -= m->len < IDLE_CLEAR - 1 ? m->len : IDLE_CLEAR - 1;
            m->version++;
            return;
        }
    } else {
        if (m->idle_run >= IDLE_CLEAR) {              /* new sequence */
            m->len = 0;
            m->sum[0].valid = m->sum[1].valid = 0;
        }
        m->idle_run = 0;
    }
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

/* an active frame of p's attack: the stretch goes on or another starts */
static void active_frame(SfexFrameMeter* m, SfexFmPlayer* s)
{
    if (!s->hits) s->startup = m->idx - s->start + 1;
    if (s->hits && (s->to[s->hits - 1] == m->idx || s->hits == SFEX_FM_HITS)) {
        s->to[s->hits - 1] = m->idx + 1;
        return;
    }
    s->from[s->hits] = m->idx;
    s->to[s->hits++] = m->idx + 1;
}

/* advantage of p's attack: once both times are there */
static void try_advantage(SfexFrameMeter* m, int p)
{
    SfexFmPlayer* s = &m->p[p];
    if (!s->pending || !s->result || s->t_att < 0 || s->t_def < 0) return;
    m->sum[p].has_adv = 1;
    m->sum[p].adv = s->t_def - s->t_att;
    s->pending = 0;
    m->version++;
}

/* p's attack ends; keep = 0 discards it (one attack frame without an active
 * part before another attack or the Excel: it is the button that starts what follows) */
static void finish_attack(SfexFrameMeter* m, int p, int keep)
{
    SfexFmPlayer* s = &m->p[p];
    s->attacking = 0;
    int total = m->idx - s->start;
    if (!keep && !s->hits && total <= 1) { s->pending = 0; return; }
    SfexFmSummary* r = &m->sum[p];
    r->valid = 1;
    r->startup = s->startup;
    r->total = total;
    r->hits = s->hits;
    for (int i = 0; i < s->hits; i++) {
        r->active[i] = s->to[i] - s->from[i];
        r->gap[i] = i + 1 < s->hits ? s->from[i + 1] - s->to[i] : 0;
    }
    r->recovery = s->hits ? m->idx - s->to[s->hits - 1] : total;
    if (r->recovery < 0) { r->total -= r->recovery; r->recovery = 0; }    /* trade: it ends on the frame in which it hits */
    r->cancelled = !keep;
    r->result = s->result;
    r->has_adv = 0;
    m->version++;
}

static void start_attack(SfexFrameMeter* m, int p)
{
    SfexFmPlayer* s = &m->p[p];
    s->attacking = 1;
    s->hits = 0;
    s->after_air = 0;
    s->start = m->idx;
    s->startup = 0;
    s->result = SFEX_FM_RES_NONE;       /* the other one still being stunned does not come from this attack */
    s->t_att = s->t_def = -1;
    s->pending = 1;
    s->tent = 0;
}

/* p's active frames in doubt were the charge of a projectile: startup */
static void reject_tentative(SfexFrameMeter* m, int p)
{
    SfexFmPlayer* s = &m->p[p];
    for (int i = m->len - 1, n = s->tent; i >= 0 && n > 0; i--)
        if (m->cells[p][i] == SFEX_FM_ACTIVE) { m->cells[p][i] = SFEX_FM_STARTUP; n--; }
    for (int n = s->tent; n > 0 && s->hits; n--)
        if (--s->to[s->hits - 1] == s->from[s->hits - 1]) s->hits--;
    if (!s->hits) s->startup = 0;
    s->tent = 0;
    m->version++;
}

void sfex_fm_step(SfexFrameMeter* m, const SfexFmIn in[2])
{
    /* hit stop: the attacker does not advance their frame and the other one is
     * stunned; the Excel activation stops the game. Those frames are not
     * drawn and do not count in startup / recovery */
    int frozen = 0, stopped[2] = { 0, 0 };      /* stopped: the hit stop of one of their attacks */
    for (int p = 0; p < 2; p++) {
        const SfexFmPlayer* s = &m->p[p];
        /* hit stop: the attack does not advance and the other one is stunned. In
         * a special the frame does not advance either during a super's pause
         * (the flash: ~35 frames with the rival frozen), without stun */
        if (is_attack(in[p].action) && s->prev_action == in[p].action &&
            s->prev_counter == (in[p].counter & 0x7F) &&
            (is_stun(in[p ^ 1].action) || in[p].action == ACT_SPECIAL)) {
            frozen = 1;
            stopped[p] = s->hits > 0 && is_stun(in[p ^ 1].action);
        }
        if (is_excel(in[p].action)) frozen = 1;
    }
    int cell[2];
    for (int p = 0; p < 2; p++) {
        SfexFmPlayer* s = &m->p[p];
        SfexFmPlayer* o = &m->p[p ^ 1];
        int a = in[p].action;
        int c = in[p].counter & 0x7F;
        if (s->attacking && is_excel(a)) {
            /* the button that activates the Excel appears as a 1-frame attack
             * and is discarded; an attack that already hit (deep jump-in and Excel on
             * landing) is kept, without advantage */
            if (s->hits) finish_attack(m, p, 1);
            s->attacking = 0;
            s->pending = 0;
        }
        if (!frozen && is_attack(a)) {
            if (!s->attacking) start_attack(m, p);
            else if (a != s->prev_action || (s->prev_counter >= 0 && c < s->prev_counter)) {
                /* chain, cancel or Excel: one ends and another starts */
                finish_attack(m, p, 0);
                start_attack(m, p);
            }
        }
        if (!frozen && s->tent && a == ACT_SPECIAL) {
            if (in[p].phase >= 2 && (in[p].flags & FLAG_ACTIVE))
                reject_tentative(m, p);                 /* the projectile comes out */
            else if (!(in[p].flags & FLAG_ACTIVE))
                s->tent = 0;                            /* body attack */
        }
        /* trade: they are hit on the same frame in which their attack turns active */
        if (!frozen && s->attacking && !s->hits && is_stun(a) &&
            (in[p].flags & FLAG_ACTIVE)) {
            active_frame(m, s);
            if (is_stun(in[p ^ 1].action))
                s->result = in[p ^ 1].action == ACT_BLOCK ? SFEX_FM_RES_BLOCK : SFEX_FM_RES_HIT;
        }
        cell[p] = classify(s, &in[p]);
        if (!frozen) {
            if (cell[p] == SFEX_FM_ACTIVE && s->attacking) {
                active_frame(m, s);
                if (a == ACT_SPECIAL && in[p].phase <= 1) s->tent++;
            }
            if (s->attacking && a == ACT_LANDING) s->after_air = 1;
            if (s->attacking && !is_attack(a) && a != ACT_LANDING) {
                s->tent = 0;
                finish_attack(m, p, !is_excel(a));      /* it ended (or went on to the Excel) */
                s->t_att = m->idx;
                /* they were hit before being free: there is no advantage to measure */
                if (is_stun(a)) s->pending = 0;
                try_advantage(m, p);
            }
        }
        int stun_now = is_stun(a) || (a == ACT_RISE && s->stunned);
        if (!frozen && !stun_now && s->stunned && o->pending) {
            o->t_def = m->idx;                          /* the other one can already act */
            try_advantage(m, p ^ 1);
        }
        /* the impact can fall on a hit stop frame: always look */
        /* the combo is cut: went from being hit to blocking (recovered and
         * blocked) or the other way round; counts as a new impact */
        int switched = stun_now && s->stunned && a != s->prev_action &&
                       (a == ACT_BLOCK || s->prev_action == ACT_BLOCK);
        /* already stunned, another impact shows in the hit counter or, if
         * blocking, in the hit stop. A projectile can arrive with the other one already free */
        const int again = stun_now && s->stunned && o->result == SFEX_FM_RES_NONE &&
                          (in[p].count > s->prev_count || stopped[p ^ 1]);
        if (stun_now && (!s->stunned || switched || again) && (o->attacking || o->pending)) {
            if (o->attacking) o->tent = 0;              /* touched them with the body */
            o->result = a == ACT_BLOCK ? SFEX_FM_RES_BLOCK : SFEX_FM_RES_HIT;
            o->t_def = -1;
            if (!o->attacking) { m->sum[p ^ 1].result = o->result; m->version++; }
        }
        /* knocked down by the other one's attack (in progress or just ended) */
        if ((a == ACT_FALL || a == ACT_DOWN) && o->pending && o->result == SFEX_FM_RES_HIT) {
            o->result = SFEX_FM_RES_KD;
            if (!o->attacking) m->sum[p ^ 1].result = SFEX_FM_RES_KD;
            m->version++;
        }
        s->stunned = stun_now;
        s->prev_action = a;
        s->prev_counter = c;
        s->prev_count = in[p].count;
    }
    if (frozen) return;
    push(m, cell[0], cell[1]);
    m->idx++;
}

void sfex_fm_text(const SfexFrameMeter* m, int side, char* out, int cap)
{
    if (cap <= 0) return;
    out[0] = '\0';
    const SfexFmSummary* r = &m->sum[side & 1];
    if (!r->valid) return;
    char act[SFEX_FM_WRITTEN * 24] = "-", end[48], startup[12] = "-";
    const int most = r->hits > SFEX_FM_WRITTEN ? 2 : r->hits;
    for (int i = 0, n = 0; i < most; i++) {
        n += snprintf(act + n, sizeof act - (size_t)n, "%d", r->active[i]);
        if (i + 1 == most && most < r->hits) snprintf(act + n, sizeof act - (size_t)n, ".. X%d", r->hits);
        if (i + 1 < most) n += snprintf(act + n, sizeof act - (size_t)n, "(%d)", r->gap[i]);
    }
    if (r->startup) snprintf(startup, sizeof startup, "%d", r->startup);
    if (r->cancelled) snprintf(end, sizeof end, "CANCELLED");
    else if (!r->startup) snprintf(end, sizeof end, "RECOVERY %d", r->recovery);
    else snprintf(end, sizeof end, "RECOVERY %d   TOTAL %d", r->recovery, r->total);
    snprintf(out, (size_t)cap, "STARTUP %s   ACTIVE %s   %s%s", startup, act, end,
             r->result == SFEX_FM_RES_BLOCK ? "   GUARDED" : r->result == SFEX_FM_RES_KD ? "   DOWN"
             : r->result == SFEX_FM_RES_HIT ? "   HIT" : "");
}

void sfex_fm_adv_text(const SfexFrameMeter* m, int side, char* out, int cap, int* sign)
{
    if (sign) *sign = 0;
    if (cap <= 0) return;
    out[0] = '\0';
    const SfexFmSummary* r = &m->sum[side & 1];
    if (!r->valid || r->result == SFEX_FM_RES_NONE || !r->has_adv) return;
    snprintf(out, (size_t)cap, r->adv ? "%+d" : "0", r->adv);
    if (sign) *sign = r->adv > 0 ? 1 : r->adv < 0 ? -1 : 0;
}
