/* sfex2p-port: going back some frames and playing them again (docs/NETPLAY_GEKKONET.md).
 * What online play needs, and the test that measures it with the real game:
 *   --rollback-test N    every so often it goes back N frames, plays them with other buttons, goes back
 *                        and plays them with the previous ones: everything has to be the same
 *   --rollback-stress N  goes back N frames on EVERY frame, at normal speed
 *   --rollback-stage N   with the others: the fight, on stage 1 to 19 (Director's order).
 *                        Without --replay it measures the title demo and closes */
#ifndef SFEX_ROLLBACK_H
#define SFEX_ROLLBACK_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { SFEX_ROLLBACK_MOST = 15 };
/* To know where a pause comes from: how long it slept waiting for the next frame
 * (sfex_clock.c), how long showing the picture took (sfex_host.cpp) and how long fetching from the card
 * what was drawn took (sfex_gl.c). They add up; whoever reports looks at the difference. */
extern double g_sfex_slept_ms, g_sfex_show_ms, g_sfex_fetch_ms;
extern double g_sfex_disc_ms;                   /* how long it waited for the disk (sfex_options.cpp) */
extern int g_sfex_resimulating;                 /* playing again: without picture, sound or messages */
void sfex_rollback_test(int frames, int every_frame);
extern int sfex_test_stage;                     /* sfex_practice_stage.c */
void sfex_rollback_fight(void);                 /* the fight of --rollback-stage was loaded */
int  sfex_rollback_testing(void);
int  sfex_rollback_frame_begin(void);           /* a frame ended; the program's part starts. 1: not shown */
void sfex_rollback_frame_end(void);             /* the game goes on, with new buttons */
void sfex_rollback_report(void);

/* For online play: saving and going back to a frame, only between two blocks of code. There is room
 * for the last SFEX_ROLLBACK_MOST + 2. sum: the same on two PCs that are in step. */
struct CPUState;
int  sfex_moment_save(uint32_t slot, const struct CPUState* cpu, unsigned* sum);
int  sfex_moment_load(uint32_t slot, struct CPUState* cpu);     /* stays repeating, without picture or sound */
void sfex_moment_live(void);                                    /* stops repeating */

/* Rewinding a replay. at: the frame of the tape shown on arriving; the game
 * goes on (or stays paused) from the next one. It goes up to the start, no further back. */
void sfex_rewind_start(uint32_t frames);
void sfex_rewind_stop(void);
int  sfex_rewind_to(int64_t at);                                /* 0: there is nothing further back */
int  sfex_rewind_pending(void);                                 /* requested: this frame does not count */
int  sfex_rewind_busy(void);                                    /* requested or arriving: no sound */
void sfex_rewind_test(void);                                    /* --rewind-test: with --replay, goes back several times */
int  sfex_rewind_testing(void);

#ifdef __cplusplus
}
#endif
#endif
