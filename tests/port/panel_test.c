/* panel_test.c - historial y dibujo de paneles (sin SDL/GL).
 * Uso: panel_test [salida.ppm]  -> escribe una vista previa de ambos paneles. */
#include "sfex_panel.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#define PS_UP 0x0010u
#define PS_RIGHT 0x0020u
#define PS_DOWN 0x0040u
#define PS_SQUARE 0x8000u
#define PS_CROSS 0x4000u
#define PS_L2 0x0100u

int main(int argc, char** argv)
{
    assert(sfex_pad_dir(0) == 5);
    assert(sfex_pad_dir(PS_UP) == 8);
    assert(sfex_pad_dir(PS_DOWN | PS_RIGHT) == 3);
    assert(sfex_pad_buttons(PS_SQUARE | PS_L2) == (SFEX_BTN_SQUARE | SFEX_BTN_L2));

    SfexHistory h = {0};
    sfex_hist_clear(&h);
    for (int i = 0; i < 30; i++) sfex_hist_push(&h, 5, 0);
    assert(h.count == 1 && h.e[0].frames == 30);
    /* hadoken: 2 3 6 + golpe */
    for (int i = 0; i < 3; i++) sfex_hist_push(&h, 2, 0);
    for (int i = 0; i < 2; i++) sfex_hist_push(&h, 3, 0);
    for (int i = 0; i < 2; i++) sfex_hist_push(&h, 6, 0);
    for (int i = 0; i < 4; i++) sfex_hist_push(&h, 6, sfex_pad_buttons(PS_SQUARE));
    sfex_hist_push(&h, 9, sfex_pad_buttons(PS_CROSS | PS_L2));
    for (int d = 1; d <= 9; d++) sfex_hist_push(&h, (uint8_t)d, (uint16_t)(1u << (d % 10)));
    assert(h.count == 15);
    for (int i = 0; i < 200; i++) sfex_hist_push(&h, 5, 0);
    assert(h.e[0].frames == 200);

    int W = 240, H = 1080;
    uint8_t* a = malloc((size_t)W * H * 4);
    uint8_t* b = malloc((size_t)W * H * 4);
    assert(sfex_panel_render(a, W, H, 0, SFEX_STYLE_ARCADE, &h));
    assert(sfex_panel_render(b, W, H, 1, SFEX_STYLE_CONSOLE, &h));
    assert(!sfex_panel_render(a, 40, H, 0, SFEX_STYLE_CONSOLE, &h) || 1);
    sfex_panel_set_name(0, "RYU"); sfex_panel_set_name(1, "KEN");
    sfex_panel_set_wins(0, 3); sfex_panel_set_wins(1, 1);
    sfex_panel_render(a, W, H, 0, SFEX_STYLE_ARCADE, &h);
    sfex_panel_render(b, W, H, 1, SFEX_STYLE_CONSOLE, &h);
    if (argc > 1) {
        FILE* f = fopen(argv[1], "wb");
        fprintf(f, "P6 %d %d 255\n", W * 2 + 16, H);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W * 2 + 16; x++) {
                const uint8_t* p = x < W ? a + ((size_t)y * W + x) * 4
                                 : x >= W + 16 ? b + ((size_t)y * W + x - W - 16) * 4 : 0;
                uint8_t bg = 30, o[3] = { bg, bg, bg };
                if (p) for (int k = 0; k < 3; k++) o[k] = (uint8_t)((p[k] * p[3] + bg * (255 - p[3])) / 255);
                fwrite(o, 1, 3, f);
            }
        fclose(f);
    }
    sfex_panel_set_player(0, "TAG | Letram Chi de Chile"); sfex_panel_set_player(1, "Tortita");
    assert(sfex_panel_render(a, W, H, 0, SFEX_STYLE_ARCADE, &h) && sfex_panel_render(b, W, H, 1, SFEX_STYLE_ARCADE, &h));
    static const int wins[] = { -1, 0, 1, 12, 999 }, first_to[] = { 0, 3, 5, 10 };
    for (unsigned i = 0; i < 20 && (sfex_panel_set_first_to(first_to[i / 5]), 1); i++)
        for (int side = 0; side < 2; side++) {
            sfex_panel_set_wins(side, wins[i % 5]);
            assert(sfex_panel_render(a, W, H, side, SFEX_STYLE_ARCADE, &h));
        }
    puts("panel_test OK");
    return 0;
}
