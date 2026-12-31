/* sfex_training.c - see sfex_training.h
 *
 * Clock: P2's control source is sampled once per frame of the game,
 * after P1's transform (the runtime solves the ports in order). While
 * recording, P1's transform stores what the player presses and leaves P1
 * neutral; the source hands it to P2 and writes it down. When playing back, the source
 * hands over what was written down.
 *
 * Directions: stored as forward / back according to where P2 faces on
 * that frame (facing left if to the right of P1: x at structure
 * + 0x12, docs/RAM_MAP.md), and turned back to left / right when playing back:
 * the recording works even if the dummy changes sides.
 * Buttons: translated from P1's BUTTON CONFIG to P2's (0x801F54A0 /
 * 0x801F54AA, value = PS1 button >> 8), so a recorded "LP" is still LP.
 */
#include "sfex_training.h"
#include "sfex_log.h"
#include "sfex_replay.h"
#include "sfex_wide.h"

#include "sfex_game.h"
#include "sfex_osd.h"
#include "sfex_sdl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RAM_MODE      0x801EEAB0u
#define RAM_SCENE_ID  0x801DDEBDu
#define RAM_P1_X      (0x801E7FD0u + 0x12u)
#define RAM_P2_X      (0x801E984Cu + 0x12u)
#define RAM_BTN_CFG   0x801F54A0u
#define RAM_LIFE_P1   (0x801E9768u + 0x14u)   /* state block + 0x14 */
#define RAM_LIFE_P2   (0x801EAFE4u + 0x14u)
#define MODE_PRACTICE 5
/* scenes that are not a fight (0x801DDEBD); the Practice fight is not 10
 * as an old note said: the Practice log shows 4, 9, 5, 1 */
#define SCENE_CONT    2
#define SCENE_MENUS   4
#define SCENE_TITLE   16
#define LIFE_MAX      200

/* PS1 buttons, active high */
#define B_SELECT 0x0001u
#define B_L3     0x0002u
#define B_R3     0x0004u
#define B_START  0x0008u
#define B_UP     0x0010u
#define B_RIGHT  0x0020u
#define B_DOWN   0x0040u
#define B_LEFT   0x0080u
#define B_DIRS   (B_UP | B_RIGHT | B_DOWN | B_LEFT)
#define B_ATTACK 0xFF00u              /* L2 R2 L1 R1 triangle circle X square */
/* in the recording: forward / back instead of right / left */
#define R_FWD    B_RIGHT
#define R_BACK   B_LEFT

#define MAX_FRAMES (60 * 60)          /* "length" option: 15 / 30 / 60 s */

enum { T_IDLE = 0, T_REC, T_PLAY };

static int s_enabled;                 /* "mode" option other than Off */
static int s_loop;
static int s_max = 60 * 30;          /* frames: "length" option */
static int s_mode = T_IDLE;
static uint16_t s_rec[MAX_FRAMES];
static int s_len;                     /* frames recorded */
static int s_pos;                     /* current frame (recording or playing back) */
static uint32_t s_p1_live;            /* what P1 presses on this frame */
static uint32_t s_p1_prev;            /* for L3 / R3 just pressed */
static int s_source_on;
static int s_want_rec, s_want_play;   /* requests (keyboard / controller) */
static int s_hint_shown;
static int s_was_fight;               /* to log entering the fight */
static int s_logged_outside;          /* L3/R3 outside Practice, logged */

/* Practice fight: the same rule as sfex_wide.c (a scene that is not
 * menu, continue or title) plus both healths valid (0xFF outside a fight). */
static int in_practice_fight(void)
{
    if (psx_mod_read_byte(RAM_MODE) != MODE_PRACTICE) return 0;
    const uint8_t sc = psx_mod_read_byte(RAM_SCENE_ID);
    if (sc == SCENE_MENUS || sc == SCENE_CONT || sc == SCENE_TITLE) return 0;
    return psx_mod_read_byte(RAM_LIFE_P1) <= LIFE_MAX &&
           psx_mod_read_byte(RAM_LIFE_P2) <= LIFE_MAX;
}

/* P2 faces left if to the right of P1. */
static int p2_faces_left(void)
{
    const int16_t x1 = (int16_t)psx_mod_read_half(RAM_P1_X);
    const int16_t x2 = (int16_t)psx_mod_read_half(RAM_P2_X);
    return x2 > x1;
}

