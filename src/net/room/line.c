/* Copyright (C) 2026 LetramChi and contributors. AGPL-3.0, with the terms of NOTICE.md */
/* line.c - see line.h */
#ifdef _WIN32
#define _CRT_RAND_S
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET SOCK;
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <unistd.h>
#define closesocket close
typedef int SOCK;
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "line.h"
#include "../monocypher/monocypher.c"

typedef union { struct sockaddr any; struct sockaddr_in four; struct sockaddr_in6 six; } ADDRESS;

static int to_address(const NETPLACE *p, ADDRESS *a)       /* its size */
{
    memset(a, 0, sizeof *a);
    if (p->six) {
        a->six.sin6_family = AF_INET6;
        a->six.sin6_port = htons(p->port);
        memcpy(&a->six.sin6_addr, p->ip, 16);
        return sizeof a->six;
    }
    a->four.sin_family = AF_INET;
    a->four.sin_port = htons(p->port);
    memcpy(&a->four.sin_addr, p->ip, 4);
    return sizeof a->four;
}
static void to_place(const ADDRESS *a, NETPLACE *p)
{
    memset(p, 0, sizeof *p);
    p->six = a->any.sa_family == AF_INET6;
    if (p->six) memcpy(p->ip, &a->six.sin6_addr, 16), p->port = ntohs(a->six.sin6_port);
    else memcpy(p->ip, &a->four.sin_addr, 4), p->port = ntohs(a->four.sin_port);
}

static long long a_door(int six, int port)
{
    SOCK s = socket(six ? AF_INET6 : AF_INET, SOCK_DGRAM, 0);
    NETPLACE any = { six };
    ADDRESS here;
    int size, yes = 1, room = 1 << 18;

    if ((long long)s == -1 || (long long)s == 0xFFFFFFFFLL) return -1;
#ifdef _WIN32
    {
        unsigned long no_wait = 1;
        ioctlsocket(s, FIONBIO, &no_wait);
        SetHandleInformation((HANDLE)s, HANDLE_FLAG_INHERIT, 0);
    }
#else
    fcntl(s, F_SETFL, O_NONBLOCK);
#endif
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, (const char *)&room, sizeof room);
    if (six) setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&yes, sizeof yes);
    else setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char *)&yes, sizeof yes);
    any.port = port;
    size = to_address(&any, &here);
    if (bind(s, &here.any, size)) { closesocket(s); return -1; }
    return (long long)s;
}

const char *line_open(DOORS *d, int port)
{
#ifdef _WIN32
    WSADATA w;
    if (WSAStartup(0x202, &w)) { d->four = d->six = -1; return "This PC has no network"; }
#endif
    d->six = -1;
    if ((d->four = a_door(0, port)) == -1) return "Another program is using the port";
    d->six = a_door(1, port);                   /* not every PC has the new ones */
    return 0;
}
void line_close(DOORS *d)
{
    if (d->four != -1) closesocket((SOCK)d->four);
    if (d->six != -1) closesocket((SOCK)d->six);
    d->four = d->six = -1;
}
int line_more(DOORS *d)                        /* one more port, of the old addresses only, whichever */
{
    d->six = -1;
    return (d->four = a_door(0, 0)) != -1;
}
int line_port(const DOORS *d, int six)
{
    ADDRESS a;
    NETPLACE p;
    socklen_t size = sizeof a;
    if ((six ? d->six : d->four) == -1 || getsockname((SOCK)(six ? d->six : d->four), &a.any, &size)) return 0;
    to_place(&a, &p);
    return p.port;
}

void line_send(const DOORS *d, const NETPLACE *to, const void *p, int n)
{
    long long s = to->six ? d->six : d->four;
    ADDRESS a;
    int size = to_address(to, &a);
    if (s != -1 && to->port) sendto((SOCK)s, p, n, 0, &a.any, size);
}

int line_receive(const DOORS *d, NETPLACE *from, void *p, int most)
{
    int i, n;

    for (i = 0; i < 2; i++) {
        long long s = i ? d->six : d->four;
        if (s == -1) continue;
        for (;;) {
            ADDRESS a;
            socklen_t size = sizeof a;
            n = recvfrom((SOCK)s, p, most, 0, &a.any, &size);
            if (n >= 0) { to_place(&a, from); return n; }
#ifdef _WIN32
            if (WSAGetLastError() == WSAECONNRESET || WSAGetLastError() == WSAEMSGSIZE || WSAGetLastError() == WSAENETRESET) continue;       /* of one that was sent: Windows says it here */
#endif
            break;
        }
    }
    return -1;
}

/* the one this PC would go out by. Nothing is sent: the system only looks at its ways */
int line_mine(int six, NETPLACE *to)
{
    NETPLACE away = { 0 };
    ADDRESS a;
    socklen_t size;
    SOCK s = socket(six ? AF_INET6 : AF_INET, SOCK_DGRAM, 0);
    int n, good = 0;

    if ((long long)s == -1 || (long long)s == 0xFFFFFFFFLL) return 0;
    place_read(six ? "[2606:4700:4700::1111]:53" : "1.1.1.1:53", &away);
    n = to_address(&away, &a);
    size = sizeof a;
    if (!connect(s, &a.any, n) && !getsockname(s, &a.any, &size)) to_place(&a, to), good = !six || !place_private(to);
    closesocket(s);
    return good;
}

