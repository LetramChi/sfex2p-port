/* sfex_training.h - recording and playing back the dummy in Practice.
 *
 * With PARTNER ACTION on HUMAN the game moves the dummy with P2's controller.
 * The port drives that port, so no
 * second controller is needed:
 *   L3 or F1  record / finish: P1's controller drives P2 (P1 stays still)
 *   R3 or F2  play back / stop: P2 repeats what was recorded (once or in a loop)
 * Maximum length: "length" option (15 / 30 / 60 s).
 * Only in Practice fights.
 */
#ifndef SFEX_TRAINING_H
#define SFEX_TRAINING_H

#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

void sfex_training_activate(void);
void sfex_training_reset(void);
void sfex_training_vblank(void);
int  sfex_training_option_changed(const char* option_id, const char* value);

/* 1 = the port drives P2 and leaves its buttons in *word (active low). */
int sfex_training_p2(uint16_t* word);

/* From the button filter (sfex_port.c), on each read of the player (active high).
 * stock = what the runtime gives the game (with the stick already on the d-pad);
 * host = the raw controller (has L3 / R3, which the digital pad does not).
 * Returns 1 if that player must stay neutral (P1 while recording). */
int sfex_training_transform(int player, uint32_t stock, uint32_t host);

/* Keyboard: F1 record, F2 play back. Returns 1 if it consumed the key. */
int sfex_training_key(int keycode, int down, int repeat);

#ifdef __cplusplus
}
#endif
#endif
