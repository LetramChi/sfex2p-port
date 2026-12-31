/* sfex_restart.h - "Restart game" without closing the window.
 *
 * At start the freshly turned on game is kept in memory, and restarting means
 * going back to that moment: the same window, without launching the program again. If there is a
 * setting that is only read on opening the game, it is launched again as before. */
#ifndef SFEX_RESTART_H
#define SFEX_RESTART_H
#ifdef __cplusplus
extern "C" {
#endif
void sfex_restart_vblank(void);
int  sfex_restart_in_place(void);     /* 0: not possible, it has to be launched again */
int  sfex_restart_state_loaded(void); /* 1 once, if the loaded state is the restart's */
#ifdef __cplusplus
}
#endif
#endif
