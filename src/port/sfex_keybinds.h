/* sfex2p-port: which key is each of the players' buttons, keybinds.ini (sfex_keybinds.c). */
#ifndef SFEX_KEYBINDS_H
#define SFEX_KEYBINDS_H
#include <stdint.h>
#include "sfex_sdl.h"
#ifdef __cplusplus
extern "C" {
#endif

#define PSXKB_MAX_PLAYERS 5
#define PSXKB_MOUSE_SC_BASE 512
#define PSXKB_MOUSE_SC(btn) ((SDL_Scancode)(PSXKB_MOUSE_SC_BASE + (btn)))
#define PSXKB_IS_MOUSE_SC(sc) \
    ((int)(sc) > PSXKB_MOUSE_SC_BASE && (int)(sc) <= PSXKB_MOUSE_SC_BASE + 5)
typedef struct {
    SDL_Scancode up, down, left, right;
    SDL_Scancode cross, circle, square, triangle;
    SDL_Scancode l1, r1, l2, r2;
    SDL_Scancode l3, r3;
    SDL_Scancode start, select;
    SDL_Scancode ls_up, ls_down, ls_left, ls_right;
    SDL_Scancode rs_up, rs_down, rs_left, rs_right;
} PsxPlayerBinds;
typedef struct {
    PsxPlayerBinds player[PSXKB_MAX_PLAYERS];
} PsxKeyBinds;
void psx_keybinds_init(const char *exe_path);
void psx_keybinds_clear_session_players(void);
void psx_keybinds_host_keys(const uint8_t *keys, uint8_t out[SDL_NUM_SCANCODES]);
uint16_t psx_keybinds_pad_word(const uint8_t *keys, int player);

#ifdef __cplusplus
}
#endif
#endif
