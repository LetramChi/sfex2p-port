/* sfex_update.h - is there a newer version in this project's releases? It only tells (sfex_update.c). */
#ifndef SFEX_UPDATE_H
#define SFEX_UPDATE_H
#ifdef __cplusplus
extern "C" {
#endif

void sfex_update_begin(void);               /* asks GitHub, in a thread: nothing waits for it */
void sfex_update_frame(void);               /* says it on screen, once */
const char* sfex_update_version(void);      /* "0.2.0", or NULL if there is none or it is not known */
int  sfex_update_open(void);                /* its page, in the browser */

/* For the tests: the version that GitHub's answer names, if it is newer than mine. */
int  sfex_update_read(const char* answer, const char* mine, char* out, int cap);

#ifdef __cplusplus
}
#endif
#endif
