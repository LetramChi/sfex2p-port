/* Copyright (C) 2026 LetramChi and contributors. AGPL-3.0, with the terms of NOTICE.md */
/* meet.c - see meet.h.
 *
 * A PC behind a router does not know the address others see. Two servers of internet that only say that (STUN, RFC 5389) are asked, from the same port the match will use; the router
 * keeps that way open while something goes through it. If the two see the same port, any other PC can use it as well. The code server gives those addresses to the other player,
 * and both send at once: each router sees that its own PC has asked first, and lets the answer in. */
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <winhttp.h>
#else
#include <netdb.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "meet.h"
#include "router.h"

#define SERVER "https://sfex2p.versusfcl.workers.dev"          /* another one: SFEX_MATCH_SERVER */
#define MANY 8

static double clock_ms(void)
{
#ifdef _WIN32
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t), QueryPerformanceFrequency(&f);
    return t.QuadPart * 1000.0 / f.QuadPart;
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
#endif
}

/* ---- what is done in a thread ---- */
enum { WORKS, DONE, LEFT };                     /* LEFT: nobody waits for it any more */
typedef struct {
    int state, post, status, found;             /* status: 0, there was no answer */
    char path[120], body[900], answer[1600];
    NETPLACE names[2];                             /* path is empty: the two servers' addresses are looked for */
} JOB;

static void a_name(const char *at, NETPLACE *to)
{
    char name[100], *c;
    struct addrinfo how = { 0 }, *who = 0;

    snprintf(name, sizeof name, "%s", at);
    if (!(c = strrchr(name, ':'))) return;
    *c++ = 0;
    how.ai_family = AF_INET, how.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(name, 0, &how, &who) || !who) return;
    to->six = 0, to->port = atoi(c);
    memcpy(to->ip, &((struct sockaddr_in *)who->ai_addr)->sin_addr, 4);
    freeaddrinfo(who);
}

#ifdef _WIN32
static void http(JOB *j, const char *server)
{
    static HMODULE lib;
#define USES(name) __typeof__(name) *p##name = (void *)GetProcAddress(lib, #name)
    if (!lib) lib = LoadLibraryA("winhttp.dll");
    if (!lib) return;
    USES(WinHttpOpen); USES(WinHttpConnect); USES(WinHttpOpenRequest); USES(WinHttpSetTimeouts); USES(WinHttpSendRequest);
    USES(WinHttpReceiveResponse); USES(WinHttpQueryHeaders); USES(WinHttpReadData); USES(WinHttpCloseHandle);
    wchar_t host[120], path[120];
    HINTERNET all, at = 0, ask = 0;
    DWORD status = 0, size = sizeof status, got;
    int safe = !strncmp(server, "https://", 8), n = 0, port = safe ? 443 : 80;
    char name[120], *c;

    snprintf(name, sizeof name, "%s", strstr(server, "://") ? strstr(server, "://") + 3 : server);
    if ((c = strchr(name, ':'))) *c = 0, port = atoi(c + 1);
    MultiByteToWideChar(CP_UTF8, 0, name, -1, host, 120);
    MultiByteToWideChar(CP_UTF8, 0, j->path, -1, path, 120);
    if (!pWinHttpOpen || !(all = pWinHttpOpen(L"sfex2plus", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, 0, 0, 0))) return;
    pWinHttpSetTimeouts(all, 5000, 5000, 5000, 5000);
    if ((at = pWinHttpConnect(all, host, port, 0)) &&
        (ask = pWinHttpOpenRequest(at, j->post ? L"POST" : L"GET", path, 0, 0, 0, safe ? WINHTTP_FLAG_SECURE : 0)) &&
        pWinHttpSendRequest(ask, j->post ? L"Content-Type: application/x-www-form-urlencoded\r\n" : 0, j->post ? (DWORD)-1 : 0, j->post ? j->body : 0, j->post ? strlen(j->body) : 0,
                            j->post ? strlen(j->body) : 0, 0) && pWinHttpReceiveResponse(ask, 0)) {
        pWinHttpQueryHeaders(ask, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, 0, &status, &size, 0);
        while (n < (int)sizeof j->answer - 1 && pWinHttpReadData(ask, j->answer + n, sizeof j->answer - 1 - n, &got) && got) n += got;
        j->answer[n] = 0;
        j->status = status;
    }
    if (ask) pWinHttpCloseHandle(ask);
    if (at) pWinHttpCloseHandle(at);
    pWinHttpCloseHandle(all);
}
#else
static void http(JOB *j, const char *server)    /* tests, with a server in this PC: http only */
{
    char name[120], port[8] = "80", s[1400], *c;
    struct addrinfo how = { 0 }, *who = 0;
    struct timeval most = { 5, 0 };
    int k, n = 0, got;

    if (strncmp(server, "http://", 7)) return;
    snprintf(name, sizeof name, "%s", server + 7);
    if ((c = strchr(name, ':'))) *c = 0, snprintf(port, sizeof port, "%s", c + 1);
    how.ai_family = AF_INET, how.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(name, port, &how, &who) || !who) return;
    k = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(k, SOL_SOCKET, SO_RCVTIMEO, &most, sizeof most);
    if (!connect(k, who->ai_addr, who->ai_addrlen)) {
        got = snprintf(s, sizeof s, "%s %s HTTP/1.0\r\nHost: %s\r\nContent-Type: application/x-www-form-urlencoded\r\nContent-Length: %d\r\n\r\n%s", j->post ? "POST" : "GET", j->path, name,
                       j->post ? (int)strlen(j->body) : 0, j->post ? j->body : "");
        if (write(k, s, got) == got) {
            while (n < (int)sizeof s - 1 && (got = read(k, s + n, sizeof s - 1 - n)) > 0) n += got;
            s[n] = 0;
            if (sscanf(s, "HTTP/%*s %d", &j->status) == 1 && (c = strstr(s, "\r\n\r\n"))) snprintf(j->answer, sizeof j->answer, "%s", c + 4);
        }
    }
    close(k);
    freeaddrinfo(who);
}
#endif

