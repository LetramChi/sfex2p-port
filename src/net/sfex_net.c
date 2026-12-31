/* sfex2p-port: ver sfex_net.h.
 *
 * Los dos parten del mismo estado: el anfitrion guarda el suyo en MODE SELECT, se lo manda al
 * invitado con sus memory cards y los dos lo cargan. Desde ahi solo viajan botones.
 *
 * GekkoNet da, por cada cuadro, una lista: volver a tal cuadro, avanzar con tales botones, guardar.
 * Avanzar es volver al juego hasta el proximo fin de cuadro, asi que la lista se consume de a un
 * cuadro. Guardar y volver no se pueden hacer en el fin de cuadro sino en el primer punto entre dos
 * bloques de codigo (sfex_rollback.c): quedan pedidos y se hacen ahi, en este orden: guardar el
 * cuadro que termino, volver, y poner los botones del que empieza. */
#include "sfex_net.h"

#include <gekkonet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "sfex_clock.h"
#include "sfex_console.h"
#include "sfex_game.h"
#include "sfex_hash.h"
#include "sfex_input.h"
#include "sfex_link.h"
#include "sfex_osd.h"
#include "sfex_log.h"
#include "sfex_record.h"
#include "sfex_rollback.h"
#include "sfex_sdl.h"
#include "sfex_state.h"
#include "room/room.h"
#include "room/router.h"

const char* sfex_setting_text(const char* id);      /* sfex_settings.cpp */
void psx_menu_request_open(void);                   /* sfex_port.c */
int  sfex_menu_on_screen(void);                     /* sfex_port.c */
int  sfex_fight_on_screen(void);                    /* sfex_wide.c */

enum { OFF, ROOM_OPEN, FINDING, AT_MENU, SENDING, RECEIVING, LOADING, PLAYING };
enum { CARD = 128 * 1024, HEAD_BYTES = 4 + REPLAY_FILE_SETTINGS_MAX, EVENTS = 64, NOTHING = -100, AUTO = -1 };
#define TIMEOUT_MS 12000u

static int s_phase, s_is_host, s_delay, s_rollback, s_told;
static int s_want_delay;                 /* lo elegido, o AUTO: se mide en cada partida */
static GekkoSession* s_session;
static int s_handle;
static uint8_t* s_start;                 /* mascara, ajustes, dos memory cards, estado */
static size_t s_start_len;
static uint16_t s_hands[2];              /* los botones del cuadro que empieza (apretado = 0) */
static int s_save, s_load, s_replaying;  /* cuadros pedidos; el que empieza ya se jugo antes */
static unsigned* s_sum_to;
static uint32_t s_frames, s_waits, s_reported;
static int s_most_back, s_lately;       /* el rollback mas largo: de la partida, y desde que se mostro */
enum { PLAYED = 64 };
static uint16_t s_played[PLAYED][2];     /* con que se jugo cada cuadro; volver atras lo corrige */
static uint32_t s_told_hands[2];
static uint64_t s_t_frame;               /* para el informe: cuanto duro cada cuadro */
static double s_t_sum, s_t_most;
static uint32_t s_t_count, s_t_slow;

typedef struct { int type, frame, again; uint16_t hands[2]; unsigned *sum, *len; } Event;
static Event s_event[EVENTS];
static int s_at, s_count;

static ReplayInputs s_tape;              /* --net-tape */
static int s_added, s_tape_ok = -1;
static int s_mash;                       /* SFEX_NET_MASH */
static int s_leave;                      /* sfex_net_leave */
static int s_from_room, s_met;           /* con sala; ya se aviso que hay rival */
static char s_code[8], s_name[32], s_rival[32], s_last[96];
static uint8_t* s_menu;                  /* anfitrion: el estado en MODE SELECT, tomado mientras espera */
static size_t s_menu_len;
static uint8_t s_menu_cards[2 * CARD];
static uint32_t s_menu_mask;
static int s_menu_asked;
static int s_broken;                     /* ya se aviso que falla el servidor de codigos */
static int s_open_menu;                  /* sfex_net_take_menu */
static int s_call_menu;                  /* hay que mostrarle el menu: llego el rival, o ya esta la partida */
static uint64_t s_touched, s_reminded;   /* cuando apreto algo; cuando se le recordo */
static int s_seconds;                    /* la cuenta que ya se mostro */
/* Un set (FT3, FT5, FT10): lo gana quien junta antes esas victorias en VERSUS, que las cuenta el juego. */
#define RAM_MODE    0x801EEAB0u
#define RAM_VS_WINS 0x801EB0F0u          /* u16 por lado (docs/RAM_MAP.md) */
enum { SET_SURE = 12, SET_REST = 90, SET_LONGEST = 60 * 12 };     /* cuadros */
static const int k_first_to[4] = { 0, 3, 5, 10 };
static int s_set, s_first_to;            /* el elegido por el anfitrion; el de esta partida */
static int s_set_held, s_set_rest;       /* cuadros desde que alguien llego; y desde que se dejo de ver la pelea */
static char s_last_set[96];
static int s_again;                      /* prueba: SFEX_NET_AGAIN, cuantas partidas mas en la misma sala */

