/* sfex2p-port: see sfex_link.h.
 *
 * The port and the encryption belong to room/line.c. With a room, everything is sealed with the key the two made;
 * by IP (local network), open.
 *
 * Our own packets: "SFXN", type, data. Everything else that comes from the rival is GekkoNet's.
 *   HELLO    guest, every 200 ms: version and id
 *   REFUSE   host: why not
 *   WELCOME  host: yes, every time a HELLO arrives
 *   PIECE    host: total length, number, piece
 *   GOT      guest: how many pieces in a row it has, and which of the next 256
 *   PING/PONG  the host's time, back again. They also keep the way open in the router
 * The state (~1.5 MB) goes out at the speed each house's upload can take: it goes up little by little, down if
 * pieces are lost, and only the missing ones are repeated. */
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

#include "sfex_link.h"
#include "room/line.h"
#include "room/room.h"

#include <gekkonet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sfex_log.h"
#include "sfex_sdl.h"

enum { VERSION = 2, HELLO = 1, REFUSE, WELCOME, PIECE, GOT, PING, PONG };
enum { HEAD = 5, PIECE_BYTES = 1100, PACKET = 2048, MOST_BLOCK = 32 << 20, WINDOW = 256 };
enum { PINGS = 32, PING_EVERY = 50, PING_WAIT = 2000, HELLO_EVERY = 200, QUIET_MS = 12000 };

static DOORS s_doors = { -1, -1 };
static NETPLACE s_rival;
static SEAL s_seal;                      /* on = 0: open */
static int  s_is_host, s_have_peer, s_ready, s_failed;
static char s_id[SFEX_LINK_TEXT], s_error[SFEX_LINK_TEXT + 64], s_peer_text[80];
static uint64_t s_hello_at, s_heard_at;

static uint8_t* s_block;                 /* the one going out, or the one coming in */
static uint32_t s_len, s_have, s_next;   /* s_have: how many in a row the guest has; s_next: the first one not sent */
static uint8_t* s_seen;                  /* which pieces the guest has */
static uint64_t* s_sent_at;              /* host: when each one went out */
static uint64_t s_flow_at, s_round_at;
static double s_rate, s_tokens;          /* bytes per ms */
static uint32_t s_round_sent, s_round_again, s_again;
static int s_answer;                     /* guest: a GOT has to be sent */
static int s_ping[PINGS], s_pings;
static uint64_t s_ping_at, s_ready_at;
static int s_called;                     /* sfex_link_called */

/* For tests: SFEX_NET_LAG=ms one way, SFEX_NET_JITTER=ms, SFEX_NET_LOSS=% lost,
 * SFEX_NET_UPLOAD=KB/s of upload (what does not fit in a 200 ms queue is lost). */
typedef struct Late { struct Late* next; uint64_t at; int len; NETPLACE from; uint8_t data[]; } Late;
static Late* s_late;
static int s_lag, s_jitter, s_loss, s_upload;
static double s_queue;
static uint64_t s_queue_at;
static uint32_t s_dice = 0x2545F491u;
static uint32_t dice(void) { s_dice ^= s_dice << 13; s_dice ^= s_dice >> 17; return s_dice ^= s_dice << 5; }

const char* sfex_link_error(void) { return s_error; }
const char* sfex_link_peer(void) { return s_peer_text; }
static int fail(const char* why)
{
    snprintf(s_error, sizeof s_error, "%s", why);
    s_failed = 1;
    return 0;
}

static void send_raw(const void* data, int len)
{
    uint8_t closed[PACKET + SEAL_MORE];
    if (!s_have_peer || len > PACKET) return;
    if (s_upload) {
        const uint64_t now = SDL_GetTicks();
        s_queue -= (double)(now - s_queue_at) * s_upload;
        s_queue_at = now;
        if (s_queue < 0) s_queue = 0;
        if (s_queue + len > 200.0 * s_upload) return;
        s_queue += len;
    }
    if (s_seal.on) { len = seal_close(&s_seal, data, len, closed); data = closed; }
    line_send(&s_doors, &s_rival, data, len);
}
static void send_own(int type, const void* a, size_t an, const void* b, size_t bn)
{
    uint8_t p[PACKET] = { 'S', 'F', 'X', 'N', (uint8_t)type };
    if (HEAD + an + bn > sizeof p) return;
    if (an) memcpy(p + HEAD, a, an);
    if (bn) memcpy(p + HEAD + an, b, bn);
    send_raw(p, (int)(HEAD + an + bn));
}
static int is_own(const uint8_t* p, int n) { return n >= HEAD && !memcmp(p, "SFXN", 4); }

