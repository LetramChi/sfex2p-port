/* sfex_gekko.c - juego en red con rollback usando GekkoNet.
 *
 * Diseno (ver docs/NETPLAY_GEKKONET.md):
 *   GekkoNet devuelve, por cada update, una lista de eventos
 *   [Load][Advance][Save][Advance]... En psxrecomp cada Advance significa
 *   "dejar correr el juego un cuadro", y eso ocurre FUERA de esta funcion:
 *   el codigo recompilado avanza hasta el siguiente vblank y vuelve a llamar
 *   a sfex_net_frame(). Por eso los eventos se encolan y se consumen de a
 *   uno por cuadro: se procesan Save/Load hasta llegar a un Advance, se
 *   aplican sus botones y se devuelve 1 para que corra ese cuadro.
 *   Solo cuando la cola queda vacia se pide un update nuevo a GekkoNet.
 */
#include "sfex_gekko.h"
#include "sfex_psx_bridge.h"

#include <gekkonet.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SFEX_INPUT_BYTES 2 /* mascara digital PS1 de 16 bits por jugador */
#define SFEX_MAX_EVENTS 64

typedef struct QueuedEvent {
    GekkoGameEventType type;
    int frame;
    int rolling_back;
    uint16_t pads[2];
    /* Save: punteros de GekkoNet validos hasta el proximo update. */
    unsigned int* save_checksum;
    unsigned int* save_len;
    unsigned char* save_buf;
    /* Load */
    const unsigned char* load_buf;
    unsigned int load_len;
} QueuedEvent;

static struct {
    GekkoSession* session;
    SfexNetStatus status;
    int local_player;
    int local_handle;
    QueuedEvent queue[SFEX_MAX_EVENTS];
    int q_head, q_count;
    size_t state_cap;
} g;

