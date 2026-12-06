/* sfex_gekko.h - sesion de juego en red con GekkoNet (rollback). */
#ifndef SFEX_GEKKO_H
#define SFEX_GEKKO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SfexNetConfig {
    int is_host;               /* anfitrion = P1, invitado = P2 */
    uint16_t local_port;       /* puerto UDP local */
    const char* remote_addr;   /* "ip:puerto" del rival */
    int local_delay;           /* cuadros de delay propio (ajustable en partida) */
    int max_rollback;          /* ventana de prediccion, 4..8 como en KOF XI */
    int disconnect_timeout_ms; /* 12000 como en KOF XI */
} SfexNetConfig;

typedef enum SfexNetStatus {
    SFEX_NET_OFF = 0,
    SFEX_NET_SYNCING,
    SFEX_NET_RUNNING,
    SFEX_NET_DISCONNECTED,
    SFEX_NET_DESYNC
} SfexNetStatus;

int  sfex_net_start(const SfexNetConfig* cfg);
void sfex_net_stop(void);

/* Llamar una vez por cuadro en el borde de cuadro (vblank del juego).
 * Devuelve 1 si el juego debe avanzar este cuadro, 0 si debe esperar. */
int  sfex_net_frame(void);

void sfex_net_set_local_delay(int frames);
SfexNetStatus sfex_net_status(void);
int  sfex_net_local_player(void); /* 0 = P1, 1 = P2 */

#ifdef __cplusplus
}
#endif

#endif /* SFEX_GEKKO_H */
