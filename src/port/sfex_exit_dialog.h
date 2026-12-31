/* sfex_exit_dialog.h - "EXIT GAME? NO / YES" dialog (logic + image).
 *
 * Without SDL or GL dependencies: it receives abstract actions and produces an
 * RGBA image that the HUD layer draws in the middle. Tested in tests/port.
 */
#ifndef SFEX_EXIT_DIALOG_H
#define SFEX_EXIT_DIALOG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum SfexDlgAction {
    SFEX_DLG_NONE = 0,
    SFEX_DLG_LEFT,
    SFEX_DLG_RIGHT,
    SFEX_DLG_TOGGLE,   /* tab / up / down: change option */
    SFEX_DLG_ACCEPT,   /* X / Enter */
    SFEX_DLG_CANCEL    /* O / Esc / Backspace */
} SfexDlgAction;

typedef enum SfexDlgResult {
    SFEX_DLG_OPEN = 0,     /* still open */
    SFEX_DLG_CLOSED_NO,    /* closed without leaving */
    SFEX_DLG_CLOSED_YES    /* the player chose to leave */
} SfexDlgResult;

/* Size of the base image (8x8 font pixels). The HUD layer scales it
 * by a whole number to keep the pixelated style. */
#define SFEX_DLG_W 160
#define SFEX_DLG_H 64

void sfex_dlg_open(void);           /* opens with NO marked */
int  sfex_dlg_is_open(void);
int  sfex_dlg_selected_yes(void);
SfexDlgResult sfex_dlg_input(SfexDlgAction a);

/* "Hold START" indicator: draws in the same image a box with
 * HOLD START TO EXIT and a progress bar (0..100). It does not open the dialog. */
void sfex_dlg_render_hold(const char* label, int percent);
/* SELECT held opens the F1 menu (sfex_port.c); the port's vblanks call it. */
void sfex_select_hold_vblank(void);

/* RGBA8 image (SFEX_DLG_W x SFEX_DLG_H, rows from top to bottom). */
const uint8_t* sfex_dlg_image(void);
/* Changes each time the image changes (to upload the texture only then). */
uint32_t sfex_dlg_image_version(void);

#ifdef __cplusplus
}
#endif

#endif /* SFEX_EXIT_DIALOG_H */