const char *meet_server(void) { const char *s = getenv("SFEX_MATCH_SERVER"); return s && *s ? s : SERVER; }

static void works(JOB *j)
{
    if (*j->path) http(j, meet_server());
    else {
        const char *other = getenv("SFEX_STUN");       /* tests: "address:port,address:port" */
        char both[200], *c;
        snprintf(both, sizeof both, "%s", other ? other : "stun.cloudflare.com:3478,stun.l.google.com:19302");
        if ((c = strchr(both, ','))) *c = 0, a_name(c + 1, &j->names[1]);
        a_name(both, &j->names[0]);
    }
    if (__atomic_exchange_n(&j->state, DONE, __ATOMIC_ACQ_REL) == LEFT) free(j);
}
#ifdef _WIN32
static DWORD WINAPI thread(void *j) { works(j); return 0; }
#else
static void *thread(void *j) { works(j); return 0; }
#endif

static JOB *begins(int post, const char *path, const char *body)
{
    JOB *j = calloc(1, sizeof *j);
    int good;

    if (!j) return 0;
    j->post = post;
    snprintf(j->path, sizeof j->path, "%s", path);
    snprintf(j->body, sizeof j->body, "%s", body);
    {
#ifdef _WIN32
        HANDLE t = CreateThread(0, 1 << 18, thread, j, STACK_SIZE_PARAM_IS_A_RESERVATION, 0);
        if ((good = t != 0)) CloseHandle(t);
#else
        pthread_t t;
        if ((good = !pthread_create(&t, 0, thread, j))) pthread_detach(t);
#endif
    }
    if (!good) free(j), j = 0;
    return j;
}
static void leave(JOB **j)
{
    if (*j && __atomic_exchange_n(&(*j)->state, LEFT, __ATOMIC_ACQ_REL) == DONE) free(*j);
    *j = 0;
}
static int ended(const JOB *j) { return __atomic_load_n(&j->state, __ATOMIC_ACQUIRE) == DONE; }

