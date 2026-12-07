/* sfex_glyphs.h - glifos propios para los paneles laterales.
 *
 *  - Flechas 8x8 de las 8 direcciones (se derivan de dos dibujos base).
 *  - Fuente mini 3x5 para rotulos de 2 letras en una celda de 8x8 ("L2", "LP").
 *
 * Dibujos originales del port, dominio publico.
 */
#ifndef SFEX_GLYPHS_H
#define SFEX_GLYPHS_H

#include <stdint.h>

/* Flecha hacia arriba y diagonal arriba-derecha; las demas salen por espejo
 * o trasposicion. '#' = pixel encendido. */
static const char* const SFEX_ARROW_UP[8] = {
    "...##...",
    "..####..",
    ".######.",
    "########",
    "...##...",
    "...##...",
    "...##...",
    "...##...",
};
static const char* const SFEX_ARROW_UR[8] = {
    "..######",
    "....####",
    "...#####",
    "..####.#",
    ".####..#",
    "####....",
    ".##.....",
    "........",
};

/* Fuente 3x5: cada caracter son 5 filas de 3 bits (bit 2 = columna izquierda). */
typedef struct SfexMini { char c; uint8_t rows[5]; } SfexMini;
static const SfexMini SFEX_MINI[] = {
    {'0', {7, 5, 5, 5, 7}}, {'1', {2, 6, 2, 2, 7}}, {'2', {7, 1, 7, 4, 7}},
    {'3', {7, 1, 3, 1, 7}}, {'4', {5, 5, 7, 1, 1}}, {'5', {7, 4, 7, 1, 7}},
    {'6', {7, 4, 7, 5, 7}}, {'7', {7, 1, 2, 2, 2}}, {'8', {7, 5, 7, 5, 7}},
    {'9', {7, 5, 7, 1, 7}},
    {'A', {2, 5, 7, 5, 5}}, {'C', {7, 4, 4, 4, 7}}, {'E', {7, 4, 6, 4, 7}},
    {'H', {5, 5, 7, 5, 5}}, {'K', {5, 6, 4, 6, 5}}, {'L', {4, 4, 4, 4, 7}},
    {'M', {5, 7, 7, 5, 5}}, {'P', {6, 5, 6, 4, 4}}, {'R', {6, 5, 6, 5, 5}},
    {'S', {7, 4, 7, 1, 7}}, {'T', {7, 2, 2, 2, 2}},
    {'X', {5, 5, 2, 5, 5}}, {'G', {7, 4, 5, 5, 7}}, {'B', {6, 5, 6, 5, 6}},
};

static inline const uint8_t* sfex_mini_rows(char c)
{
    for (unsigned i = 0; i < sizeof(SFEX_MINI) / sizeof(SFEX_MINI[0]); i++)
        if (SFEX_MINI[i].c == c) return SFEX_MINI[i].rows;
    return 0;
}

#endif /* SFEX_GLYPHS_H */
