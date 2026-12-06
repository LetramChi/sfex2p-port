/* fake_bridge_test.c - prueba del adaptador GekkoNet sin el juego.
 *
 * Simula el contrato de psxrecomp con un "juego" determinista diminuto:
 * el loop hace lo mismo que el runtime (en cada vblank llama a
 * sfex_net_frame(); si devuelve 1 corre un cuadro con los botones fijados).
 * Se lanzan dos procesos (anfitrion e invitado) por UDP local con botones
 * pseudoaleatorios distintos y latencia artificial; al final ambos imprimen
 * el hash del estado en el mismo cuadro: deben coincidir.
 *
 * Uso: fake_bridge_test host|guest <puerto_local> <ip:puerto_rival> <cuadros>
 */
#include "../../src/net/sfex_gekko.h"
#include "../../src/net/sfex_psx_bridge.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct Game {
    int32_t frame;
    int32_t x[2], hp[2];
    uint32_t rng;
} Game;

static Game game;
static uint16_t pads[2];
static uint16_t local_seed;
static int resim, rollbacks, local_frame;
static uint32_t frame_hash[100000];

size_t sfex_psx_state_max_size(void) { return sizeof(Game); }
size_t sfex_psx_state_save(uint8_t* buf, size_t cap)
{
    if (cap < sizeof(Game)) return 0;
    memcpy(buf, &game, sizeof(Game));
    return sizeof(Game);
}
int sfex_psx_state_load(const uint8_t* buf, size_t len)
{
    if (len != sizeof(Game)) return 0;
    memcpy(&game, buf, sizeof(Game));
    rollbacks++;
    return 1;
}
void sfex_psx_set_pad(int player, uint16_t b) { pads[player] = b; }
uint16_t sfex_psx_read_local_pad(void)
{
    /* botones locales distintos por proceso y cambiantes cada pocos cuadros */
    local_frame++;
    uint32_t v = (uint32_t)(local_frame / 3) * 2654435761u + local_seed;
    return (uint16_t)(v >> 16);
}
void sfex_psx_set_resimulating(int on) { resim = on; }

static void game_step(void)
{
    for (int p = 0; p < 2; p++) {
        if (pads[p] & 0x2000) game.x[p] += 2;   /* derecha */
        if (pads[p] & 0x8000) game.x[p] -= 2;   /* izquierda */
        if (pads[p] & 0x0040) game.hp[1 - p] -= (int32_t)(game.rng % 5);
    }
    game.rng = game.rng * 1103515245u + 12345u + pads[0] * 31u + pads[1];
    game.frame++;
    uint32_t h = 2166136261u;
    const uint8_t* q = (const uint8_t*)&game;
    for (size_t i = 0; i < sizeof(game); i++) { h ^= q[i]; h *= 16777619u; }
    if (game.frame < 100000) frame_hash[game.frame] = h; /* se sobrescribe al re-simular */
}

static void sleep_ms(int ms)
{
    struct timespec ts = { 0, ms * 1000000L };
    nanosleep(&ts, NULL);
}

int main(int argc, char** argv)
{
    if (argc < 5) {
        fprintf(stderr, "uso: %s host|guest puerto ip:puerto cuadros\n", argv[0]);
        return 2;
    }
    int is_host = strcmp(argv[1], "host") == 0;
    int target = atoi(argv[4]);
    local_seed = is_host ? 0x1234 : 0xBEEF;
    memset(&game, 0, sizeof(game));
    game.hp[0] = game.hp[1] = 1000;

    SfexNetConfig cfg = { 0 };
    cfg.is_host = is_host;
    cfg.local_port = (uint16_t)atoi(argv[2]);
    cfg.remote_addr = argv[3];
    cfg.local_delay = 1;
    cfg.max_rollback = 8;
    cfg.disconnect_timeout_ms = 5000;
    if (!sfex_net_start(&cfg)) { fprintf(stderr, "start fallo\n"); return 1; }

    int waited = 0;
    while (game.frame < target) {
        int r = sfex_net_frame();
        if (sfex_net_status() == SFEX_NET_DISCONNECTED) {
            fprintf(stderr, "desconectado\n");
            return 1;
        }
        if (sfex_net_status() == SFEX_NET_DESYNC) {
            fprintf(stderr, "DESYNC en cuadro %d\n", game.frame);
            return 3;
        }
        if (r) {
            game_step();
            if (!resim) sleep_ms(4 + (is_host ? 0 : 3)); /* ritmo distinto */
        } else {
            sleep_ms(1);
            if (++waited > 20000) { fprintf(stderr, "timeout\n"); return 1; }
        }
    }
    /* Los ultimos cuadros pueden ser prediccion. Se compara un cuadro ya
     * confirmado (muy por detras de la ventana de rollback) y se sigue
     * corriendo para que las correcciones lleguen. */
    int check = target - 50;
    int extra = 0;
    while (extra < 120) {
        int r = sfex_net_frame();
        if (r) { game_step(); extra++; if (!resim) sleep_ms(4); }
        else sleep_ms(1);
        if (sfex_net_status() == SFEX_NET_DESYNC) { fprintf(stderr, "DESYNC\n"); return 3; }
    }
    printf("%s check_frame=%d hash=%08x rollbacks=%d\n", argv[1], check,
           frame_hash[check], rollbacks);
    for (int i = 0; i < 300; i++) { if (sfex_net_frame()) game_step(); sleep_ms(2); }
    sfex_net_stop();
    return 0;
}
