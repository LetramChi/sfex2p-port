/* sfex_wide.h - ventana 16:9 con overlay y paneles laterales. */
#ifndef SFEX_WIDE_H
#define SFEX_WIDE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Plugin wide-overlay (registrado desde sfex_port.c). */
void sfex_wide_activate(void);
void sfex_wide_vblank(void);
void sfex_wide_reset(void);
void sfex_wide_restarted(void);      /* Restart game: paneles, victorias y medidor en cero */
int  sfex_wide_enabled(void);

/* Contenido de la franja inferior bajo el juego (opcion "bottom-band"). */
enum { SFEX_BAND_EMPTY = 0, SFEX_BAND_INFO = 1, SFEX_BAND_METER = 2 };
int  sfex_wide_band_mode(void);
/* Filas de la imagen corridas hacia arriba (= alto de la franja inferior, en
 * filas del juego de 240); 0 si la imagen esta en su lugar original. */
int  sfex_image_shift_rows(void);
/* 1 = sin franja negra: la linea de info va encima de la imagen. */
int  sfex_image_full(void);
/* Lee la opcion Arcade proportions y la aplica (sfex_port.c). */
void sfex_image_shape_refresh(void);
/* Vuelve a aplicar la posicion de la imagen (Auto depende de la franja). */
void sfex_image_position_refresh(void);
/* Callback de opcion en vivo del feature wide-overlay (menu F1). */
int  sfex_wide_option_changed(const char* option_id, const char* value);

/* Estado del control de un jugador (botones PS1, 1 = presionado), llamado
 * desde el transform de pad antes de que el port lo modifique. */
void sfex_wide_feed(uint32_t player, uint32_t pressed);

/* --- servicios compartidos de sfex_port.c --------------------------------- */
/* Registra (una vez por sesion) la captura de eventos y la capa HUD. */
void sfex_hooks_ensure(void);
void sfex_hooks_session_start(void);
/* Lo que el port le cambia a los botones de un jugador antes de que el juego los lea
 * (activo en bajo). held: el control tal cual; word: lo que va a leer el juego. */
void sfex_pad_filter(int player, uint16_t held, uint16_t* word);

/* Aviso "Loading..." al abrir (opcion Notifications > Loading note): on lo
 * publica, el vblank del plugin de notificaciones lo apaga cuando el juego
 * muestra imagen o llega al titulo. */
void sfex_wide_loading_note(int on);
void sfex_wide_loading_note_option(int enabled);
void sfex_wide_note_vblank(void);

/* Borra la linea del ultimo combo (golpes y dano). */
void sfex_wide_clear_combo(void);

/* Red (sfex_rollback.c): el medidor y los golpes se guardan y vuelven con el juego;
 * en los cuadros que se juegan de nuevo se cuentan otra vez. */
enum { SFEX_WIDE_MOMENTS = 17 };
void sfex_wide_moment(int slot, int save);
int  sfex_wide_moment_differs(int slot);
void sfex_wide_count_again(void);
void sfex_wide_state_loaded(void);
void* sfex_wide_look_save(void);                /* rebobinar: se libera con free */
void sfex_wide_look_load(const void* look);

#ifdef __cplusplus
}
#endif

#endif /* SFEX_WIDE_H */
