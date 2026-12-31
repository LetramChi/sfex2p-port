/* sfex2p-port: finding files without going through the disc and hiding the game's
 * loading messages (sfex_loads.c). */
#ifndef SFEX_LOADS_H
#define SFEX_LOADS_H

void sfex_loads_register(void);
void sfex_loads_clean(void);      /* erases the messages; called by sfex_cd.c */

#endif
