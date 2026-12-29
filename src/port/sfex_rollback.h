/* sfex2p-port: volver atras unos cuadros y jugarlos de nuevo (docs/NETPLAY_GEKKONET.md).
 * Lo que necesita el juego en red, y la prueba que lo mide con el juego de verdad:
 *   --rollback-test N    cada tanto vuelve N cuadros, los juega con otros botones, vuelve
 *                        y los juega con los de antes: tiene que quedar todo igual
 *   --rollback-stress N  vuelve N cuadros en TODOS los cuadros, a velocidad normal
 *   --rollback-stage N   con los otros: la pelea, en el escenario 1 a 19 (orden de Director).
 *                        Sin --replay mide la demo del titulo y cierra */
#ifndef SFEX_ROLLBACK_H
#define SFEX_ROLLBACK_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { SFEX_ROLLBACK_MOST = 15 };
/* Para saber de donde sale una pausa: lo que se durmio esperando el cuadro siguiente
 * (sfex_clock.c), lo que tomo mostrar la imagen (sfex_host.cpp) y lo que tomo traer de la tarjeta
 * lo dibujado (sfex_gl.c). Suman; quien informa mira la diferencia. */
extern double g_sfex_slept_ms, g_sfex_show_ms, g_sfex_fetch_ms;
extern double g_sfex_disc_ms;                   /* lo que se espero al disco (sfex_options.cpp) */
extern int g_sfex_resimulating;                 /* jugando de nuevo: sin imagen, sonido ni avisos */
void sfex_rollback_test(int frames, int every_frame);
extern int sfex_test_stage;                     /* sfex_practice_stage.c */
void sfex_rollback_fight(void);                 /* se cargo la pelea de --rollback-stage */
int  sfex_rollback_testing(void);
int  sfex_rollback_frame_begin(void);           /* termino un cuadro; empieza lo del programa. 1: no se muestra */
void sfex_rollback_frame_end(void);             /* el juego sigue, con botones nuevos */
void sfex_rollback_report(void);

/* Para el juego en red: guardar y volver a un cuadro, solo entre dos bloques de codigo. Hay lugar
 * para los ultimos SFEX_ROLLBACK_MOST + 2. sum: igual en dos PC que van iguales. */
struct CPUState;
int  sfex_moment_save(uint32_t slot, const struct CPUState* cpu, unsigned* sum);
int  sfex_moment_load(uint32_t slot, struct CPUState* cpu);     /* queda repitiendo, sin imagen ni sonido */
void sfex_moment_live(void);                                    /* deja de repetir */

/* Rebobinar una repeticion. at: el cuadro de la cinta que se muestra al llegar; el juego
 * sigue (o queda en pausa) desde el que viene. Va hasta el inicio, no mas atras. */
void sfex_rewind_start(uint32_t frames);
void sfex_rewind_stop(void);
int  sfex_rewind_to(int64_t at);                                /* 0: no hay mas atras */
int  sfex_rewind_pending(void);                                 /* pedido: este cuadro no cuenta */
int  sfex_rewind_busy(void);                                    /* pedido o llegando: sin sonido */
void sfex_rewind_test(void);                                    /* --rewind-test: con --replay, vuelve varias veces */
int  sfex_rewind_testing(void);

#ifdef __cplusplus
}
#endif
#endif
