/* Copyright (C) 2026 LetramChi and contributors. AGPL-3.0, with the terms of NOTICE.md */
/* room.c - see room.h. The menu's part of the netplay: two players find each other, see who the other one is and how far, and count three seconds.
 * The match has its own greeting (sfex_link.c), at the same port and with the same key.
 *
 * In one network: who looks asks all of it, and each room answers. By internet the code server says where the other one is (meet.c). Then it is the same: who has the code calls,
 * the room answers, and from there on each packet is signed with a key that only the two have. The code never goes out of the network. Every packet is a NOTE. */
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "release.h"
#include "line.h"
#include "meet.h"
#include "room.h"

const char room_letters[] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";         /* without 0 and O, 1 and I */
#define FEW 8                           /* rooms of a network that are listed */
#define LOST 5000                       /* ms without a word */
#define VERSION ROOM_GAME RELEASE        /* for the code server, that other programs use too */

/* LOOK who is there?  HERE a room  CALL let me in  YES come in  PING, PONG  GO now  BYE  OPEN nothing: for the router to let the other one's in */
enum { LOOK, HERE, CALL, YES, PING, PONG, GO, BYE, OPEN };
typedef struct __attribute__((packed)) {        /* the same in any build */
    char mark[4];
    unsigned char what, set, busy, zero;
    char version[16], code[ROOM_CODE + 2], name[ROOM_NAME + 4];
    double stamp;
    unsigned char open[32], sign[16];           /* half of the key; and the proof of it all */
} NOTE;

static DOORS doors = { -1, -1 };
static int state;
static ROOM mine;
static char me[ROOM_NAME + 1], rival[ROOM_NAME + 1], wrong[120];
static NETPLACE other;
static double asked, called, found, heard, ping;
static struct { ROOM room; double when; NETPLACE at; } seen[FEW];
static unsigned char secret[32], half[32], his[32], code_key[32], key[32];      /* half: what the other one has to know of my secret */
static int hosts, meets;                        /* meets: the code server has been asked */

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

char room_letter(char c)
{
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c == 'O') c = '0';
    if (c == '0') return 'Q';           /* what the eye takes one for */
    if (c == '1' || c == 'I') return 'L';
    return c && strchr(room_letters, c) ? c : 0;
}

static void words(char *to, const char *from, int room)     /* only what the letters have */
{
    int n = 0;
    for (; *from && n < room; from++) if (*from >= ' ' && *from <= '~') to[n++] = *from;
    to[n] = 0;
}

void (*room_note)(const char *line);
static int noted;                               /* what of it has been said */
static void note(const char *what)
{
    char s[400], how[300];
    if (!room_note) return;
    meet_says(how, sizeof how);
    snprintf(s, sizeof s, "room, %s: %s. %s", hosts ? "host" : "guest", what, how);
    room_note(s);
}
static const char *way(const NETPLACE *p) { return p->six ? "met, by IPv6" : place_private(p) ? "met, in this network" : "met, by IPv4"; }

static void say(int what, const NETPLACE *to, double stamp)
{
    NOTE k;

    memset(&k, 0, sizeof k);
    memcpy(k.mark, ROOM_MARK, 4);
    k.what = what, k.stamp = stamp;
    if (what != LOOK && what != OPEN) {
        k.set = mine.set, k.busy = state != ROOM_WAITS;
        snprintf(k.version, sizeof k.version, "%s", RELEASE);
        strcpy(k.name, me);
    }
    if (what == HERE) strcpy(k.code, mine.code);        /* only in this network */
    if (what == CALL || what == YES) memcpy(k.open, half, 32);
    if (what >= CALL && what <= BYE) seal_sign(k.sign, what <= YES ? code_key : key, &k, sizeof k);
    line_send(&doors, to, &k, sizeof k);
}
static int his_own(NOTE *k)                     /* signed, by who has the code, or by the other one */
{
    unsigned char sign[16];
    memcpy(sign, k->sign, 16);
    memset(k->sign, 0, 16);
    return seal_signed(sign, k->what <= YES ? code_key : key, k, sizeof *k);
}

