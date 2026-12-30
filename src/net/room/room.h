/* Copyright (C) 2026 LetramChi and contributors. AGPL-3.0, with the terms of NOTICE.md */
/* room.h - a room: where two players find each other before a match, by its code. Those of the same network find it by themselves; by internet, with the code (meet.h). */
#ifndef PORT_ROOM_H
#define PORT_ROOM_H
#include "line.h"

#define ROOM_CODE 6                     /* letters, of those that cannot be taken for others */
#define ROOM_NAME 24                    /* a tag and a nick: "SDX | Letram Chi" */
#define ROOM_PORT 7845

typedef struct {
    char code[ROOM_CODE + 1], name[ROOM_NAME + 1];
    int set;                            /* 0 casual, 1 to 3: FT3, FT5, FT10 */
    int busy;                           /* there are two already */
} ROOM;

enum { ROOM_NONE, ROOM_WAITS, ROOM_LOOKS, ROOM_CALLS, ROOM_FOUND, ROOM_STARTS, ROOM_FAILED };

int room_create(const char *name, int set);     /* 0: it cannot be, room_wrong. Its code comes a moment later: room_mine */
enum { ROOM_ASKS, ROOM_ANYWHERE, ROOM_NEAR };   /* who can come: it is not known yet; anyone with the code; those of this network */
int room_reach(void);
int room_meets(void);                   /* who joins: the room is there, and it is being reached by internet */
int room_line(NETLINE *l);                 /* ROOM_STARTS: the line, for the match */
int room_look(void);                    /* for the ones of this network */
int room_call(const char *code, const char *name);      /* after room_look: to that one */
int room_frame(void);                   /* in each frame of the menu. What there is: ROOM_* */
int room_hosts(void);                   /* this one is of here */
extern void (*room_note)(const char *line);     /* for the log, if there is one: what happens, without addresses */
void room_leave(void);                  /* after the match: the port that the router opened is shut */
void room_close(void);                  /* the other player is told */
const ROOM *room_mine(void);            /* the one created, or the one called */
int room_list(ROOM *to, int most);      /* those of this network that wait */
const char *room_rival(void);           /* found: who */
int room_ping(void);                    /* ms, or -1 */
int room_seconds(void);                 /* before it starts */
const char *room_wrong(void);           /* why ROOM_FAILED */
char room_letter(char c);               /* the letter of a code for that key, or 0 */
extern const char room_letters[];

#endif