int sfex_net_on(void) { return s_phase != OFF; }
int psx_netplay_active(void) { return s_phase == PLAYING; }
const char* sfex_net_player(int side)
{
    if (s_phase != PLAYING) return NULL;
    const char* name = !side == !!s_is_host ? s_name : s_rival;
    return *name ? name : side ? "Player 2" : "Player 1";
}

static void say(const char* text, int ms) { host_osd_tell(text, ms); sfex_logf("red: %s\n", text); }

int sfex_net_first_to(void) { return s_phase == PLAYING ? s_first_to : 0; }
void sfex_net_choose_set(int set)
{
    s_set = set & 3;
    if (s_phase == ROOM_OPEN && s_is_host) room_set(s_set);
}

/* Lo que tiene que ser igual en los dos: version, ejecucion y disco. Las opciones no: en red las que cambian el
 * juego valen lo mismo para ambos (unlock-all si; secret-challengers y practice-stage no). */
static int identity(char* id, size_t cap)
{
    char why[128] = "", disc[17];
    ReplayIdentity me;
    if (!replay_host_identity(&me, why, sizeof why)) { say(why, 4000); return 0; }
    for (int i = 0; i < 8; i++) snprintf(disc + i * 2, 3, "%02x", me.disc_digest[i]);
    snprintf(id, cap, "%s %.12s %s", SFEX_NET_BUILD, me.build, disc);
    return 1;
}
static void room_log(const char* line) { sfex_logf("red: %s\n", line); }

void sfex_net_tune(int delay, int rollback)
{
    s_want_delay = delay < 0 ? AUTO : delay > 8 ? 8 : delay;
    if (s_phase != OFF && s_phase != ROOM_OPEN) return;
    s_delay = s_want_delay;
    s_rollback = rollback < 1 ? 1 : rollback > 8 ? 8 : rollback;
}
int sfex_net_start(const SfexNetConfig* c)
{
    char id[SFEX_LINK_TEXT];
    if (s_phase != OFF) return 0;
    if (!identity(id, sizeof id)) return 0;
    s_last[0] = s_rival[0] = s_code[0] = s_last_set[0] = 0;
    s_set = c->set & 3;
    s_first_to = 0;
    sfex_net_tune(c->delay, c->rollback);
    s_again = getenv("SFEX_NET_AGAIN") ? atoi(getenv("SFEX_NET_AGAIN")) : 0;
    s_mash = getenv("SFEX_NET_MASH") ? atoi(getenv("SFEX_NET_MASH")) : 0;
    s_told = s_met = 0;
    s_from_room = c->room != SFEX_NET_DIRECT;
    memset(&s_tape, 0, sizeof s_tape);
    if (s_from_room) {
        snprintf(s_name, sizeof s_name, "%s", c->name && *c->name ? c->name : "Player");
        room_note = room_log;
        router_may = !strcmp(sfex_setting_text("netplay.open_port"), "true");
        s_is_host = c->room == SFEX_NET_CREATE;
        if (!(s_is_host ? room_create(s_name, s_set) : room_look())) { say(room_wrong(), 5000); snprintf(s_last, sizeof s_last, "%s", room_wrong()); return 0; }
        s_phase = ROOM_OPEN;
        sfex_logf("red: %s, delay %d, rollback %d\n  %s\n", s_is_host ? "sala nueva" : "buscando sala", s_delay, s_rollback, id);
        if (!s_is_host && c->code) sfex_net_call(c->code);
        return 1;
    }
    if (c->tape) {
        const char* const bad = replay_file_inputs(c->tape, &s_tape);
        if (bad) { sfex_logf("red: %s: %s\n", c->tape, bad); return 0; }
    }
    if (!sfex_link_open(c->peer, c->port ? c->port : SFEX_NET_PORT, id)) { say(sfex_link_error(), 5000); sfex_link_close(); return 0; }
    s_is_host = !c->peer;
    s_phase = FINDING;
    sfex_logf("red: %s, puerto %u, delay %d, rollback %d\n  %s\n", s_is_host ? "anfitrion" : "invitado",
              c->port ? c->port : SFEX_NET_PORT, s_delay, s_rollback, id);
    say(s_is_host ? "Netplay: waiting for the other player" : "Netplay: looking for the host", 6000);
    return 1;
}
int sfex_net_call(const char* code)
{
    char c[ROOM_CODE + 1];
    int n = 0;
    for (; code && *code && n < ROOM_CODE; code++) if (room_letter(*code)) c[n++] = room_letter(*code);
    c[n] = 0;
    if (s_phase != ROOM_OPEN || s_is_host || n != ROOM_CODE || !room_call(c, s_name)) return 0;
    snprintf(s_code, sizeof s_code, "%s", c);
    return 1;
}
static void match_over(const char* why);
static void report(void)
{
    GekkoNetworkStats n = { 0 };
    GekkoRollbackStats r = { 0 };
    gekko_network_stats(s_session, !s_handle, &n);
    gekko_rollback_stats(s_session, &r);
    sfex_logf("red: %u cuadros, ping %.0f ms (varia %.0f), %u vueltas de %.1f cuadros (max %d), %u esperas, adelante %.1f\n",
              s_frames, n.avg_ping, n.jitter, r.total_count, r.avg_frames, s_most_back, s_waits, gekko_frames_ahead(s_session));
    if (s_t_count)
        sfex_logf("red: %.2f ms por cuadro (max %.0f), %u de %u pasaron de 20 ms\n", s_t_sum / s_t_count, s_t_most, s_t_slow, s_t_count);
    double lag, most;
    if (sfex_lag_take(&lag, &most))
        sfex_logf("red: del control a la imagen %.1f ms (max %.0f), mas %d cuadros de delay\n", lag, most, s_delay);
    s_t_sum = s_t_most = 0;
    s_t_count = s_t_slow = 0;
    s_reported = s_frames;
}
/* Lo de la partida, o de su preparacion: el juego queda solo, donde estaba. */
static void end_match(void)
{
    if (s_session) {
        report();
        gekko_disconnect_actor(s_session, s_handle);         /* avisa que se va */
        gekko_destroy(&s_session);
    }
    if (s_phase >= LOADING) {
        sfex_moment_live();
        replay_host_settings_restore();
        replay_host_cards_restore();
    }
    g_sfex_state_probe = NULL;
    s_at = s_count = s_leave = 0;
    free(s_start);
    s_start = NULL;
}
/* De la partida a la sala, por el mismo puerto. gone: el rival ya no esta. 0 = no hay sala a donde volver. */
static int to_room(int gone)
{
    NETLINE line;
    if (!s_from_room || s_phase <= ROOM_OPEN || !sfex_link_give(&line)) return 0;
    end_match();
    s_phase = ROOM_OPEN;
    if (room_back(&line, gone)) return 1;
    if (!gone) line_close(&line.doors);
    return 0;
}
/* La partida no sigue: a la sala si se puede, o afuera. */
static void match_over(const char* why)
{
    if (s_phase == PLAYING && s_set_held >= SET_SURE) why = s_last_set;      /* gano alguien: el otro se fue un poco antes */
    const int gone = sfex_link_called() == 2 || (sfex_link_called() != 1 && sfex_link_quiet() > 4000u);
    if (!to_room(gone)) { sfex_net_stop(why); return; }
    if (s_again > 0) s_again--;
    s_delay = s_want_delay;
    s_met = !gone;
    s_seconds = 0;
    s_open_menu = 1;
    psx_menu_request_open();
    if (why) say(why, 5000);
    sfex_logf("red: de vuelta en la sala\n");
}
void sfex_net_stop(const char* why)
{
    if (s_phase == OFF) return;
    if (s_phase == ROOM_OPEN || to_room(0)) room_close();    /* en plena partida tambien se le avisa */
    else { end_match(); room_leave(); }
    sfex_link_close();
    s_phase = OFF;
    s_at = s_count = s_leave = s_open_menu = s_broken = s_call_menu = 0;
    free(s_menu);
    s_menu = NULL;
    s_menu_asked = 0;
    snprintf(s_last, sizeof s_last, "%s", why ? why : "");
    if (why) say(why, 5000);
    else sfex_logf("red: fin\n");
}

