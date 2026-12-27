/* sfex2p-port: juego en red entre dos PC, con rollback (docs/NETPLAY_GEKKONET.md). */
#ifndef SFEX_NET_H
#define SFEX_NET_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct SfexNetConfig {
    const char* peer;          /* NULL = anfitrion (P1); "ip" o "ip:puerto" = invitado (P2) */
    uint16_t port;
    int delay;                 /* cuadros entre apretar y que el juego lo use, 0..8; -1 = segun el ping */
    int rollback;              /* cuantos cuadros se puede adelantar al rival, 1..8 */
    const char* tape;          /* prueba: jugar con los botones de una repeticion y comparar el final */
} SfexNetConfig;
enum { SFEX_NET_PORT = 7845 };

int    sfex_net_start(const SfexNetConfig* config);
void   sfex_net_stop(const char* why);         /* why: aviso en pantalla, o NULL */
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
