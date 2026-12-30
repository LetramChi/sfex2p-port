/* Copyright (C) 2026 LetramChi and contributors. AGPL-3.0, with the terms of NOTICE.md */
/* meet.h - a room by internet: the code server (server/sfex2p-match) keeps, by its code, how to reach who waits, and tells each of the two how to reach the other one.
 * Nothing of the match goes through it. What waits for others (names, the server) is done in threads; nothing here stops a frame. */
#ifndef PORT_MEET_H
#define PORT_MEET_H
#include "line.h"

enum { MEET_OFF, MEET_ASKS, MEET_OPEN, MEET_FOUND, MEET_NO_NET, MEET_NO_ROOM, MEET_FULL, MEET_VERSION, MEET_BROKEN };      /* BROKEN: there is internet, but the code server fails */
/* OPEN: there is a code, and nobody yet. FOUND: meet_places */

void meet_look(const DOORS *d);                 /* how this PC is seen from outside: what both need first */
void meet_host(const char *name, const char *version);
void meet_join(const char *code, const char *name, const char *version);
void meet_again(void);                          /* who came has gone: the room is open again, with its code */
int meet_frame(void);                           /* MEET_*. In each frame */
int meet_packet(const void *p, int n);          /* is it an answer for here? */
const char *meet_code(void);
const char *meet_token(void);                   /* the host's, for the hall (hall.h) */
const char *meet_server(void);
int meet_places(const NETPLACE **to);              /* where the other one may be: how many */
int meet_fails(void);                           /* the code server has just answered with an error, and it is asked again */
int meet_strict(void);                          /* this network gives another port to each one it talks to: a direct line is hard */
void meet_says(char *s, int size);              /* how it goes, for the log. No address is in it */
void meet_lives(void);                          /* they play: every 45 s it is told that the room goes on, or it would forget the code */
void meet_rests(int yes, const DOORS *d);       /* they play: nothing is asked; and again, by that port */
void meet_close(void);                          /* the room is taken out of the server */

#endif
