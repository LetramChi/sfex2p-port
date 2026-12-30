/* Copyright (C) 2026 LetramChi and contributors. AGPL-3.0, with the terms of NOTICE.md */
/* room.c - see room.h. The menu's part of the netplay: two players find each other, see who the other one is and how far, write to each other, and when both say that they are
 * ready three seconds are counted, that any of the two can stop. After the match they come back here by the same line (room_back).
 * The match has its own greeting (sfex_link.c), at the same port, once this one has closed it.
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
#include "router.h"
#include "room.h"

const char room_letters[] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";         /* without 0 and O, 1 and I */
#define FEW 8                           /* rooms of a network that are listed */
#define LOST 8000                       /* ms without a word */
#define COUNT 3000                      /* and from when both are ready until it starts */
#define VERSION ROOM_GAME RELEASE        /* for the code server, that other programs use too */

/* LOOK who is there?  HERE a room  CALL let me in  YES come in  PING, PONG  GO now  BYE  OPEN here I am: for the router to let the other one's in, and for him to call there */
enum { LOOK, HERE, CALL, YES, PING, PONG, GO, BYE, OPEN };
typedef struct __attribute__((packed)) {        /* the same in any build */
    char mark[4];
    unsigned char what, set, busy, watch;       /* watch: how many do */
    unsigned long match;                        /* how many they have played: each one has a key of its own */
    char version[16], code[ROOM_CODE + 2], name[ROOM_NAME + 4];
    double stamp;
    /* of PING and PONG: how I am, and the line that I am saying, until it is said that it has been heard */
    unsigned char is, turn, left, heard;        /* is: IS_...; turn: which set it is, of the ones the host has put; left: tenths of a second to go, 0 not yet */
    unsigned char line, who;                    /* line: its number, 0 none; who: 0 the host, 1 the other player, 2 somebody who watches */
    char said[ROOM_NAME + ROOM_SAID + 4];       /* his name, a tab, and what he says, if he watches; or only what he says */
    unsigned char open[32], sign[16];           /* half of the key; and the proof of it all */
} NOTE;
enum { IS_READY = 1, IS_TRAINING = 2 };

static DOORS doors = { -1, -1 };
static int state;
static ROOM mine;
static char me[ROOM_NAME + 1], rival[ROOM_NAME + 1], wrong[120];
static NETPLACE other;
static double asked, called, found, heard, ping;
static struct { ROOM room; double when; NETPLACE at; } seen[FEW];
static unsigned char secret[32], half[32], his[32], code_key[32], key[32];      /* half: what the other one has to know of my secret */
static int hosts, meets;                        /* meets: the code server has been asked */
static int watching;
static unsigned long match;
static int is, his_is, turn, turns_seen;        /* turns_seen: the changes of set that room_turned has told */
static double count_from, his_left_at;          /* both are ready since then; the other one: when the host said how long there is, */
static int his_left;                            /* and what he said */
#define LINES 8
static struct { int who; char text[ROOM_NAME + ROOM_SAID + 4]; } out[LINES];     /* not heard yet, the first one first */
static int out_n;
static unsigned char out_number, in_number;     /* of the one being said, and of the last one that came */
void (*room_talk)(int who, const char *name, const char *text);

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