/* P1's attack buttons -> the same attacks in P2's configuration. */
static uint32_t translate_attacks(uint32_t pressed)
{
    uint8_t c1[10], c2[10];
    int same = 1;
    for (int i = 0; i < 10; i++) {
        c1[i] = psx_mod_read_byte(RAM_BTN_CFG + (uint32_t)i);
        c2[i] = psx_mod_read_byte(RAM_BTN_CFG + 10u + (uint32_t)i);
        same &= c1[i] == c2[i];
    }
    if (same) return pressed & B_ATTACK;
    uint32_t out = 0;
    for (int i = 0; i < 10; i++) {
        const uint32_t m1 = (uint32_t)c1[i] << 8, m2 = (uint32_t)c2[i] << 8;
        if (m1 && (pressed & m1)) out |= m2;
    }
    return out & B_ATTACK;
}

/* left / right <-> back / forward (P2 facing left: their
 * forward is left) */
static uint32_t to_relative(uint32_t b, int faces_left)
{
    uint32_t r = b & (B_UP | B_DOWN);
    const uint32_t fwd = faces_left ? B_LEFT : B_RIGHT, back = faces_left ? B_RIGHT : B_LEFT;
    if (b & fwd) r |= R_FWD;
    if (b & back) r |= R_BACK;
    return r;
}
static uint32_t from_relative(uint32_t r, int faces_left)
{
    uint32_t b = r & (B_UP | B_DOWN);
    if (r & R_FWD) b |= faces_left ? B_LEFT : B_RIGHT;
    if (r & R_BACK) b |= faces_left ? B_RIGHT : B_LEFT;
    return b;
}

static void osd(const char* msg, int ms)
{
    host_osd_push(msg, ms);
}

static void stop(const char* why)
{
    if (s_mode == T_REC) {
        /* without the empty frames at the beginning (the time until the
         * player started): when playing back, the dummy acts at once */
        int lead = 0;
        while (lead < s_pos && s_rec[lead] == 0) lead++;
        s_len = s_pos - lead;
        if (lead && s_len) memmove(s_rec, s_rec + lead, (size_t)s_len * sizeof s_rec[0]);
        char m[64];
        snprintf(m, sizeof m, "Recording saved (%.1f s)", s_len / 60.0);
        osd(s_len ? m : "Recording empty", 1500);
        sfex_logf("sfex: dummy: recording of %d frames (%s)\n", s_len, why);
    } else if (s_mode == T_PLAY) {
        osd("Playback stopped", 900);
    }
    s_mode = T_IDLE;
    s_pos = 0;
}

static void start_rec(void)
{
    if (s_mode != T_IDLE) stop("new recording");
    s_mode = T_REC;
    s_pos = 0;
    s_len = 0;
    osd(s_hint_shown ? "Recording dummy" :
                       "Recording dummy (PARTNER ACTION must be HUMAN)", 2000);
    s_hint_shown = 1;
    sfex_logf("sfex: dummy: recording\n");
}

static void start_play(void)
{
    if (s_mode == T_REC) stop("play back");
    if (!s_len) { osd("No recording yet (L3 / F4 records)", 1500); return; }
    s_mode = T_PLAY;
    s_pos = 0;
    osd(s_loop ? "Playing recording (loop)" : "Playing recording", 900);
}

/* P2's buttons while recording or playing back: advances one frame. */
static uint16_t p2_step(void)
{
    uint32_t pressed = 0;
    if (s_mode == T_REC) {
        if (s_pos >= s_max) {
            stop("time limit");
        } else {
            const int left = p2_faces_left();
            const uint32_t dirs = s_p1_live & B_DIRS;
            const uint32_t att = translate_attacks(s_p1_live);
            s_rec[s_pos++] = (uint16_t)(to_relative(dirs, left) | att);
            pressed = dirs | att;
        }
    } else if (s_mode == T_PLAY) {
        if (s_pos >= s_len) {
            if (s_loop && s_len) s_pos = 0;
            else { s_mode = T_IDLE; s_pos = 0; }
        }
        if (s_mode == T_PLAY) {
            const uint32_t r = s_rec[s_pos++];
            pressed = from_relative(r & B_DIRS, p2_faces_left()) | (r & B_ATTACK);
        }
    }
    if (s_mode != T_IDLE) sfex_wide_feed(1, pressed);   /* P2's history */
    return (uint16_t)~pressed;
}
/* The controller is read more than once per frame; the recording advances one. */
int sfex_training_p2(uint16_t* word)
{
    extern uint64_t s_frame_count;
    static uint64_t frame;
    static uint16_t now;
    if (!s_source_on) { frame = 0; return 0; }
    if (frame != s_frame_count) { frame = s_frame_count; now = p2_step(); }
    *word = now;
    return 1;
}

static void source_attach(int on) { s_source_on = on; }

