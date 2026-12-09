/* sfex_exit_dialog.c - logica e imagen del dialogo de salida. */
#include "sfex_exit_dialog.h"
#include "font8x8_basic.h"

#include <string.h>

static int s_open;
static int s_yes;            /* 0 = NO marcado (por defecto), 1 = YES */
static uint32_t s_version;
static uint8_t s_img[SFEX_DLG_W * SFEX_DLG_H * 4];

typedef struct Rgba { uint8_t r, g, b, a; } Rgba;

/* Tema "clasico oscuro" del menu F2 de KOF XI: naranja sobre carbon. */
static const Rgba C_BG     = { 24, 24, 28, 230 };
static const Rgba C_BORDER = { 255, 140, 0, 255 };
static const Rgba C_TITLE  = { 255, 140, 0, 255 };
static const Rgba C_SEL    = { 255, 224, 72, 255 };
static const Rgba C_UNSEL  = { 150, 150, 150, 255 };
static const Rgba C_HINT   = { 120, 120, 120, 255 };

static void px(int x, int y, Rgba c)
{
    if (x < 0 || y < 0 || x >= SFEX_DLG_W || y >= SFEX_DLG_H) return;
    uint8_t* p = &s_img[(y * SFEX_DLG_W + x) * 4];
    p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = c.a;
}

static void text(int x, int y, const char* s, Rgba c)
{
    for (; *s; s++, x += 8) {
        unsigned ch = (unsigned char)*s;
        if (ch > 127) ch = '?';
        for (int row = 0; row < 8; row++) {
            unsigned bits = font8x8_basic[ch][row];
            for (int col = 0; col < 8; col++)
                if (bits & (1u << col)) px(x + col, y + row, c);
        }
    }
}

static int text_w(const char* s) { return (int)strlen(s) * 8; }

static void redraw(void)
{
    for (int y = 0; y < SFEX_DLG_H; y++)
        for (int x = 0; x < SFEX_DLG_W; x++) {
            int edge = (x == 0 || y == 0 || x == SFEX_DLG_W - 1 || y == SFEX_DLG_H - 1);
            px(x, y, edge ? C_BORDER : C_BG);
        }

    const char* title = "EXIT GAME?";
    text((SFEX_DLG_W - text_w(title)) / 2, 10, title, C_TITLE);

    /* Opciones: la marcada lleva > < y color amarillo. */
    const char* no  = s_yes ? " NO " : ">NO<";
    const char* yes = s_yes ? ">YES<" : " YES ";
    int total = text_w(no) + 24 + text_w(yes);
    int x0 = (SFEX_DLG_W - total) / 2;
    text(x0, 28, no, s_yes ? C_UNSEL : C_SEL);
    text(x0 + text_w(no) + 24, 28, yes, s_yes ? C_SEL : C_UNSEL);

    const char* hint = "X:OK  O:BACK";
    text((SFEX_DLG_W - text_w(hint)) / 2, 46, hint, C_HINT);

    s_version++;
}

void sfex_dlg_open(void)
{
    s_open = 1;
    s_yes = 0;
    redraw();
}

int sfex_dlg_is_open(void) { return s_open; }
int sfex_dlg_selected_yes(void) { return s_yes; }

SfexDlgResult sfex_dlg_input(SfexDlgAction a)
{
    if (!s_open) return SFEX_DLG_CLOSED_NO;
    switch (a) {
    case SFEX_DLG_LEFT:   if (s_yes) { s_yes = 0; redraw(); } break;
    case SFEX_DLG_RIGHT:  if (!s_yes) { s_yes = 1; redraw(); } break;
    case SFEX_DLG_TOGGLE: s_yes = !s_yes; redraw(); break;
    case SFEX_DLG_ACCEPT:
        s_open = 0;
        return s_yes ? SFEX_DLG_CLOSED_YES : SFEX_DLG_CLOSED_NO;
    case SFEX_DLG_CANCEL:
        s_open = 0;
        return SFEX_DLG_CLOSED_NO;
    default: break;
    }
    return SFEX_DLG_OPEN;
}

const uint8_t* sfex_dlg_image(void) { return s_img; }
uint32_t sfex_dlg_image_version(void) { return s_version; }

void sfex_dlg_render_hold(const char* label, int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    /* fondo transparente fuera del recuadro */
    memset(s_img, 0, sizeof(s_img));
    const int bx = 4, by = 18, bw = SFEX_DLG_W - 8, bh = 28;
    for (int y = by; y < by + bh; y++)
        for (int x = bx; x < bx + bw; x++) {
            int edge = (x == bx || y == by || x == bx + bw - 1 || y == by + bh - 1);
            px(x, y, edge ? C_BORDER : C_BG);
        }
    const char* t = label ? label : "";
    text((SFEX_DLG_W - text_w(t)) / 2, by + 5, t, C_TITLE);
    const int barx = bx + 8, bary = by + 18, barw = bw - 16, barh = 4;
    int fill = barw * percent / 100;
    for (int y = bary; y < bary + barh; y++)
        for (int x = barx; x < barx + barw; x++)
            px(x, y, x < barx + fill ? C_SEL : C_HINT);
    s_version++;
}
