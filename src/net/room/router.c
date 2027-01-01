/* Copyright (C) 2026 LetramChi and contributors. AGPL-3.0, with the terms of NOTICE.md */
/* router.c - see router.h
 *
 * NAT-PMP (RFC 6886) is a packet to the router; UPnP, a shout in the network, a page of the router that says where to ask, and a letter in XML. Both are asked at once. What a router
 * says is not believed: only one of this network is talked to, what it sends has a limit of size and of time, and numbers are looked at before they are used. */
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET SOCK;
#define NOT_YET (WSAGetLastError() == WSAEWOULDBLOCK)
#else
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#define closesocket close
#define NOT_YET (errno == EINPROGRESS || errno == EAGAIN)
typedef int SOCK;
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "release.h"
#include "router.h"

#ifndef LONG                            /* the tests say a short one */
#define LONG 7200                       /* how long it is asked for, in seconds. At half of it, it is asked for again: a session of many hours does not lose it */
#endif
#define PAGE 65536
int router_may = 1;

enum { WORKS, DONE, LEFT };             /* LEFT: the game does not want it any more */
enum { NONE, BY_PMP, BY_UPNP };
typedef struct {
    int users;                          /* the game and the thread: the last one frees it */
    int state, port, by, outer, known;  /* outer: the port outside; known: its address is */
    int refused;                        /* it answered, and did not want to */
    int lease;                          /* for how long it opened it, in seconds; 0: for ever */
    unsigned char gate[4], ip[4];       /* the router, and its address outside */
    unsigned char mine[4];
    char host[40], path[300], service[100];
    int http;
} DOOR;
static DOOR *door;
static int renewed;

static double clock_s(void)
{
#ifdef _WIN32
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t), QueryPerformanceFrequency(&f);
    return (double)t.QuadPart / f.QuadPart;
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
#endif
}

/* ---- sockets ---- */
static int bad(SOCK s) { return (long long)s == -1 || (long long)s == 0xFFFFFFFFLL; }
static SOCK a_socket(int kind)
{
    SOCK s = socket(AF_INET, kind, 0);
    if (bad(s)) return s;
#ifdef _WIN32
    { unsigned long yes = 1; ioctlsocket(s, FIONBIO, &yes); }
#else
    fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
#endif
    return s;
}
static struct sockaddr_in at(const unsigned char ip[4], int port)
{
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET, a.sin_port = htons(port), memcpy(&a.sin_addr, ip, 4);
    return a;
}
static int waits(SOCK s, int to_write, double until)
{
    fd_set set;
    double left = until - clock_s();
    struct timeval t;
    if (left <= 0) return 0;
    t.tv_sec = (long)left, t.tv_usec = (long)((left - (long)left) * 1e6);
    FD_ZERO(&set);
    FD_SET(s, &set);
    return select((int)s + 1, to_write ? 0 : &set, to_write ? &set : 0, 0, &t) > 0;
}
static int in_house(const unsigned char ip[4])
{
    NETPLACE p = { 0 };
    memcpy(p.ip, ip, 4);
    return place_private(&p) && ip[0] != 127;
}
static int of_internet(const unsigned char ip[4])      /* 100.64 to 100.127 are of the company: another router is after this one */
{
    NETPLACE p = { 0 };
    memcpy(p.ip, ip, 4);
    return !place_private(&p) && ip[0] && ip[0] < 224 && !(ip[0] == 100 && (ip[1] & 0xC0) == 64);
}
static int reads_ip(const char *s, unsigned char ip[4])
{
    unsigned a, b, c, d;
    char more;
    if (sscanf(s, "%3u.%3u.%3u.%3u%c", &a, &b, &c, &d, &more) != 4 || a > 255 || b > 255 || c > 255 || d > 255) return 0;
    ip[0] = a, ip[1] = b, ip[2] = c, ip[3] = d;
    return 1;
}

static void find_gate(DOOR *d)          /* where what is not of this network goes; if it is not known, the first address of it */
{
    memcpy(d->gate, d->mine, 4), d->gate[3] = 1;
#ifdef _WIN32
    {
        HMODULE lib = LoadLibraryA("iphlpapi.dll");
        DWORD (WINAPI *best)(DWORD, DWORD, DWORD *) = lib ? (void *)GetProcAddress(lib, "GetBestRoute") : 0;
        DWORD row[14], to = 0x01010101;                 /* 1.1.1.1; the next hop is the fourth */
        if (best && !best(to, 0, row) && in_house((unsigned char *)&row[3])) memcpy(d->gate, &row[3], 4);
        if (lib) FreeLibrary(lib);
    }
#else
    {
        FILE *f = fopen("/proc/net/route", "r");
        char s[300];
        unsigned to, gate;
        while (f && fgets(s, sizeof s, f)) if (sscanf(s, "%*s %x %x", &to, &gate) == 2 && !to && gate) { memcpy(d->gate, &gate, 4); break; }
        if (f) fclose(f);
    }
#endif
}