static uint32_t pieces(void) { return (s_len + PIECE_BYTES - 1u) / PIECE_BYTES; }
static uint32_t piece_len(uint32_t i) { return i + 1u < pieces() ? PIECE_BYTES : s_len - i * PIECE_BYTES; }

/* The id is "version execution disc" (sfex_net.c): which is the first one that differs. */
static const char* why_not(const char* mine, const char* his)
{
    static const char* const what[] = { "The two PCs have different versions of the port", "The two PCs have different versions of the port",
                                        "The two PCs have different discs" };
    for (int i = 0; i < 3; i++) {
        const size_t a = strcspn(mine, " "), b = strcspn(his, " ");
        if (a != b || memcmp(mine, his, a)) return what[i];
        mine += a + (mine[a] != 0);
        his += b + (his[b] != 0);
    }
    return "The two PCs are not the same";
}
static void set_peer(const NETPLACE* from)
{
    s_rival = *from;
    s_have_peer = 1;
    if (s_seal.on) snprintf(s_peer_text, sizeof s_peer_text, "rival");   /* their address is not written down */
    else place_write(from, s_peer_text, sizeof s_peer_text);
}

static void own(const uint8_t* p, int n, const NETPLACE* from)
{
    const int type = p[4];
    const uint8_t* const d = p + HEAD;
    n -= HEAD;
    if (s_is_host && type == HELLO && n >= 4 && n < 4 + SFEX_LINK_TEXT) {
        char id[SFEX_LINK_TEXT] = "";
        uint32_t version;
        if (s_ready && !place_same(from, &s_rival)) return;  /* there is already a rival */
        memcpy(&version, d, 4);
        memcpy(id, d + 4, (size_t)n - 4u);
        id[sizeof id - 1] = 0;
        const NETPLACE was = s_rival;
        const int had = s_have_peer;
        set_peer(from);
        if (version != VERSION || strcmp(id, s_id)) {
            const char* const why = version != VERSION ? "The two PCs have different versions of the port" : why_not(s_id, id);
            send_own(REFUSE, why, strlen(why) + 1u, NULL, 0);
            sfex_logf("net: rejected %s\n  here: %s\n  there: %s\n", s_peer_text, s_id, id);
            s_rival = was;
            s_have_peer = had;
            if (s_seal.on) fail(why);                        /* in a room no other one is going to arrive */
            return;
        }
        if (!s_ready) sfex_logf("net: %s arrived\n", s_peer_text);
        s_ready = 1;
        send_own(WELCOME, NULL, 0, NULL, 0);
    } else if (!s_is_host && type == REFUSE && n > 0) {
        char why[SFEX_LINK_TEXT] = "";
        memcpy(why, d, (size_t)n < sizeof why - 1u ? (size_t)n : sizeof why - 1u);
        fail(why);
    } else if (!s_is_host && type == WELCOME) {
        s_ready = 1;
    } else if (!s_is_host && type == PIECE && n > 8) {
        uint32_t len, i;
        memcpy(&len, d, 4);
        memcpy(&i, d + 4, 4);
        if (!s_block && len && len <= MOST_BLOCK) {
            s_len = len;
            s_block = malloc(len);
            s_seen = calloc(pieces() + WINDOW, 1);
        }
        if (s_block && s_seen && len == s_len && i < pieces() && (uint32_t)n - 8u == piece_len(i) && !s_seen[i]) {
            memcpy(s_block + i * PIECE_BYTES, d + 8, piece_len(i));
            s_seen[i] = 1;
            while (s_have < pieces() && s_seen[s_have]) s_have++;
        }
        s_answer = 1;
    } else if (s_is_host && type == GOT && n == 4 + WINDOW / 8) {
        uint32_t got;
        memcpy(&got, d, 4);
        if (!s_block || got > pieces()) return;
        while (s_have < got) s_seen[s_have++] = 1;
        for (uint32_t i = 0; i < WINDOW && got + i < pieces(); i++)
            if (d[4 + i / 8] >> (i & 7) & 1) s_seen[got + i] = 1;
        while (s_have < pieces() && s_seen[s_have]) s_have++;
    } else if (type == PING && n == 4) {
        send_own(PONG, d, 4, NULL, 0);
    } else if (type == PONG && n == 4) {
        uint32_t sent;
        memcpy(&sent, d, 4);
        s_ping[s_pings++ % PINGS] = (int)((uint32_t)SDL_GetTicks() - sent);
    }
}