/* --- antes de jugar -------------------------------------------------------------------------------- */
/* El ping se mide una vez por cuadro en cada lado: trae unos 16 ms de mas. Hasta un cuadro de ida no
 * hace falta delay; de ahi, uno mas por cada ~50 ms, y el resto lo cubre volver atras. */
static int delay_for(int ping) { return ping < 0 ? 1 : ping <= 45 ? 0 : ping <= 100 ? 1 : ping <= 160 ? 2 : ping <= 230 ? 3 : ping <= 280 ? 4 : 5; }

static int pack(uint8_t* state, size_t len, const uint8_t* cards, uint32_t mask)
{
    s_start_len = HEAD_BYTES + 2u * CARD + len;
    s_start = calloc(1, s_start_len);
    const int ping = sfex_link_ping();
    mask |= (uint32_t)delay_for(ping) << 8;                  /* para los dos, salvo quien eligio el suyo */
    sfex_logf("red: ping antes de empezar %d ms, delay sugerido %d\n", ping, delay_for(ping));
    if (s_start) {
        memcpy(s_start, &mask, 4);
        replay_host_settings_capture((char*)s_start + 4, REPLAY_FILE_SETTINGS_MAX);
        memcpy(s_start + HEAD_BYTES, cards, 2u * CARD);
        memcpy(s_start + HEAD_BYTES + 2u * CARD, state, len);
    }
    return s_start != NULL;
}
/* Comprimido: por internet son segundos menos de espera. Adelante va el largo de verdad. */
static int send_start(void)
{
    uLongf len = compressBound((uLong)s_start_len);
    uint8_t* const z = malloc(len + 4u);
    const uint32_t raw = (uint32_t)s_start_len;
    if (!z || compress2(z + 4, &len, s_start, (uLong)s_start_len, 6) != Z_OK) { free(z); match_over("Netplay stopped: out of memory"); return 0; }
    memcpy(z, &raw, 4);
    sfex_link_send(z, len + 4u);
    free(z);
    sfex_logf("red: enviando %u KB (de %u)\n", (unsigned)(len / 1024u), raw / 1024u);
    return 1;
}
static int open_start(void)
{
    uint32_t raw = 0;
    if (s_start_len > 4) memcpy(&raw, s_start, 4);
    uint8_t* const all = raw && raw <= 32u << 20 ? malloc(raw) : NULL;
    uLongf len = raw;
    const int good = all && uncompress(all, &len, s_start + 4, (uLong)(s_start_len - 4)) == Z_OK && len == raw;
    free(s_start);
    s_start = good ? all : NULL;
    s_start_len = good ? raw : 0;
    if (!good) { free(all); match_over("Netplay: the starting state is damaged"); }
    return good;
}
static void enter(void)
{
    char differs[256];
    uint32_t mask;
    if (s_start_len <= HEAD_BYTES + 2u * CARD) { match_over("Netplay: the starting state is damaged"); return; }
    memcpy(&mask, s_start, 4);
    if (s_delay == AUTO) s_delay = (int)(mask >> 8 & 7u);
    s_start[HEAD_BYTES - 1] = 0;
    s_phase = LOADING;
    replay_host_settings_apply((const char*)s_start + 4, differs, sizeof differs);
    if (!replay_host_cards_install(s_start + HEAD_BYTES, mask & 3u) ||
        !replay_host_load_anchor(s_start + HEAD_BYTES + 2u * CARD, s_start_len - HEAD_BYTES - 2u * CARD))
        match_over("Netplay: the starting state does not load");
}
static int due(void);
static void at_edge(CPUState* cpu, uint32_t pc, int (*can_resume)(uint32_t));
static const SfexStateProbe k_probe = { due, at_edge };