void room_clean(char *to, const char *from, int room)       /* only what there are letters for, those of Spanish too, as Windows numbers them */
{
    int n = 0;
    for (; *from && n < room; from++) if ((*from >= ' ' && *from <= '~') || (unsigned char)*from > 0xA0) to[n++] = *from;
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

#define KEY_OF(what) ((what) <= YES || (what) == OPEN ? code_key : key)       /* before the two have one, that of the code */
static void say_by(const DOORS *by, int what, const NETPLACE *to, double stamp)
{
    NOTE k;

    memset(&k, 0, sizeof k);
    memcpy(k.mark, ROOM_MARK, 4);
    k.what = what, k.stamp = stamp;
    if (what != LOOK && what != OPEN) {
        k.set = mine.set, k.busy = state != ROOM_WAITS, k.watch = watching, k.match = match;
        snprintf(k.version, sizeof k.version, "%s", RELEASE);
        strcpy(k.name, me);
    }
    if (what == HERE) strcpy(k.code, mine.code);        /* only in this network */
    if (what == CALL || what == YES) memcpy(k.open, half, 32);
    if (what == PING || what == PONG) {
        k.is = is, k.turn = turn, k.heard = in_number;
        if (hosts && count_from) { double left = COUNT - (clock_ms() - count_from); k.left = left < 100 ? 1 : (int)(left / 100); }
        if (out_n) k.line = out_number, k.who = out[0].who, strcpy(k.said, out[0].text);
    }
    if (what >= CALL) seal_sign(k.sign, KEY_OF(what), &k, sizeof k);
    line_send(by, to, &k, sizeof k);
}
static void say(int what, const NETPLACE *to, double stamp) { say_by(&doors, what, to, stamp); }

static int his_own(NOTE *k)                     /* signed, by who has the code, or by the other one */
{
    unsigned char sign[16];
    memcpy(sign, k->sign, 16);
    memset(k->sign, 0, 16);
    return seal_signed(sign, KEY_OF(k->what), k, sizeof *k);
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

/* the many ports of a strict router's side: see hard() */
#define MANY 200
#define TRIES 3000
static DOORS many[MANY];
static int many_on, tried;
static double many_said, calls_at;

static void new_rival(void)             /* nothing is known of him yet */
{
    is = his_is = his_left = 0, count_from = his_left_at = 0;
    out_n = 0, out_number = 1, in_number = 0;
}

static void many_close(void)
{
    int i;
    for (i = 0; i < many_on; i++) line_close(&many[i]);
    many_on = 0;
}

static int begin(int port)
{
    const char *why;

    meet_close();
    line_close(&doors);
    *wrong = *rival = 0;
    memset(seen, 0, sizeof seen);
    asked = called = heard = found = 0, ping = -1, meets = noted = 0;
    turn = turns_seen = 0, match = 0, new_rival();
    many_close();
    tried = 0, many_said = calls_at = 0;
    if ((why = line_open(&doors, port))) {
        snprintf(wrong, sizeof wrong, "%s", why);
        state = ROOM_FAILED;
        return 0;
    }
    seal_pair(secret, half);
    meet_look(&doors);
    router_open(line_port(&doors, 0));  /* until room_close, that comes after the match too */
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

    room_clean(me, name, ROOM_NAME);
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
    room_clean(me, name, ROOM_NAME);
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
    return !*mine.code ? ROOM_ASKS : s == MEET_OPEN || s == MEET_FOUND ? ROOM_ANYWHERE : s == MEET_BROKEN ? ROOM_BROKEN : ROOM_NEAR;
}
int room_trying(void) { return meet_fails(); }
int room_meets(void) { return meets && !hosts && meet_frame() == MEET_FOUND; }

void room_close(void)
{
    int i;
    if (state == ROOM_FOUND) for (i = 0; i < 3; i++) say(BYE, &other, 0);
    many_close();
    meet_close();
    router_close();
    line_close(&doors);
    state = ROOM_NONE;
}

int room_line(NETLINE *l)
{
    if (state != ROOM_STARTS) return 0;
    memset(l, 0, sizeof *l);
    l->doors = doors, l->to = other, l->host = hosts;
    for (int i = 0; i < 2; i++) { unsigned long what[2] = { match, i }; seal_sign(l->key + 16 * i, key, what, sizeof what); }          /* the same one twice would show what is in it */
    doors.four = doors.six = -1;                /* they are the match's now */
    many_close();
    state = ROOM_NONE;
    return 1;
}

static void fails(const char *why)
{
    snprintf(wrong, sizeof wrong, "%s", why);
    note(why);
    many_close();
    meet_close();
    router_close();
    line_close(&doors);
    state = ROOM_FAILED;
}

/* before the match has begun. Who waits goes on waiting, with the same code and the same port */
static void he_left(void)
{
    if (!hosts) { fails("The other player has left"); return; }
    note("the other player has left: the room goes on");
    seal_pair(secret, half);
    memset(his, 0, sizeof his), memset(&other, 0, sizeof other);
    *rival = 0, ping = -1;
    found = heard = calls_at = 0, tried = 0;
    new_rival();
    many_close();
    meet_again();
    noted = 1, state = ROOM_WAITS;
}

static void see(const NOTE *k, const NETPLACE *from, double now)
{
    int i, old = 0;

    for (i = 0; i < FEW; i++) {
        if (!strcmp(seen[i].room.code, k->code)) { old = i; break; }
        if (seen[i].when < seen[old].when) old = i;
    }
    room_clean(seen[old].room.code, k->code, ROOM_CODE);
    room_clean(seen[old].room.name, k->name, ROOM_NAME);
    seen[old].room.set = k->set & 3;
    seen[old].room.busy = k->busy;
    seen[old].when = now;
    seen[old].at = *from;
}

static void how_he_is(NOTE *k, double now)
{
    if (!hosts && k->turn != turn) turn = k->turn, mine.set = k->set & 3, is &= ~IS_READY;        /* another set: he has to say yes again */
    his_is = k->is;
    if (!hosts) watching = k->watch;
    if (k->turn != turn) his_is &= ~IS_READY;                      /* it was for the one before */
    if (!hosts) {
        if (!k->left || !(is & IS_READY)) his_left_at = 0;
        else if (!his_left_at) his_left_at = now;
        his_left = k->left;
    }
    if (out_n && k->heard == out_number) {
        memmove(out, out + 1, --out_n * sizeof *out);
        if (!++out_number) out_number = 1;
        asked = 0;
    }
    if (k->line && k->line != in_number) {
        char s[sizeof k->said], name[ROOM_NAME + 1], what[ROOM_SAID + 1], *c;
        in_number = k->line, asked = 0;
        k->said[sizeof k->said - 1] = 0;
        strcpy(s, k->said);
        c = k->who == 2 && !hosts ? strchr(s, '\t') : 0;           /* only the host passes on what others say */
        if (c) *c++ = 0, room_clean(name, s, ROOM_NAME); else strcpy(name, rival);
        room_clean(what, c ? c : s, ROOM_SAID);
        if (*what && room_talk) room_talk(c ? 2 : !hosts ? 0 : 1, name, what);
    }
}

/* a note that is whole. 1: the room is over, or it starts */
static int taken(NOTE *k, const NETPLACE *from, double now)
{
    k->version[sizeof k->version - 1] = k->code[sizeof k->code - 1] = k->name[sizeof k->name - 1] = 0;
    /* who asks from outside does not get the code */
    if (k->what == LOOK) { if (hosts && *mine.code && (state == ROOM_WAITS || state == ROOM_FOUND) && place_private(from)) say(HERE, from, 0); return 0; }
    if (k->what == HERE) { if (state == ROOM_LOOKS || state == ROOM_CALLS) see(k, from, now); return 0; }
    if (k->what == OPEN) {          /* the host, by a port that nobody knew: his router uses another for each address, and mine lets him in */
        if (!hosts && state == ROOM_CALLS && his_own(k)) say(CALL, from, 0);
        return 0;
    }
    if (k->what < CALL || k->what > BYE || (k->what > YES && state != ROOM_FOUND) || (k->what <= YES && !*mine.code) || !his_own(k)) return 0;
    if (k->what == CALL) {
        if (!hosts || (state != ROOM_WAITS && !(state == ROOM_FOUND && !memcmp(his, k->open, 32)))) return 0;
        if (strcmp(k->version, RELEASE)) { say(YES, from, 0); return 0; }      /* it has mine there, and tells its player */
        if (state == ROOM_WAITS) {
            if (!seal_key(key, secret, k->open, half, k->open, mine.code)) return 0;
            memcpy(his, k->open, 32);
            other = *from;
            room_clean(rival, k->name, ROOM_NAME);
            found = heard = now;
            state = ROOM_FOUND;
        }
        say(YES, from, 0);         /* it may come by more than one way: it takes the first that answers */
        return 0;
    }
    if (k->what == YES) {
        if (hosts || state != ROOM_CALLS) return 0;
        if (strcmp(k->version, RELEASE)) { fails("The other player has another version"); return 1; }
        if (k->busy != 1 || !seal_key(key, secret, k->open, k->open, half, mine.code)) return 0;
        memcpy(his, k->open, 32);
        other = *from;
        room_clean(rival, k->name, ROOM_NAME);
        room_clean(mine.name, k->name, ROOM_NAME);
        mine.set = k->set & 3;
        heard = found = now;
        state = ROOM_FOUND;
        return 0;
    }
    if (k->match < match && k->what != BYE) return 0;                /* of before the last match, that was still on its way */
    heard = now;
    other = *from;                   /* signed: it is the other one, by the way it has taken */
    if (!hosts) match = k->match;
    if (k->what == PING || k->what == PONG) how_he_is(k, now);
    if (k->what == PING) say(PONG, from, k->stamp);
    else if (k->what == PONG && now >= k->stamp) { double p = now - k->stamp; ping = ping < 0 || p < ping ? p : ping * 0.8 + p * 0.2; }
    else if (k->what == GO && !hosts) { state = ROOM_STARTS; return 1; }
    else if (k->what == BYE) { he_left(); return state == ROOM_FAILED; }
    return 0;
}

/* ---- a strict router gives another port to each address, and the other router only lets in who it has called: nobody knows where to call.
 * So the strict side opens many ports, each one calls the other side, and the other side calls ports at random of the strict one: with 200
 * and 3000 of 64000, one of them is right 999 times of 1000. The port that hears is the room's from then on, and the match's.
 * If both are strict there is no way without somebody in the middle. ---- */
static void hard(double now, double since)
{
    const NETPLACE *to;
    int i, k, n = meet_places(&to), what = hosts ? OPEN : CALL;

    if (now - since < 5000 || !n) return;
    if (meet_strict()) {
        if (!many_on) {
            while (many_on < MANY && line_more(&many[many_on])) many_on++;
            note("its router is strict: many ports");
        }
        if (now - many_said < 1500) return;
        many_said = now;
        for (k = 0; k < many_on; k++) for (i = 0; i < n; i++) if (!to[i].six && !place_private(&to[i])) say_by(&many[k], what, &to[i], 0);
    } else if (now - since > 6500 && tried < (now - since > 14000 ? 2 * TRIES : TRIES)) {
        unsigned short dice[16];
        if (!tried) note("no answer: ports at random, in case the other router is strict");
        seal_random(dice, sizeof dice);
        for (i = 0; i < n; i++) if (!to[i].six && !place_private(&to[i])) {
            NETPLACE p = to[i];
            for (k = 0; k < 16; k++) p.port = 1024 + dice[k] % 64512, say(what, &p, 0);
            break;                              /* one address is enough: the others are the same router */
        }
        tried += 16;
    }
}

static void hear(double now)
{
    union { NOTE k; unsigned char any[600]; } in;
    NOTE *k = &in.k, copy;
    NETPLACE from;
    int n, i;

    while (doors.four != -1 && (n = line_receive(&doors, &from, &in, sizeof in)) >= 0) {
        if (meet_packet(&in, n) || n != sizeof *k || memcmp(k->mark, ROOM_MARK, 4)) continue;
        if (taken(k, &from, now)) return;
    }
    for (i = 0; i < many_on; i++) while (many[i].four != -1 && (n = line_receive(&many[i], &from, &in, sizeof in)) >= 0) {
        if (n != sizeof *k || memcmp(k->mark, ROOM_MARK, 4) || (k->what != OPEN && k->what != CALL && k->what != YES) || !*mine.code) continue;
        copy = *k;
        copy.version[sizeof copy.version - 1] = copy.code[sizeof copy.code - 1] = copy.name[sizeof copy.name - 1] = 0;
        if (!his_own(&copy)) continue;
        { long long old = doors.four; doors.four = many[i].four, many[i].four = old; }      /* this port is the room's now */
        many_close();
        note("one of the many ports hears the other player");
        if (taken(k, &from, now)) return;
        break;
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
        else if (net == MEET_NO_NET || net == MEET_BROKEN) a_code();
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
        else if (here < 0 && now - found > 4000 && net == MEET_BROKEN) fails("The code server is failing. Try again later");
        else if (now - found > 25000) fails(net == MEET_FOUND ? "The two networks do not let you connect" : "Nobody answers");
    }
    if (state == ROOM_WAITS && net == MEET_FOUND) { if (!calls_at) calls_at = now; hard(now, calls_at); }
    else if (state == ROOM_CALLS && meets && here < 0 && net == MEET_FOUND) hard(now, found);
    else if (state == ROOM_WAITS) calls_at = 0;
    if (state == ROOM_FOUND) {
        if (!hosts || !(is & his_is & IS_READY)) count_from = 0;
        else if (!count_from) count_from = now, asked = 0;
        if (now - asked > 100) asked = now, say(PING, &other, now);
        if (now - heard > LOST) he_left();
        else if (hosts && count_from && now - count_from > COUNT) {         /* who waits says when */
            for (i = 0; i < 5; i++) say(GO, &other, 0);
            state = ROOM_STARTS;
        } else if (!hosts && his_left_at && now - his_left_at > COUNT + 1500) state = ROOM_STARTS;       /* it was lost */
    }
    if (!noted && hosts && *mine.code) noted = 1, note("it has its code");
    if (!noted && !hosts && net == MEET_FOUND) noted = 1, note("the room is there");
    if (noted < 2 && net == MEET_FOUND && hosts) noted = 2, note("somebody calls");
    if (noted < 3 && state == ROOM_FOUND) noted = 3, note(way(&other));
    if (state == ROOM_STARTS) {
        char s[40];
        snprintf(s, sizeof s, "it starts, ping %d ms", room_ping());
        note(s);
        if (hosts) meet_rests(1, 0); else meet_close();        /* the code goes on being of this room */
    }
    return state;
}

int room_state(void) { return state; }
int room_hosts(void) { return hosts; }
const char *room_version(void) { return VERSION; }
const ROOM *room_mine(void) { return &mine; }
const char *room_rival(void) { return rival; }
const char *room_wrong(void) { return wrong; }
int room_ping(void) { return ping < 0 ? -1 : (int)(ping + 0.5); }
int room_seconds(void)
{
    double left = hosts ? count_from ? COUNT - (clock_ms() - count_from) : -1 : his_left_at && is & IS_READY ? his_left * 100.0 : -1;
    return left < 0 ? state == ROOM_STARTS ? 1 : 0 : left < 1 ? 1 : (int)((left - 1) / 1000) + 1;
}
void room_is(int ready, int training) { is = (ready ? IS_READY : 0) | (training ? IS_TRAINING : 0), asked = 0; }
void room_watched(int n) { watching = n; }
int room_watching(void) { return watching; }
int room_ready(void) { return is & IS_READY; }
int room_he_is(void) { return state != ROOM_FOUND ? 0 : his_is & IS_READY ? ROOM_READY : his_is & IS_TRAINING ? ROOM_TRAINS : ROOM_THINKS; }
void room_set(int set)
{
    if (!hosts || set == mine.set) return;
    mine.set = set & 3, turn = (turn + 1) & 255, is &= ~IS_READY, his_is &= ~IS_READY, count_from = asked = 0;
}
int room_turned(void) { int yes = turn != turns_seen; turns_seen = turn; return yes; }
int room_say(int who, const char *name, const char *text)
{
    char s[ROOM_SAID + 1];

    if (state != ROOM_FOUND || out_n == LINES) return 0;
    room_clean(s, text, ROOM_SAID);
    if (!*s) return 0;
    out[out_n].who = who;
    snprintf(out[out_n++].text, sizeof out->text, "%.*s%s%s", who == 2 ? ROOM_NAME : 0, name ? name : "", who == 2 ? "\t" : "", s);
    asked = 0;
    return 1;
}

/* from the match, by the same line. gone: the other one is not there any more. 0: the room is over */
int room_back(const NETLINE *l, int gone)
{
    if (l->doors.four == -1 || state != ROOM_NONE) return 0;
    doors = l->doors, other = l->to;
    new_rival();
    match++;
    *wrong = 0;
    if (hosts) meet_rests(0, &doors);
    state = ROOM_FOUND, noted = 3, meets = hosts, turns_seen = turn;
    found = heard = clock_ms(), asked = 0;
    if (gone) he_left();
    return state != ROOM_FAILED;
}
/* in the match, a packet that is not of it: has he gone back to the room? 1: he is there; 2: he has left it too */
int room_calls(const void *p, int n)
{
    NOTE k;
    if (n != sizeof k || memcmp(p, ROOM_MARK, 4)) return 0;
    memcpy(&k, p, sizeof k);
    if ((k.what != PING && k.what != BYE) || k.match <= match || !his_own(&k)) return 0;
    return k.what == BYE ? 2 : 1;
}
void room_lives(void) { if (hosts) meet_lives(); }             /* they play: the code server keeps the room */
void room_leave(void) { meet_close(), router_close(); }         /* the match has ended without a line to come back by */

int room_list(ROOM *to, int most)
{
    double now = clock_ms();
    int i, n = 0;

    for (i = 0; i < FEW && n < most; i++) if (seen[i].when && now - seen[i].when < LOST) to[n++] = seen[i].room;
    return n;
}
