/* sfex_replay.c - fight replays (see sfex_replay.h). */
#include "sfex_replay.h"
#include "sfex_log.h"

#include "sfex_record.h"
#include "sfex_rollback.h"
#include "sfex_sdl.h"
#include "sfex_state.h"
#include "sfex_overlay.h"
#include "sfex_osd.h"
#include "../net/sfex_net.h"
#include "sfex_game.h"

#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#endif

#define KEEP       50                 /* replays that are kept */
#define LIST_MAX   KEEP
#define NAME_MAX_  128
#define PATH_MAX_  1024
#define PREFIX     "sfex-"
#define EXT        ".psxrpl"

enum { RP_IDLE, RP_RECORDING, RP_STOPPING, RP_SAVE_RETURN, RP_PLAYING, RP_RESTORE };
static int s_state = RP_IDLE;
static int s_enabled;                 /* fight-replays feature active (the list) */
static int s_save;                    /* "save" option: record the fights */
static int s_was_fight;
static int s_hold;                    /* do not record until this fight ends */
static int s_rec_played;
static uint32_t s_rec_frames;         /* recorded frames, for the length */
static int s_res_winner = -1;         /* result of the recorded fight (-1 not finished) */
static int s_res_rounds[2];
static char s_rec_path[PATH_MAX_];
static char s_play_path[PATH_MAX_];
static int s_play_pending, s_stop_pending;
static uint8_t* s_ret;                /* the current game, to go back to */
static size_t s_ret_size;
static uint8_t* s_ret_cards;
static char s_status[96];

static char s_list[LIST_MAX][NAME_MAX_];
static int s_count;
static int s_dirty = 1;

/* --- folder and list --------------------------------------------------------- */
static int replay_dir(char* out, size_t cap)
{
    const char* root = savestate_root_dir();
    if (!root || !root[0]) return 0;
    snprintf(out, cap, "%s/replays", root);
#ifdef _WIN32
    _mkdir(out);
#else
    mkdir(out, 0755);
#endif
    return 1;
}

int sfex_blood_active(void);              /* sfex_blood.c */
void sfex_blood_replay(int without_blood);
static int s_rec_blood;                /* the fight is recorded with the blood on */

/* "-95sB.psxrpl": recorded with blood. Without the B, without blood. */
static int has_blood_mark(const char* path)
{
    const size_t l = strlen(path), e = strlen(EXT);
    return l > e + 2 && path[l - e - 1] == 'B' && path[l - e - 2] == 's';
}

static int is_ours(const char* n)
{
    size_t l = strlen(n), e = strlen(EXT);
    return l > strlen(PREFIX) + e && !strncmp(n, PREFIX, strlen(PREFIX)) && !strcmp(n + l - e, EXT);
}

static int newest_first(const void* a, const void* b) { return strcmp((const char*)b, (const char*)a); }

/* Reads the folder again; with prune it deletes those over KEEP. */
static time_t s_scanned;              /* last reading of the folder */
static void refresh(int prune)
{
    char dir[896];
    s_count = 0;
    s_scanned = time(NULL);
    /* The menu asks for the list as soon as it starts, before the runtime sets the
     * saves folder: then it stays pending and is read again. */
    if (!replay_dir(dir, sizeof dir)) {
        static int s_logged_none;
        if (!s_logged_none++) sfex_logf("sfex: replays: no saves folder yet\n");
        return;
    }
    DIR* d = opendir(dir);
    if (!d) {
        sfex_logf("sfex: replays: could not open %s\n", dir);
        return;
    }
    s_dirty = 0;
    size_t cap = 64, n = 0;
    char (*all)[NAME_MAX_] = malloc(cap * NAME_MAX_);
    struct dirent* e;
    while (all && (e = readdir(d))) {
        if (!is_ours(e->d_name) || strlen(e->d_name) >= NAME_MAX_) continue;
        if (n == cap) {
            char (*g)[NAME_MAX_] = realloc(all, cap * 2 * NAME_MAX_);
            if (!g) break;
            all = g;
            cap *= 2;
        }
        snprintf(all[n++], NAME_MAX_, "%s", e->d_name);
    }
    closedir(d);
    if (!all) return;
    qsort(all, n, NAME_MAX_, newest_first);
    for (size_t i = 0; i < n; i++) {
        if (i < LIST_MAX) {
            snprintf(s_list[s_count++], NAME_MAX_, "%s", all[i]);
        } else if (prune) {
            char p[PATH_MAX_ + NAME_MAX_];
            snprintf(p, sizeof p, "%s/%s", dir, all[i]);
            remove(p);
        }
    }
    free(all);
    static int s_logged = -1;
    if ((int)n != s_logged) {            /* to know where they are looked for */
        s_logged = (int)n;
        sfex_logf("sfex: replays in %s: %u\n", dir, (unsigned)n);
    }
}