static void begin(void)
{
    double skip[2];
    sfex_lag_take(&skip[0], &skip[1]);                       /* el informe es solo de la partida */
    GekkoConfig c = { 0 };
    GekkoNetAddress peer = { (void*)sfex_link_peer(), (unsigned)strlen(sfex_link_peer()) };
    c.num_players = 2;
    c.max_input_prediction_window = (unsigned char)s_rollback;
    c.input_size = 2;
    c.state_size = 4;                    /* los estados los guarda sfex_rollback.c */
    c.desync_detection = true;
    if (!gekko_create(&s_session, GekkoGameSession)) { match_over("Netplay: cannot start"); return; }
    gekko_start(s_session, &c);
    gekko_net_adapter_set(s_session, sfex_link_adapter());
    for (int p = 0; p < 2; p++) {
        if (p == !s_is_host) s_handle = gekko_add_actor(s_session, GekkoLocalPlayer, NULL);
        else gekko_add_actor(s_session, GekkoRemotePlayer, &peer);
    }
    gekko_set_local_delay(s_session, s_handle, (unsigned char)s_delay);
    gekko_set_disconnect_timeout(s_session, TIMEOUT_MS);
    for (int s = 0; s < 2 && !s_tape.frames; s++) {      /* los dos lados con el mismo control enchufado */
        if (!sio_get_pad_connected(s)) sio_set_pad_connected(s, 1);
        if (sio_get_pad_analog(s)) sio_set_pad_type(s, 0, 0x80, 0x80, 0x80, 0x80);
    }
    s_set_held = s_set_rest = 0;
    s_save = s_load = NOTHING;
    s_at = s_count = s_added = s_replaying = s_most_back = 0;
    s_frames = s_waits = s_reported = 0;
    s_told_hands[0] = s_told_hands[1] = 0;
    s_t_frame = 0;
    s_t_sum = s_t_most = 0;
    s_t_count = s_t_slow = 0;
    s_tape_ok = -1;
    s_phase = PLAYING;
    g_sfex_state_probe = &k_probe;
    char text[120];
    snprintf(text, sizeof text, "Netplay: %s%s, you are P%d (delay %d)", s_from_room ? "playing with " : "connected", s_rival,
             s_is_host ? 1 : 2, s_delay);
    say(text, 3500);
    if (s_first_to) {
        snprintf(text, sizeof text, "FT%d: %d wins in VERSUS. P2 joins with START", s_first_to, s_first_to);
        say(text, 7000);
    }
}

static void playing(void);

/* El anfitrion guarda su MODE SELECT la primera vez que pasa por ahi con la sala abierta: cuando llega el
 * rival, la partida empieza sola, este donde este. */
