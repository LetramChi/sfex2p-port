/* sfex_exit_dialog.h - dialogo "EXIT GAME? NO / YES" (logica + imagen).
 *
 * Sin dependencias de SDL ni GL: recibe acciones abstractas y produce una
 * imagen RGBA que la capa HUD dibuja centrada. Se prueba en tests/port.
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
    SFEX_DLG_TOGGLE,   /* tab / arriba / abajo: cambiar opcion */
    SFEX_DLG_ACCEPT,   /* X / Enter */
    SFEX_DLG_CANCEL    /* O / Esc / Backspace */
} SfexDlgAction;

typedef enum SfexDlgResult {
    SFEX_DLG_OPEN = 0,     /* sigue abierto */
    SFEX_DLG_CLOSED_NO,    /* se cerro sin salir */
    SFEX_DLG_CLOSED_YES    /* el jugador eligio salir */
} SfexDlgResult;

/* Tamano de la imagen base (pixeles de fuente 8x8). La capa HUD la escala
 * por un entero para mantener el estilo pixelado. */
#define SFEX_DLG_W 160
#define SFEX_DLG_H 64

void sfex_dlg_open(void);           /* abre con NO marcado */
int  sfex_dlg_is_open(void);
int  sfex_dlg_selected_yes(void);
SfexDlgResult sfex_dlg_input(SfexDlgAction a);

/* Indicador "mantener START": dibuja en la misma imagen un recuadro con
 * HOLD START TO EXIT y una barra de progreso (0..100). No abre el dialogo. */
void sfex_dlg_render_hold(const char* label, int percent);
/* SELECT mantenido abre el menu F10 (sfex_port.c); lo llaman los vblank del port. */
void sfex_select_hold_vblank(void);

/* Imagen RGBA8 (SFEX_DLG_W x SFEX_DLG_H, filas de arriba hacia abajo). */
const uint8_t* sfex_dlg_image(void);
/* Cambia cada vez que la imagen cambia (para subir la textura solo entonces). */
uint32_t sfex_dlg_image_version(void);

#ifdef __cplusplus
}
#endif

#endif /* SFEX_EXIT_DIALOG_H */
