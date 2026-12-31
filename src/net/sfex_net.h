/* sfex2p-port: juego en red entre dos PC, con rollback (docs/NETPLAY_GEKKONET.md). */
#ifndef SFEX_NET_H
#define SFEX_NET_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { SFEX_NET_DIRECT, SFEX_NET_CREATE, SFEX_NET_JOIN };
typedef struct SfexNetConfig {
    int room;                  /* DIRECT: por IP. CREATE: abrir una sala y ser P1. JOIN: buscar salas, o entrar a `code` */
    const char* code;          /* JOIN: NULL = solo buscar en esta red (sfex_net_call despues) */
    const char* name;          /* de este jugador */
    const char* peer;          /* DIRECT: NULL = anfitrion (P1); "ip" o "ip:puerto" = invitado (P2) */
    uint16_t port;
    int set;                   /* CREATE: 0 sin set, 1 a 3: FT3, FT5, FT10 */
    int delay;                 /* cuadros entre apretar y que el juego lo use, 0..8; -1 = segun el ping */
    int rollback;              /* cuantos cuadros se puede adelantar al rival, 1..8 */
    const char* tape;          /* prueba: jugar con los botones de una repeticion y comparar el final */
} SfexNetConfig;
enum { SFEX_NET_PORT = 7845 };

int    sfex_net_start(const SfexNetConfig* config);
void   sfex_net_leave(void);                    /* lo pide el jugador, al terminar el cuadro: de la partida a la sala, de la sala afuera */
void   sfex_net_stop(const char* why);         /* why: aviso en pantalla, o NULL */
int    sfex_net_call(const char* code);         /* buscando: entrar a esa sala */

/* Para el menu (F1 > NETPLAY). */
/* MET: los dos en la sala; empieza cuando ambos dicen READY. PREPARES: se manda la partida. */
enum { SFEX_ROOM_NONE, SFEX_ROOM_LOOKS, SFEX_ROOM_WAITS, SFEX_ROOM_CALLS, SFEX_ROOM_MET, SFEX_ROOM_PREPARES, SFEX_ROOM_PLAYS };
typedef struct SfexNetRoom {
    int  state;
    int  host, ready, he_is, ping;             /* MET: soy P1; dije READY; lo dijo el; ms, o -1 */
    int  at_menu;              /* P1: ya paso por MODE SELECT, de donde parte la partida */
    int  set;                  /* el de la sala, como en SfexNetConfig */
    char last_set[96];         /* como termino el ultimo, o "" */
    char code[8], rival[32], text[96];         /* text: como va, o por que termino */
    int  near_count;           /* salas de esta red */
    char near_code[4][8], near_name[4][32];
} SfexNetRoom;
/* El nombre de cada jugador durante la partida; NULL si no se juega en red. */
const char* sfex_net_player(int side);
int    sfex_net_first_to(void);                 /* jugando un set: a cuantas victorias (3, 5, 10); 0 = sin set */
void   sfex_net_choose_set(int set);            /* el anfitrion, en la sala: los dos tienen que decir READY otra vez */
void   sfex_net_room(SfexNetRoom* out);
int    sfex_net_ready(int yes);                /* 0 = todavia no se puede: sfex_net_room().text dice por que */
void   sfex_net_tune(int delay, int rollback); /* para la proxima partida; como en SfexNetConfig */
int    sfex_net_take_menu(void);               /* una vez: el menu se abre solo, en NETPLAY */
int    sfex_net_status(char* out, size_t cap); /* "Ping 120 ms ...", mientras se juega */

int    sfex_net_on(void);                      /* conectando o jugando */
int    psx_netplay_active(void);               /* jugando */
void   sfex_net_tick(void);                    /* termino un cuadro (sfex_rollback.c) */
/* Botones ya jugados de un lado (apretado = 1), de a un cuadro y en orden, para los paneles.
 * Los del rival salen unos cuadros despues, cuando ya no pueden cambiar. 0 = no hay mas. */
int    sfex_net_next_hands(int player, uint16_t* pressed);
double sfex_net_pace(void);                    /* por cuanto alargar el cuadro, si se va adelante */

uint16_t sfex_host_local_pad(void);            /* sfex_host.cpp: los botones del jugador de este PC */
void     sfex_host_net_wait(unsigned waited_ms);             /* esperando al rival: atender la ventana */
int      sfex_host_at_mode_select(void);

#ifdef __cplusplus
}
#endif
#endif
