/* sfex2p-port: online play between two PCs, with rollback (docs/NETPLAY_GEKKONET.md). */
#ifndef SFEX_NET_H
#define SFEX_NET_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { SFEX_NET_DIRECT, SFEX_NET_CREATE, SFEX_NET_JOIN };
typedef struct SfexNetConfig {
    int room;                  /* DIRECT: by IP. CREATE: open a room and be P1. JOIN: look for rooms, or enter `code` */
    const char* code;          /* JOIN: NULL = only look on this network (sfex_net_call later) */
    const char* name;          /* of this player */
    const char* peer;          /* DIRECT: NULL = host (P1); "ip" or "ip:port" = guest (P2) */
    uint16_t port;
    int set;                   /* CREATE: 0 no set, 1 to 3: FT3, FT5, FT10 */
    int delay;                 /* frames between pressing and the game using it, 0..8; -1 = by the ping */
    int rollback;              /* how many frames it can get ahead of the rival, 1..8 */
    const char* tape;          /* test: play with the buttons of a replay and compare the end */
} SfexNetConfig;
enum { SFEX_NET_PORT = 7845 };

int    sfex_net_start(const SfexNetConfig* config);
void   sfex_net_leave(void);                    /* the player asks for it, when the frame ends: from the match to the room, from the room out */
void   sfex_net_stop(const char* why);         /* why: message on screen, or NULL */
int    sfex_net_call(const char* code);         /* looking: enter that room */

/* For the menu (F1 > NETPLAY). */
/* MET: both in the room; it starts when both say READY. PREPARES: the match is being sent. */
enum { SFEX_ROOM_NONE, SFEX_ROOM_LOOKS, SFEX_ROOM_WAITS, SFEX_ROOM_CALLS, SFEX_ROOM_MET, SFEX_ROOM_PREPARES, SFEX_ROOM_PLAYS };
typedef struct SfexNetRoom {
    int  state;
    int  host, ready, he_is, ping;             /* MET: I am P1; I said READY; they said it; ms, or -1 */
    int  at_menu;              /* P1: has already been in MODE SELECT, where the match starts from */
    int  set;                  /* the room's, as in SfexNetConfig */
    char last_set[96];         /* how the last one ended, or "" */
    char code[8], rival[32], text[96];         /* text: how it is going, or why it ended */
    int  near_count;           /* rooms on this network */
    char near_code[4][8], near_name[4][32];
} SfexNetRoom;
/* Each player's name during the match; NULL if not playing online. */
const char* sfex_net_player(int side);
int    sfex_net_first_to(void);                 /* playing a set: up to how many wins (3, 5, 10); 0 = no set */
void   sfex_net_choose_set(int set);            /* the host, in the room: both have to say READY again */
void   sfex_net_room(SfexNetRoom* out);
int    sfex_net_ready(int yes);                /* 0 = not possible yet: sfex_net_room().text says why */
void   sfex_net_tune(int delay, int rollback); /* for the next match; as in SfexNetConfig */
int    sfex_net_take_menu(void);               /* once: the menu opens by itself, on NETPLAY */
int    sfex_net_status(char* out, size_t cap); /* "Ping 120 ms ...", while playing */

int    sfex_net_on(void);                      /* connecting or playing */
int    psx_netplay_active(void);               /* playing */
void   sfex_net_tick(void);                    /* a frame ended (sfex_rollback.c) */
/* Buttons already played by one side (pressed = 1), one frame at a time and in order, for the panels.
 * The rival's come out some frames later, when they can no longer change. 0 = no more. */
int    sfex_net_next_hands(int player, uint16_t* pressed);
double sfex_net_pace(void);                    /* how much to stretch the frame, if it is getting ahead */

uint16_t sfex_host_local_pad(void);            /* sfex_host.cpp: the buttons of this PC's player */
void     sfex_host_net_wait(unsigned waited_ms);             /* waiting for the rival: attend to the window */
int      sfex_host_at_mode_select(void);

#ifdef __cplusplus
}
#endif
#endif