/* ---- NAT-PMP ---- */
static void pmp_asks(DOOR *d, SOCK s, int seconds)         /* if it is open, for the same port outside */
{
    struct sockaddr_in to = at(d->gate, 5351);
    unsigned char p[12] = { 0, 1, 0, 0, d->port >> 8, d->port, 0, 0, seconds >> 24, seconds >> 16, seconds >> 8, seconds };
    int out = d->outer ? d->outer : d->port;
    if (seconds) p[6] = out >> 8, p[7] = out;
    sendto(s, (char *)p, 12, 0, (struct sockaddr *)&to, sizeof to);
    p[1] = 0;
    if (seconds) sendto(s, (char *)p, 2, 0, (struct sockaddr *)&to, sizeof to);         /* and its address */
}
static void pmp_hears(DOOR *d, SOCK s)
{
    unsigned char p[32];
    struct sockaddr_in from;
    socklen_t size = sizeof from;
    int n = recvfrom(s, (char *)p, sizeof p, 0, (struct sockaddr *)&from, &size);
    if (n < 12 || memcmp(&from.sin_addr, d->gate, 4) || p[0]) return;
    if (p[2] | p[3]) { d->refused = 1; return; }
    if (p[1] == 128) memcpy(d->ip, p + 8, 4), d->known = 1;
    if (p[1] == 129 && n >= 16 && (p[8] << 8 | p[9]) == d->port && (p[10] | p[11]))
        d->by = BY_PMP, d->outer = p[10] << 8 | p[11], d->lease = p[12] & 0x80 ? LONG : p[12] << 24 | p[13] << 16 | p[14] << 8 | p[15];
}