/* to all of each network this PC is in: with only one address Windows chooses the card, and it may be another program's */
static void ask_all(void)
{
    NETPLACE to = { 0 };

    to.port = ROOM_PORT;
#ifdef _WIN32
    {
        INTERFACE_INFO all[32];
        DWORD size = 0, i;
        if (!WSAIoctl((SOCKET)doors.four, SIO_GET_INTERFACE_LIST, 0, 0, all, sizeof all, &size, 0, 0)) for (i = 0; i < size / sizeof *all; i++) {
            unsigned long a = all[i].iiAddress.AddressIn.sin_addr.s_addr, m = all[i].iiNetmask.AddressIn.sin_addr.s_addr;
            if (!(all[i].iiFlags & IFF_UP) || all[i].iiFlags & IFF_LOOPBACK) continue;
            a |= ~m;
            memcpy(to.ip, &a, 4);
            say(LOOK, &to, 0);
        }
    }
#else
    {
        struct ifaddrs *all, *a;
        if (!getifaddrs(&all)) {
            for (a = all; a; a = a->ifa_next) if (a->ifa_addr && a->ifa_addr->sa_family == AF_INET && a->ifa_flags & IFF_BROADCAST && a->ifa_broadaddr) {
                memcpy(to.ip, &((struct sockaddr_in *)a->ifa_broadaddr)->sin_addr, 4);
                say(LOOK, &to, 0);
            }
            freeifaddrs(all);
        }
    }
#endif
    memcpy(to.ip, "\177\0\0\1", 4);            /* and another copy in this PC */
    say(LOOK, &to, 0);
}

static int begin(int port)
{
    const char *why;

    meet_close();
    line_close(&doors);
    *wrong = *rival = 0;
    memset(seen, 0, sizeof seen);
    asked = called = heard = found = 0, ping = -1, meets = noted = 0;
    if ((why = line_open(&doors, port))) {
        snprintf(wrong, sizeof wrong, "%s", why);
        state = ROOM_FAILED;
        return 0;
    }
    seal_pair(secret, half);
    meet_look(&doors);
    return 1;
}

static void a_code(void)                        /* of this network only */
{
    unsigned char dice[ROOM_CODE];
    int i;
    seal_random(dice, sizeof dice);
    for (i = 0; i < ROOM_CODE; i++) mine.code[i] = room_letters[dice[i] & 31];
    seal_code(code_key, mine.code);
}

int room_create(const char *name, int set)
{
    const char *test = getenv("SFEX_ROOM_PORT");       /* tests: two rooms in one PC */

    words(me, name, ROOM_NAME);
    if (!begin(test ? atoi(test) : ROOM_PORT)) return 0;
    memset(&mine, 0, sizeof mine);
    strcpy(mine.name, me);
    mine.set = set & 3;
    hosts = meets = 1;
    meet_host(me, VERSION);
    state = ROOM_WAITS;
    return 1;
}

int room_look(void)
{
    memset(&mine, 0, sizeof mine);
    *me = 0;
    hosts = 0;
    if (!begin(0)) return 0;
    state = ROOM_LOOKS;
    return 1;
}

int room_call(const char *code, const char *name)
{
    if (state != ROOM_LOOKS) return 0;
    words(me, name, ROOM_NAME);
    snprintf(mine.code, sizeof mine.code, "%s", code);
    seal_code(code_key, mine.code);
    found = clock_ms();
    asked = called = 0;
    state = ROOM_CALLS;
    return 1;
}

int room_reach(void)
{
    int s = meets ? meet_frame() : MEET_OFF;
    return !*mine.code ? ROOM_ASKS : s == MEET_OPEN || s == MEET_FOUND ? ROOM_ANYWHERE : ROOM_NEAR;
}
int room_meets(void) { return meets && !hosts && meet_frame() == MEET_FOUND; }