/* Name for the file: letters and digits; the rest, '_'. */
static void token(char* out, size_t cap, const char* in)
{
    size_t j = 0;
    for (const char* c = in ? in : "UNKNOWN"; *c && j + 1 < cap; c++) {
        char ch = *c;
        int ok = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9');
        out[j++] = ok ? ch : '_';
    }
    out[j] = 0;
    if (!j) snprintf(out, cap, "UNKNOWN");
}

/* Known modes (0x801EEAB0, docs/RAM_MAP.md); the others go as MODE<n>
 * so that they can be identified. VS Bison II (Bonus) runs in mode 1: it shows VS. */
static const char* mode_token(int mode)
{
    static char other[12];
    if (mode == 0) return "ARCADE";
    if (mode == 1) return "VS";
    if (mode == 5) return "PRACTICE";
    if (mode == 9) return "BONUS";
    if (mode == 10 || mode == 11) return "DIRECTOR";
    snprintf(other, sizeof other, "MODE%d", mode & 0xFF);
    return other;
}

static int new_path(char* out, size_t cap, const SfexReplayFrame* f)
{
    char dir[896], a[40], b[40], stamp[32];
    if (!replay_dir(dir, sizeof dir)) return 0;
    time_t now = time(NULL);
    struct tm lt;
#ifdef _WIN32
    localtime_s(&lt, &now);
#else
    localtime_r(&now, &lt);
#endif
    strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &lt);
    token(a, sizeof a, f->p1);
    token(b, sizeof b, f->p2);
    snprintf(out, cap, "%s/" PREFIX "%s-%s-%s-%s" EXT, dir, stamp, mode_token(f->mode), a, b);
    return 1;
}

/* On saving, the name gets the length in seconds and, if the fight
 * ended, each side's rounds (like Fightcade: the score says who
 * won):
 *   sfex-20261210-123045-VS-RYU-KEN-2-1-95s.psxrpl -> "10/12 12:30  VS  RYU 2-1 KEN  1:35"
 *   sfex-20261210-123045-VS-RYU-KEN-95s.psxrpl     -> "10/12 12:30  VS  RYU - KEN  1:35"
 * Files without that data (earlier ones) are shown without it. */
static void describe(const char* name, char* out, size_t cap)
{
    char buf[NAME_MAX_];
    snprintf(buf, sizeof buf, "%s", name + strlen(PREFIX));
    char* dot = strstr(buf, EXT);
    if (dot) *dot = 0;
    char* part[8] = { 0 };
    int n = 0;
    for (char* p = strtok(buf, "-"); p && n < 8; p = strtok(NULL, "-")) part[n++] = p;
    if (n < 5 || strlen(part[0]) != 8 || strlen(part[1]) != 6) {
        snprintf(out, cap, "%s", name);
        return;
    }
    for (int i = 3; i < 5; i++)
        for (char* c = part[i]; *c; c++)
            if (*c == '_') *c = ' ';
    char score[16] = "-", dur[16] = "";
    const char* secs = n == 6 ? part[5] : n == 8 ? part[7] : NULL;
    if (n == 8) snprintf(score, sizeof score, "%.2s-%.2s", part[5], part[6]);
    if (secs) {
        const int s = atoi(secs);
        snprintf(dur, sizeof dur, "  %d:%02d", s / 60, s % 60);
    }
    snprintf(out, cap, "%.2s/%.2s %.2s:%.2s  %-8s %s %s %s%s", part[0] + 6, part[0] + 4, part[1], part[1] + 2,
             part[2], part[3], score, part[4], dur);
}

/* The file just saved now carries length and result in its name. */
static void name_result(void)
{
    char to[PATH_MAX_ + 32], tail[40];
    const size_t l = strlen(s_rec_path), e = strlen(EXT);
    if (l <= e) return;
    const unsigned secs = (unsigned)((s_rec_frames + 30u) / 60u);
    const char* mark = s_rec_blood ? "B" : "";
    if (s_res_winner >= 0)
        snprintf(tail, sizeof tail, "-%d-%d-%us%s", s_res_rounds[0], s_res_rounds[1], secs, mark);
    else
        snprintf(tail, sizeof tail, "-%us%s", secs, mark);
    snprintf(to, sizeof to, "%.*s%s" EXT, (int)(l - e), s_rec_path, tail);
    if (rename(s_rec_path, to) == 0) snprintf(s_rec_path, sizeof s_rec_path, "%s", to);
    else sfex_logf("sfex: could not rename the replay to %s\n", to);
}