/* ---- UPnP ---- */
static void shouts(DOOR *d, SOCK s)
{
    static const unsigned char all[4] = { 239, 255, 255, 250 };
    struct sockaddr_in to = at(all, 1900);
    char q[300];
    int i, n;
    setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, (char *)d->mine, 4);
    for (i = 1; i <= 2; i++) {
        n = sprintf(q, "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:%d\r\n\r\n", i);
        sendto(s, q, n, 0, (struct sockaddr *)&to, sizeof to);
    }
}
/* "http://192.168.1.1:5000/x.xml": only of this network, and by number */
static int reads_url(const char *s, int n, unsigned char ip[4], int *port, char *path, int room)
{
    char host[64];
    int k = 0;
    if (n < 8 || strncmp(s, "http://", 7)) return 0;
    for (s += 7, n -= 7; n && *s != '/' && *s != ':' && k < 20; s++, n--) host[k++] = *s;
    host[k] = 0;
    if (!reads_ip(host, ip) || !in_house(ip)) return 0;
    *port = 80;
    if (n && *s == ':') for (*port = 0, s++, n--; n && *s >= '0' && *s <= '9' && *port < 65536; s++, n--) *port = *port * 10 + *s - '0';
    if (*port < 1 || *port > 65535 || (n && *s != '/') || n >= room) return 0;
    if (n) memcpy(path, s, n), path[n] = 0; else strcpy(path, "/");
    for (k = 0; path[k]; k++) if ((unsigned char)path[k] <= ' ') return 0;
    return 1;
}
static int low(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static const char *has(const char *s, const char *what)        /* large and small letters are the same */
{
    for (; *s; s++) {
        int i = 0;
        while (what[i] && low(s[i]) == low(what[i])) i++;
        if (!what[i]) return s;
    }
    return 0;
}
static int hears_one(DOOR *d, SOCK s, char *path, int room)
{
    char p[2048];
    const char *a;
    unsigned char ip[4];
    struct sockaddr_in from;
    socklen_t size = sizeof from;
    int n = recvfrom(s, p, sizeof p - 1, 0, (struct sockaddr *)&from, &size), port;
    if (n <= 0) return 0;
    p[n] = 0;
    if (!(a = has(p, "\nlocation:"))) return 0;
    for (a += 10; *a == ' '; a++) {}
    if (!reads_url(a, strcspn(a, "\r\n"), ip, &port, path, room) || memcmp(ip, &from.sin_addr, 4)) return 0;
    memcpy(d->gate, ip, 4), d->http = port;
    return 1;
}
/* a page of the router: its number, 200; 0, none. The answer without its head, in to (PAGE) */
static int asks_page(DOOR *d, const char *post, const char *path, const char *action, char *to)
{
    char head[900];
    struct sockaddr_in a = at(d->gate, d->http);
    double until = clock_s() + 1.5;
    SOCK s = a_socket(SOCK_STREAM);
    int n, k, part, all = 0, status = 0, long_is = -1;
    char *b;
    const char *c;

    *to = 0;
    if (bad(s)) return 0;
    n = snprintf(head, sizeof head, "%s %s HTTP/1.0\r\nHost: %d.%d.%d.%d:%d\r\nConnection: close\r\n", post ? "POST" : "GET", path, d->gate[0], d->gate[1], d->gate[2], d->gate[3], d->http);
    if (post) n += snprintf(head + n, sizeof head - n, "Content-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"%s#%s\"\r\nContent-Length: %d\r\n", d->service, action, (int)strlen(post));
    if (n + 3 > (int)sizeof head) { closesocket(s); return 0; }
    n += sprintf(head + n, "\r\n");
    if (connect(s, (struct sockaddr *)&a, sizeof a) && !NOT_YET) { closesocket(s); return 0; }
    for (part = 0; part < (post ? 2 : 1); part++) {
        const char *p = part ? post : head;
        int size = part ? (int)strlen(post) : n;
        while (size > 0 && waits(s, 1, until)) {
            if ((k = send(s, p, size, 0)) <= 0) { if (k < 0 && NOT_YET) continue; break; }
            p += k, size -= k;
        }
        if (size) { closesocket(s); return 0; }
    }
    while (all < PAGE - 1 && waits(s, 0, until) && (k = recv(s, to + all, PAGE - 1 - all, 0)) > 0) {
        to[all += k] = 0;
        if ((b = strstr(to, "\r\n\r\n"))) {             /* some do not hang up */
            if (long_is < 0) { *b = 0, c = has(to, "\ncontent-length:"), *b = '\r', long_is = c ? atoi(c + 16) : PAGE; }
            if (all - (b + 4 - to) >= long_is) break;
        }
    }
    closesocket(s);
    if (sscanf(to, "HTTP/%*s %d", &status) != 1 || !(b = strstr(to, "\r\n\r\n"))) { *to = 0; return 0; }
    memmove(to, b + 4, strlen(b + 4) + 1);
    return status;
}
static int value(const char *xml, const char *name, char *to, int room)
{
    char tag[60];
    const char *a, *b;
    snprintf(tag, sizeof tag, "<%s>", name);
    if (!(a = strstr(xml, tag)) || !(b = strchr(a += strlen(tag), '<')) || b - a >= room) { *to = 0; return 0; }
    memcpy(to, a, b - a), to[b - a] = 0;
    return 1;
}
static int letter(DOOR *d, const char *action, const char *with, char *page)            /* what UPnP says of it: 200, or its error */
{
    char post[1500], s[12];
    int is;
    snprintf(post, sizeof post, "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body>"
             "<u:%s xmlns:u=\"%s\">%s</u:%s></s:Body></s:Envelope>\r\n", action, d->service, with, action);
    is = asks_page(d, post, d->path, action, page);
    return is == 200 ? 200 : value(page, "errorCode", s, sizeof s) ? atoi(s) : is;
}
static int maps(DOOR *d, int outer, int lease, char *page)
{
    char s[600];
    snprintf(s, sizeof s, "<NewRemoteHost></NewRemoteHost><NewExternalPort>%d</NewExternalPort><NewProtocol>UDP</NewProtocol><NewInternalPort>%d</NewInternalPort>"
             "<NewInternalClient>%d.%d.%d.%d</NewInternalClient><NewEnabled>1</NewEnabled><NewPortMappingDescription>" ROOM_ROUTER "</NewPortMappingDescription><NewLeaseDuration>%d</NewLeaseDuration>",
             outer, d->port, d->mine[0], d->mine[1], d->mine[2], d->mine[3], lease);
    return letter(d, "AddPortMapping", s, page);
}
static void upnp(DOOR *d, const char *where, char *page)
{
    static const char *const kinds[] = { "urn:schemas-upnp-org:service:WANIPConnection:", "urn:schemas-upnp-org:service:WANPPPConnection:" };
    const char *a = 0;
    char s[1000], url[300];
    unsigned char ip[4];
    int i, is = 0, port, lease = LONG;

    if (asks_page(d, 0, where, 0, page) != 200) return;
    for (i = 0; i < 2 && !a; i++) a = strstr(page, kinds[i]);
    if (!a || (int)strcspn(a, "<") >= (int)sizeof d->service) return;
    snprintf(d->service, sizeof d->service, "%.*s", (int)strcspn(a, "<"), a);
    for (i = 0; d->service[i]; i++) if (d->service[i] <= ' ' || strchr("\"<>&", d->service[i])) return;
    if (!value(a, "controlURL", url, sizeof url)) return;
    if (!strncmp(url, "http://", 7)) {
        if (!reads_url(url, strlen(url), ip, &port, d->path, sizeof d->path) || memcmp(ip, d->gate, 4)) return;
        d->http = port;
    } else {
        for (i = 0; url[i]; i++) if ((unsigned char)url[i] <= ' ') return;
        snprintf(d->path, sizeof d->path, "%s%.290s", *url == '/' ? "" : "/", url);
    }
    for (i = 0; i < 4 && is != 200; i++) {              /* the same port outside; if somebody else has it, one of the next */
        is = maps(d, d->port + i, lease, page);
        if (is == 725 && lease) lease = 0, i--;         /* this router only knows for ever */
        else if (is == 200) d->by = BY_UPNP, d->outer = d->port + i, d->lease = lease;
        else if (is != 718) break;
    }
    if (!d->by) { d->refused = 1; return; }
    if (letter(d, "GetExternalIPAddress", "", page) == 200 && value(page, "NewExternalIPAddress", s, 20) && reads_ip(s, ip)) memcpy(d->ip, ip, 4), d->known = 1;
}

/* ---- the threads ---- */
static void lets(DOOR *d) { if (!__atomic_sub_fetch(&d->users, 1, __ATOMIC_ACQ_REL)) free(d); }
static void shuts(DOOR *d)
{
    if (d->by == BY_PMP) {
        SOCK s = a_socket(SOCK_DGRAM);
        if (!bad(s)) pmp_asks(d, s, 0), waits(s, 0, clock_s() + 0.2), closesocket(s);
    } else if (d->by == BY_UPNP) {
        char s[200], *page = malloc(PAGE);
        snprintf(s, sizeof s, "<NewRemoteHost></NewRemoteHost><NewExternalPort>%d</NewExternalPort><NewProtocol>UDP</NewProtocol>", d->outer);
        if (page) letter(d, "DeletePortMapping", s, page);
        free(page);
    }
}
static void opens(DOOR *d)
{
    char where[300], *page = malloc(PAGE);
    NETPLACE here;
    SOCK pmp, up;
    double from = clock_s();
    int found = 0, i;

    if (!page || !line_mine(0, &here) || !in_house(here.ip)) { free(page); return; }    /* without a router there is nothing to open */
    memcpy(d->mine, here.ip, 4);
    find_gate(d);
    pmp = a_socket(SOCK_DGRAM), up = a_socket(SOCK_DGRAM);
    if (!bad(pmp) && !bad(up)) for (i = 0; i < 4 && !d->by && !found; i++) {
        double until = from + 0.3 * (i + 1);
        if (!d->refused) pmp_asks(d, pmp, LONG);
        if (i < 2) shouts(d, up);
        while (clock_s() < until && !d->by && !found) {
            if (waits(pmp, 0, clock_s() + 0.01)) pmp_hears(d, pmp);
            if (waits(up, 0, clock_s() + 0.01)) found = hears_one(d, up, where, sizeof where);
        }
    }
    if (d->by == BY_PMP) while (!d->known && waits(pmp, 0, clock_s() + 0.2)) pmp_hears(d, pmp);
    if (!bad(pmp)) closesocket(pmp);
    if (!bad(up)) closesocket(up);
    if (!d->by && found) d->refused = 0, upnp(d, where, page);
    free(page);
}
/* Asked for again. The others read the door meanwhile, so it is done in a copy. 0: the router did not say yes */
static int again(const DOOR *d)
{
    DOOR c = *d;
    int is = 0;

    if (d->by == BY_UPNP) {
        char *page = malloc(PAGE);
        is = page && maps(&c, c.outer, LONG, page) == 200;
        free(page);
    } else {
        SOCK s = a_socket(SOCK_DGRAM);
        if (bad(s)) return 0;
        c.by = NONE;
        for (int i = 0; i < 3 && !c.by; i++) {
            double until = clock_s() + 0.5;
            pmp_asks(&c, s, LONG);
            while (!c.by && waits(s, 0, until)) pmp_hears(&c, s);
        }
        closesocket(s);
        is = c.by && c.outer == d->outer;       /* another port would be of no use: the other player has this one */
    }
    return is;
}
static void rests(void)
{
#ifdef _WIN32
    Sleep(200);
#else
    struct timespec t = { 0, 200000000 };
    nanosleep(&t, 0);
#endif
}
static int left(const DOOR *d) { return __atomic_load_n(&d->state, __ATOMIC_ACQUIRE) == LEFT; }
/* Until it is shut, this thread asks for it again at half of its time; if the router does not answer, once a minute */
static void works(DOOR *d)
{
    double next;

    opens(d);
    next = clock_s() + d->lease / 2.0;
    if (__atomic_exchange_n(&d->state, DONE, __ATOMIC_ACQ_REL) == LEFT) shuts(d);      /* nobody waited for it */
    else if (d->by && d->lease) while (rests(), !left(d)) if (clock_s() >= next) {
        int is = again(d);
        double wait = d->lease / 2.0;
        if (left(d)) { shuts(d); break; }       /* it was shut meanwhile, and this has opened it */
        if (is) __atomic_add_fetch(&renewed, 1, __ATOMIC_RELAXED);
        next = clock_s() + (is || wait < 60 ? wait : 60);
    }
    lets(d);
}
static void ends(DOOR *d) { shuts(d), lets(d); }

#ifdef _WIN32
static DWORD WINAPI to_open(void *d) { works(d); return 0; }
static DWORD WINAPI to_shut(void *d) { ends(d); return 0; }
static int thread(DWORD (WINAPI *what)(void *), DOOR *d)
{
    HANDLE t = CreateThread(0, 1 << 18, what, d, STACK_SIZE_PARAM_IS_A_RESERVATION, 0);
    if (t) CloseHandle(t);
    return t != 0;
}
#else
static void *to_open(void *d) { works(d); return 0; }
static void *to_shut(void *d) { ends(d); return 0; }
static int thread(void *(*what)(void *), DOOR *d)
{
    pthread_t t;
    if (pthread_create(&t, 0, what, d)) return 0;
    pthread_detach(t);
    return 1;
}
#endif

static void at_exit(void)               /* the program ends with it open: the threads would not have time */
{
    if (door && __atomic_exchange_n(&door->state, LEFT, __ATOMIC_ACQ_REL) == DONE) shuts(door);
}

void router_close(void)
{
    DOOR *d = door;
    door = 0;
    if (!d) return;
    if (__atomic_exchange_n(&d->state, LEFT, __ATOMIC_ACQ_REL) != DONE || !d->by || !thread(to_shut, d)) lets(d);       /* if it is being opened, that thread shuts it */
}

void router_open(int port)
{
    static int ready;

    router_close();
    if (!router_may || port <= 0 || !(door = calloc(1, sizeof *door))) return;
    if (!ready) ready = 1, atexit(at_exit);
    door->port = port, door->users = 2;
    if (!thread(to_open, door)) free(door), door = 0;
}

int router_there(NETPLACE *to)
{
    if (!door) return -1;
    if (__atomic_load_n(&door->state, __ATOMIC_ACQUIRE) != DONE) return 0;
    if (!door->by || (door->known && !of_internet(door->ip))) return -1;
    if (to) {
        memset(to, 0, sizeof *to);
        to->port = door->outer;
        if (door->known) memcpy(to->ip, door->ip, 4);
    }
    return 1;
}

int router_renewed(void) { return __atomic_load_n(&renewed, __ATOMIC_RELAXED); }

const char *router_says(void)
{
    if (!door) return "not asked";
    if (__atomic_load_n(&door->state, __ATOMIC_ACQUIRE) != DONE) return "being asked";
    if (!door->by) return door->refused ? "it does not want to" : "it does not know how";
    if (door->known && !of_internet(door->ip)) return "open, but there is another router after it";
    return door->by == BY_PMP ? "open, by NAT-PMP" : "open, by UPnP";
}