int sfex_link_ping(void)
{
    int v[PINGS];
    const int n = s_pings < PINGS ? s_pings : PINGS;
    if (!n) return -1;
    memcpy(v, s_ping, sizeof v);
    for (int i = 1; i < n; i++)
        for (int k = i; k > 0 && v[k - 1] > v[k]; k--) { const int t = v[k]; v[k] = v[k - 1]; v[k - 1] = t; }
    return v[n / 2];
}

/* Reads what arrived. Our own is handled here; GekkoNet's goes to `other`. */
typedef void (*Other)(const uint8_t* p, int n);
static void handle(const uint8_t* p, int n, const NETPLACE* from, Other other)
{
    uint8_t clear[PACKET];
    if (s_seal.on) {
        const int size = n;
        if (n > PACKET || (n = seal_open(&s_seal, p, n, clear)) < 0) {
            const int called = room_calls(p, size);
            if (called) s_called = called;
            return;
        }
        p = clear;
        s_rival = *from;                 /* it is them: if their router changed their address, we follow it */
    }
    if (!s_have_peer || place_same(from, &s_rival)) s_heard_at = SDL_GetTicks();
    if (is_own(p, n)) own(p, n, from);
    else if (other && s_have_peer && place_same(from, &s_rival)) other(p, n);
}
static void receive(Other other)
{
    uint8_t p[PACKET + SEAL_MORE];
    NETPLACE from;
    if (s_doors.four == -1) return;
    for (int i = 0; i < 4096; i++) {
        const int n = line_receive(&s_doors, &from, p, sizeof p);
        if (n < 0) break;
        if (!s_lag && !s_jitter && !s_loss) { handle(p, n, &from, other); continue; }
        if ((int)(dice() % 100u) < s_loss) continue;
        Late* const l = malloc(sizeof *l + (size_t)n);
        if (!l) continue;
        l->at = SDL_GetTicks() + (uint64_t)s_lag + (s_jitter ? dice() % (uint32_t)s_jitter : 0u);
        l->len = n;
        l->from = from;
        memcpy(l->data, p, (size_t)n);
        Late** to = &s_late;
        while (*to && (*to)->at <= l->at) to = &(*to)->next;
        l->next = *to;
        *to = l;
    }
    while (s_late && s_late->at <= SDL_GetTicks()) {
        Late* const l = s_late;
        s_late = l->next;
        handle(l->data, l->len, &l->from, other);
        free(l);
    }
}

