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

/* Botones que guarda el historial: los fisicos del control PS1 (mascara
 * propia). Al dibujar se muestran como consola (simbolos PS1) o como arcade
 * (LP MP HP LK MK HK, con la configuracion de fabrica del juego:
 * cuadrado LP, triangulo MP, R1 HP, X LK, circulo MK, R2 HK). En la fase 3b
 * la traduccion saldra de la RAM (respeta la configuracion del jugador y
 * expande los atajos L1/L2). */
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

/* Entradas del historial: el panel muestra siempre estas 25, escaladas al
 * ancho del panel (mismo aspecto en ventana y pantalla completa). */
#define SFEX_HIST_MAX 25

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

/* Dibuja un panel en rgba (w x h, filas de arriba abajo, opaco). side 0 = P1
 * (izquierda), 1 = P2 (derecha). Siempre pinta el arte de fondo del margen;
 * con hist != NULL agrega la tarjeta con el historial (si el margen alcanza).
 * Devuelve 1 si dibujo algo. */
/* Arte de fondo de los margenes: imagen RGBA completa (pensada 16:9) que se
 * estira a la ventana, como el bezel del runtime. NULL = arte propio
 * procedural. El puntero debe seguir valido mientras se use. */
void sfex_panel_set_art(const uint8_t* rgba, int w, int h);
/* Arte de fabrica generado por el port (sin archivo): llena rgba (w x h) con
 * el fondo de los paneles a los lados y el degradado al centro. */
int sfex_panel_builtin_art(uint8_t* rgba, int w, int h);

/* Ancho de la imagen del juego para un alto dado. Proporcion del arcade: el
 * juego muestra 228 lineas de las 240 de un cuadro 4:3, asi que van en
 * 80:57 (4 * 240 : 3 * 228); si no, 4:3. */
#define SFEX_ARCADE_NUM 80
#define SFEX_ARCADE_DEN 57
void sfex_set_arcade_shape(int on);
int  sfex_arcade_shape(void);
int  sfex_game_width(int height);
/* Aviso de una linea (blanco con sombra, fondo transparente). */
void sfex_note_size(const char* text, int* w, int* h);
int sfex_note_render(uint8_t* rgba, int w, int h, const char* text);

/* Configuracion de botones del juego para un jugador (10 bytes de la RAM, en
 * orden LP MP HP LK MK HK PUNCHx3 KICKx3 EXCEL GUARD-BREAK; cada valor es el
 * boton PS1 asignado con bytes invertidos: cuadrado 0x80, triangulo 0x10, R1
 * 0x08, X 0x40, circulo 0x20, R2 0x02, L1 0x04, L2 0x01). NULL = la de
 * fabrica. En estilo arcade el historial traduce cada boton con esta tabla:
 * los atajos se muestran como los botones que activan (PUNCHx3 = LP MP HP). */
/* cfg: tabla de 10 codigos (NULL = fabrica). assigned: bits 0-9 de las acciones
 * que tienen boton (0 = desconocido: se deduce de la tabla). */
void sfex_panel_set_config(int side, const uint8_t cfg[10], uint16_t assigned);

/* Paso mas lento del ultimo super / Meteor (sfex_motion.h), junto a
 * "INPUTS": verde hasta 9 cuadros, amarillo 10, rojo desde 11. frames <= 0 lo
 * oculta.
 * Llamar antes de sfex_panel_render (y forzar el redibujo). */
void sfex_panel_set_motion(int side, int frames);

/* Nombre a mostrar sobre el panel de cada jugador (NULL = nada). */
void sfex_panel_set_name(int side, const char* name);

/* Estilo de los botones en el historial. */
enum { SFEX_STYLE_ARCADE = 0, SFEX_STYLE_CONSOLE = 1 };

int sfex_panel_render(uint8_t* rgba, int w, int h, int side, int style,
                      const SfexHistory* hist);

/* Peleas ganadas de cada jugador, junto al "P1"/"P2" de la tarjeta; < 0 la
 * oculta. Llamar antes de sfex_panel_render (y forzar el redibujo). */
void sfex_panel_set_wins(int side, int wins);

/* Franja inferior (linea de informacion): fondo transparente, texto de P1
 * alineado a la izquierda y de P2 a la derecha, con el color de cada jugador.
 * left/right pueden ser NULL o "". Devuelve 0 si w/h no sirven. */
int sfex_band_render(uint8_t* rgba, int w, int h, const char* left, const char* left_pct,
                     const char* right, const char* right_pct);

/* Medidor de cuadros (recuadro semitransparente, estilo KOF XI): fila de
 * celdas de P1 y de P2 (cells[i] = SFEX_FM_*, bit 0x80 = pausa del impacto),
 * "P1"/"P2" a la izquierda, largo de cada tramo, regla cada 10 cuadros, y el
 * ultimo golpe de cada lado (P1 arriba, P2 abajo) con la ventaja a la derecha
 * (sign: verde > 0, rojo < 0). s = escala de la fuente (8 px). */
int sfex_meter_box_height(int s);
/* Ancho exacto del recuadro para un ancho disponible: las celdas miden un
 * numero entero de pixeles, asi que sobra un resto; con este ancho no queda
 * hueco a la derecha y el contenido se ve centrado. */
int sfex_meter_fit_width(int avail, int s, int cols);
int sfex_meter_render(uint8_t* rgba, int w, int h, int s, const uint8_t* cells0,
                      const uint8_t* cells1, int len, int cols,
                      const char* text0, const char* adv0, int sign0,
                      const char* text1, const char* adv1, int sign1);

#ifdef __cplusplus
}
#endif

#endif /* SFEX_PANEL_H */
