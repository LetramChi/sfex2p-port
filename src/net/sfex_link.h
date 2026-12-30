/* sfex2p-port: un puerto UDP entre dos PC. Lo comparten la presentacion (quien es quien y de
 * donde parte la partida) y GekkoNet, asi alcanza con un solo puerto. */
#ifndef SFEX_LINK_H
#define SFEX_LINK_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { SFEX_LINK_TEXT = 256 };

/* peer: "ip" o "ip:puerto"; NULL = esperar a que llegue alguien. id: lo que tiene que ser igual en
 * los dos (juego, disco, opciones). 0 = no se pudo; el motivo queda en sfex_link_error. */
int  sfex_link_open(const char* peer, uint16_t port, const char* id);
struct NETLINE;
/* El puerto y la clave que dejo la sala (room/room.h). */
void sfex_link_take(const struct NETLINE* line, const char* id);
/* Termino la partida: el puerto vuelve a la sala. 0 = no hay. */
int  sfex_link_give(struct NETLINE* line);
/* El rival ya no esta en la partida: 1 = volvio a la sala, 2 = tambien salio de ella; 0 = sigue. */
int  sfex_link_called(void);
unsigned sfex_link_quiet(void);         /* ms sin oirlo */
void sfex_link_close(void);
const char* sfex_link_error(void);

/* Una vez por cuadro mientras se conecta. 1 = hay rival y es compatible; -1 = no se puede. */
int  sfex_link_poll(void);

/* El anfitrion manda un bloque; el invitado lo recibe. 1 = llego entero. */
void sfex_link_send(const uint8_t* data, size_t len);
int  sfex_link_sent(void);
int  sfex_link_received(uint8_t** data, size_t* len);   /* el bloque es de quien lo pide (free) */
int  sfex_link_percent(void);
int  sfex_link_ping(void);              /* ms de ida y vuelta, el del medio; -1 = sin datos */

/* Para GekkoNet: struct GekkoNetAdapter*, y la direccion del rival. */
void* sfex_link_adapter(void);
const char* sfex_link_peer(void);

#ifdef __cplusplus
}
#endif
#endif