static int number(const char* name) { const char* const v = getenv(name); return v ? atoi(v) : 0; }
static void start(const char* id, int is_host)
{
    s_error[0] = 0;
    snprintf(s_id, sizeof s_id, "%s", id);
    s_is_host = is_host;
    s_lag = number("SFEX_NET_LAG");
    s_jitter = number("SFEX_NET_JITTER");
    s_loss = number("SFEX_NET_LOSS");
    s_upload = number("SFEX_NET_UPLOAD");
    s_dice ^= (uint32_t)SDL_GetPerformanceCounter() | 1u;
    s_heard_at = SDL_GetTicks();
}
int sfex_link_open(const char* peer, uint16_t port, const char* id)
{
    sfex_link_close();
    start(id, !peer);
    if (line_open(&s_doors, s_is_host ? port : 0)) return fail("The network port is in use");    /* the guest, anyone: there can be two on one PC */
    if (peer) {
        char name[128];
        struct addrinfo want = { 0 }, *found = NULL;
        NETPLACE to = { 0 };
        snprintf(name, sizeof name, "%s", peer);
        char* const colon = strrchr(name, ':');
        if (colon) { *colon = 0; port = (uint16_t)atoi(colon + 1); }
        want.ai_family = AF_INET;
        want.ai_socktype = SOCK_DGRAM;
        if (getaddrinfo(name, NULL, &want, &found) || !found) return fail("That address does not exist");
        memcpy(to.ip, &((const struct sockaddr_in*)(const void*)found->ai_addr)->sin_addr, 4);
        freeaddrinfo(found);
        to.port = port;
        set_peer(&to);
    }
    return 1;
}
void sfex_link_take(const NETLINE* l, const char* id)
{
    sfex_link_close();
    start(id, l->host);
    s_doors = l->doors;
    seal_start(&s_seal, l->key, l->host);
    set_peer(&l->to);
}
int sfex_link_give(NETLINE* l)
{
    if (!s_seal.on || s_doors.four == -1) return 0;
    memset(l, 0, sizeof *l);
    l->doors = s_doors;
    l->to = s_rival;
    l->host = s_is_host;
    s_doors.four = s_doors.six = -1;
    sfex_link_close();
    return 1;
}
int sfex_link_called(void) { return s_called; }
unsigned sfex_link_quiet(void) { const uint64_t now = SDL_GetTicks(); return now > s_heard_at ? (unsigned)(now - s_heard_at) : 0u; }
void sfex_link_close(void)
{
    if (s_doors.four != -1 || s_doors.six != -1) line_close(&s_doors);
    while (s_late) { Late* const l = s_late; s_late = l->next; free(l); }
    free(s_block);
    free(s_seen);
    free(s_sent_at);
    s_block = s_seen = NULL;
    s_sent_at = NULL;
    memset(&s_seal, 0, sizeof s_seal);
    s_len = s_have = s_next = 0;
    s_have_peer = s_ready = s_failed = s_answer = 0;
    s_hello_at = s_ping_at = s_ready_at = 0;
    s_pings = s_called = 0;
}

static void send_piece(uint32_t i, uint64_t now)
{
    const uint32_t head[2] = { s_len, i };
    send_own(PIECE, head, sizeof head, s_block + i * PIECE_BYTES, piece_len(i));
    s_sent_at[i] = now;
    s_tokens -= PIECE_BYTES;
    s_round_sent++;
}
static void push_pieces(void)
{
    if (!s_is_host || !s_block || s_have == pieces()) return;
    const uint64_t now = SDL_GetTicks();
    const int ping = sfex_link_ping() < 0 ? 100 : sfex_link_ping();
    const uint64_t again = (uint64_t)ping + (uint64_t)ping / 2u + 60u;
    if (now - s_round_at >= (uint64_t)ping + 30u) {      /* one round trip: adjust the speed */
        if (s_round_sent) s_rate *= s_round_again * 7u > s_round_sent ? 0.7 : 1.25;
        s_rate = s_rate < 40 ? 40 : s_rate > 8000 ? 8000 : s_rate;
        s_round_at = now;
        s_round_sent = s_round_again = 0;
    }
    s_tokens += (double)(now - s_flow_at) * s_rate;
    s_flow_at = now;
    if (s_tokens > 40 * s_rate) s_tokens = 40 * s_rate;  /* no bursts of more than 40 ms */
    for (uint32_t i = s_have; i < s_next && s_tokens > 0; i++)
        if (!s_seen[i] && now - s_sent_at[i] >= again) { send_piece(i, now); s_round_again++; s_again++; }
    while (s_next < pieces() && s_next < s_have + WINDOW && s_tokens > 0) send_piece(s_next++, now);
}
static void answer(void)
{
    uint8_t got[4 + WINDOW / 8] = { 0 };
    if (!s_answer) return;
    s_answer = 0;
    memcpy(got, &s_have, 4);
    for (uint32_t i = 0; i < WINDOW && s_have + i < pieces(); i++) if (s_seen[s_have + i]) got[4 + i / 8] |= (uint8_t)(1u << (i & 7));
    send_own(GOT, got, sizeof got, NULL, 0);
}
int sfex_link_poll(void)
{
    const uint64_t now = SDL_GetTicks();
    receive(NULL);
    if (s_failed) return -1;
    if (!s_is_host && !s_ready && now - s_hello_at >= HELLO_EVERY) {
        const uint32_t version = VERSION;
        s_hello_at = now;
        send_own(HELLO, &version, 4, s_id, strlen(s_id) + 1u);
    }
    answer();
    if (s_ready && now - s_ping_at >= PING_EVERY) {
        const uint32_t hour = (uint32_t)now;
        s_ping_at = now;
        send_own(PING, &hour, 4, NULL, 0);
    }
    push_pieces();
    if ((s_ready || s_seal.on) && now - s_heard_at > QUIET_MS && now >= s_heard_at) { fail("The other player left"); return -1; }
    if (s_is_host && s_ready && s_pings < 8) {           /* half a second, to know the ping */
        if (!s_ready_at) s_ready_at = now;
        if (now - s_ready_at < PING_WAIT) return 0;
    }
    return s_ready;
}