/* ---- the state ---- */
static int state, hosts, asks;                  /* asks: what the job is for */
enum { FOR_ROOM = 1, FOR_NEWS };
static const DOORS *doors;
static JOB *job, *names;
static char code[8], token[40], me[80], version[70];
static NETPLACE there[MANY];
static int there_n;
static struct { NETPLACE server, seen; unsigned char id[12]; int there, has; double sent; } mirror[2];
static double began, asked;
static int status;                              /* of the server's last answer */
static double came_at;                          /* since when there is somebody */
static char gone[200], came[200];               /* who came and has left, and who is there: how the server says them */
static int slow;                                /* the server did not answer: how many times */
static int fails;                               /* it answered that it cannot (5xx, or 429: too much asked): how many times */

static const char *value(const char *text, const char *name, char *to, int room)        /* of the lines "name=value" */
{
    int n = strlen(name), k = 0;
    const char *p = text;
    *to = 0;
    while (p && strncmp(p, name, n)) p = strchr(p, '\n') ? strchr(p, '\n') + 1 : 0;
    if (p && p[n] == '=') for (p += n + 1; *p && *p != '\n' && *p != '\r' && k < room - 1; ) to[k++] = *p++;
    to[k] = 0;
    return to;
}
static void coded(char *to, int room, const char *from)         /* for a form */
{
    int n = 0;
    for (; *from && n < room - 4; from++)
        if ((*from >= 'a' && *from <= 'z') || (*from >= 'A' && *from <= 'Z') || (*from >= '0' && *from <= '9')) to[n++] = *from;
        else n += sprintf(to + n, "%%%02X", (unsigned char)*from & 0x80 ? '?' : (unsigned char)*from);          /* a name goes whole between the two: this one nobody reads */
    to[n] = 0;
}

void meet_look(const DOORS *d)
{
    leave(&job), leave(&names);
    doors = d;
    state = MEET_OFF, there_n = slow = fails = status = 0, *code = *token = *gone = *came = 0;
    memset(mirror, 0, sizeof mirror);
    began = clock_ms(), asked = 0;
    names = begins(0, "", "");
}
static void who(const char *name, const char *v)
{
    coded(me, sizeof me, name);
    coded(version, sizeof version, v);
    asked = 0;
    state = MEET_ASKS;
}
void meet_host(const char *name, const char *v) { hosts = 1; who(name, v); }
void meet_join(const char *c, const char *name, const char *v) { hosts = 0; snprintf(code, sizeof code, "%s", c); who(name, v); }

void meet_rests(int yes, const DOORS *d)
{
    if (yes) { leave(&job), leave(&names); doors = 0; return; }
    doors = d;
    asked = 0, slow = fails = 0;
}

void meet_lives(void)
{
    char s[100];
    if (job && ended(job)) leave(&job);
    if (job || !hosts || !*token || clock_ms() - asked < 45000) return;
    asked = clock_ms(), asks = FOR_NEWS;
    snprintf(s, sizeof s, "/v1/poll?code=%s&token=%s", code, token);
    job = begins(0, s, "");
}

/* the server says the same of who has left until it has been told: only another answer is somebody new */
void meet_again(void)
{
    if (!hosts || state != MEET_FOUND) return;
    strcpy(gone, came), *came = 0;
    state = MEET_OPEN, there_n = 0;
}
static int is_new(const char *answer)
{
    char lan[90], pub[90], v6[90];
    value(answer, "lan", lan, sizeof lan), value(answer, "pub", pub, sizeof pub), value(answer, "v6", v6, sizeof v6);
    snprintf(came, sizeof came, "%.60s|%.60s|%.60s", lan, pub, v6);
    if (*gone && !strcmp(came, gone)) return 0;
    *gone = 0;
    if (state != MEET_FOUND) came_at = clock_ms();
    return 1;
}

