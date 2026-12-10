/* sfex_replay.h - repeticiones de peleas (fase 1).
 *
 * Cada pelea (Arcade, Versus o Practice, la que alguien juega) se graba sola
 * con el grabador de psxrecomp (replay_session.h, parche 0005): el estado al
 * empezar la pelea, los botones de P1 y P2 en cada cuadro y huellas para
 * comprobar al reproducir que todo va igual. Quedan en <saves>/replays como
 * sfex-AAAAMMDD-HHMMSS-MODO-P1-P2.psxrpl; se guardan las 50 mas recientes.
 *
 * El menu F10 (pestana Replays, psx_menu_set_replay_menu) las lista y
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
/* Una vez por cuadro en vivo (no en re-simulacion). */
void sfex_replay_vblank(const SfexReplayFrame* f);
/* 1 mientras se ve una repeticion (incluye guardar / volver). */
int sfex_replay_playing(void);
/* Resultado de la pelea que se esta grabando (lado ganador 0/1 y rounds de
 * cada lado); va al nombre del archivo y a la lista del menu. Fuera de una
 * grabacion no hace nada. */
void sfex_replay_note_result(int winner, int rounds_p1, int rounds_p2);
/* Detiene la repeticion y vuelve a la partida. */
void sfex_replay_stop(void);

#ifdef __cplusplus
}
#endif

#endif
