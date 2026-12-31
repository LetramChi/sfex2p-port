/* sfex_frames.h - frame meter (box over the picture, same as KOF XI United's).
 *
 * Per frame and per player (docs/RAM_MAP.md, sfex_state_log.bin log in
 * Practice, Ryu vs Ken):
 *   action   structure + 0x17AA (state block + 0x12): 0x12 normal attack
 *            (standing, crouching or in the air), 0x13 special, 0x16 blocking,
 *            0x1C being hit, 0x1A / 0x1B knocked down (air / ground),
 *            0x11 getting up, 0x07 before the jump, 0x0A in the air,
 *            0x0C falling, 0x21-0x23 Excel activation (37 frames with the
 *            game stopped), 0 standing, 0x02/0x04/0x05 walking
 *   In chains, cancels and Excel the action stays at 0x12 / 0x13 and the
 *   counter goes back to 0 or 1: that marks a new attack.
 *   counter  structure + 0x17B9: frame inside the attack; does not advance during
 *            hit stop nor during the flash of a super
 *            (~35 frames with the rival frozen); bit 0x80 apart. Those
 *            frames are not drawn and do not count (Shinkuu Hadouken
 *            startup 5 instead of 39, Meteor 8 instead of 52)
 *   attack active: structure + 0x73, bit 0x08
 *   count    structure + 0x17B8: hits received so far in the combo
 *   phase:   structure + 0x05; in specials 1 startup, 2 the attack or the
 *            projectile comes out, 3 recovery (in normals 1 the whole attack)
 * Results (same as the community's sheet): Ryu L.PUNCH 3 / 4 / 7
 * (+2 on hit), H.PUNCH 9 / 5 / 18 (+6 on hit, +4 on block), jumping heavy
 * kick startup 7. Specials: the attack-active bit turns on from
 * frame 1 (Hadoken: 1-12), so the phase is used (Hadoken startup 7). */
#ifndef SFEX_FRAMES_H
#define SFEX_FRAMES_H

#include <stdint.h>

#define SFEX_FM_CELLS 76
#define SFEX_FM_HITS 32       /* active stretches of an attack */
#define SFEX_FM_WRITTEN 4     /* with more, the first two are written and how many there are */

enum {
    SFEX_FM_EMPTY = 0,
    SFEX_FM_IDLE,       /* free (standing, walking) */
    SFEX_FM_MOVE,       /* jump */
    SFEX_FM_STARTUP,    /* the attack's startup */
    SFEX_FM_ACTIVE,     /* attack active */
    SFEX_FM_RECOVERY,   /* recovery (includes the fall after an attack in the air) */
    SFEX_FM_HIT,        /* being hit */
    SFEX_FM_BLOCK       /* blocking */
};

typedef struct SfexFmIn { uint8_t action, counter, flags, phase, count; } SfexFmIn;

enum { SFEX_FM_RES_NONE = 0, SFEX_FM_RES_HIT, SFEX_FM_RES_BLOCK, SFEX_FM_RES_KD };

/* Last attack finished by one side (what is shown). */
typedef struct SfexFmSummary {
    int valid;
    int startup, recovery, total;    /* startup 0 = no active attack */
    int hits;                        /* active stretches, and how long each one lasts */
    int active[SFEX_FM_HITS], gap[SFEX_FM_HITS];   /* gap[i]: until the next stretch */
    int cancelled;                   /* went on to another attack before finishing */
    int result;                      /* SFEX_FM_RES_* */
    int has_adv, adv;
} SfexFmSummary;

typedef struct SfexFmPlayer {
    int attacking, start, startup, after_air;
    int hits, from[SFEX_FM_HITS], to[SFEX_FM_HITS];   /* active stretches: [from, to) */
    int stunned;          /* stunned, knocked down or getting up (counts as stunned) */
    int prev_action, prev_counter, prev_count;
    /* attack in progress / last attack of this side */
    int result, t_att, t_def, pending;
    /* special with an active part in phase 1: it can be a body attack
     * (rush) or the charge of a projectile (Hadoken: the mark stays until
     * it comes out). It is decided when phase 1 ends; tent = frames in doubt */
    int tent;
} SfexFmPlayer;

typedef struct SfexFrameMeter {
    uint8_t cells[2][SFEX_FM_CELLS];
    int len, idle_run, idx;
    SfexFmPlayer p[2];
    SfexFmSummary sum[2];
    uint32_t version;
} SfexFrameMeter;

void sfex_fm_reset(SfexFrameMeter* m);
void sfex_fm_step(SfexFrameMeter* m, const SfexFmIn in[2]);
/* "STARTUP 9   ACTIVE 3(4)2   RECOVERY 18   TOTAL 35   HIT"; with more than four
 * parts, "ACTIVE 1(1)3.. X9"; TOTAL counts the first frame that hits only
 * once (it is in STARTUP and in ACTIVE). Without an active
 * attack, "STARTUP -   ACTIVE -   RECOVERY 20"; "" without an attack */
void sfex_fm_text(const SfexFrameMeter* m, int side, char* out, int cap);
/* Advantage: "+6" / "-3" / "0"; "" if not known. *sign: -1/0/+1 */
void sfex_fm_adv_text(const SfexFrameMeter* m, int side, char* out, int cap, int* sign);

#endif
