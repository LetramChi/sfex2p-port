/* sfex2p-port: ver sfex_link.h.
 *
 * Paquetes propios: "SFXN", tipo, datos. Todo lo demas que llega del rival es de GekkoNet.
 *   HELLO    invitado, cada 200 ms: version e id
 *   REFUSE   anfitrion: por que no
 *   WELCOME  anfitrion: si, cada vez que llega un HELLO
 *   PIECE    anfitrion: largo total, numero, pedazo
 *   GOT      invitado: cuantos pedazos seguidos tiene
 * Los pedazos salen de a tandas y se repiten desde el ultimo confirmado si no hay respuesta. */
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef int socklen_t;
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int SOCKET;
#define INVALID_SOCKET (-1)
#define closesocket close
#endif

#include "sfex_link.h"

#include <gekkonet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sfex_log.h"
#include "sfex_sdl.h"

enum { VERSION = 1, HELLO = 1, REFUSE, WELCOME, PIECE, GOT, PING, PONG };
enum { HEAD = 5, PIECE_BYTES = 1100, BATCH = 48, PACKET = 2048, MOST_BLOCK = 32 << 20 };
#define HELLO_EVERY 200u
#define AGAIN_AFTER 40u

static SOCKET s_socket = INVALID_SOCKET;
static struct sockaddr_in s_rival;
static int  s_is_host, s_have_peer, s_ready, s_failed;
static char s_id[SFEX_LINK_TEXT], s_error[SFEX_LINK_TEXT + 64], s_peer_text[64];
static uint64_t s_hello_at;

static uint8_t* s_block;                 /* el que sale, o el que llega */
static uint32_t s_len, s_acked, s_next, s_have;
static uint8_t* s_seen;                  /* invitado: que pedazos llegaron */
static uint64_t s_ack_at;

/* Para pruebas: SFEX_NET_LAG=ms de ida, SFEX_NET_JITTER=ms, SFEX_NET_LOSS=% que se pierde. */
typedef struct Late { struct Late* next; uint64_t at; int len; uint8_t data[]; } Late;
static Late* s_late;
static int s_lag, s_jitter, s_loss;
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
    if (s_have_peer) sendto(s_socket, (const char*)data, len, 0, (const struct sockaddr*)&s_rival, sizeof s_rival);
}
static void send_own(int type, const void* a, size_t an, const void* b, size_t bn)
{
    uint8_t p[PACKET] = { 'S', 'F', 'X', 'N', (uint8_t)type };
    if (HEAD + an + bn > sizeof p) return;
    if (an) memcpy(p + HEAD, a, an);
    if (bn) memcpy(p + HEAD + an, b, bn);
    send_raw(p, (int)(HEAD + an + bn));
}
enum { PINGS = 32, PING_EVERY = 50, PING_WAIT = 2000 };
static int s_ping[PINGS], s_pings;
static uint64_t s_ping_at, s_ready_at;
static int is_own(const uint8_t* p, int n) { return n >= HEAD && !memcmp(p, "SFXN", 4); }

static uint32_t pieces(void) { return (s_len + PIECE_BYTES - 1u) / PIECE_BYTES; }
static uint32_t piece_len(uint32_t i) { return i + 1u < pieces() ? PIECE_BYTES : s_len - i * PIECE_BYTES; }

static void set_peer(const struct sockaddr_in* from)
{
    char ip[48] = "";
    s_rival = *from;
    s_have_peer = 1;
    inet_ntop(AF_INET, &from->sin_addr, ip, sizeof ip);
    snprintf(s_peer_text, sizeof s_peer_text, "%s:%u", ip, (unsigned)ntohs(from->sin_port));
}
static int from_peer(const struct sockaddr_in* a) { return a->sin_addr.s_addr == s_rival.sin_addr.s_addr && a->sin_port == s_rival.sin_port; }

