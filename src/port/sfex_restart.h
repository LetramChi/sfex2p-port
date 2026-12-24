/* sfex_restart.h - "Restart game" sin cerrar la ventana.
 *
 * Al arrancar se guarda en memoria el juego recien encendido, y reiniciar es
 * volver a ese momento: la misma ventana, sin relanzar el programa. Si hay un
 * ajuste que solo se lee al abrir el juego, psxrecomp relanza como antes
 * (patches/psxrecomp/0027). */
#ifndef SFEX_RESTART_H
#define SFEX_RESTART_H
#ifdef __cplusplus
extern "C" {
#endif
void sfex_restart_vblank(void);
int  sfex_restart_in_place(void);     /* 0: no se puede, hay que relanzar */
int  sfex_restart_state_loaded(void); /* 1 una vez, si el estado cargado es el del reinicio */
#ifdef __cplusplus
}
#endif
#endif
