/* combo_test.c - contador de golpes/dano (sin SDL/GL).
 * Uso: combo_test [franja.ppm] -> escribe una vista previa de la franja. */
#include "sfex_combo.h"
#include "sfex_panel.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STAND 0x00
#define HURT  0x1C
#define BLOCK 0x16
#define THROWN 0x1A

static uint8_t s_act = STAND;   /* accion de quien recibe en los pasos */

static void steps(SfexCombo* c, int n, uint8_t life, uint8_t count)
{
    for (int i = 0; i < n; i++) sfex_combo_step(c, life, count, s_act);
}

static void step1(SfexCombo* c, uint8_t life, uint8_t count)
{
    sfex_combo_step(c, life, count, s_act);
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
    step1(&c, 198, 1);
    steps(&c, 10, 198, 1);
    steps(&c, 5, 198, 0);
    expect(&c, "1 HIT 2 DMG");

    /* combo de 3; la vida baja un cuadro despues del contador (antes, dano
     * de bloqueo hasta 190) */
    s_act = BLOCK;
    steps(&c, 2, 190, 0);
    s_act = STAND;
    step1(&c, 190, 1);
    step1(&c, 182, 1);
    step1(&c, 182, 2);
    step1(&c, 176, 3);
    steps(&c, 5, 176, 3);
    expect(&c, "3 HITS 14 DMG");
    steps(&c, 5, 176, 0);
    expect(&c, "3 HITS 14 DMG");      /* queda hasta el proximo combo */

    /* bloqueo: baja la vida sin contador -> no cambia */
    s_act = BLOCK;
    steps(&c, 3, 174, 0);
    expect(&c, "3 HITS 14 DMG");
    s_act = STAND;
    steps(&c, 3, 174, 0);
    expect(&c, "3 HITS 14 DMG");

    /* super de 6 golpes que mata en el tercero: la vida queda en 0xFF y el
     * contador sigue */
    step1(&c, 150, 1);
    step1(&c, 120, 2);
    step1(&c, 0xFF, 3);
    step1(&c, 0xFF, 4);
    step1(&c, 0xFF, 5);
    step1(&c, 0xFF, 6);
    expect(&c, "6 HITS 174 DMG");

    /* combo nuevo sin pasar por 0 (contador baja) */
    sfex_combo_reset(&c);
    steps(&c, 2, 100, 0);
    step1(&c, 90, 4);
    step1(&c, 85, 1);
    expect(&c, "1 HIT 5 DMG");
    {
        char pc[8];
        sfex_combo_pct(&c, pc, sizeof(pc));
        assert(!strcmp(pc, "3%"));               /* 5 de 200 = 2.5 -> 3 */
        c.dmg = 200; sfex_combo_pct(&c, pc, sizeof(pc)); assert(!strcmp(pc, "100%"));
        c.dmg = 15;  sfex_combo_pct(&c, pc, sizeof(pc)); assert(!strcmp(pc, "8%"));
        c.dmg = 5;
    }

    /* agarre: la vida baja sin contador y sin bloquear (en dos partes) */
    sfex_combo_reset(&c);
    steps(&c, 5, 200, 0);
    s_act = THROWN;
    steps(&c, 3, 200, 0);
    steps(&c, 4, 190, 0);
    steps(&c, 4, 176, 0);
    expect(&c, "1 HIT 24 DMG");
    s_act = STAND;
    steps(&c, 80, 176, 0);
    expect(&c, "1 HIT 24 DMG");       /* queda hasta el proximo combo */

    /* agarre y combo enseguida (dentro de la ventana): suma ambos */
    s_act = THROWN;
    steps(&c, 2, 160, 0);
    expect(&c, "1 HIT 16 DMG");
    s_act = HURT;
    steps(&c, 10, 160, 0);
    step1(&c, 150, 1);
    step1(&c, 140, 2);
    expect(&c, "2 HITS 36 DMG");
    steps(&c, 5, 140, 0);

    /* combo mucho despues del agarre: no suma */
    s_act = THROWN;
    steps(&c, 2, 130, 0);
    s_act = STAND;
    steps(&c, SFEX_THROW_WINDOW + 5, 130, 0);
    s_act = HURT;
    step1(&c, 120, 1);
    expect(&c, "1 HIT 10 DMG");
    steps(&c, 5, 120, 0);

    /* agarre que mata: vida a 0xFF sin contador */
    s_act = THROWN;
    steps(&c, 2, 0xFF, 0);
    expect(&c, "1 HIT 120 DMG");
    /* el round siguiente arranca en 0xFF -> 200 sin dano */
    s_act = STAND;
    steps(&c, 5, 0xFF, 0);
    steps(&c, 5, 200, 0);
    expect(&c, "1 HIT 120 DMG");

    /* KO por dano de bloqueo: la accion deja de ser 0x16 en el mismo cuadro */
    sfex_combo_reset(&c);
    s_act = BLOCK;
    steps(&c, 5, 3, 0);
    s_act = STAND;
    step1(&c, 0xFF, 0);
    expect(&c, "");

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
