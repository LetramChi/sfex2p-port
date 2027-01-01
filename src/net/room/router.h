/* Copyright (C) 2026 LetramChi and contributors. AGPL-3.0, with the terms of NOTICE.md */
/* router.h - the router is asked to let in what comes to the room's port, as players did by hand: by NAT-PMP or by UPnP, whichever it has. With it a PC can be reached by one whose router
 * uses another port for each address. In threads: nothing here stops a frame. */
#ifndef PORT_ROUTER_H
#define PORT_ROUTER_H
#include "line.h"

extern int router_may;                  /* "netplay.open_port", in settings.toml */
void router_open(int port);             /* UDP, of this PC */
int router_there(NETPLACE *to);         /* 0: it is being asked; 1: it is open, and this is how it is seen from outside (without address, if the router does not say it); -1: it is not */
const char *router_says(void);          /* for the log, without addresses */
int router_renewed(void);               /* how many times it has been asked for again, as its time was ending */
void router_close(void);                /* it is shut again. If the PC goes off with it open, the router shuts it in two hours or less */

#endif
