/* combo_test.c - hit/damage counter (without SDL/GL).
 * Usage: combo_test [strip.ppm] -> writes a preview of the strip. */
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

static uint8_t s_act = STAND;   /* action of the one being hit in the steps */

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
        fprintf(stderr, "expected '%s', got '%s'\n", want, t);
        abort();
    }
}

int main(int argc, char** argv)
{
    SfexCombo c;
    sfex_combo_reset(&c);

    /* outside a fight (ranking at the start): counter at 1 from the beginning */
    steps(&c, 10, 0, 1);
    steps(&c, 10, 0xFF, 1);
    expect(&c, "");

    /* start of the round: health goes from 0xFF to 200 without hits (it used to give
     * "1 HIT 55 DMG") */
    steps(&c, 3, 0xFF, 0);
    steps(&c, 5, 200, 0);
    expect(&c, "");

    /* a single hit */
    step1(&c, 198, 1);
    steps(&c, 10, 198, 1);
    steps(&c, 5, 198, 0);
    expect(&c, "1 HIT 2 DMG");

    /* combo of 3; health goes down one frame after the counter (before, block
     * damage down to 190) */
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
    expect(&c, "3 HITS 14 DMG");      /* stays until the next combo */

    /* block: health goes down without the counter -> does not change */
    s_act = BLOCK;
    steps(&c, 3, 174, 0);
    expect(&c, "3 HITS 14 DMG");
    s_act = STAND;
    steps(&c, 3, 174, 0);
    expect(&c, "3 HITS 14 DMG");

    /* 6-hit super that kills on the third: health stays at 0xFF and the
     * counter goes on */
    step1(&c, 150, 1);
    step1(&c, 120, 2);
    step1(&c, 0xFF, 3);
    step1(&c, 0xFF, 4);
    step1(&c, 0xFF, 5);
    step1(&c, 0xFF, 6);
    expect(&c, "6 HITS 174 DMG");

    /* new combo without passing through 0 (the counter goes down) */
    sfex_combo_reset(&c);
    steps(&c, 2, 100, 0);
    step1(&c, 90, 4);
    step1(&c, 85, 1);
    expect(&c, "1 HIT 5 DMG");
    {
        char pc[8];
        sfex_combo_pct(&c, pc, sizeof(pc));
        assert(!strcmp(pc, "3%"));               /* 5 of 200 = 2.5 -> 3 */
        c.dmg = 200; sfex_combo_pct(&c, pc, sizeof(pc)); assert(!strcmp(pc, "100%"));
        c.dmg = 15;  sfex_combo_pct(&c, pc, sizeof(pc)); assert(!strcmp(pc, "8%"));
        c.dmg = 5;
    }

    /* throw: health goes down without the counter and without blocking (in two parts) */
    sfex_combo_reset(&c);
    steps(&c, 5, 200, 0);
    s_act = THROWN;
    steps(&c, 3, 200, 0);
    steps(&c, 4, 190, 0);
    steps(&c, 4, 176, 0);
    expect(&c, "1 HIT 24 DMG");
    s_act = STAND;
    steps(&c, 80, 176, 0);
    expect(&c, "1 HIT 24 DMG");       /* stays until the next combo */

    /* throw and combo right after (inside the window): adds both */
    s_act = THROWN;
    steps(&c, 2, 160, 0);
    expect(&c, "1 HIT 16 DMG");
    s_act = HURT;
    steps(&c, 10, 160, 0);
    step1(&c, 150, 1);
    step1(&c, 140, 2);
    expect(&c, "2 HITS 36 DMG");
    steps(&c, 5, 140, 0);

    /* combo long after the throw: does not add */
    s_act = THROWN;
    steps(&c, 2, 130, 0);
    s_act = STAND;
    steps(&c, SFEX_THROW_WINDOW + 5, 130, 0);
    s_act = HURT;
    step1(&c, 120, 1);
    expect(&c, "1 HIT 10 DMG");
    steps(&c, 5, 120, 0);

    /* throw that kills: health to 0xFF without the counter */
    s_act = THROWN;
    steps(&c, 2, 0xFF, 0);
    expect(&c, "1 HIT 120 DMG");
    /* the next round starts at 0xFF -> 200 without damage */
    s_act = STAND;
    steps(&c, 5, 0xFF, 0);
    steps(&c, 5, 200, 0);
    expect(&c, "1 HIT 120 DMG");

    /* KO by block damage: the action stops being 0x16 on the same frame */
    sfex_combo_reset(&c);
    s_act = BLOCK;
    steps(&c, 5, 3, 0);
    s_act = STAND;
    step1(&c, 0xFF, 0);
    expect(&c, "");

    /* preview */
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
