/* Copyright (C) 2026 LetramChi and contributors. AGPL-3.0, with the terms of NOTICE.md */
/* line.h - the line between two PCs: a UDP port, for the old addresses of internet and for the new ones, and what goes in it closed to others. The room (room.c) opens it,
 * and the same one goes to the match (sfex_link.c): a router lets in only what comes to a port that has already asked for it. */
#ifndef PORT_LINE_H
#define PORT_LINE_H

typedef struct { unsigned char six, ip[16]; unsigned short port; } NETPLACE;       /* an address, of 4 or 16 bytes, and its port */
typedef struct { long long four, six; } DOORS;                                 /* the two sockets; -1: it has none */
typedef struct NETLINE { DOORS doors; NETPLACE to; unsigned char key[32]; int host, taken; } NETLINE;         /* taken: by the match, that closes it */

const char *line_open(DOORS *d, int port);      /* 0: any port. Why it could not, or 0 */
int line_more(DOORS *d);                       /* one more, at any port, with line_open done before. 0: it could not */
void line_close(DOORS *d);
int line_port(const DOORS *d, int six);
void line_send(const DOORS *d, const NETPLACE *to, const void *p, int n);
int line_receive(const DOORS *d, NETPLACE *from, void *p, int most);               /* -1: there is nothing */
int line_mine(int six, NETPLACE *to);              /* this PC's address in its network, or 0 */

int place_same(const NETPLACE *a, const NETPLACE *b);
int place_private(const NETPLACE *p);              /* of a house, not of internet */
int place_read(const char *s, NETPLACE *to);       /* "1.2.3.4:5" or "[2001:db8::1]:5" */
void place_write(const NETPLACE *p, char *s, int size);

/* ---- closed to others: X25519 for the key, XChaCha20 and Poly1305 for each packet (Monocypher) ---- */
#define SEAL_MORE 24                            /* what a closed packet has of more */
typedef struct { unsigned char out[32], in[32]; unsigned long long sent, last, before; int on; } SEAL;
int seal_random(void *p, int n);
void seal_pair(unsigned char secret[32], unsigned char open[32]);
/* the key of the two, that depends on the code too. 0: what the other one sent is not good */
int seal_key(unsigned char key[32], const unsigned char mine[32], const unsigned char his[32], const unsigned char host[32], const unsigned char guest[32], const char *code);
void seal_code(unsigned char key[32], const char *code);        /* before there is one: of who knows the code */
void seal_sign(unsigned char sign[16], const unsigned char key[32], const void *p, int n);
int seal_signed(const unsigned char sign[16], const unsigned char key[32], const void *p, int n);
void seal_start(SEAL *s, const unsigned char key[32], int host);
int seal_close(SEAL *s, const void *p, int n, unsigned char *to);              /* how many: n + SEAL_MORE */
int seal_open(SEAL *s, const unsigned char *p, int n, unsigned char *to);      /* how many, or -1: it is not of the other one, or it has been here already */

#endif
