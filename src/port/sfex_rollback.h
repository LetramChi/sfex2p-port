/* sfex2p-port: volver atras unos cuadros y jugarlos de nuevo (docs/NETPLAY_GEKKONET.md).
 * Lo que necesita el juego en red, y la prueba que lo mide con el juego de verdad:
 *   --rollback-test N    cada tanto vuelve N cuadros, los juega con otros botones, vuelve
 *                        y los juega con los de antes: tiene que quedar todo igual
 *   --rollback-stress N  vuelve N cuadros en TODOS los cuadros, a velocidad normal
 *   --rollback-stage N   con los otros: la pelea, en el escenario 1 a 19 (orden de Director).
 *                        Sin --replay mide la demo del titulo y cierra */
#ifndef SFEX_ROLLBACK_H
#define SFEX_ROLLBACK_H
#ifdef __cplusplus
extern "C" {
#endif
enum { SFEX_ROLLBACK_MOST = 15 };
extern double g_sfex_disc_ms;                   /* lo que se espero al disco (sfex_options.cpp) */
extern int g_sfex_resimulating;                 /* jugando de nuevo: sin imagen, sonido ni avisos */
void sfex_rollback_test(int frames, int every_frame);
extern int sfex_test_stage;                     /* sfex_practice_stage.c */
void sfex_rollback_fight(void);                 /* se cargo la pelea de --rollback-stage */
int  sfex_rollback_testing(void);
void sfex_rollback_frame_begin(void);           /* termino un cuadro; empieza lo del programa */
void sfex_rollback_frame_end(void);             /* el juego sigue, con botones nuevos */
void sfex_rollback_report(void);
#ifdef __cplusplus
}
#endif
#endif