/* FNV-1a de 32 bits; GekkoNet lo usa para detectar desync. */
static unsigned int sfex_hash(const unsigned char* p, size_t n)
{
    unsigned int h = 2166136261u;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static GekkoNetAddress make_addr(const char* s)
{
    GekkoNetAddress a;
    a.data = (void*)s;
    a.size = (unsigned int)strlen(s);
    return a;
}

int sfex_net_start(const SfexNetConfig* cfg)
{
    if (!cfg || g.session) return 0;
    memset(&g, 0, sizeof(g));
    if (!gekko_create(&g.session, GekkoGameSession)) return 0;

    g.state_cap = sfex_psx_state_max_size();

    GekkoConfig gc;
    memset(&gc, 0, sizeof(gc));
    gc.num_players = 2;
    gc.max_spectators = 0; /* espectadores: fase posterior */
    gc.max_input_prediction_window =
        (unsigned char)(cfg->max_rollback > 0 ? cfg->max_rollback : 8);
    gc.input_size = SFEX_INPUT_BYTES;
    gc.state_size = (unsigned int)g.state_cap;
    gc.desync_detection = true;
    gc.check_distance = 10;
    gekko_start(g.session, &gc);

    gekko_net_adapter_set(g.session, gekko_default_adapter(cfg->local_port));

    /* Anfitrion = P1 (handle 0), invitado = P2 (handle 1). Los actores se
     * agregan en orden de jugador. */
    GekkoNetAddress remote = make_addr(cfg->remote_addr ? cfg->remote_addr : "");
    if (cfg->is_host) {
        g.local_handle = gekko_add_actor(g.session, GekkoLocalPlayer, NULL);
        gekko_add_actor(g.session, GekkoRemotePlayer, &remote);
        g.local_player = 0;
    } else {
        gekko_add_actor(g.session, GekkoRemotePlayer, &remote);
        g.local_handle = gekko_add_actor(g.session, GekkoLocalPlayer, NULL);
        g.local_player = 1;
    }

    gekko_set_local_delay(g.session, g.local_handle,
                          (unsigned char)(cfg->local_delay >= 0 ? cfg->local_delay : 1));
    gekko_set_disconnect_timeout(g.session,
        (unsigned int)(cfg->disconnect_timeout_ms > 0 ? cfg->disconnect_timeout_ms : 12000));

    g.status = SFEX_NET_SYNCING;
    return 1;
}

void sfex_net_stop(void)
{
    if (g.session) {
        gekko_destroy(&g.session);
        gekko_default_adapter_destroy();
    }
    sfex_psx_set_resimulating(0);
    memset(&g, 0, sizeof(g));
}

void sfex_net_set_local_delay(int frames)
{
    if (g.session && frames >= 0 && frames <= 10)
        gekko_set_local_delay(g.session, g.local_handle, (unsigned char)frames);
}

SfexNetStatus sfex_net_status(void) { return g.status; }
int sfex_net_local_player(void) { return g.local_player; }

static void poll_session_events(void)
{
    int n = 0;
    GekkoSessionEvent** ev = gekko_session_events(g.session, &n);
    for (int i = 0; i < n; i++) {
        switch (ev[i]->type) {
        case GekkoSessionStarted:      g.status = SFEX_NET_RUNNING; break;
        case GekkoPlayerDisconnected:  g.status = SFEX_NET_DISCONNECTED; break;
        case GekkoDesyncDetected:      g.status = SFEX_NET_DESYNC; break;
        default: break;
        }
    }
}

static void enqueue_update(void)
{
    int n = 0;
    GekkoGameEvent** ev = gekko_update_session(g.session, &n);
    g.q_head = 0;
    g.q_count = 0;
    for (int i = 0; i < n && g.q_count < SFEX_MAX_EVENTS; i++) {
        QueuedEvent* q = &g.queue[g.q_count++];
        memset(q, 0, sizeof(*q));
        q->type = ev[i]->type;
        switch (ev[i]->type) {
        case GekkoAdvanceEvent: {
            const unsigned char* in = ev[i]->data.adv.inputs;
            q->frame = ev[i]->data.adv.frame;
            q->rolling_back = ev[i]->data.adv.rolling_back ? 1 : 0;
            for (int p = 0; p < 2; p++)
                q->pads[p] = (uint16_t)(in[p * 2] | (in[p * 2 + 1] << 8));
            break;
        }
        case GekkoSaveEvent:
            q->frame = ev[i]->data.save.frame;
            q->save_checksum = ev[i]->data.save.checksum;
            q->save_len = ev[i]->data.save.state_len;
            q->save_buf = ev[i]->data.save.state;
            break;
        case GekkoLoadEvent:
            q->frame = ev[i]->data.load.frame;
            q->load_buf = ev[i]->data.load.state;
            q->load_len = ev[i]->data.load.state_len;
            break;
        default:
            g.q_count--;
            break;
        }
    }
}

int sfex_net_frame(void)
{
    if (!g.session) return 1;

    for (;;) {
        if (g.q_count == 0) {
            gekko_network_poll(g.session);
            poll_session_events();
            if (g.status == SFEX_NET_DISCONNECTED) return 0;

            uint16_t pad = sfex_psx_read_local_pad();
            unsigned char in[SFEX_INPUT_BYTES] = {
                (unsigned char)(pad & 0xFF), (unsigned char)(pad >> 8)
            };
            gekko_add_local_input(g.session, g.local_handle, in);
            enqueue_update();
            if (g.q_count == 0) return 0; /* todavia sincronizando: esperar */
        }

        QueuedEvent* q = &g.queue[g.q_head++];
        g.q_count--;

        switch (q->type) {
        case GekkoSaveEvent: {
            size_t len = sfex_psx_state_save(q->save_buf, g.state_cap);
            *q->save_len = (unsigned int)len;
            *q->save_checksum = sfex_hash(q->save_buf, len);
            break;
        }
        case GekkoLoadEvent:
            /* El runtime aplica el estado en el borde seguro y vuelve a
             * despachar: el juego retoma desde el cuadro guardado y en el
             * siguiente vblank seguimos consumiendo esta misma cola. */
            sfex_psx_state_load(q->load_buf, q->load_len);
            break;
        case GekkoAdvanceEvent:
            sfex_psx_set_resimulating(q->rolling_back);
            sfex_psx_set_pad(0, q->pads[0]);
            sfex_psx_set_pad(1, q->pads[1]);
            return 1;
        default:
            break;
        }
    }
}