static void own(const uint8_t* p, int n, const struct sockaddr_in* from)
{
    const int type = p[4];
    const uint8_t* const d = p + HEAD;
    n -= HEAD;
    if (s_is_host && type == HELLO && n >= 4 && n < 4 + SFEX_LINK_TEXT) {
        char id[SFEX_LINK_TEXT] = "";
        uint32_t version;
        if (s_ready && !from_peer(from)) return;             /* ya hay rival */
        memcpy(&version, d, 4);
        memcpy(id, d + 4, (size_t)n - 4u);
        const struct sockaddr_in was = s_rival;
        const int had = s_have_peer;
        set_peer(from);
        if (version != VERSION || strcmp(id, s_id)) {
            static const char why[] = "The other PC has a different version, disc or options";
            send_own(REFUSE, why, sizeof why, NULL, 0);
            sfex_logf("red: rechazado %s\n  aca: %s\n  alla: %s\n", s_peer_text, s_id, id);
            s_rival = was;
            s_have_peer = had;
            return;
        }
        if (!s_ready) sfex_logf("red: llego %s\n", s_peer_text);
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
            s_seen = calloc(pieces(), 1);
        }
        if (s_block && s_seen && len == s_len && i < pieces() && (uint32_t)n - 8u == piece_len(i) && !s_seen[i]) {
            memcpy(s_block + i * PIECE_BYTES, d + 8, piece_len(i));
            s_seen[i] = 1;
            while (s_have < pieces() && s_seen[s_have]) s_have++;
        }
        send_own(GOT, &s_have, 4, NULL, 0);
    } else if (s_is_host && type == GOT && n == 4) {
        uint32_t got;
        memcpy(&got, d, 4);
        if (s_block && got <= pieces() && got > s_acked) { s_acked = got; s_ack_at = SDL_GetTicks(); }
    } else if (!s_is_host && type == PING && n == 4) {
        send_own(PONG, d, 4, NULL, 0);
    } else if (s_is_host && type == PONG && n == 4) {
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

/* Lee lo que llego. Lo propio se atiende aca; lo de GekkoNet va a `other`. */
typedef void (*Other)(const uint8_t* p, int n);
static void handle(const uint8_t* p, int n, const struct sockaddr_in* from, Other other)
{
    if (is_own(p, n)) own(p, n, from);
    else if (other && s_have_peer && from_peer(from)) other(p, n);
}
static void receive(Other other)
{
    uint8_t p[PACKET];
    struct sockaddr_in from;
    if (s_socket == INVALID_SOCKET) return;
    for (int i = 0; i < 4096; i++) {
        socklen_t size = sizeof from;
        const int n = (int)recvfrom(s_socket, (char*)p, sizeof p, 0, (struct sockaddr*)&from, &size);
        if (n < 0) {
#ifdef _WIN32
            if (WSAGetLastError() == WSAECONNRESET) continue;   /* el rival todavia no abrio su puerto */
#endif
            break;
        }
        if (!s_lag && !s_jitter && !s_loss) { handle(p, n, &from, other); continue; }
        if ((int)(dice() % 100u) < s_loss) continue;
        Late* const l = malloc(sizeof *l + sizeof from + (size_t)n);
        if (!l) continue;
        l->at = SDL_GetTicks() + (uint64_t)s_lag + (s_jitter ? dice() % (uint32_t)s_jitter : 0u);
        l->len = n;
        memcpy(l->data, &from, sizeof from);
        memcpy(l->data + sizeof from, p, (size_t)n);
        Late** to = &s_late;
        while (*to && (*to)->at <= l->at) to = &(*to)->next;
        l->next = *to;
        *to = l;
    }
    while (s_late && s_late->at <= SDL_GetTicks()) {
        Late* const l = s_late;
        s_late = l->next;
        memcpy(&from, l->data, sizeof from);
        handle(l->data + sizeof from, l->len, &from, other);
        free(l);
    }
}

int sfex_link_open(const char* peer, uint16_t port, const char* id)
{
    struct sockaddr_in here = { 0 };
    sfex_link_close();
    s_error[0] = 0;
#ifdef _WIN32
    WSADATA w;
    if (WSAStartup(MAKEWORD(2, 2), &w)) return fail("Windows networking is not available");
#endif
    snprintf(s_id, sizeof s_id, "%s", id);
    s_is_host = !peer;
    s_socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_socket == INVALID_SOCKET) return fail("Cannot open a network socket");
    here.sin_family = AF_INET;
    here.sin_addr.s_addr = htonl(INADDR_ANY);
    here.sin_port = htons(s_is_host ? port : 0);            /* el invitado, cualquiera: pueden ser dos en un PC */
    if (bind(s_socket, (const struct sockaddr*)&here, sizeof here)) return fail("The network port is in use");
    int room = 4 << 20;
    setsockopt(s_socket, SOL_SOCKET, SO_RCVBUF, (const char*)&room, sizeof room);
    setsockopt(s_socket, SOL_SOCKET, SO_SNDBUF, (const char*)&room, sizeof room);
#ifdef _WIN32
    u_long now = 1;
    ioctlsocket(s_socket, FIONBIO, &now);
#else
    fcntl(s_socket, F_SETFL, fcntl(s_socket, F_GETFL, 0) | O_NONBLOCK);
#endif
    if (peer) {
        char name[128];
        struct addrinfo want = { 0 }, *found = NULL;
        snprintf(name, sizeof name, "%s", peer);
        char* const colon = strrchr(name, ':');
        if (colon) { *colon = 0; port = (uint16_t)atoi(colon + 1); }
        want.ai_family = AF_INET;
        want.ai_socktype = SOCK_DGRAM;
        if (getaddrinfo(name, NULL, &want, &found) || !found) return fail("That address does not exist");
        struct sockaddr_in to = *(const struct sockaddr_in*)(const void*)found->ai_addr;
        freeaddrinfo(found);
        to.sin_port = htons(port);
        set_peer(&to);
    }
    const char *lag = getenv("SFEX_NET_LAG"), *jitter = getenv("SFEX_NET_JITTER"), *loss = getenv("SFEX_NET_LOSS");
    s_lag = lag ? atoi(lag) : 0;
    s_jitter = jitter ? atoi(jitter) : 0;
    s_loss = loss ? atoi(loss) : 0;
    s_dice ^= (uint32_t)SDL_GetPerformanceCounter() | 1u;
    return 1;
}
void sfex_link_close(void)
{
    if (s_socket != INVALID_SOCKET) {
        closesocket(s_socket);
        s_socket = INVALID_SOCKET;
#ifdef _WIN32
        WSACleanup();
#endif
    }
    while (s_late) { Late* const l = s_late; s_late = l->next; free(l); }
    free(s_block);
    free(s_seen);
    s_block = s_seen = NULL;
    s_len = s_acked = s_next = s_have = 0;
    s_have_peer = s_ready = s_failed = 0;
    s_hello_at = s_ping_at = s_ready_at = 0;
    s_pings = 0;
}