/* ---- the addresses ---- */
int place_same(const NETPLACE *a, const NETPLACE *b) { return a->six == b->six && a->port == b->port && !memcmp(a->ip, b->ip, a->six ? 16 : 4); }

int place_private(const NETPLACE *p)
{
    const unsigned char *a = p->ip;
    if (p->six) return (a[0] & 0xFE) == 0xFC || (a[0] == 0xFE && (a[1] & 0xC0) == 0x80) || !a[0];
    return a[0] == 10 || a[0] == 127 || (a[0] == 172 && (a[1] & 0xF0) == 16) || (a[0] == 192 && a[1] == 168) || (a[0] == 169 && a[1] == 254);
}

int place_read(const char *s, NETPLACE *to)
{
    char ip[64];
    const char *c = strrchr(s, ':');
    int six = *s == '[', n = c ? (int)(c - s) - 2 * six : 0, port = c ? atoi(c + 1) : 0;

    memset(to, 0, sizeof *to);
    if (n <= 0 || n >= (int)sizeof ip || port < 1 || port > 65535) return 0;
    memcpy(ip, s + six, n), ip[n] = 0;
    to->six = six, to->port = port;
    return inet_pton(six ? AF_INET6 : AF_INET, ip, to->ip) == 1;
}
void place_write(const NETPLACE *p, char *s, int size)
{
    char ip[64] = "";
    inet_ntop(p->six ? AF_INET6 : AF_INET, (void *)p->ip, ip, sizeof ip);
    snprintf(s, size, p->six ? "[%s]:%d" : "%s:%d", ip, p->port);
}

/* ---- closed to others ---- */
int seal_random(void *to, int n)
{
#ifdef _WIN32
    unsigned char *p = to;
    while (n > 0) {
        unsigned int v;
        int k = n < 4 ? n : 4;
        if (rand_s(&v)) return 0;
        memcpy(p, &v, k), p += k, n -= k;
    }
    return 1;
#else
    return getrandom(to, n, 0) == n;
#endif
}

void seal_pair(unsigned char secret[32], unsigned char open[32]) { seal_random(secret, 32); crypto_x25519_public_key(open, secret); }

int seal_key(unsigned char key[32], const unsigned char mine[32], const unsigned char his[32], const unsigned char host[32], const unsigned char guest[32], const char *code)
{
    static const unsigned char none[32];
    unsigned char both[32], all[100] = "kofxi united line 1";
    int n = 20;

    crypto_x25519(both, mine, his);
    if (!crypto_verify32(both, none)) return 0;
    memcpy(all + n, host, 32), n += 32;
    memcpy(all + n, guest, 32), n += 32;
    while (*code && n < (int)sizeof all) all[n++] = *code++;
    crypto_blake2b_keyed(key, 32, both, 32, all, n);
    crypto_wipe(both, sizeof both);
    return 1;
}
void seal_code(unsigned char key[32], const char *code) { crypto_blake2b_keyed(key, 32, (const unsigned char *)"kofxi united room 1", 19, (const unsigned char *)code, strlen(code)); }
void seal_sign(unsigned char sign[16], const unsigned char key[32], const void *p, int n) { crypto_blake2b_keyed(sign, 16, key, 32, p, n); }
int seal_signed(const unsigned char sign[16], const unsigned char key[32], const void *p, int n)
{
    unsigned char good[16];
    seal_sign(good, key, p, n);
    return !crypto_verify16(good, sign);
}

void seal_start(SEAL *s, const unsigned char key[32], int host)
{
    memset(s, 0, sizeof *s);                    /* a key for each way: the same number never has the same one twice */
    crypto_blake2b_keyed(host ? s->out : s->in, 32, key, 32, (const unsigned char *)"to who joins", 12);
    crypto_blake2b_keyed(host ? s->in : s->out, 32, key, 32, (const unsigned char *)"to the host", 11);
    s->on = 1;
}
/* the number of the packet, 8 bytes; its proof, 16; and it */
int seal_close(SEAL *s, const void *p, int n, unsigned char *to)
{
    unsigned char once[24] = { 0 };
    int i;
    s->sent++;
    for (i = 0; i < 8; i++) once[i] = to[i] = s->sent >> 8 * i;
    crypto_aead_lock(to + SEAL_MORE, to + 8, s->out, once, 0, 0, p, n);
    return n + SEAL_MORE;
}
int seal_open(SEAL *s, const unsigned char *p, int n, unsigned char *to)
{
    unsigned char once[24] = { 0 };
    unsigned long long number = 0, back;
    int i;

    if (n < SEAL_MORE) return -1;
    for (i = 0; i < 8; i++) once[i] = p[i], number |= (unsigned long long)p[i] << 8 * i;
    if (!number) return -1;
    if (number <= s->last && ((back = s->last - number) >= 64 || s->before >> back & 1)) return -1;    /* it has been here, or it is too old */
    if (crypto_aead_unlock(to, p + 8, s->in, once, 0, 0, p + SEAL_MORE, n - SEAL_MORE)) return -1;
    if (number > s->last) {
        back = number - s->last;
        s->before = back >= 64 ? 1 : s->before << back | 1;
        s->last = number;
    } else s->before |= 1ULL << (s->last - number);
    return n - SEAL_MORE;
}
