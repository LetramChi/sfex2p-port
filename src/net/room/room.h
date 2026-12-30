/* Copyright (C) 2026 LetramChi and contributors. AGPL-3.0, with the terms of NOTICE.md */
/* room.h - a room: where two players find each other before a match, by its code. Those of the same network find it by themselves; by internet, with the code (meet.h). */
#ifndef PORT_ROOM_H
#define PORT_ROOM_H
#include "line.h"

#define ROOM_CODE 6                     /* letters, of those that cannot be taken for others */
#define ROOM_NAME 24                    /* a tag and a nick: "TAG | Player 1" */
#define ROOM_PORT 7845
#define ROOM_SAID 60                    /* and of each line that is written to the others */

typedef struct {
    char code[ROOM_CODE + 1], name[ROOM_NAME + 1];
    int set;                            /* 0 casual, 1 to 3: FT3, FT5, FT10 */
    int busy;                           /* there are two already */
} ROOM;

enum { ROOM_NONE, ROOM_WAITS, ROOM_LOOKS, ROOM_CALLS, ROOM_FOUND, ROOM_STARTS, ROOM_FAILED };

int room_create(const char *name, int set);     /* 0: it cannot be, room_wrong. Its code comes a moment later: room_mine */
enum { ROOM_ASKS, ROOM_ANYWHERE, ROOM_NEAR, ROOM_BROKEN };       /* who can come: it is not known yet; anyone with the code; those of this network, for there is no internet, or for the code server fails */
int room_trying(void);                  /* the code server has just failed, and it is asked again */
int room_reach(void);
int room_meets(void);                   /* who joins: the room is there, and it is being reached by internet */
int room_line(NETLINE *l);                 /* ROOM_STARTS: the line, for the match */
int room_look(void);                    /* for the ones of this network */
int room_call(const char *code, const char *name);      /* after room_look: to that one */
int room_frame(void);                   /* in each frame of the menu. What there is: ROOM_* */
int room_state(void);
int room_hosts(void);                   /* this one is of here */
extern void (*room_note)(const char *line);     /* for the log, if there is one: what happens, without addresses */
void room_close(void);                  /* and after the match: the router shuts the port. The other player is told */
const char *room_version(void);         /* as the code server has it */
const ROOM *room_mine(void);            /* the one created, or the one called */
int room_list(ROOM *to, int most);      /* those of this network that wait */
const char *room_rival(void);           /* found: who */
int room_ping(void);                    /* ms, or -1 */
int room_seconds(void);                 /* before it starts, once both are ready; 0: not yet */
/* found: each one says how he is. It starts when both are ready, and a new set takes that away from both */
enum { ROOM_THINKS = 1, ROOM_TRAINS, ROOM_READY };
void room_is(int ready, int training);
void room_watched(int n);               /* the host says how many watch; and the two know it */
int room_watching(void);
int room_ready(void);                   /* this one has said so, and it stands */
int room_he_is(void);                   /* 0: there is nobody */
void room_set(int set);                 /* the host puts another one */
int room_turned(void);                  /* 1, once: the set is another */
int room_say(int who, const char *name, const char *text);     /* to the other player. who: 0 the host, 1 the other player, 2 somebody who watches, whose name goes too. 0: too much at once */
extern void (*room_talk)(int who, const char *name, const char *text);         /* what comes */
void room_clean(char *to, const char *from, int room);
int room_calls(const void *p, int n);
void room_lives(void);                  /* in each frame of the match */
int room_back(const NETLINE *l, int gone);         /* after the match */
void room_leave(void);
const char *room_wrong(void);           /* why ROOM_FAILED */
char room_letter(char c);               /* the letter of a code for that key, or 0 */
extern const char room_letters[];

#endif
