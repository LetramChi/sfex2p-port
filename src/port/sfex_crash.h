/* sfex2p-port: failure reports.
 *
 * While everything goes well nothing is written to the disk. Next to the executable there may be:
 *   sfex_crash.txt    the game crashed or stopped because of an internal error
 *   sfex_freeze.txt   it stopped advancing for several seconds. If it goes on by itself later,
 *                     the file is deleted and a line stays in sfex_port.log
 * The reason for a normal close goes to sfex_port.log. */
#ifndef SFEX_CRASH_H
#define SFEX_CRASH_H

#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

void sfex_crash_install(void);            /* at the start of main(), from the main thread */
void sfex_crash_watch(void);              /* starts watching that the game advances */
void sfex_crash_pause(int paused);        /* menus and pauses: the game stops on purpose */
/* For the rollback test: which code the game was in during its first pauses of more than 100 ms. */
void sfex_stall_watch(void);
void sfex_stall_write(FILE* f);
uint32_t sfex_page_faults(void);
void sfex_closing(const char* why);       /* before each exit */

/* Internal error with no way out: leaves the report and closes. */
void psx_fatal_halt(const char* reason);

#ifdef __cplusplus
}
#endif
#endif
