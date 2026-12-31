/* sfex_log.h - the port's messages: to stderr and to sfex_port.log next to the exe.
 *
 * A different name from the one used when redirecting stderr (sfex_log.txt): if they
 * match, both write the same file and it ends up empty. stderr only
 * reaches a file if the game is opened redirected; besides, the
 * runtime may launch the process again (menu / launcher). Our own file is
 * written with the General setting "Save log (sfex_port.log)", on by
 * default: the previous session stays in sfex_port.old.log. */
#ifndef SFEX_LOG_H
#define SFEX_LOG_H

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
void sfex_logf(const char* fmt, ...);
/* Another thread writes it; before closing or a failure report, wait for it to finish. */
void sfex_log_flush(void);

/* The last messages, for the failure reports: 0 is the newest. */
#define SFEX_LOG_KEPT 32        /* power of 2 */
const char* sfex_log_last(int back);

#ifdef __cplusplus
}
#endif

#endif