void sfex_replay_note_result(int winner, int rounds_p1, int rounds_p2)
{
    if (s_state != RP_RECORDING) return;
    s_res_winner = winner;
    s_res_rounds[0] = rounds_p1 < 0 ? 0 : rounds_p1 > 9 ? 9 : rounds_p1;
    s_res_rounds[1] = rounds_p2 < 0 ? 0 : rounds_p2 > 9 ? 9 : rounds_p2;
}

/* --- menu F1 ---------------------------------------------------------------- */
/* The list is read again if it was pending and, with the menu open, every few
 * seconds (files copied by hand to the folder show up by themselves). */
static int m_count(void)
{
    if (s_dirty || time(NULL) - s_scanned >= 3) refresh(0);
    return s_count;
}

static int m_label(int i, char* out, size_t cap)
{
    if (s_dirty) refresh(0);
    if (i < 0 || i >= s_count) return 0;
    describe(s_list[i], out, cap);
    return 1;
}

static int m_play(int i)
{
    char dir[896];
    if (s_dirty) refresh(0);
    if (i < 0 || i >= s_count || !replay_dir(dir, sizeof dir)) return 0;
    if (s_state == RP_SAVE_RETURN || s_state == RP_PLAYING || s_state == RP_RESTORE) return 0;
    snprintf(s_play_path, sizeof s_play_path, "%s/%s", dir, s_list[i]);
    s_play_pending = 1;
    return 1;
}

static void m_status(char* out, size_t cap) { snprintf(out, cap, "%s", s_status); }
static int m_playing(void) { return sfex_replay_playing(); }
static void m_stop(void) { sfex_replay_stop(); }

static const PsxReplayMenu k_menu = { m_count, m_label, m_play, m_status, m_playing, m_stop };

void sfex_replay_init(void)
{
    replay_session_set_two_players(1);
    psx_menu_set_replay_menu(&k_menu);
    s_enabled = 1;
    s_dirty = 1;
    char v[16];
    s_save = psx_mod_current_option_value("save", v, sizeof v) && strcmp(v, "true") == 0;
}

/* From the menu: counts for the next fight; the one being recorded goes on to its end. */
int sfex_replay_option_changed(const char* option_id, const char* value)
{
    if (!option_id || strcmp(option_id, "save") != 0) return 0;
    s_save = value && strcmp(value, "true") == 0;
    return 1;
}

static void viewer_reset(void);
void sfex_replay_reset(void)
{
    s_enabled = 0;
    sfex_blood_replay(0);
    viewer_reset();                        /* without a pause or a changed speed */
}

/* --- recording and playing back ---------------------------------------------- */
static void finish_stop(void)
{
    if (!s_rec_played) {           /* the demo: nobody played */
        remove(s_rec_path);
        sfex_logf("sfex: replay discarded (nobody played): %s\n", s_rec_path);
    } else {
        name_result();
        sfex_logf("sfex: replay saved: %s\n", s_rec_path);
    }
    refresh(1);
    s_state = RP_IDLE;
}

static void restore_game(void)
{
    sfex_blood_replay(0);
    if (s_ret && savestate_request_load_blob_quiet(s_ret, s_ret_size)) {
        s_state = RP_RESTORE;
        return;
    }
    free(s_ret);
    s_ret = NULL;
    host_osd_push("Replay: could not return to the game", 2600);
    s_state = RP_IDLE;
    psx_menu_request_open();
}

static void set_result_status(void)
{
    uint32_t frame = 0;
    unsigned parts = 0;
    const int div = replay_session_first_divergence(&frame, &parts);
    sfex_logf("sfex: replay ended: result %d%s (diverges at frame %u, parts %x)\n",
              (int)replay_session_last_result(), div ? "" : " without divergence", (unsigned)frame, parts);
    switch (replay_session_last_result()) {
    case REPLAY_RESULT_IN_SYNC:     snprintf(s_status, sizeof s_status, "Last replay: in sync"); break;
    case REPLAY_RESULT_OUT_OF_SYNC: snprintf(s_status, sizeof s_status, "Last replay: OUT OF SYNC"); break;
    case REPLAY_RESULT_FAILED:      snprintf(s_status, sizeof s_status, "Last replay: could not play"); break;
    case REPLAY_RESULT_TAKEN_OVER:  snprintf(s_status, sizeof s_status, "Last replay: taken over"); break;
    default:                        snprintf(s_status, sizeof s_status, "Last replay: stopped"); break;
    }
}