static void push_pieces(void)
{
    if (!s_is_host || !s_block || s_acked == pieces()) return;
    const uint64_t now = SDL_GetTicks();
    if (s_next < s_acked) s_next = s_acked;
    if (s_next > s_acked && now - s_ack_at > AGAIN_AFTER + 2u * (uint32_t)s_lag) { s_next = s_acked; s_ack_at = now; }
    for (int i = 0; i < BATCH && s_next < pieces() && s_next < s_acked + 512u; i++, s_next++) {
        const uint32_t head[2] = { s_len, s_next };
        send_own(PIECE, head, sizeof head, s_block + s_next * PIECE_BYTES, piece_len(s_next));
    }
}
int sfex_link_poll(void)
{
    receive(NULL);
    if (s_failed) return -1;
    if (!s_is_host && !s_ready && SDL_GetTicks() - s_hello_at >= HELLO_EVERY) {
        const uint32_t version = VERSION;
        s_hello_at = SDL_GetTicks();
        send_own(HELLO, &version, 4, s_id, strlen(s_id) + 1u);
    }
    if (s_is_host && s_ready && SDL_GetTicks() - s_ping_at >= PING_EVERY) {
        const uint32_t now = (uint32_t)SDL_GetTicks();
        s_ping_at = SDL_GetTicks();
        send_own(PING, &now, 4, NULL, 0);
    }
    push_pieces();
    if (s_is_host && s_ready && s_pings < 8) {           /* medio segundo, para saber el ping */
        if (!s_ready_at) s_ready_at = SDL_GetTicks();
        if (SDL_GetTicks() - s_ready_at < PING_WAIT) return 0;
    }
    return s_ready;
}

void sfex_link_send(const uint8_t* data, size_t len)
{
    s_block = malloc(len);
    if (!s_block || len > MOST_BLOCK) { fail("Out of memory"); return; }
    memcpy(s_block, data, len);
    s_len = (uint32_t)len;
    s_acked = s_next = 0;
    s_ack_at = SDL_GetTicks();
}
int sfex_link_sent(void) { return s_is_host && s_block && s_acked == pieces(); }
int sfex_link_received(uint8_t** data, size_t* len)
{
    if (s_is_host || !s_block || !s_seen || s_have != pieces()) return 0;
    *data = malloc(s_len);
    if (!*data) return 0;
    memcpy(*data, s_block, s_len);
    *len = s_len;
    return 1;
}
int sfex_link_percent(void) { return s_block ? (int)((uint64_t)(s_is_host ? s_acked : s_have) * 100u / pieces()) : 0; }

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
    receive(keep);                       /* el ultimo GOT se pudo perder: tambien se atiende */
    *count = s_results;
    return s_result;
}
void* sfex_link_adapter(void)
{
    static GekkoNetAdapter a = { gekko_send, gekko_receive, free };
    return &a;
}