int sfex_training_transform(int player, uint32_t stock, uint32_t host)
{
    if (!s_enabled || player != 0 || sfex_replay_playing()) return 0;    /* in TAKE OVER, L3 is something else */
    const uint32_t sticks = (stock | host) & (B_L3 | B_R3);
    const uint32_t newly = sticks & ~s_p1_prev;
    s_p1_prev = sticks;
    if (newly & B_L3) s_want_rec = 1;
    if (newly & B_R3) s_want_play = 1;
    s_p1_live = stock;
    /* recording: P1's controller belongs to the dummy; START is left for pausing */
    return s_mode == T_REC && s_source_on ? 1 : 0;
}

int sfex_training_key(int keycode, int down, int repeat)
{
    if (!s_enabled || (keycode != SDLK_F4 && keycode != SDLK_F2)) return 0;
    if (!in_practice_fight()) return 0;
    if (down && !repeat) {
        if (keycode == SDLK_F4) s_want_rec = 1;
        else s_want_play = 1;
    }
    return 1;
}

void sfex_training_vblank(void)
{
    if (!s_enabled) return;
    const int want_rec = s_want_rec, want_play = s_want_play;
    s_want_rec = s_want_play = 0;

    if (!in_practice_fight()) {
        if (s_mode != T_IDLE) stop("outside the fight");
        source_attach(0);
        if (s_was_fight) sfex_logf("sfex: dummy: outside the Practice fight\n");
        s_was_fight = 0;
        if ((want_rec || want_play) && !s_logged_outside) {
            s_logged_outside = 1;
            sfex_logf("sfex: dummy: %s outside a Practice fight (mode %u scene %u, healths %u/%u)\n",
                      want_rec ? "L3/F4" : "R3/F2",
                      (unsigned)psx_mod_read_byte(RAM_MODE), (unsigned)psx_mod_read_byte(RAM_SCENE_ID),
                      (unsigned)psx_mod_read_byte(RAM_LIFE_P1), (unsigned)psx_mod_read_byte(RAM_LIFE_P2));
        }
        return;
    }
    source_attach(1);
    if (!s_was_fight) {
        s_was_fight = 1;
        sfex_logf("sfex: dummy: in the Practice fight (scene %u); P2's port %s\n",
                  (unsigned)psx_mod_read_byte(RAM_SCENE_ID), s_source_on ? "taken" : "NOT taken");
    }
    if (!s_source_on) return;

    if (want_rec) {
        if (s_mode == T_REC) stop("L3 / F4");
        else start_rec();
    } else if (want_play) {
        if (s_mode == T_PLAY) stop("R3 / F2");
        else start_play();
    }
}

static void set_length(const char* v)
{
    int sec = v ? atoi(v) : 30;
    if (sec != 15 && sec != 30 && sec != 60) sec = 30;
    s_max = 60 * sec;
}

/* Off / once / loop; it can be changed in the middle of a fight. */
static void set_mode(const char* v)
{
    const int on = v && (strcmp(v, "once") == 0 || strcmp(v, "loop") == 0);
    s_loop = on && strcmp(v, "loop") == 0;
    if (on == s_enabled) return;
    if (!on) {
        if (s_mode != T_IDLE) stop("turned off in the menu");
        source_attach(0);
    }
    s_want_rec = s_want_play = 0;
    s_p1_prev = B_L3 | B_R3;               /* do not count what was already pressed */
    s_was_fight = 0;
    s_enabled = on;
}

static void read_options(void)
{
    char v[32];
    set_mode(psx_mod_current_option_value("mode", v, sizeof v) ? v : "off");
    set_length(psx_mod_current_option_value("length", v, sizeof v) ? v : NULL);
}

int sfex_training_option_changed(const char* option_id, const char* value)
{
    if (!option_id) return 0;
    if (!strcmp(option_id, "mode")) { set_mode(value); return 1; }
    if (!strcmp(option_id, "length")) { set_length(value); return 1; }
    return 0;
}

void sfex_training_activate(void)
{
    s_enabled = 0;                         /* the option decides (read_options) */
    s_mode = T_IDLE;
    s_pos = 0;
    s_p1_prev = 0;
    s_source_on = 0;
    s_was_fight = 0;
    s_logged_outside = 0;
    read_options();
    if (s_enabled) sfex_logf("sfex: dummy: L3/F4 records, R3/F2 plays back (Practice, PARTNER ACTION HUMAN), "
              "up to %d s%s\n", s_max / 60, s_loop ? ", in a loop" : "");
}

void sfex_training_reset(void)
{
    s_source_on = 0;
    s_enabled = 0;
    s_mode = T_IDLE;
    s_pos = 0;
}