/* --- viewer -------------------------------------------------------------------- */
#define RAM_ROUND 0x801E6679u          /* current round; changes at the start of each round */
static const int k_speeds[] = { 25, 50, 100, 200, 400 };
#define SPEED_NORMAL 2
#define SPEED_COUNT ((int)(sizeof k_speeds / sizeof k_speeds[0]))
#define SKIP_SPEED 800                 /* going forward to the next round */
static int s_vpaused;                  /* the viewer's pause pushed to the host */
static int s_speed_i = SPEED_NORMAL;
static int s_skip_round = -1;          /* round in which the skip was requested; -1 no skip */
static int s_hint_shown;
static int s_back_held, s_back_running, s_back_resume;
static uint64_t s_back_since, s_back_last;

static void apply_speed(void)
{
    psx_host_set_speed_percent(s_skip_round >= 0 ? SKIP_SPEED : k_speeds[s_speed_i]);
}

static void speed_osd(void)
{
    char m[32];
    const int s = k_speeds[s_speed_i];
    if (s >= 100) snprintf(m, sizeof m, "Speed %dx", s / 100);
    else snprintf(m, sizeof m, "Speed 1/%dx", 100 / s);
    host_osd_push(m, 1200);
}

/* On leaving the replay: no pause, normal speed. */
static void viewer_reset(void)
{
    if (s_vpaused) {
        psx_host_pause_pop();
        s_vpaused = 0;
    }
    s_skip_round = -1;
    s_speed_i = SPEED_NORMAL;
    s_hint_shown = 0;
    s_back_held = s_back_running = 0;
    psx_host_set_speed_percent(100);
}

int sfex_replay_viewer_active(void)
{
    return s_state == RP_PLAYING && replay_session_state() == REPLAY_PLAYING &&
           replay_session_seat() < 0;          /* after TAKE OVER the buttons belong to the game */
}

int sfex_replay_viewer_paused(void) { return s_vpaused; }

static void viewer_pause(int on)
{
    if (on && !s_vpaused) {
        if (s_skip_round >= 0) {
            s_skip_round = -1;
            apply_speed();
        }
        if (!psx_host_pause_push("sfex_replay")) return;
        s_vpaused = 1;
        host_osd_push("Paused  -  LEFT / RIGHT: one frame", 1600);
    } else if (!on && s_vpaused) {
        psx_host_pause_pop();
        s_vpaused = 0;
    }
}

/* Rewinding: a tap on left is one frame back, paused; held, it goes back at 2x and after
 * 2.5 s at 4x. On release it goes on as it was: running or paused. */
static uint32_t s_seat_at;             /* frame of the tape at which control was taken */

static void go_back(int frames)
{
    char m[48];
    const uint32_t all = replay_session_frames() / 60u;
    if (!sfex_rewind_to((int64_t)replay_session_position() - 1 - frames)) {
        host_osd_push("Start of the replay", 700);
        return;
    }
    psx_host_pause_step();                             /* lets the discarded frame go by */
    const uint32_t at = replay_session_position() > (uint32_t)frames ? (replay_session_position() - (uint32_t)frames) / 60u : 0;
    snprintf(m, sizeof m, "%s  %u:%02u / %u:%02u", s_back_running ? "<< Rewind" : "< Frame", (unsigned)(at / 60u), (unsigned)(at % 60u),
             (unsigned)(all / 60u), (unsigned)(all % 60u));
    host_osd_push(m, 900);
}
void sfex_replay_viewer_back(int down)
{
    if (!down) {
        const int resume = s_back_held && s_back_running && s_back_resume;
        s_back_held = s_back_running = 0;
        if (resume) viewer_pause(0);
        return;
    }
    if (s_back_held || !sfex_replay_viewer_active()) return;
    s_back_resume = !s_vpaused;
    viewer_pause(1);
    if (!s_vpaused) return;
    s_back_held = 1;
    s_back_since = s_back_last = SDL_GetTicks();
    go_back(1);
}
/* While paused, many times per second (sfex_host.cpp). */
void sfex_replay_pause_tick(void)
{
    const uint64_t now = SDL_GetTicks();
    if (!s_back_held) return;
    if (!s_vpaused || psx_host_pause_depth() != 1 || !sfex_replay_viewer_active()) { s_back_held = s_back_running = 0; return; }
    if (now - s_back_since < 300u) { s_back_last = now; return; }
    if (sfex_rewind_busy()) return;                    /* first the frame that was reached is shown */
    const uint32_t ms = now - s_back_last > 250u ? 250u : (uint32_t)(now - s_back_last);
    const int frames = (int)(ms * 60u / 1000u) * (now - s_back_since > 2800u ? 4 : 2);
    if (frames < 4) return;
    s_back_last = now;
    s_back_running = 1;
    go_back(frames);
}
/* After TAKE OVER: back to the frame at which control was taken, paused and in the viewer again. */
int sfex_replay_try_again(void)
{
    if (s_state != RP_PLAYING || replay_session_seat() < 0 || s_vpaused || psx_host_pause_depth()) return 0;
    if (!sfex_rewind_to((int64_t)s_seat_at - 1)) return 0;
    if (!psx_host_pause_push("sfex_replay")) return 0;
    s_vpaused = 1;
    psx_host_pause_step();
    host_osd_push("Back to where you took over  |  L1/L2 take P1/P2, START play", 3000);
    sfex_logf("sfex: viewer: again from frame %u\n", (unsigned)s_seat_at);
    return 1;
}