void room_close(void)
{
    int i;
    if (state == ROOM_FOUND) for (i = 0; i < 3; i++) say(BYE, &other, 0);
    meet_close();
    line_close(&doors);
    state = ROOM_NONE;
}

int room_line(NETLINE *l)
{
    if (state != ROOM_STARTS) return 0;
    memset(l, 0, sizeof *l);
    l->doors = doors, l->to = other, l->host = hosts;
    memcpy(l->key, key, 32);
    doors.four = doors.six = -1;                /* they are the match's now */
    state = ROOM_NONE;
    return 1;
}

static void fails(const char *why)
{
    snprintf(wrong, sizeof wrong, "%s", why);
    note(why);
    meet_close();
    line_close(&doors);
    state = ROOM_FAILED;
}

static void see(const NOTE *k, const NETPLACE *from, double now)
{
    int i, old = 0;

    for (i = 0; i < FEW; i++) {
        if (!strcmp(seen[i].room.code, k->code)) { old = i; break; }
        if (seen[i].when < seen[old].when) old = i;
    }
    words(seen[old].room.code, k->code, ROOM_CODE);
    words(seen[old].room.name, k->name, ROOM_NAME);
    seen[old].room.set = k->set & 3;
    seen[old].room.busy = k->busy;
    seen[old].when = now;
    seen[old].at = *from;
}

static void hear(double now)
{
    union { NOTE k; unsigned char any[600]; } in;
    NOTE *k = &in.k;
    NETPLACE from;
    int n;

    while (doors.four != -1 && (n = line_receive(&doors, &from, &in, sizeof in)) >= 0) {
        if (meet_packet(&in, n) || n != sizeof *k || memcmp(k->mark, ROOM_MARK, 4)) continue;
        k->version[sizeof k->version - 1] = k->code[sizeof k->code - 1] = k->name[sizeof k->name - 1] = 0;
        /* who asks from outside does not get the code */
        if (k->what == LOOK) { if (hosts && *mine.code && (state == ROOM_WAITS || state == ROOM_FOUND) && place_private(&from)) say(HERE, &from, 0); continue; }
        if (k->what == HERE) { if (state == ROOM_LOOKS || state == ROOM_CALLS) see(k, &from, now); continue; }
        if (k->what < CALL || k->what > BYE || (k->what > YES && state != ROOM_FOUND) || (k->what <= YES && !*mine.code) || !his_own(k)) continue;
        if (k->what == CALL) {
            if (!hosts || (state != ROOM_WAITS && !(state == ROOM_FOUND && !memcmp(his, k->open, 32)))) continue;
            if (strcmp(k->version, RELEASE)) { say(YES, &from, 0); continue; }      /* it has mine there, and tells its player */
            if (state == ROOM_WAITS) {
                if (!seal_key(key, secret, k->open, half, k->open, mine.code)) continue;
                memcpy(his, k->open, 32);
                other = from;
                words(rival, k->name, ROOM_NAME);
                found = heard = now;
                state = ROOM_FOUND;
            }
            say(YES, &from, 0);         /* it may come by more than one way: it takes the first that answers */
            continue;
        }
        if (k->what == YES) {
            if (hosts || state != ROOM_CALLS) continue;
            if (strcmp(k->version, RELEASE)) { fails("The other player has another version"); return; }
            if (k->busy != 1 || !seal_key(key, secret, k->open, k->open, half, mine.code)) continue;
            memcpy(his, k->open, 32);
            other = from;
            words(rival, k->name, ROOM_NAME);
            words(mine.name, k->name, ROOM_NAME);
            mine.set = k->set & 3;
            heard = found = now;
            state = ROOM_FOUND;
            continue;
        }
        heard = now;
        other = from;                   /* signed: it is the other one, by the way it has taken */
        if (k->what == PING) say(PONG, &from, k->stamp);
        else if (k->what == PONG && now >= k->stamp) { double p = now - k->stamp; ping = ping < 0 || p < ping ? p : ping * 0.8 + p * 0.2; }
        else if (k->what == GO && !hosts) { state = ROOM_STARTS; return; }
        else if (k->what == BYE) { fails("The other player has left"); return; }
    }
}