static void keep_menu(void)
{
    if (!s_is_host || s_menu || s_tape.frames) return;
    if (!s_menu_asked) {
        if (sfex_host_at_mode_select()) s_menu_asked = replay_host_request_anchor();
        return;
    }
    const int r = replay_host_take_anchor(&s_menu, &s_menu_len, s_menu_cards, &s_menu_mask);
    if (r) s_menu_asked = 0;
    if (r < 0) { free(s_menu); s_menu = NULL; }
    if (r > 0) s_call_menu = 1;
}
/* Con el rival en la sala: el menu se abre solo, salvo en plena pelea. Ahi se le recuerda, y se abre al terminar. */
static void call_player(void)
{
    const uint64_t now = SDL_GetTicks();
    char text[96];
    if (sio_get_pad_buttons_slot(0) != 0xFFFFu || sio_get_pad_buttons_slot(1) != 0xFFFFu) s_touched = now;
    if (!s_met) return;
    if (sfex_menu_on_screen()) { s_call_menu = 0; s_reminded = now; return; }
    const int busy = sfex_fight_on_screen() && s_touched && now - s_touched < 10000u;
    if (s_call_menu && !busy) { s_call_menu = 0; s_reminded = now; psx_menu_request_open(); return; }
    if (now - s_reminded < 5000u || s_seconds) return;
    s_reminded = now;
    snprintf(text, sizeof text, s_is_host && !s_menu ? "%s is here. Press START until MODE SELECT" : busy ? "%s is here. The menu opens after this fight (or F1)"
                              : room_ready() ? "You are READY. Waiting for %s" : "%s is here. Press F1 and choose READY", s_rival);
    host_osd_tell(text, 4500);
}
static void in_room(void)
{
    const int s = room_frame();
    char text[96];
    keep_menu();
    call_player();
    if (s_is_host && !s_code[0] && room_mine()->code[0]) {
        snprintf(s_code, sizeof s_code, "%s", room_mine()->code);
        SDL_SetClipboardText(s_code);
        snprintf(text, sizeof text, "Your room is open: %s (copied)", s_code);
        host_osd_tell(text, 8000);                           /* el codigo no va al log */
    }
    if (s == ROOM_WAITS && !s_broken && room_reach() == ROOM_BROKEN) {
        s_broken = 1;
        say("Netplay: the code server is failing. Your room is only for this network", 8000);
    }
    if (s == ROOM_FAILED) { sfex_net_stop(room_wrong()); return; }
    if (s == ROOM_FOUND && !s_met) {
        s_met = 1;
        s_last_set[0] = 0;
        (void)room_turned();                                  /* el que ya tenia no es un cambio */
        snprintf(s_rival, sizeof s_rival, "%s", room_rival());
        snprintf(text, sizeof text, s_is_host ? "%s is here" : "Netplay: you are in %s's room", s_rival);
        say(text, 6000);
        s_call_menu = 1;
        s_reminded = SDL_GetTicks();
    }
    if (s == ROOM_WAITS && s_met) {                          /* se fue: la sala sigue, con su codigo */
        s_met = 0;
        snprintf(text, sizeof text, "Netplay: %s left. Your room is still open", s_rival);
        say(text, 5000);
    }
    if (s == ROOM_FOUND) {
        if (room_turned() && !s_is_host) {
            const int to = k_first_to[room_mine()->set & 3];
            if (to) snprintf(text, sizeof text, "%s chose FT%d: say READY again", s_rival, to);
            else snprintf(text, sizeof text, "%s chose no set: say READY again", s_rival);
            say(text, 5000);
        }
        const int left = room_seconds();
        if (left && left != s_seconds) { snprintf(text, sizeof text, "The match starts in %d", left); host_osd_tell(text, 1100); }
        s_seconds = left;
        if (s_mash && !room_ready()) sfex_net_ready(1);      /* prueba */
    }
    if (s == ROOM_STARTS) {
        char id[SFEX_LINK_TEXT];
        NETLINE line;
        if (!room_line(&line)) return;
        s_phase = FINDING;
        s_is_host = line.host;
        s_first_to = k_first_to[room_mine()->set & 3];
        s_told = 0;
        const int good = identity(id, sizeof id);
        sfex_link_take(&line, good ? id : "");
        if (!good) match_over("Netplay: cannot start");
    }
}
static void connecting(void)
{
    if (s_phase == ROOM_OPEN) { in_room(); return; }
    keep_menu();
    const int link = s_phase < LOADING ? sfex_link_poll() : 1;
    char text[64];
    if (link < 0) { match_over(sfex_link_error()); return; }
    if (sfex_link_called()) { match_over("Netplay: the other player went back"); return; }
    room_lives();
    switch (s_phase) {
    case FINDING:
        if (link <= 0) break;
        s_phase = s_is_host ? AT_MENU : RECEIVING;
        if (s_is_host && s_tape.frames) {
            s_phase = pack(s_tape.state, s_tape.state_len, s_tape.cards, s_tape.mask) ? SENDING : OFF;
            if (s_phase == SENDING) send_start();
        }
        if (s_phase == RECEIVING && !s_from_room) say("Netplay: host found, wait for MODE SELECT", 6000);
        break;
    case AT_MENU:
        if (s_menu) {                                        /* ya lo tenia */
            if (!pack(s_menu, s_menu_len, s_menu_cards, s_menu_mask)) { match_over("Netplay stopped: out of memory"); break; }
            if (send_start()) s_phase = SENDING;
            break;
        }
        if (s_menu_asked) break;
        if (!sfex_host_at_mode_select()) {
            if (!s_told) { s_told = 1; say("Netplay: player found. Go to MODE SELECT to start", 8000); }
            break;
        }
        break;
    case SENDING:
        if (sfex_link_sent()) { enter(); break; }
        snprintf(text, sizeof text, "Netplay: sending %d%%", sfex_link_percent());
        host_osd_tell(text, 400);
        break;
    case RECEIVING:
        if (sfex_link_received(&s_start, &s_start_len)) { if (open_start()) enter(); break; }
        if (!sfex_link_percent()) break;
        snprintf(text, sizeof text, "Netplay: receiving %d%%", sfex_link_percent());
        host_osd_tell(text, 400);
        break;
    case LOADING: {
        const int r = replay_host_take_load_result();
        if (r < 0) match_over("Netplay: the starting state does not load");
        if (r > 0) {                               /* lo que el anfitrion hubiera ganado antes no cuenta */
            for (int p = 0; p < 2 && !s_tape.frames; p++) psx_mod_write_half(RAM_VS_WINS + 2u * (uint32_t)p, 0);
            begin();
        }
        if (s_phase == PLAYING) playing();         /* este ya es el cuadro 0 */
        break;
    }
    default: break;
    }
}