void sfex_replay_viewer_action(int action)
{
    if (!sfex_replay_viewer_active()) return;
    switch (action) {
    case SFEX_RV_PAUSE:
        viewer_pause(!s_vpaused);
        break;
    case SFEX_RV_STEP:
        if (s_vpaused) psx_host_pause_step();
        else viewer_pause(1);
        break;
    case SFEX_RV_FASTER:
    case SFEX_RV_SLOWER: {
        const int i = s_speed_i + (action == SFEX_RV_FASTER ? 1 : -1);
        if (i < 0 || i >= SPEED_COUNT) break;
        s_speed_i = i;
        if (s_skip_round < 0) apply_speed();
        speed_osd();
        break;
    }
    case SFEX_RV_NEXT_ROUND:
        s_skip_round = psx_mod_read_byte(RAM_ROUND);
        viewer_pause(0);
        apply_speed();
        host_osd_push("Next round...", 1200);
        sfex_logf("sfex: viewer: next round (from round %d)\n", s_skip_round);
        break;
    case SFEX_RV_STOP:
        viewer_pause(0);
        sfex_replay_stop();
        break;
    case SFEX_RV_TAKE_P1:
    case SFEX_RV_TAKE_P2: {
        const int side = action == SFEX_RV_TAKE_P2;
        viewer_pause(0);
        s_skip_round = -1;
        s_speed_i = SPEED_NORMAL;
        apply_speed();
        s_seat_at = replay_session_position();
        if (!replay_session_take_seat(side)) break;
        host_osd_push(side ? "TAKE OVER: you are P2  |  L3 or F8: try again"
                           : "TAKE OVER: you are P1  |  L3 or F8: try again", 3000);
        sfex_logf("sfex: viewer: TAKE OVER as P%d\n", side + 1);
        break;
    }
    default:
        break;
    }
}

/* Once per frame of the replay. */
static void viewer_vblank(void)
{
    if (replay_session_state() != REPLAY_PLAYING) return;
    if (!s_hint_shown) {
        s_hint_shown = 1;
        host_osd_push("START pause | LEFT/RIGHT frame, hold LEFT rewind | UP/DOWN speed | R1 next round | L1/L2 take P1/P2", 5000);
    }
    if (s_skip_round >= 0 && psx_mod_read_byte(RAM_ROUND) != (uint8_t)s_skip_round) {
        char m[24];
        snprintf(m, sizeof m, "Round %u", (unsigned)psx_mod_read_byte(RAM_ROUND));
        s_skip_round = -1;
        apply_speed();
        host_osd_push(m, 1200);
    }
}

