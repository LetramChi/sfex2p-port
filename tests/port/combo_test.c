/* combo_test.c - contador de golpes/dano (sin SDL/GL).
 * Uso: combo_test [franja.ppm] -> escribe una vista previa de la franja. */
#include "sfex_combo.h"
#include "sfex_panel.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void steps(SfexCombo* c, int n, uint8_t life, uint8_t count)
{
    for (int i = 0; i < n; i++) sfex_combo_step(c, life, count);
}

static void expect(const SfexCombo* c, const char* want)
{
    char t[32];
    sfex_combo_text(c, t, sizeof(t));
    if (strcmp(t, want) != 0) {
        fprintf(stderr, "esperaba '%s', salio '%s'\n", want, t);
        abort();
    }
}

int main(int argc, char** argv)
{
    SfexCombo c;
    sfex_combo_reset(&c);

    /* fuera de pelea (ranking del inicio): contador en 1 desde el principio */
    steps(&c, 10, 0, 1);
    steps(&c, 10, 0xFF, 1);
    expect(&c, "");

    /* inicio de round: la vida pasa de 0xFF a 200 sin golpes (antes daba
     * "1 HIT 55 DMG") */
    steps(&c, 3, 0xFF, 0);
    steps(&c, 5, 200, 0);
    expect(&c, "");

    /* un golpe suelto */
    sfex_combo_step(&c, 198, 1);
    steps(&c, 10, 198, 1);
    steps(&c, 5, 198, 0);
    expect(&c, "1 HIT 2 DMG");

    /* combo de 3; la vida baja un cuadro despues del contador */
    steps(&c, 2, 190, 0);
    sfex_combo_step(&c, 190, 1);
    sfex_combo_step(&c, 182, 1);
    sfex_combo_step(&c, 182, 2);
    sfex_combo_step(&c, 176, 3);
    steps(&c, 5, 176, 3);
    expect(&c, "3 HITS 14 DMG");
    steps(&c, 5, 176, 0);
    expect(&c, "3 HITS 14 DMG");      /* queda hasta el proximo combo */

    /* bloqueo: baja la vida sin contador -> no cambia */
    steps(&c, 3, 174, 0);
    expect(&c, "3 HITS 14 DMG");

    /* super de 6 golpes que mata en el tercero: la vida queda en 0xFF y el
     * contador sigue */
    sfex_combo_step(&c, 150, 1);
    sfex_combo_step(&c, 120, 2);
    sfex_combo_step(&c, 0xFF, 3);
    sfex_combo_step(&c, 0xFF, 4);
    sfex_combo_step(&c, 0xFF, 5);
    sfex_combo_step(&c, 0xFF, 6);
    expect(&c, "6 HITS 174 DMG");

    /* combo nuevo sin pasar por 0 (contador baja) */
    sfex_combo_reset(&c);
    steps(&c, 2, 100, 0);
    sfex_combo_step(&c, 90, 4);
    sfex_combo_step(&c, 85, 1);
    expect(&c, "1 HIT 5 DMG");
    {
        char pc[8];
        sfex_combo_pct(&c, pc, sizeof(pc));
        assert(!strcmp(pc, "3%"));               /* 5 de 200 = 2.5 -> 3 */
        c.dmg = 200; sfex_combo_pct(&c, pc, sizeof(pc)); assert(!strcmp(pc, "100%"));
        c.dmg = 15;  sfex_combo_pct(&c, pc, sizeof(pc)); assert(!strcmp(pc, "8%"));
        c.dmg = 5;
    }

    /* vista previa */
    int W = 640, H = 24;
    uint8_t* img = (uint8_t*)calloc((size_t)W * H, 4);
    assert(sfex_band_render(img, W, H, "5 HITS 34 DMG", "17%", "1 HIT 2 DMG", "1%"));
    assert(!sfex_band_render(img, 8, 4, "x", "", "y", ""));
    sfex_band_render(img, W, H, "15 HITS 200 DMG", "100%", "24 HITS 200 DMG", "100%");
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
