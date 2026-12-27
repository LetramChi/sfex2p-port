/* sfex2p-port: esperar el cuadro siguiente y medir los que se muestran (sfex_clock.c). */
#ifndef SFEX_CLOCK_H
#define SFEX_CLOCK_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void sfex_sleep_us(unsigned us);
/* Espera a *next y lo corre un periodo. *next = 0: empezar desde ahora. */
void sfex_pace(uint64_t* next, double period_ms);
/* Cuanto pasa entre leer los controles y mostrar el cuadro que los uso. */
void sfex_lag_frame(void);              /* el juego termino un cuadro */
void sfex_lag_read(void);               /* se leyeron los controles del siguiente */
void sfex_lag_shown(void);              /* se mostro el que termino */
int  sfex_lag_take(double* mean_ms, double* most_ms);   /* desde la ultima vez; 0 = sin datos */
void sfex_presented(void);              /* se acaba de mostrar un cuadro */
void sfex_present_rate(double* fps, unsigned* hitches, unsigned* worst_ms);
/* Pantallas que traban el juego al sincronizar: a la tercera se apaga (sfex_gl_present.c). */
uint32_t psx_present_note_slow(void);
int      psx_present_vsync_disabled(void);
void     psx_present_disable_vsync(void);
int      psx_present_vsync_owns_cadence(void);
#ifdef __cplusplus
}
#endif
#endif
