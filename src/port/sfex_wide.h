/* sfex_wide.h - 16:9 window with overlay and side panels. */
#ifndef SFEX_WIDE_H
#define SFEX_WIDE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* wide-overlay plugin (registered from sfex_port.c). */
void sfex_wide_activate(void);
void sfex_wide_vblank(void);
void sfex_wide_reset(void);
void sfex_wide_restarted(void);      /* Restart game: panels, wins and meter to zero */
int  sfex_wide_enabled(void);

/* Content of the bottom strip under the game ("bottom-band" option). */
enum { SFEX_BAND_EMPTY = 0, SFEX_BAND_INFO = 1, SFEX_BAND_METER = 2 };
int  sfex_wide_band_mode(void);
/* Rows the picture is moved up (= height of the bottom strip, in
 * rows of the game out of 240); 0 if the picture is in its original place. */
int  sfex_image_shift_rows(void);
/* 1 = without the black band: the info line goes over the picture. */
int  sfex_image_full(void);
/* Reads the Arcade proportions option and applies it (sfex_port.c). */
void sfex_image_shape_refresh(void);
/* Applies the picture's position again (Auto depends on the strip). */
void sfex_image_position_refresh(void);
/* Live option callback of the wide-overlay feature (F1 menu). */
int  sfex_wide_option_changed(const char* option_id, const char* value);

/* State of a player's controller (PS1 buttons, 1 = pressed), called
 * from the pad transform before the port modifies it. */
void sfex_wide_feed(uint32_t player, uint32_t pressed);

/* --- shared services of sfex_port.c --------------------------------------- */
/* Registers (once per session) the event capture and the HUD layer. */
void sfex_hooks_ensure(void);
void sfex_hooks_session_start(void);
/* What the port changes in a player's buttons before the game reads them
 * (active low). held: the controller as it is; word: what the game is going to read. */
void sfex_pad_filter(int player, uint16_t held, uint16_t* word);

/* "Loading..." message on opening (Notifications > Loading note option): on
 * publishes it, the notifications plugin's vblank turns it off when the game
 * shows a picture or reaches the title. */
void sfex_wide_loading_note(int on);
void sfex_wide_loading_note_option(int enabled);
void sfex_wide_note_vblank(void);

/* Clears the line of the last combo (hits and damage). */
void sfex_wide_clear_combo(void);

/* Network (sfex_rollback.c): the meter and the hits are saved and go back with the game;
 * on the frames played again they are counted again. */
enum { SFEX_WIDE_MOMENTS = 17 };
void sfex_wide_moment(int slot, int save);
int  sfex_wide_moment_differs(int slot);
void sfex_wide_count_again(void);
void sfex_wide_state_loaded(void);
void* sfex_wide_look_save(void);                /* rewinding: freed with free */
void sfex_wide_look_load(const void* look);

#ifdef __cplusplus
}
#endif

#endif /* SFEX_WIDE_H */
