/* sfex_panel.h - historial de botones y dibujo de los paneles laterales.
 *
 * Sin SDL ni GL: recibe el estado del control por cuadro y dibuja una imagen
 * RGBA del tamano del margen lateral. Se prueba en tests/port.
 */
#ifndef SFEX_PANEL_H
#define SFEX_PANEL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Botones que muestra el historial (mascara propia, no la del PS1). Fase 3a:
 * botones fisicos del control PS1. En la fase 3b se agregan los 6 botones del
 * juego, ya traducidos desde la RAM. */
enum {
    SFEX_BTN_SQUARE   = 1u << 0,
    SFEX_BTN_TRIANGLE = 1u << 1,
    SFEX_BTN_CIRCLE   = 1u << 2,
    SFEX_BTN_CROSS    = 1u << 3,
    SFEX_BTN_L1       = 1u << 4,
    SFEX_BTN_L2       = 1u << 5,
    SFEX_BTN_R1       = 1u << 6,
    SFEX_BTN_R2       = 1u << 7,
    SFEX_BTN_START    = 1u << 8,
    SFEX_BTN_SELECT   = 1u << 9,
    SFEX_BTN_COUNT    = 10
};

#define SFEX_HIST_MAX 40

typedef struct SfexHistEntry {
    uint8_t dir;        /* 1..9 en notacion numerica (5 = neutro) */
    uint16_t buttons;   /* SFEX_BTN_* */
    uint16_t frames;    /* cuadros que se mantuvo (tope 999) */
} SfexHistEntry;

typedef struct SfexHistory {
    SfexHistEntry e[SFEX_HIST_MAX]; /* e[0] = el mas reciente */
    int count;
    uint32_t version;               /* cambia cuando cambia lo que se ve */
} SfexHistory;

void sfex_hist_clear(SfexHistory* h);
/* Un cuadro de juego con el control en ese estado. */
void sfex_hist_push(SfexHistory* h, uint8_t dir, uint16_t buttons);

/* Convierte los botones PS1 (activos en ALTO: 1 = presionado) a direccion
 * numerica y mascara SFEX_BTN_*. */
uint8_t sfex_pad_dir(uint32_t pressed);
uint16_t sfex_pad_buttons(uint32_t pressed);

/* Dibuja un panel en rgba (w x h, filas de arriba abajo). side 0 = P1
 * (izquierda), 1 = P2 (derecha). Devuelve 0 si el margen es muy angosto. */
int sfex_panel_render(uint8_t* rgba, int w, int h, int side, const SfexHistory* hist);

#ifdef __cplusplus
}
#endif

#endif /* SFEX_PANEL_H */
