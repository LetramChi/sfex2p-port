/* sfex_replay.h - repeticiones de peleas (fase 1).
 *
 * Cada pelea (Arcade, Versus o Practice, la que alguien juega) se graba sola
 * con el grabador de psxrecomp (replay_session.h, parche 0005): el estado al
 * empezar la pelea, los botones de P1 y P2 en cada cuadro y huellas para
 * comprobar al reproducir que todo va igual. Quedan en <saves>/replays como
 * sfex-AAAAMMDD-HHMMSS-MODO-P1-P2.psxrpl; se guardan las 50 mas recientes.
 *
 * El menu F1 (pestana Replays, psx_menu_set_replay_menu) las lista y
 * reproduce. Antes de reproducir se guarda la partida en curso en memoria y
 * al terminar (o al detenerla) se vuelve a ese punto, con el menu abierto en
 * la lista para elegir otra. */
#ifndef SFEX_REPLAY_H
#define SFEX_REPLAY_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SfexReplayFrame {
    int fight;           /* en una pelea (personajes validos, escena de pelea) */
    int mode;            /* 0 arcade, 1 versus, 5 practice */
    int played;          /* alguien toco el control en esta pelea (no es la demo) */
    const char* p1;      /* nombres de los personajes (NULL = desconocido) */
    const char* p2;
} SfexReplayFrame;

/* Paquete sfex.port, funcion fight-replays: activacion y reinicio de sesion. */
void sfex_replay_init(void);
void sfex_replay_reset(void);
int  sfex_replay_option_changed(const char* option_id, const char* value);
/* Una vez por cuadro en vivo (no en re-simulacion). */
void sfex_replay_vblank(const SfexReplayFrame* f);
/* 1 mientras se ve una repeticion (incluye guardar / volver). */
int sfex_replay_playing(void);
/* 1 si no se graba ni se reproduce nada. */
int sfex_replay_idle(void);
/* Resultado de la pelea que se esta grabando (lado ganador 0/1 y rounds de
 * cada lado); va al nombre del archivo y a la lista del menu. Fuera de una
 * grabacion no hace nada. */
void sfex_replay_note_result(int winner, int rounds_p1, int rounds_p2);
/* Visor (fase 2): mientras se ve una repeticion el control y el teclado no
 * llegan al juego, asi que manejan el visor. sfex_port.c traduce los eventos
 * a estas acciones. */
enum {
    SFEX_RV_PAUSE,       /* START / Espacio: pausa y sigue */
    SFEX_RV_STEP,        /* derecha: un cuadro (pausa si estaba corriendo) */
    SFEX_RV_FASTER,      /* arriba: 1/4x 1/2x 1x 2x 4x */
    SFEX_RV_SLOWER,      /* abajo */
    SFEX_RV_NEXT_ROUND,  /* R1 / N: avanza rapido hasta el siguiente round */
    SFEX_RV_STOP,        /* triangulo / Retroceso: vuelve a la lista */
    SFEX_RV_TAKE_P1,     /* L1 / 1: TAKE OVER, tu control pasa a ser P1 */
    SFEX_RV_TAKE_P2      /* L2 / 2: TAKE OVER como P2 */
};
/* Tras TAKE OVER el otro lado sigue la grabacion; el visor deja de tomar
 * los botones (son del juego) y al terminar la pelea, o con Stop replay en
 * F1, se vuelve a la lista como al terminar una repeticion. */
int sfex_replay_viewer_active(void);   /* la repeticion esta corriendo */
int sfex_replay_viewer_paused(void);   /* pausada por el visor */
void sfex_replay_viewer_action(int action);
/* Izquierda, al apretarla y al soltarla: un cuadro atras, o rebobinar si se mantiene. */
void sfex_replay_viewer_back(int down);
void sfex_replay_pause_tick(void);     /* mientras el juego esta en pausa */
int  sfex_replay_try_again(void);      /* L3 o F8 tras TAKE OVER: vuelve al cuadro en que se tomo el control */
/* Detiene la repeticion y vuelve a la partida. */
void sfex_replay_stop(void);

#ifdef __cplusplus
}
#endif

#endif