/* ---- how this PC is seen ---- */
static void look(double now)
{
    int i;

    if (names && ended(names)) {
        for (i = 0; i < 2; i++) if (names->names[i].port) mirror[i].server = names->names[i], mirror[i].there = 1, seal_random(mirror[i].id, 12);
        leave(&names);
    }
    for (i = 0; i < 2; i++) {
        unsigned char ask[20] = { 0, 1, 0, 0, 0x21, 0x12, 0xA4, 0x42 };
        if (!mirror[i].there || now - mirror[i].sent < (mirror[i].has ? 15000 : 400)) continue;       /* and later, so that the router keeps the way open */
        mirror[i].sent = now;
        memcpy(ask + 8, mirror[i].id, 12);
        line_send(doors, &mirror[i].server, ask, sizeof ask);
    }
}
int meet_packet(const void *data, int n)
{
    const unsigned char *p = data;
    int i, k, size, kind, have = 0;

    if (n < 20 || p[0] != 1 || p[1] != 1 || p[4] != 0x21 || p[5] != 0x12 || p[6] != 0xA4 || p[7] != 0x42) return 0;
    for (i = 0; i < 2; i++) if (mirror[i].there && !memcmp(p + 8, mirror[i].id, 12)) break;
    if (i == 2) return 1;
    for (k = 20; k + 4 <= n; k += 4 + ((size + 3) & ~3)) {
        kind = p[k] << 8 | p[k + 1], size = p[k + 2] << 8 | p[k + 3];
        if (k + 4 + size > n) break;
        if ((kind != 0x20 && (kind != 1 || have)) || size < 8 || p[k + 5] != 1) continue;
        mirror[i].seen.six = 0;
        mirror[i].seen.port = (p[k + 6] << 8 | p[k + 7]) ^ (kind == 0x20 ? 0x2112 : 0);
        for (have = 0; have < 4; have++) mirror[i].seen.ip[have] = p[k + 8 + have] ^ (kind == 0x20 ? p[4 + have] : 0);
        mirror[i].has = 1;
    }
    return 1;
}
int meet_fails(void) { return fails; }
int meet_strict(void) { return mirror[0].has && mirror[1].has && !place_same(&mirror[0].seen, &mirror[1].seen); }

/* the form with how to reach this PC */
static void form(char *to, int room)
{
    char s[80], all[300] = "";
    NETPLACE p, two[3];
    int i, k, n = 0;

#define ADD(name, place) (place_write(place, s, sizeof s), snprintf(all + strlen(all), sizeof all - strlen(all), "%s", name), coded(all + strlen(all), sizeof all - strlen(all), s))
    if (line_mine(0, &p) && (p.port = line_port(doors, 0))) ADD("&lan=", &p);
    /* from outside: the port that the router has opened, and those that the two servers have seen. The code server takes two */
    if (router_there(&p) == 1) {
        if (!p.ip[0] && (mirror[0].has || mirror[1].has)) memcpy(p.ip, mirror[!mirror[0].has].seen.ip, 4);
        if (p.ip[0]) two[n++] = p;
    }
    for (i = 0; i < 2; i++) if (mirror[i].has) {
        for (k = 0; k < n && !place_same(&two[k], &mirror[i].seen); k++) {}
        if (k == n) two[n++] = mirror[i].seen;
    }
    for (i = 0; i < n && i < 2; i++) ADD(i ? "%2C" : "&pub=", &two[i]);
    if (line_mine(1, &p) && (p.port = line_port(doors, 1))) ADD("&v6=", &p);
    snprintf(to, room, "name=%s&ver=%s%s&nat=%s", me, version, all, meet_strict() ? "strict" : mirror[0].has && mirror[1].has ? "open" : "unknown");
}

static void reads_places(const char *answer)
{
    static const char *const kinds[] = { "lan", "v6", "pub" };
    NETPLACE now[MANY];
    char s[300], *p, *q;
    int i, n = 0;

    for (i = 0; i < 3; i++) for (value(answer, kinds[i], s, sizeof s), p = s; *p && n < MANY; p = q) {
        if ((q = strchr(p, ','))) *q++ = 0; else q = p + strlen(p);
        if (place_read(p, &now[n])) n++;
    }
    memcpy(there, now, sizeof now);
    there_n = n;
}

