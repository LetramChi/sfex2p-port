/* sfex2p-port: waiting for the next frame and measuring those shown (sfex_clock.c). */
#ifndef SFEX_CLOCK_H
#define SFEX_CLOCK_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void sfex_sleep_us(unsigned us);
/* Waits for *next and moves it one period. *next = 0: start from now. */
void sfex_pace(uint64_t* next, double period_ms);
/* How long passes between reading the controllers and showing the frame that used them. */
void sfex_lag_frame(void);              /* the game finished a frame */
void sfex_lag_read(void);               /* the controllers of the next one were read */
void sfex_lag_shown(void);              /* the finished one was shown */
int  sfex_lag_take(double* mean_ms, double* most_ms);   /* since the last time; 0 = no data */
void sfex_presented(void);              /* a frame was just shown */
void sfex_present_rate(double* fps, unsigned* hitches, unsigned* worst_ms);
/* Screens that stall the game when syncing: at the third one it is turned off (sfex_gl_present.c). */
uint32_t psx_present_note_slow(void);
int      psx_present_vsync_disabled(void);
void     psx_present_disable_vsync(void);
int      psx_present_vsync_owns_cadence(void);
#ifdef __cplusplus
}
#endif
#endif