void sfex_link_send(const uint8_t* data, size_t len)
{
    s_block = len && len <= MOST_BLOCK ? malloc(len) : NULL;
    s_len = (uint32_t)len;
    s_seen = calloc(pieces() + WINDOW, 1);
    s_sent_at = calloc(pieces(), sizeof *s_sent_at);
    if (!s_block || !s_seen || !s_sent_at) { fail("Out of memory"); return; }
    memcpy(s_block, data, len);
    s_have = s_next = s_again = s_round_sent = s_round_again = 0;
    s_flow_at = s_round_at = SDL_GetTicks();
    s_rate = 400;                                        /* ~3 Mbit/s to start with */
    s_tokens = 0;
}
int sfex_link_sent(void) { return s_is_host && s_block && s_have == pieces(); }
int sfex_link_received(uint8_t** data, size_t* len)
{
    if (s_is_host || !s_block || !s_seen || s_have != pieces()) return 0;
    *data = malloc(s_len);
    if (!*data) return 0;
    memcpy(*data, s_block, s_len);
    *len = s_len;
    return 1;
}
int sfex_link_percent(void) { return s_block ? (int)((uint64_t)s_have * 100u / pieces()) : 0; }

/* --- GekkoNet ----------------------------------------------------------------------------------- */
enum { MOST_RESULTS = 1024 };
static GekkoNetResult* s_result[MOST_RESULTS];
static int s_results;

static void keep(const uint8_t* p, int n)
{
    if (s_results == MOST_RESULTS) return;
    GekkoNetResult* const r = malloc(sizeof *r);
    if (!r) return;
    r->addr.size = (unsigned)strlen(s_peer_text);
    r->addr.data = malloc(r->addr.size);
    r->data = malloc((size_t)n + 1u);
    r->data_len = (unsigned)n;
    if (!r->addr.data || !r->data) { free(r->addr.data); free(r->data); free(r); return; }
    memcpy(r->addr.data, s_peer_text, r->addr.size);
    memcpy(r->data, p, (size_t)n);
    s_result[s_results++] = r;
}
static void gekko_send(GekkoNetAddress* to, const char* data, int len) { (void)to; send_raw(data, len); }
static GekkoNetResult** gekko_receive(int* count)
{
    s_results = 0;
    receive(keep);
    answer();                            /* the last GOT may have been lost */
    *count = s_results;
    return s_result;
}
void* sfex_link_adapter(void)
{
    static GekkoNetAdapter a = { gekko_send, gekko_receive, free };
    return &a;
}