void sfex_replay_vblank(const SfexReplayFrame* f)
{
    /* Online none of this: recording builds a savestate (anchor) and
     * playing back loads states, and an online match allows neither. */
    if (psx_netplay_active()) return;
    const ReplayState rs = replay_session_state();
    if (!f->fight) s_hold = 0;
    switch (s_state) {
    case RP_IDLE:
        if (s_play_pending) {
            s_play_pending = 0;
            if (sfex_net_on()) {                       /* the room lives with the game, and the match can start */
                host_osd_push("Replay: close the netplay room first", 2400);
                psx_menu_request_open();
                break;
            }
            if (!s_ret_cards) s_ret_cards = (uint8_t*)calloc(2, 128u * 1024u);
            if (s_ret_cards && rs == REPLAY_IDLE && savestate_request_anchor()) s_state = RP_SAVE_RETURN;
            else {
                host_osd_push("Replay: the game cannot be saved now", 2400);
                psx_menu_request_open();
            }
            break;
        }
        if (s_enabled && s_save && f->fight && !s_was_fight) {
            if (s_hold || rs != REPLAY_IDLE) {
                sfex_logf("sfex: fight not recorded (%s)\n", s_hold ? "came back from a replay"
                                                                   : "the recorder is busy");
            } else if (!new_path(s_rec_path, sizeof s_rec_path, f)) {
                sfex_logf("sfex: fight not recorded (no saves folder)\n");
            } else if (!replay_session_record_to(s_rec_path)) {
                sfex_logf("sfex: fight not recorded (the recorder rejected it: see the message)\n");
            } else {
                s_rec_played = 0;
                s_rec_frames = 0;
                s_rec_blood = sfex_blood_active();
                s_res_winner = -1;
                s_state = RP_RECORDING;
                sfex_logf("sfex: recording replay %s\n", s_rec_path);
            }
        }
        break;
    case RP_RECORDING:
        if (f->played) s_rec_played = 1;
        s_rec_frames++;
        if (rs == REPLAY_IDLE) {                               /* the recorder stopped by itself */
            sfex_logf("sfex: the recorder stopped before the end of the fight\n");
            finish_stop();
            break;
        }
        if (!f->fight || s_play_pending || !s_enabled) {
            replay_session_stop_record();
            s_state = RP_STOPPING;
        }
        break;
    case RP_STOPPING:
        if (rs == REPLAY_IDLE) finish_stop();
        break;
    case RP_SAVE_RETURN: {
        uint32_t mask = 0;
        uint8_t* data = NULL;
        size_t size = 0;
        int r = savestate_take_anchor(&data, &size, s_ret_cards, &mask);
        if (r == 0) break;
        if (r < 0 || !data) {
            free(data);
            host_osd_push("Replay: the game cannot be saved now", 2400);
            s_state = RP_IDLE;
            psx_menu_request_open();
            break;
        }
        free(s_ret);
        s_ret = data;
        s_ret_size = size;
        s_stop_pending = 0;
        replay_session_set_takeover(0);
        sfex_logf("sfex: playing back %s\n", s_play_path);
        if (has_blood_mark(s_play_path) && !sfex_blood_active())
            sfex_logf("sfex: replay recorded with blood and the option is off: it may go out of sync\n");
        sfex_blood_replay(!has_blood_mark(s_play_path));
        if (replay_session_play_file(s_play_path)) {
            s_state = RP_PLAYING;
            snprintf(s_status, sizeof s_status, "Playing a replay");
        } else {
            set_result_status();
            restore_game();
        }
        break;
    }
    case RP_PLAYING:
        if (s_stop_pending && (rs == REPLAY_PLAYING || rs == REPLAY_LOADING)) {
            s_stop_pending = 0;
            replay_session_shutdown();                 /* playback ends */
        }
        if (replay_session_state() == REPLAY_IDLE) {
            viewer_reset();
            set_result_status();
            restore_game();
            break;
        }
        if (replay_session_seat() >= 0 && !f->fight) {  /* TAKE OVER: the fight ended */
            sfex_logf("sfex: viewer: end of the fight taken over\n");
            replay_session_shutdown();
            break;
        }
        viewer_vblank();
        break;
    case RP_RESTORE:
        if (!savestate_pending()) {
            sfex_logf("sfex: back in the game\n");
            free(s_ret);
            s_ret = NULL;
            s_hold = 1;                                /* the fight it came back to is not recorded */
            replay_session_set_takeover(1);
            s_state = RP_IDLE;
            psx_menu_request_open();                   /* back on the replay list */
        }
        break;
    }
    s_was_fight = f->fight;
}

int sfex_replay_idle(void) { return s_state == RP_IDLE; }

int sfex_replay_playing(void)
{
    return s_state == RP_SAVE_RETURN || s_state == RP_PLAYING || s_state == RP_RESTORE;
}

void sfex_replay_stop(void)
{
    viewer_pause(0);                 /* paused by the viewer: without this it would not advance to stop */
    if (s_state == RP_PLAYING) s_stop_pending = 1;
}
