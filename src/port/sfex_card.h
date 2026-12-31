/* sfex2p-port: which video card the game runs on, on machines with two (sfex_card.cpp).
 * It is Windows' per-program preference (Settings > Display > Graphics): the
 * system reads it when opening the program, so a change counts from the next time it is opened. */
#ifndef SFEX_CARD_H
#define SFEX_CARD_H
#ifdef __cplusplus
extern "C" {
#endif
/* choice: "auto", "integrated" or "dedicated". 1 = something else was written and it changed.
 * "auto" removes what was written and Windows decides. Outside Windows it does nothing. */
int sfex_card_set(const char* choice);
/* Opens the game again with the same arguments, waits for it to close and returns its exit
 * code; -1 = not possible, or this one is already the second. */
int sfex_card_reopen(void);
#ifdef __cplusplus
}
#endif
#endif