/* --- jugando ------------------------------------------------------------------------------------------ */
/* Prueba: SFEX_NET_MASH=cuadros aprieta al azar todo ese rato y cierra. */
static uint16_t mash(int frame)
{
    static uint32_t r;
    static uint16_t held = 0xFFFFu;
    if (!r) r = s_is_host ? 0x1234567u : 0x89ABCDEu;
    if (frame % 7 == 0) {
        r ^= r << 13; r ^= r >> 17; r ^= r << 5;
        held = 0xFFFFu;
        if (r & 1u) held &= (uint16_t)~(0x10u << (r >> 4 & 3u));                    /* cruz */
        if (r & 2u) held &= (uint16_t)~(0x100u << (r >> 8 & 7u));                   /* golpes */
        if (r % 23u == 0) held &= (uint16_t)~8u;                                    /* START */
    }
    if (frame > s_mash) { if (s_again > 0) s_leave = 1; else { report(); replay_host_exit(0, "net-mash"); } }
    return held;
}
static uint16_t my_hands(int frame)
{
    if (s_mash) return mash(frame);
    if (!s_tape.frames) return sfex_host_local_pad();
    frame += s_delay;                    /* con delay, el primero que se usa es este */
    const uint16_t* const from = s_is_host ? s_tape.p1 : s_tape.p2;
    return from && (uint32_t)frame < s_tape.frames ? from[frame] : 0xFFFFu;
}
static void check_tape(void)             /* termino el cuadro s_frames - 1: puede ser la primera vez o la buena */
{
    uint8_t sum[32];
    if (!s_tape.frames) return;
    if (s_frames == s_tape.frames) {
        psx_sha256_compute(replay_host_ram(), 0x200000u, sum);
        s_tape_ok = !memcmp(sum, s_tape.end_sha256, 32) && replay_host_cycle() == s_tape.end_cycle;
    }
    if (s_frames == s_tape.frames + 60u && !g_sfex_resimulating) {
        sfex_logf("red: PRUEBA %s\n", s_tape_ok == 1 ? "IGUAL a la repeticion" : "DISTINTA de la repeticion");
        report();
        replay_host_exit(s_tape_ok == 1 ? 0 : 3, "net-tape");
    }
}
static int session_events(void)          /* 0 = la partida se termino */
{
    int n = 0;
    GekkoSessionEvent** const e = gekko_session_events(s_session, &n);
    for (int i = 0; i < n; i++) {
        if (e[i]->type == GekkoSessionStarted) sfex_logf("red: empieza\n");
        if (e[i]->type == GekkoPlayerDisconnected) { match_over("Netplay: the other player left the match"); return 0; }
        if (e[i]->type == GekkoDesyncDetected) {
            sfex_logf("red: DISTINTO en el cuadro %d (%08x aca, %08x alla)\n", e[i]->data.desynced.frame,
                      e[i]->data.desynced.local_checksum, e[i]->data.desynced.remote_checksum);
            match_over("Netplay stopped: the two games are out of sync");
            if (s_tape.frames || s_mash) replay_host_exit(5, "net-test");
            return 0;
        }
    }
    return 1;
}
static int ask(void)                     /* 0 = la partida se termino */
{
    int n = 0;
    GekkoGameEvent** const e = gekko_update_session(s_session, &n);
    if (!session_events()) return 0;
    if (sfex_link_called()) { match_over("Netplay: the other player left the match"); return 0; }
    room_lives();
    s_at = s_count = 0;
    for (int i = 0; i < n && s_count < EVENTS; i++) {
        Event* const v = &s_event[s_count];
        v->type = e[i]->type;
        if (v->type == GekkoAdvanceEvent) {
            const unsigned char* const in = e[i]->data.adv.inputs;
            v->frame = e[i]->data.adv.frame;
            v->again = e[i]->data.adv.rolling_back;
            for (int p = 0; p < 2; p++) v->hands[p] = (uint16_t)~(in[p * 2] | in[p * 2 + 1] << 8);
        } else if (v->type == GekkoSaveEvent) {
            v->frame = e[i]->data.save.frame;
            v->sum = e[i]->data.save.checksum;
            v->len = e[i]->data.save.state_len;
        } else if (v->type == GekkoLoadEvent) v->frame = e[i]->data.load.frame;
        else continue;
        s_count++;
    }
    return 1;
}
static void give(void) { for (int p = 0; p < 2; p++) { sio_set_pad_state_slot(p, s_hands[p]); sio_set_pad_sticks(p, 0x80, 0x80, 0x80, 0x80); } }

