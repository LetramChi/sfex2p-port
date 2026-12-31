/* sfex_restart.c - "Restart game" without closing the window (see sfex_restart.h). */
#include "sfex_restart.h"

#include <stddef.h>
#include <stdint.h>

#include "sfex_osd.h"
#include "sfex_console.h"
#include "sfex_record.h"
#include "sfex_state.h"
#include "sfex_log.h"
#include "sfex_replay.h"
#include "sfex_wide.h"

#define FIRST_MOMENTS (60ull * 565045ull)   /* 1 second: after that it is no longer a start */

extern int psx_starts_from_file(void);      /* main.cpp */

enum { ST_WAIT, ST_SAVING, ST_READY, ST_NONE };
static int s_state = ST_WAIT;
static int s_restarting;
static uint8_t* s_boot;
static size_t s_boot_size;

/* Once per frame. If the game started from a state or a replay, the
 * clock is already further ahead and there is no start to save. */
void sfex_restart_vblank(void)
{
    if (s_state == ST_WAIT) {
        if (psx_starts_from_file() || psx_get_cycle_count() > FIRST_MOMENTS || replay_session_state() != REPLAY_IDLE)
            s_state = ST_NONE;
        else if (!savestate_pending() && savestate_request_anchor()) s_state = ST_SAVING;
    } else if (s_state == ST_SAVING) {
        static uint8_t cards[2u * 128u * 1024u];
        uint32_t mask = 0;
        const int r = savestate_take_anchor(&s_boot, &s_boot_size, cards, &mask);
        if (!r) return;
        s_state = r > 0 && s_boot ? ST_READY : ST_NONE;
        if (s_state == ST_READY) sfex_logf("sfex: restart: start saved (%u KB)\n", (unsigned)(s_boot_size / 1024u));
    }
}

int sfex_restart_in_place(void)
{
    if (s_state != ST_READY || sfex_replay_playing()) return 0;
    if (replay_session_state() == REPLAY_RECORDING) replay_session_stop_record();   /* what was played is saved */
    if (!savestate_request_load_blob_quiet(s_boot, s_boot_size)) return 0;
    s_restarting = 1;
    sfex_logf("sfex: game restarted in the same window\n");
    return 1;
}

int sfex_restart_state_loaded(void)
{
    if (!s_restarting) return 0;
    s_restarting = 0;
    sfex_wide_restarted();
    return 1;
}