int room_frame(void)
{
    double now = clock_ms();
    const NETPLACE *to;
    int i, n, here = -1, net = meets ? meet_frame() : (state == ROOM_LOOKS || state == ROOM_CALLS) ? meet_frame() : MEET_OFF;

    hear(now);
    if (state == ROOM_WAITS && !*mine.code) {
        if (net == MEET_OPEN || net == MEET_FOUND) snprintf(mine.code, sizeof mine.code, "%s", meet_code()), seal_code(code_key, mine.code);
        else if (net == MEET_NO_NET) a_code();
    }
    if (state == ROOM_WAITS && now - called > 150 && (n = meet_places(&to))) for (called = now, i = 0; i < n; i++) say(OPEN, &to[i], 0);
    if ((state == ROOM_LOOKS || state == ROOM_CALLS) && now - asked > 700) {
        asked = now;
        ask_all();
    }
    if (state == ROOM_CALLS) {
        for (i = 0; i < FEW; i++) if (seen[i].when && !strcmp(seen[i].room.code, mine.code)) here = i;
        if (here >= 0 && seen[here].room.busy) { fails("That room has two players already"); return state; }
        if (here < 0 && !meets && now - found > 600) meets = 1, meet_join(mine.code, me, VERSION);        /* it is not in this network */
        if (now - called > 150) {
            called = now;
            if (here >= 0) say(CALL, &seen[here].at, 0);
            for (n = meet_places(&to), i = 0; i < n; i++) say(CALL, &to[i], 0);
        }
        if (net == MEET_VERSION) fails("The other player has another version");
        else if (here < 0 && net == MEET_FULL) fails("That room has two players already");
        else if (here < 0 && now - found > 2500 && net == MEET_NO_ROOM) fails("Nobody has that room. Is the code right?");
        else if (here < 0 && now - found > 4000 && net == MEET_NO_NET) fails("No room in this network, and no internet");
        else if (now - found > 25000) fails(net == MEET_FOUND ? "The two networks do not let you connect" : "Nobody answers");
    }
    if (state == ROOM_FOUND) {
        if (now - asked > 100) asked = now, say(PING, &other, now);
        if (now - heard > LOST) fails("The other player has left");
        else if (hosts && now - found > 3000) {         /* who waits says when */
            for (i = 0; i < 5; i++) say(GO, &other, 0);
            state = ROOM_STARTS;
        } else if (!hosts && now - found > 4500) state = ROOM_STARTS;       /* it was lost */
    }
    if (!noted && hosts && *mine.code) noted = 1, note("it has its code");
    if (!noted && !hosts && net == MEET_FOUND) noted = 1, note("the room is there");
    if (noted < 2 && net == MEET_FOUND && hosts) noted = 2, note("somebody calls");
    if (noted < 3 && state == ROOM_FOUND) noted = 3, note(way(&other));
    if (state == ROOM_STARTS) {
        char s[40];
        snprintf(s, sizeof s, "it starts, ping %d ms", room_ping());
        note(s);
        meet_close();
    }
    return state;
}

int room_hosts(void) { return hosts; }
const ROOM *room_mine(void) { return &mine; }
const char *room_rival(void) { return rival; }
const char *room_wrong(void) { return wrong; }
int room_ping(void) { return ping < 0 ? -1 : (int)(ping + 0.5); }
int room_seconds(void) { double left = 3000 - (clock_ms() - found); return left <= 0 ? 0 : (int)(left / 1000) + 1; }

int room_list(ROOM *to, int most)
{
    double now = clock_ms();
    int i, n = 0;

    for (i = 0; i < FEW && n < most; i++) if (seen[i].when && now - seen[i].when < LOST) to[n++] = seen[i].room;
    return n;
}