int sfex_net_next_hands(int player, uint16_t* pressed)
{
    const uint32_t behind = player == s_handle ? 0u : (uint32_t)s_rollback + 1u;
    uint32_t* const at = &s_told_hands[player];
    if (*at + PLAYED < s_frames) *at = s_frames - PLAYED;
    if (s_phase != PLAYING || *at + behind >= s_frames) return 0;
    *pressed = (uint16_t)~s_played[(*at)++ % PLAYED][player];
    return 1;
}
static void time_frame(void)
{
    const uint64_t now = SDL_GetPerformanceCounter();
    if (s_t_frame) {
        const double ms = (double)(now - s_t_frame) * 1000.0 / (double)SDL_GetPerformanceFrequency();
        s_t_sum += ms;
        s_t_count++;
        s_t_slow += ms > 20.0;
        if (ms > s_t_most) s_t_most = ms;
    }
    s_t_frame = now;
}

/* Una vez por cuadro nuevo. Una victoria puede ser de un cuadro adivinado: vale cuando dura mas de lo que se puede
 * volver atras. Se sigue jugando hasta que pasa la pose del ganador, y ahi los dos vuelven a la sala. */
static int set_over(void)
{
    if (!s_first_to || psx_mod_read_byte(RAM_MODE) != 1) return 0;
    int won[2];
    for (int p = 0; p < 2; p++) won[p] = psx_mod_read_byte(RAM_VS_WINS + 2u * (uint32_t)p) | psx_mod_read_byte(RAM_VS_WINS + 2u * (uint32_t)p + 1u) << 8;
    const int who = won[0] >= s_first_to ? 0 : won[1] >= s_first_to ? 1 : -1;
    if (who < 0) { s_set_held = s_set_rest = 0; return 0; }
    if (++s_set_held == SET_SURE) {
        snprintf(s_last_set, sizeof s_last_set, "%s wins the FT%d: %d - %d", sfex_net_player(who), s_first_to, won[who], won[!who]);
        say(s_last_set, 8000);
    }
    s_set_rest = sfex_fight_on_screen() ? 0 : s_set_rest + 1;
    return s_set_held > SET_SURE && (s_set_rest > SET_REST || s_set_held > SET_LONGEST);
}
static int leaves(void);
static void playing(void)
{
    if (s_set_held > SET_SURE && s_leave) s_leave = 0;             /* ya termino: se vuelve igual, con el resultado */
    uint64_t waiting = 0;
    if (g_sfex_resimulating && !s_replaying) sfex_moment_live();    /* paso un cuadro sin ningun punto entre bloques */
    if (s_save != NOTHING) sfex_logf("red: el cuadro %d quedo sin guardar\n", s_save);
    s_save = s_load = NOTHING;
    check_tape();
    for (;;) {
        while (s_at < s_count) {
            const Event* const v = &s_event[s_at++];
            if (v->type == GekkoSaveEvent) { s_save = v->frame; s_sum_to = v->sum; *v->len = 4; }
            else if (v->type == GekkoLoadEvent) {
                s_load = v->frame;
                const int back = (int)s_frames - 1 - v->frame;
                if (back > s_most_back) s_most_back = back;
                if (back > s_lately) s_lately = back;
            } else {
                s_hands[0] = v->hands[0];
                s_hands[1] = v->hands[1];
                s_replaying = v->again;
                memcpy(s_played[(uint32_t)v->frame % PLAYED], s_hands, sizeof s_hands);
                if (!v->again) {
                    time_frame();
                    if (set_over()) { match_over(s_last_set); return; }
                }
                s_frames = (uint32_t)v->frame + 1u;
                give();
                if (s_save != NOTHING || s_load != NOTHING || g_sfex_resimulating) sfex_state_wake();
                if (waiting && SDL_GetTicks() - waiting > 200u) sfex_logf("red: %u ms esperando al rival\n", (unsigned)(SDL_GetTicks() - waiting));
                if (!g_sfex_resimulating && s_frames >= s_reported + 1800u) report();
                return;
            }
        }
        if (!waiting) {                  /* un cuadro nuevo: los botones de este PC, una vez */
            const uint16_t in = (uint16_t)~my_hands(s_added++);
            unsigned char b[2] = { (unsigned char)in, (unsigned char)(in >> 8) };
            gekko_add_local_input(s_session, s_handle, b);
        } else {
            s_waits += s_frames > 0;
            sfex_host_net_wait((unsigned)(SDL_GetTicks() - waiting));
            if (leaves()) return;
        }
        if (!ask()) return;
        if (!waiting) waiting = SDL_GetTicks();
    }
}
void sfex_net_room(SfexNetRoom* out)
{
    memset(out, 0, sizeof *out);
    snprintf(out->code, sizeof out->code, "%s", s_code);
    snprintf(out->rival, sizeof out->rival, "%s", s_rival);
    if (s_phase == OFF) { snprintf(out->text, sizeof out->text, "%s", s_last); return; }
    out->host = s_is_host;
    out->set = s_from_room && s_phase >= ROOM_OPEN ? s_is_host ? s_set : room_mine()->set & 3 : 0;
    snprintf(out->last_set, sizeof out->last_set, "%s", s_last_set);
    out->at_menu = !s_is_host || s_menu != NULL;
    if (s_phase == PLAYING) { out->state = SFEX_ROOM_PLAYS; sfex_net_status(out->text, sizeof out->text); return; }
    if (s_phase == ROOM_OPEN && !s_met) {
        out->state = s_is_host ? SFEX_ROOM_WAITS : s_code[0] ? SFEX_ROOM_CALLS : SFEX_ROOM_LOOKS;
        const int reach = s_is_host ? room_reach() : ROOM_ASKS;
        snprintf(out->text, sizeof out->text, "%s", reach != ROOM_BROKEN && room_trying() ? "The code server is failing: trying again..."
                                                  : reach == ROOM_BROKEN ? "The code server is failing: only for this network"
                                                  : s_is_host ? reach == ROOM_ASKS ? "Asking for a code..." : reach == ROOM_ANYWHERE ? "Waiting for your rival" : "No internet: only for this network"
                                                    : !s_code[0] ? "" : room_meets() ? "Room found, connecting..." : "Looking for the room...");
        ROOM near[4];
        if (!s_is_host) out->near_count = room_list(near, 4);
        for (int i = 0; i < out->near_count; i++) {
            snprintf(out->near_code[i], sizeof out->near_code[i], "%s", near[i].code);
            snprintf(out->near_name[i], sizeof out->near_name[i], "%s", near[i].name);
        }
        return;
    }
    if (s_phase == ROOM_OPEN) {
        const int left = room_seconds();
        out->state = SFEX_ROOM_MET;
        out->ready = room_ready();
        out->he_is = room_he_is() == ROOM_READY;
        out->ping = room_ping();
        if (left) snprintf(out->text, sizeof out->text, "The match starts in %d", left);
        else snprintf(out->text, sizeof out->text, "%s", s_is_host && !s_menu ? "First, go to MODE SELECT" : out->ready ? "Waiting for your rival" : out->he_is ? "Your rival is READY. And you?" : "Press READY to play");
        return;
    }
    out->state = SFEX_ROOM_PREPARES;
    if (s_phase == SENDING || (s_phase == RECEIVING && sfex_link_percent())) snprintf(out->text, sizeof out->text, "Preparing the match %d%%", sfex_link_percent());
    else snprintf(out->text, sizeof out->text, "%s", s_phase == AT_MENU && !s_menu ? "Go to MODE SELECT to start" : "It starts in a moment");
}
int sfex_net_status(char* out, size_t cap)
{
    GekkoNetworkStats n = { 0 };
    if (s_phase != PLAYING) return 0;
    gekko_network_stats(s_session, !s_handle, &n);
    snprintf(out, cap, "Ping %.0f ms  Delay %d  Rollback %d", n.avg_ping, s_delay, s_lately);
    s_lately = 0;
    return 1;
}
int sfex_net_ready(int yes)
{
    if (s_phase != ROOM_OPEN || room_state() != ROOM_FOUND || (yes && s_is_host && !s_menu)) return 0;
    room_is(yes, 0);
    return 1;
}
int sfex_net_take_menu(void) { const int yes = s_open_menu; s_open_menu = 0; return yes; }
void sfex_net_leave(void) { if (s_phase != OFF) s_leave = 1; }
static int leaves(void)
{
    if (!s_leave) return 0;
    if (s_phase > ROOM_OPEN) match_over("Netplay: you left the match");
    else sfex_net_stop(NULL);
    return 1;
}
void sfex_net_tick(void)
{
    if (leaves()) return;
    if (s_phase == PLAYING) playing();
    else connecting();
}
double sfex_net_pace(void)
{
    if (s_phase != PLAYING) return 1.0;
    const double ahead = gekko_frames_ahead(s_session);
    return ahead < 0.15 ? 1.0 : ahead > 3.0 ? 1.03 : 1.0 + ahead * 0.01;
}

/* El primer punto entre dos bloques despues de un fin de cuadro. */
static int due(void) { return s_phase == PLAYING && (s_save != NOTHING || s_load != NOTHING || (g_sfex_resimulating && !s_replaying)); }
static void at_edge(CPUState* cpu, uint32_t pc, int (*can_resume)(uint32_t))
{
    (void)can_resume;
    if (s_save != NOTHING) {
        CPUState at = *cpu;
        at.pc = pc;
        const int f = s_save;
        s_save = NOTHING;
        if (!sfex_moment_save((uint32_t)(f + 1), &at, s_sum_to)) { match_over("Netplay stopped: out of memory"); return; }
    }
    if (s_load != NOTHING) {
        const int f = s_load;
        s_load = NOTHING;
        if (!sfex_moment_load((uint32_t)(f + 1), cpu)) { match_over("Netplay stopped: a frame could not be restored"); return; }
        give();
        if (!s_replaying) sfex_state_wake();
        psx_scheduler_resume_at(cpu->pc);                    /* no vuelve */
    }
    if (g_sfex_resimulating && !s_replaying) sfex_moment_live();
}