int meet_frame(void)
{
    double now = clock_ms();
    char s[1000], t[60];
    int seen = mirror[0].has && mirror[1].has;

    if (!doors) return MEET_OFF;
    look(now);
    if (state == MEET_OFF || state >= MEET_NO_NET) return state;
    if (job && ended(job)) {
        const char *a = job->answer;
        value(a, "error", t, sizeof t);
        status = job->status;
        if (!job->status) { if (++slow >= (*token || !hosts ? 5 : 2)) state = MEET_NO_NET; }
        else if (job->status >= 500 || job->status == 429) {    /* not of internet, nor of the code: again, and a room that is open waits for a minute */
            if (++fails >= (*token ? 12 : 4)) state = MEET_BROKEN;
        } else if (*t || job->status != 200) state = !strcmp(t, "version") ? MEET_VERSION : !strcmp(t, "busy") && !hosts ? MEET_FULL : hosts ? MEET_BROKEN : !strcmp(t, "not_found") ? MEET_NO_ROOM : MEET_BROKEN;
        else {
            slow = fails = 0;
            if (hosts && asks == FOR_ROOM) {
                value(a, "token", token, sizeof token), value(a, "code", code, sizeof code);
                state = strlen(code) == 6 && *token ? MEET_OPEN : MEET_NO_NET;
            } else if (!hosts) reads_places(a), state = MEET_FOUND;
            else if (!strcmp(value(a, "state", t, sizeof t), "matched")) { if (is_new(a)) reads_places(a), state = MEET_FOUND; }
            else *gone = 0;
        }
        leave(&job);
        asked = now;
    }
    if (job || state >= MEET_NO_NET) return state;
    if (state == MEET_ASKS && (seen || now - began > 2500) && (router_there(0) || now - began > 2000) && now - asked > (fails ? fails * 1000 : slow ? 1000 : 0)) {
        if (!hosts) sprintf(t, "code=%s&", code); else *t = 0;
        strcpy(s, t);
        form(s + strlen(s), sizeof s - strlen(s));
        asks = FOR_ROOM;
        job = begins(1, hosts ? "/v1/host" : "/v1/join", s);
    } else if (hosts && state >= MEET_OPEN && now - asked > (fails ? 5000 : now - came_at > 15000 && state == MEET_FOUND ? 20000 : now - began < 120000 || state == MEET_FOUND ? 1000 : 3000)) {      /* less often when it has waited for long */
        snprintf(s, sizeof s, "/v1/poll?code=%s&token=%s", code, token);
        if (*gone) strcat(s, "&gone="), coded(s + strlen(s), sizeof s - strlen(s), gone);
        asks = FOR_NEWS;
        job = begins(0, s, "");
    }
    return state;
}

void meet_says(char *s, int size)
{
    static const char *const names_of[] = { "not asked", "asking", "open", "found", "no internet", "no such room", "full", "another version", "it fails" };
    NETPLACE p;
    int i, n[3] = { 0 };

    for (i = 0; i < there_n; i++) n[there[i].six ? 2 : place_private(&there[i]) ? 0 : 1]++;
    snprintf(s, size, "code server: %s (%d); router: %s; IPv6: %s; its port: %s; the other one: %d near, %d by IPv4, %d by IPv6", names_of[state], status,
             !mirror[0].has && !mirror[1].has ? "it could not be asked" : !(mirror[0].has && mirror[1].has) ? "only one answer" : meet_strict() ? "STRICT" : "ordinary",
             doors && line_mine(1, &p) ? "yes" : "no", router_says(), n[0], n[1], n[2]);
}
const char *meet_token(void) { return token; }
const char *meet_code(void) { return hosts && *token ? code : ""; }
int meet_places(const NETPLACE **to) { *to = there; return state == MEET_FOUND ? there_n : 0; }

void meet_close(void)
{
    char s[100];
    JOB *j;

    leave(&job), leave(&names);
    if (hosts && *token) {
        snprintf(s, sizeof s, "code=%s&token=%s", code, token);
        j = begins(1, "/v1/close", s);
        leave(&j);
    }
    *token = 0, state = MEET_OFF, doors = 0;
}
