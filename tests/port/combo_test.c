/* combo_test.c - contador de golpes/dano (sin SDL/GL).
 * Uso: combo_test [franja.ppm] -> escribe una vista previa de la franja. */
#include "sfex_combo.h"
#include "sfex_panel.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void steps(SfexCombo* c, int n, uint8_t life, uint8_t act)
{
    for (int i = 0; i < n; i++) sfex_combo_step(c, life, act);
}

int main(int argc, char** argv)
{
    SfexCombo c;
    char t[32];
    sfex_combo_reset(&c);
    steps(&c, 5, 200, SFEX_ACT_STAND);
    sfex_combo_text(&c, t, sizeof(t));
    assert(t[0] == '\0');

    /* un golpe suelto */
    sfex_combo_step(&c, 198, SFEX_ACT_HURT);
    steps(&c, 10, 198, SFEX_ACT_HURT);
    steps(&c, 5, 198, SFEX_ACT_STAND);
    sfex_combo_text(&c, t, sizeof(t));
    assert(strcmp(t, "1 HIT  2 DMG") == 0);

    /* combo de 3 (C2-like), con la accion cambiando un cuadro despues */
    sfex_combo_step(&c, 190, SFEX_ACT_STAND);
    steps(&c, 4, 190, SFEX_ACT_HURT);
    sfex_combo_step(&c, 180, SFEX_ACT_HURT);
    steps(&c, 2, 180, 0x13);            /* transitorio corto: sigue el combo */
    sfex_combo_step(&c, 170, SFEX_ACT_HURT);
    steps(&c, 10, 170, SFEX_ACT_STAND);
    sfex_combo_text(&c, t, sizeof(t));
    assert(strcmp(t, "3 HITS  28 DMG") == 0);

    /* golpe nuevo despues de recuperarse: combo nuevo */
    sfex_combo_step(&c, 165, SFEX_ACT_HURT);
    sfex_combo_text(&c, t, sizeof(t));
    assert(strcmp(t, "1 HIT  5 DMG") == 0);
    steps(&c, 10, 165, SFEX_ACT_STAND);

    /* dano por bloqueo: no cuenta */
    sfex_combo_step(&c, 163, SFEX_ACT_BLOCK);
    sfex_combo_text(&c, t, sizeof(t));
    assert(strcmp(t, "1 HIT  5 DMG") == 0);

    /* round nuevo: la vida sube, se mantiene el texto y el siguiente golpe
     * empieza combo nuevo */
    steps(&c, 3, 200, SFEX_ACT_STAND);
    sfex_combo_step(&c, 196, SFEX_ACT_HURT);
    sfex_combo_text(&c, t, sizeof(t));
    assert(strcmp(t, "1 HIT  4 DMG") == 0);

    /* vista previa */
    int W = 640, H = 24;
    uint8_t* img = (uint8_t*)calloc((size_t)W * H, 4);
    assert(sfex_band_render(img, W, H, "5 HITS  34 DMG", "1 HIT  2 DMG"));
    assert(!sfex_band_render(img, 8, 4, "x", "y"));
    sfex_band_render(img, W, H, "5 HITS  34 DMG", "1 HIT  2 DMG");
    if (argc > 1) {
        FILE* f = fopen(argv[1], "wb");
        fprintf(f, "P6 %d %d 255\n", W, H);
        for (int i = 0; i < W * H; i++) {
            uint8_t* p = img + i * 4;
            int a = p[3];
            fputc(p[0] * a / 255, f); fputc(p[1] * a / 255, f); fputc(p[2] * a / 255, f);
        }
        fclose(f);
    }
    free(img);
    puts("combo_test OK");
    return 0;
}
