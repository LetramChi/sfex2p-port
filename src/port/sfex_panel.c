/* sfex_panel.c - button history and drawing of the side panels. */
#include "sfex_frames.h"
#include "../menu/psx_menu_font.h"
#include "sfex_panel.h"
#include "sfex_motion.h"
#include "sfex_glyphs.h"
#include "font8x8_basic.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

/* --- PS1 buttons (bit = 1 pressed, already inverted) ---------------------- */
#define PS_SELECT   0x0001u
#define PS_START    0x0008u
#define PS_UP       0x0010u
#define PS_RIGHT    0x0020u
#define PS_DOWN     0x0040u
#define PS_LEFT     0x0080u
#define PS_L2       0x0100u
#define PS_R2       0x0200u
#define PS_L1       0x0400u
#define PS_R1       0x0800u
#define PS_TRIANGLE 0x1000u
#define PS_CIRCLE   0x2000u
#define PS_CROSS    0x4000u
#define PS_SQUARE   0x8000u

uint8_t sfex_pad_dir(uint32_t p)
{
    int x = ((p & PS_RIGHT) ? 1 : 0) - ((p & PS_LEFT) ? 1 : 0);
    int y = ((p & PS_UP) ? 1 : 0) - ((p & PS_DOWN) ? 1 : 0);
    /* numeric notation: 7 8 9 / 4 5 6 / 1 2 3 */
    return (uint8_t)(5 + x + 3 * y);
}

uint16_t sfex_pad_buttons(uint32_t p)
{
    uint16_t b = 0;
    if (p & PS_SQUARE)   b |= SFEX_BTN_SQUARE;
    if (p & PS_TRIANGLE) b |= SFEX_BTN_TRIANGLE;
    if (p & PS_CIRCLE)   b |= SFEX_BTN_CIRCLE;
    if (p & PS_CROSS)    b |= SFEX_BTN_CROSS;
    if (p & PS_L1)       b |= SFEX_BTN_L1;
    if (p & PS_L2)       b |= SFEX_BTN_L2;
    if (p & PS_R1)       b |= SFEX_BTN_R1;
    if (p & PS_R2)       b |= SFEX_BTN_R2;
    if (p & PS_START)    b |= SFEX_BTN_START;
    if (p & PS_SELECT)   b |= SFEX_BTN_SELECT;
    return b;
}

/* --- history --------------------------------------------------------------- */
#define FRAMES_CAP 999
#define FRAMES_SHOWN 99   /* beyond this the image does not change */

void sfex_hist_clear(SfexHistory* h)
{
    uint32_t v = h->version;
    memset(h, 0, sizeof(*h));
    h->version = v + 1;
}

void sfex_hist_push(SfexHistory* h, uint8_t dir, uint16_t buttons)
{
    if (h->count > 0 && h->e[0].dir == dir && h->e[0].buttons == buttons) {
        if (h->e[0].frames < FRAMES_CAP) {
            h->e[0].frames++;
            if (h->e[0].frames <= FRAMES_SHOWN + 1) h->version++;
        }
        return;
    }
    int n = h->count < SFEX_HIST_MAX ? h->count : SFEX_HIST_MAX - 1;
    memmove(&h->e[1], &h->e[0], (size_t)n * sizeof(h->e[0]));
    h->e[0].dir = dir;
    h->e[0].buttons = buttons;
    h->e[0].frames = 1;
    h->count = n + 1;
    h->version++;
}

/* --- drawing ---------------------------------------------------------------- */
typedef struct Canvas { uint8_t* p; int w, h, stride; } Canvas;   /* stride 0 = w */
typedef struct Rgba { uint8_t r, g, b, a; } Rgba;

static const Rgba C_CARD  = { 8, 10, 18, 150 };
static const Rgba C_TEXT  = { 236, 238, 244, 255 };
static const Rgba C_DIM   = { 128, 134, 150, 255 };
static const Rgba C_P1    = { 255, 122, 26, 255 };
static const Rgba C_P2    = { 40, 150, 255, 255 };
static const Rgba C_SQ    = { 255, 111, 181, 255 };
static const Rgba C_TRI   = { 61, 220, 132, 255 };
static const Rgba C_CIR   = { 255, 77, 77, 255 };
static const Rgba C_CRS   = { 90, 160, 255, 255 };
static const Rgba C_SHLD  = { 200, 204, 214, 255 };
/* arcade: light blue, medium yellow, heavy red (P and K are told apart by the letter) */
static const Rgba C_LIGHT = { 70, 150, 255, 255 };
static const Rgba C_MED   = { 255, 200, 40, 255 };
static const Rgba C_HEAVY = { 240, 60, 60, 255 };

static void put(Canvas* c, int x, int y, Rgba col)
{
    if (x < 0 || y < 0 || x >= c->w || y >= c->h) return;
    uint8_t* d = c->p + ((size_t)y * (c->stride ? c->stride : c->w) + x) * 4;
    if (col.a == 255 || d[3] == 0) {
        d[0] = col.r; d[1] = col.g; d[2] = col.b; d[3] = col.a;
        return;
    }
    /* blends over what is already there (semi-transparent background) */
    int a = col.a, ia = 255 - a;
    d[0] = (uint8_t)((col.r * a + d[0] * ia) / 255);
    d[1] = (uint8_t)((col.g * a + d[1] * ia) / 255);
    d[2] = (uint8_t)((col.b * a + d[2] * ia) / 255);
    d[3] = (uint8_t)(a + d[3] * ia / 255);
}

static void fill(Canvas* c, int x, int y, int w, int h, Rgba col)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > c->w) w = c->w - x;
    if (y + h > c->h) h = c->h - y;
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) put(c, i, j, col);
}

/* logical 8x8 cell scaled by s */
static void cell_px(Canvas* c, int cx, int cy, int s, int px, int py, Rgba col)
{
    fill(c, cx + px * s, cy + py * s, s, s, col);
}

static void draw_char(Canvas* c, int x, int y, int s, char ch, Rgba col)
{
    unsigned u = (unsigned char)ch;
    if (u >= 128) return;
    for (int r = 0; r < 8; r++) {
        uint8_t bits = (uint8_t)font8x8_basic[u][r];
        for (int b = 0; b < 8; b++)
            if (bits & (1u << b)) cell_px(c, x, y, s, b, r, col);
    }
}

static void draw_text(Canvas* c, int x, int y, int s, const char* t, Rgba col)
{
    for (; *t; t++, x += 8 * s) draw_char(c, x, y, s, *t, col);
}

#define NAME_CHARS 8
typedef struct SmoothMask {
    char text[32];
    float cw, ch;
    int w, h;
    uint8_t* a;          /* alpha per pixel */
} SmoothMask;
static SmoothMask s_masks[6];
static int s_mask_next;

static const SmoothMask* smooth_mask(const char* t, float cw, float ch)
{
    for (int i = 0; i < 6; i++)
        if (s_masks[i].a && s_masks[i].cw == cw && s_masks[i].ch == ch &&
            !strncmp(s_masks[i].text, t, sizeof(s_masks[i].text)))
            return &s_masks[i];
    SmoothMask* m = &s_masks[s_mask_next];
    s_mask_next = (s_mask_next + 1) % 6;
    const int SS = 4;
    int n = (int)strlen(t);
    int W = (int)(cw * (float)n) + 1, H = (int)ch + 1;
    uint8_t* a = (uint8_t*)realloc(m->a, (size_t)W * H);
    if (!a) return NULL;
    memset(a, 0, (size_t)W * H);
    for (int py = 0; py < H; py++)
        for (int px = 0; px < W; px++) {
            int hit = 0;
            for (int sy = 0; sy < SS; sy++)
                for (int sx = 0; sx < SS; sx++) {
                    float fx = ((float)px + ((float)sx + 0.5f) / SS) / cw;
                    float fy = ((float)py + ((float)sy + 0.5f) / SS) / ch * 8.0f;
                    int ci = (int)fx;
                    if (ci < 0 || ci >= n || fy < 0.0f || fy >= 8.0f) continue;
                    unsigned u = (unsigned char)t[ci];
                    if (u >= 128) continue;
                    int gx = (int)((fx - (float)ci) * 8.0f);
                    if ((uint8_t)font8x8_basic[u][(int)fy] & (1u << gx)) hit++;
                }
            a[(size_t)py * W + px] = (uint8_t)(255 * hit / (SS * SS));
        }
    snprintf(m->text, sizeof(m->text), "%s", t);
    m->cw = cw;
    m->ch = ch;
    m->w = W;
    m->h = H;
    m->a = a;
    return m;
}

/* Text of fractional size: each letter measures cw x ch pixels, with a smoothed
 * edge (4x4 samples per pixel over the 8x8 font). The mask is
 * kept: the panel is redrawn up to every frame and the name hardly ever changes. */
static void draw_text_smooth(Canvas* c, int x, int y, float cw, float ch, const char* t, Rgba col)
{
    if (cw <= 0.0f || ch <= 0.0f || !t[0]) return;
    const SmoothMask* m = smooth_mask(t, cw, ch);
    if (!m) return;
    for (int py = 0; py < m->h; py++)
        for (int px = 0; px < m->w; px++) {
            uint8_t al = m->a[(size_t)py * m->w + px];
            if (!al) continue;
            Rgba k = col;
            k.a = (uint8_t)(col.a * al / 255);
            put(c, x + px, y + py, k);
        }
}

/* two letters of the mini font in an 8x8 cell (columns 0-2 and 4-6, rows 1-5) */
static void draw_mini2(Canvas* c, int x, int y, int s, const char* two, Rgba col)
{
    for (int k = 0; k < 2 && two[k]; k++) {
        const uint8_t* rows = sfex_mini_rows(two[k]);
        if (!rows) continue;
        for (int r = 0; r < 5; r++)
            for (int b = 0; b < 3; b++)
                if (rows[r] & (4u >> b)) cell_px(c, x, y, s, k * 4 + b, r + 2, col);
    }
}

static void draw_arrow(Canvas* c, int x, int y, int s, uint8_t dir, Rgba col)
{
    if (dir == 5) { /* neutral: dot */
        fill(c, x + 3 * s, y + 3 * s, 2 * s, 2 * s, C_DIM);
        return;
    }
    int diag = (dir == 7 || dir == 9 || dir == 1 || dir == 3);
    const char* const* g = diag ? SFEX_ARROW_UR : SFEX_ARROW_UP;
    for (int r = 0; r < 8; r++)
        for (int b = 0; b < 8; b++) {
            int sr = r, sb = b;
            if (diag) {
                if (dir == 7 || dir == 1) sb = 7 - b;     /* horizontal mirror */
                if (dir == 1 || dir == 3) sr = 7 - r;     /* vertical mirror */
            } else if (dir == 2) {
                sr = 7 - r;
            } else if (dir == 4) {
                sr = b; sb = r;                           /* transpose: left */
            } else if (dir == 6) {
                sr = 7 - b; sb = r;                       /* right */
            }
            if (g[sr][sb] == '#') cell_px(c, x, y, s, b, r, col);
        }
}

static void draw_button(Canvas* c, int x, int y, int s, int bit)
{
    switch (bit) {
    case SFEX_BTN_SQUARE:
        for (int i = 1; i < 7; i++) {
            cell_px(c, x, y, s, i, 1, C_SQ); cell_px(c, x, y, s, i, 6, C_SQ);
            cell_px(c, x, y, s, 1, i, C_SQ); cell_px(c, x, y, s, 6, i, C_SQ);
        }
        break;
    case SFEX_BTN_TRIANGLE: {
        static const char* t[6] = { "...##...", "..#..#..", "..#..#..",
                                    ".#....#.", ".#....#.", "########" };
        for (int r = 0; r < 6; r++)
            for (int b = 0; b < 8; b++)
                if (t[r][b] == '#') cell_px(c, x, y, s, b, r + 1, C_TRI);
        break;
    }
    case SFEX_BTN_CIRCLE: {
        static const char* o[6] = { "..####..", ".#....#.", ".#....#.",
                                    ".#....#.", ".#....#.", "..####.." };
        for (int r = 0; r < 6; r++)
            for (int b = 0; b < 8; b++)
                if (o[r][b] == '#') cell_px(c, x, y, s, b, r + 1, C_CIR);
        break;
    }
    case SFEX_BTN_CROSS:
        for (int i = 1; i < 7; i++) {
            cell_px(c, x, y, s, i, i, C_CRS);
            cell_px(c, x, y, s, 7 - i, i, C_CRS);
        }
        break;
    case SFEX_BTN_L1: draw_mini2(c, x, y, s, "L1", C_SHLD); break;
    case SFEX_BTN_L2: draw_mini2(c, x, y, s, "L2", C_SHLD); break;
    case SFEX_BTN_R1: draw_mini2(c, x, y, s, "R1", C_SHLD); break;
    case SFEX_BTN_R2: draw_mini2(c, x, y, s, "R2", C_SHLD); break;
    case SFEX_BTN_START:  draw_mini2(c, x, y, s, "ST", C_TEXT); break;
    case SFEX_BTN_SELECT: draw_mini2(c, x, y, s, "SE", C_TEXT); break;
    default: break;
    }
}

/* arcade button: two letters in the color of its strength, with a bar below */
static void draw_arcade(Canvas* c, int x, int y, int s, const char* two, Rgba col)
{
    draw_mini2(c, x, y, s, two, col);
    for (int b = 0; b < 7; b++) cell_px(c, x, y, s, b, 0, col);
}


/* Opaque background of the margin: the built-in art generated by the port (gradient,
 * diagonal grid and accent lines next to the game). It is drawn here and not only
 * as the runtime's bezel because during loads (screen off) the runtime
 * clears to black without a bezel. It is cached by size and side. */
static uint8_t* s_bg[2];
static int s_bg_w[2], s_bg_h[2];
static uint32_t s_bg_art_ver[2];
static int s_bg_ver[2];            /* changes each time the background is redone */

/* Chosen art (full 16:9 image); if there is none, the procedural one is drawn. */
static const uint8_t* s_art;
static int s_art_w, s_art_h;
static uint32_t s_art_ver = 1;

void sfex_panel_set_art(const uint8_t* rgba, int w, int h)
{
    s_art = (rgba && w > 0 && h > 0) ? rgba : 0;
    s_art_w = w;
    s_art_h = h;
    s_art_ver++;
}

/* Bilinear sample of the art stretched to the whole window (like the runtime's
 * bezel): (fx, fy) in 0..1. */
static void art_sample(float fx, float fy, uint8_t* o)
{
    float x = fx * s_art_w - 0.5f, y = fy * s_art_h - 0.5f;
    int x0 = (int)x, y0 = (int)y;
    if (x < 0) { x0 = 0; x = 0; }
    if (y < 0) { y0 = 0; y = 0; }
    int x1 = x0 + 1 < s_art_w ? x0 + 1 : s_art_w - 1;
    int y1 = y0 + 1 < s_art_h ? y0 + 1 : s_art_h - 1;
    if (x0 >= s_art_w) x0 = s_art_w - 1;
    if (y0 >= s_art_h) y0 = s_art_h - 1;
    float tx = x - x0, ty = y - y0;
    const uint8_t* a = s_art + ((size_t)y0 * s_art_w + x0) * 4;
    const uint8_t* b = s_art + ((size_t)y0 * s_art_w + x1) * 4;
    const uint8_t* c = s_art + ((size_t)y1 * s_art_w + x0) * 4;
    const uint8_t* d = s_art + ((size_t)y1 * s_art_w + x1) * 4;
    for (int k = 0; k < 3; k++) {
        float top = a[k] + (b[k] - a[k]) * tx, bot = c[k] + (d[k] - c[k]) * tx;
        o[k] = (uint8_t)(top + (bot - top) * ty + 0.5f);
    }
    o[3] = 255;
}

static void build_from_art(uint8_t* p, int w, int h, int side)
{
    /* The side band of the art (what is left outside a 4:3 of its height)
     * is stretched to the panel's width. That way the art's dividing line falls right
     * next to the game even if the window is not 16:9 (maximized window, with a
     * title bar or a taskbar). */
    float side_frac = s_art_h > 0
        ? (s_art_w - s_art_h * 4.0f / 3.0f) / (2.0f * s_art_w) : 0.0f;
    if (side_frac <= 0.02f) side_frac = 0.125f;            /* art without a band: 16:9 */
    float u0 = side ? 1.0f - side_frac : 0.0f;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            art_sample(u0 + side_frac * (x + 0.5f) / w, (y + 0.5f) / h,
                       p + ((size_t)y * w + x) * 4);
}

static int s_arcade_shape;
void sfex_set_arcade_shape(int on) { s_arcade_shape = on != 0; }
int  sfex_arcade_shape(void) { return s_arcade_shape; }
int  sfex_game_width(int height)
{
    return s_arcade_shape ? height * SFEX_ARCADE_NUM / SFEX_ARCADE_DEN : height * 4 / 3;
}

static void build_background(uint8_t* p, int w, int h, int side)
{
    const Rgba acc = side ? C_P2 : C_P1;
    const float k = h / 1080.0f;
    const int step = (int)(36 * k) > 4 ? (int)(36 * k) : 4;
    for (int y = 0; y < h; y++) {
        float t = (float)y / (float)(h > 1 ? h - 1 : 1);
        float br = 16 + (6 - 16) * t, bg = 20 + (8 - 20) * t, bb = 34 + (14 - 34) * t;
        for (int x = 0; x < w; x++) {
            int from_outer = side ? (w - 1 - x) : x;       /* 0 at the edge of the screen */
            int from_inner = side ? x : (w - 1 - x);       /* 0 next to the game */
            float v = 0.75f + 0.25f * (float)from_outer / (float)w;
            float r = br * v, g = bg * v, b = bb * v;
            /* faint diagonal grid */
            int d = side ? (from_inner + y) : (from_outer + y);
            if (d % step == 0) { r += acc.r / 14.0f; g += acc.g / 14.0f; b += acc.b / 14.0f; }
            uint8_t* o = p + ((size_t)y * w + x) * 4;
            o[0] = (uint8_t)(r > 255 ? 255 : r);
            o[1] = (uint8_t)(g > 255 ? 255 : g);
            o[2] = (uint8_t)(b > 255 ? 255 : b);
            o[3] = 255;
        }
    }
    Canvas c = { p, w, h };
    int lw = (int)(2 * k) > 1 ? (int)(2 * k) : 1;
    int ex = side ? 1 : w - 1 - lw;                        /* accent line next to the game */
    fill(&c, ex, 0, lw, h, acc);
    Rgba half = { (uint8_t)(acc.r / 2), (uint8_t)(acc.g / 2), (uint8_t)(acc.b / 2), 255 };
    int ox = side ? (int)(11 * k) : w - 1 - (int)(12 * k);
    int y0 = (int)(h * 0.08f), y1 = (int)(h * 0.92f);
    fill(&c, ox, y0, 1, y1 - y0, half);
    int m = (int)(40 * k);
    for (int i = 0; i < m; i++) {                          /* corner marks */
        int dx = side ? i : -i;
        put(&c, ox + dx, y0 - i, half);
        put(&c, ox + dx, y1 + i, half);
    }
}

/* Full built-in art (16:9 or the requested size): the center with the
 * same gradient and the sides with the panels' background, so that the runtime's
 * bezel (bands above/below the picture, loads) and the panels match. */
int sfex_panel_builtin_art(uint8_t* p, int w, int h)
{
    if (!p || w < 16 || h < 16) return 0;
    const int gw = h * 4 / 3;
    const int m = (w - gw) / 2;
    for (int y = 0; y < h; y++) {
        float t = (float)y / (float)(h > 1 ? h - 1 : 1);
        uint8_t r = (uint8_t)(16 + (6 - 16) * t), g = (uint8_t)(20 + (8 - 20) * t),
                b = (uint8_t)(34 + (14 - 34) * t);
        for (int x = 0; x < w; x++) {
            uint8_t* o = p + ((size_t)y * w + x) * 4;
            o[0] = r; o[1] = g; o[2] = b; o[3] = 255;
        }
    }
    if (m < 8) return 1;
    uint8_t* side_px = (uint8_t*)malloc((size_t)m * h * 4);
    if (!side_px) return 1;
    for (int side = 0; side < 2; side++) {
        build_background(side_px, m, h, side);
        const int x0 = side ? w - m : 0;
        for (int y = 0; y < h; y++)
            memcpy(p + ((size_t)y * w + x0) * 4, side_px + (size_t)y * m * 4, (size_t)m * 4);
    }
    free(side_px);
    return 1;
}

static void draw_background(uint8_t* rgba, int w, int h, int side)
{
    if (!s_bg[side] || s_bg_w[side] != w || s_bg_h[side] != h ||
        s_bg_art_ver[side] != s_art_ver) {
        uint8_t* n = (uint8_t*)realloc(s_bg[side], (size_t)w * h * 4);
        if (!n) { memset(rgba, 0, (size_t)w * h * 4); return; }
        s_bg[side] = n;
        s_bg_w[side] = w;
        s_bg_h[side] = h;
        s_bg_art_ver[side] = s_art_ver;
        s_bg_ver[side]++;
        if (s_art) build_from_art(n, w, h, side);
        else build_background(n, w, h, side);
    }
    memcpy(rgba, s_bg[side], (size_t)w * h * 4);
}

static const char* s_name[2];
void sfex_panel_set_name(int side, const char* name) { s_name[side ? 1 : 0] = name; }
static char s_player[2][32];
void sfex_panel_set_player(int side, const char* name) { snprintf(s_player[side ? 1 : 0], sizeof s_player[0], "%s", name ? name : ""); }
static int s_first_to;
void sfex_panel_set_first_to(int wins) { s_first_to = wins; }
static int s_wins[2] = { -1, -1 };
void sfex_panel_set_wins(int side, int wins) { s_wins[side ? 1 : 0] = wins; }
static int s_motion[2];
void sfex_panel_set_motion(int side, int frames) { s_motion[side ? 1 : 0] = frames; }

/* --- translation to the game's buttons -------------------------------------- */
static const uint8_t k_cfg_factory[10] = { 0x80, 0x10, 0x08, 0x40, 0x20, 0x02,
                                          0x04, 0x01, 0x04, 0x01 };
static uint8_t s_cfg[2][10] = {
    { 0x80, 0x10, 0x08, 0x40, 0x20, 0x02, 0x04, 0x01, 0x04, 0x01 },
    { 0x80, 0x10, 0x08, 0x40, 0x20, 0x02, 0x04, 0x01, 0x04, 0x01 },
};
static uint16_t s_assigned[2];
void sfex_panel_set_config(int side, const uint8_t cfg[10], uint16_t assigned)
{
    memcpy(s_cfg[side ? 1 : 0], cfg ? cfg : k_cfg_factory, 10);
    s_assigned[side ? 1 : 0] = cfg ? assigned : 0;
}

/* Physical button (SFEX_BTN_*) -> code of the configuration table. */
static uint8_t cfg_code(int bit)
{
    switch (bit) {
    case SFEX_BTN_SQUARE:   return 0x80;
    case SFEX_BTN_TRIANGLE: return 0x10;
    case SFEX_BTN_R1:       return 0x08;
    case SFEX_BTN_CROSS:    return 0x40;
    case SFEX_BTN_CIRCLE:   return 0x20;
    case SFEX_BTN_R2:       return 0x02;
    case SFEX_BTN_L1:       return 0x04;
    case SFEX_BTN_L2:       return 0x01;
    default:                return 0;
    }
}

/* Output of the translation: the game's buttons (bits 0-5 = LP MP HP LK MK HK),
 * EXCEL, GUARD BREAK, PUNCHx3 and KICKx3 (one bit each) and unassigned physical
 * buttons. */
#define G_EXCEL 0x40u
#define G_GB    0x80u
#define G_PPP   0x100u
#define G_KKK   0x200u
static void translate(const uint8_t* cfg, uint16_t assigned, uint16_t phys, unsigned* game,
                      uint16_t* raw_left)
{
    static const unsigned k_action_mask[10] = { 0x01, 0x02, 0x04, 0x08, 0x10, 0x20,
                                                G_PPP, G_KKK, G_EXCEL, G_GB };
    *game = 0;
    *raw_left = phys & (SFEX_BTN_START | SFEX_BTN_SELECT);
    for (int b = 0; b < SFEX_BTN_COUNT; b++) {
        int bit = 1 << b;
        if (!(phys & bit)) continue;
        uint8_t code = cfg_code(bit);
        if (!code) continue;
        /* An unassigned button ("--") stores another one's code. Among the 4
         * repeated shortcuts the first one wins: the default 04 01 04 01 is PUNCHx3 L1,
         * KICKx3 L2, EXCEL and GUARD BREAK "--". A normal button that lost its
         * button takes the code of the shortcut that took it (H.PUNCH "--" with
         * GUARD BREAK on L2 stores L2), so shortcuts go first. */
        int found = -1;
        if (assigned) {
            /* the game marks which actions have a button (0x801E5DB8): only
             * those count, and a code belongs to a single assigned action */
            for (int a = 0; a < 10 && found < 0; a++)
                if (cfg[a] == code && (assigned & (1u << a))) found = a;
        } else {
            for (int a = 6; a < 10 && found < 0; a++)
                if (cfg[a] == code) found = a;
            for (int a = 0; a < 6 && found < 0; a++)
                if (cfg[a] == code) found = a;
        }
        if (found >= 0) *game |= k_action_mask[found];
        else *raw_left |= (uint16_t)bit;
    }
}

typedef struct GameShow { unsigned bit; const char* label; const Rgba* col; } GameShow;
static const GameShow GAME_ORDER[] = {
    { 0x01, "LP", &C_LIGHT }, { 0x02, "MP", &C_MED }, { 0x04, "HP", &C_HEAVY },
    { 0x08, "LK", &C_LIGHT }, { 0x10, "MK", &C_MED }, { 0x20, "HK", &C_HEAVY },
    { G_PPP, "P3", &C_TEXT }, { G_KKK, "K3", &C_TEXT },
    { G_EXCEL, "EX", &C_TEXT }, { G_GB, "GB", &C_TEXT },
};

/* Row: [frames 2][sp][dir 1][arrow 1][sp][up to 4 buttons] = 10 cells */
#define ROW_CELLS 10

/* header of the card: large P1 / P2 and the fights won on the other side */
#define SET_H  12      /* the set's line, if any */
#define HEAD_H 32      /* height of the score, in units of the card */
/* 6x8 numbers with a thick stroke: the common font's slashed 0, at this size, is a smudge. */
static const uint8_t k_digit[10][8] = {
    { 0x1E, 0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x1E },
    { 0x0C, 0x1C, 0x3C, 0x0C, 0x0C, 0x0C, 0x0C, 0x3F },
    { 0x1E, 0x33, 0x03, 0x06, 0x0C, 0x18, 0x30, 0x3F },
    { 0x1E, 0x33, 0x03, 0x0E, 0x03, 0x03, 0x33, 0x1E },
    { 0x06, 0x0E, 0x1E, 0x36, 0x36, 0x3F, 0x06, 0x06 },
    { 0x3F, 0x30, 0x3E, 0x03, 0x03, 0x03, 0x33, 0x1E },
    { 0x1E, 0x30, 0x30, 0x3E, 0x33, 0x33, 0x33, 0x1E },
    { 0x3F, 0x03, 0x06, 0x06, 0x0C, 0x0C, 0x18, 0x18 },
    { 0x1E, 0x33, 0x33, 0x1E, 0x33, 0x33, 0x33, 0x1E },
    { 0x1E, 0x33, 0x33, 0x33, 0x1F, 0x03, 0x03, 0x1E }
};
static void draw_number(Canvas* c, int x, int y, float w, int h, const char* num, Rgba col)
{
    const float px = w / ((float)strlen(num) * 7.0f - 1.0f);      /* 6 for the number and 1 of spacing */
    for (int i = 0; num[i]; i++)
        for (int row = 0; row < 8; row++)
            for (int b = 0; b < 6; b++) {
                if (!(k_digit[num[i] - '0'][row] >> (5 - b) & 1)) continue;
                const int x0 = (int)((float)(i * 7 + b) * px + 0.5f), x1 = (int)((float)(i * 7 + b + 1) * px + 0.5f);
                fill(c, x + x0, y + row * h / 8, x1 - x0, (row + 1) * h / 8 - row * h / 8, col);
            }
}
/* The score: the large number toward the center of the screen; P1/P2 and WINS, small, outward. */
static void draw_header(Canvas* c, int side, int x, int w, int y, int s, Rgba acc)
{
    const int out = side ? x + w : x;
    draw_text(c, side ? out - 2 * 8 * s : out, y + 5 * s, s, side ? "P2" : "P1", acc);
    if (s_wins[side] < 0) return;
    const char* label = s_wins[side] == 1 ? "WIN" : "WINS";
    draw_text(c, side ? out - (int)strlen(label) * 8 * s : out, y + 17 * s, s, label, C_DIM);
    char num[12];
    snprintf(num, sizeof num, "%d", s_wins[side]);
    const int n = (int)strlen(num);
    const float full = (float)((n * 7 - 1) * HEAD_H * s) / 8.0f, room = (float)(w - 38 * s);  /* what "WINS" leaves */
    const float nw = full < room ? full : room;
    draw_number(c, side ? x : x + w - (int)(nw + 0.5f), y, nw, HEAD_H * s, num, C_TEXT);
    if (!s_first_to) return;
    const Rgba empty = { 60, 66, 84, 255 };
    const int ty = y + (HEAD_H + 4) * s, step = (w - 36 * s) / s_first_to;
    char ft[8];
    snprintf(ft, sizeof ft, "FT%d", s_first_to);
    draw_text(c, side ? out - (int)strlen(ft) * 8 * s : out, ty, s, ft, C_DIM);
    for (int i = 0; i < s_first_to; i++)                  /* they fill from the center of the screen */
        fill(c, side ? x + i * step : x + w - (i + 1) * step + s, ty, step - s, 7 * s, i < s_wins[side] ? acc : empty);
}

/* a row of the history at (cx, y) with whole-number scale s */
static void draw_row(Canvas* c, const SfexHistEntry* e, int i, int cx, int y, int s,
                     int side, int style)
{
    Rgba fcol = i == 0 ? C_TEXT : C_DIM;
    char num[4];
    int f = e->frames > FRAMES_SHOWN ? FRAMES_SHOWN : e->frames;
    num[0] = f >= 10 ? (char)('0' + f / 10) : ' ';
    num[1] = (char)('0' + f % 10);
    num[2] = 0;
    draw_text(c, cx, y, s, num, fcol);
    char d[2] = { (char)('0' + e->dir), 0 };
    draw_text(c, cx + 3 * 8 * s, y, s, d, e->dir == 5 ? C_DIM : C_TEXT);
    draw_arrow(c, cx + 4 * 8 * s, y, s, e->dir, C_TEXT);
    int bx = cx + 6 * 8 * s, shown = 0;
    const int max_shown = ROW_CELLS - 6;
    if (style == SFEX_STYLE_ARCADE) {
        unsigned game;
        uint16_t raw;
        translate(s_cfg[side], s_assigned[side], e->buttons, &game, &raw);
        for (unsigned k = 0; k < sizeof(GAME_ORDER) / sizeof(GAME_ORDER[0]) &&
                             shown < max_shown; k++) {
            if (!(game & GAME_ORDER[k].bit)) continue;
            draw_arcade(c, bx, y, s, GAME_ORDER[k].label, *GAME_ORDER[k].col);
            bx += 8 * s;
            shown++;
        }
        for (int b = 0; b < SFEX_BTN_COUNT && shown < max_shown; b++) {
            if (!(raw & (1 << b))) continue;          /* unassigned / START */
            draw_button(c, bx, y, s, 1 << b);
            bx += 8 * s;
            shown++;
        }
    } else {
        for (int b = 0; b < SFEX_BTN_COUNT && shown < max_shown; b++) {
            if (!(e->buttons & (1 << b))) continue;
            draw_button(c, bx, y, s, 1 << b);
            bx += 8 * s;
            shown++;
        }
    }
}

/* Copies src (sw x sh, RGBA over transparent) into c at (x, y) with size dw x dh,
 * averaging 2x2 samples per pixel (premultiplied alpha). Same size:
 * direct copy. It is redrawn up to every frame, so the sample
 * indexes are computed once per row and column. */
#define BLIT_SS 2
static void blit_scaled(Canvas* c, const uint8_t* src, int sw, int sh, int x, int y,
                        int dw, int dh)
{
    if (dw <= 0 || dh <= 0) return;
    if (dw == sw && dh == sh) {
        for (int py = 0; py < dh; py++)
            for (int px = 0; px < dw; px++) {
                const uint8_t* q = src + ((size_t)py * sw + px) * 4;
                if (!q[3]) continue;
                Rgba k = { q[0], q[1], q[2], q[3] };
                put(c, x + px, y + py, k);
            }
        return;
    }
    static int* xs;
    static int xs_n;
    if (xs_n < dw * BLIT_SS) {
        int* n = (int*)realloc(xs, sizeof(int) * (size_t)dw * BLIT_SS);
        if (!n) return;
        xs = n;
        xs_n = dw * BLIT_SS;
    }
    for (int px = 0; px < dw; px++)
        for (int k = 0; k < BLIT_SS; k++) {
            int ix = (int)(((float)px + ((float)k + 0.5f) / BLIT_SS) * (float)sw / (float)dw);
            xs[px * BLIT_SS + k] = ix < sw ? ix : sw - 1;
        }
    /* columns with something in each row of the source (almost everything is transparent) */
    static int *ext0, *ext1;
    static int ext_n;
    if (ext_n < sh) {
        int* a0 = (int*)realloc(ext0, sizeof(int) * (size_t)sh);
        if (!a0) return;
        ext0 = a0;
        int* a1 = (int*)realloc(ext1, sizeof(int) * (size_t)sh);
        if (!a1) return;
        ext1 = a1;
        ext_n = sh;
    }
    for (int iy = 0; iy < sh; iy++) {
        const uint8_t* r = src + (size_t)iy * sw * 4;
        int lo = sw, hi = -1;
        for (int ix = 0; ix < sw; ix++)
            if (r[ix * 4 + 3]) { if (ix < lo) lo = ix; hi = ix; }
        ext0[iy] = lo;
        ext1[iy] = hi;
    }
    for (int py = 0; py < dh; py++) {
        const uint8_t* rowp[BLIT_SS];
        int lo = sw, hi = -1;
        for (int k = 0; k < BLIT_SS; k++) {
            int iy = (int)(((float)py + ((float)k + 0.5f) / BLIT_SS) * (float)sh / (float)dh);
            if (iy >= sh) iy = sh - 1;
            rowp[k] = src + (size_t)iy * sw * 4;
            if (ext0[iy] < lo) lo = ext0[iy];
            if (ext1[iy] > hi) hi = ext1[iy];
        }
        if (hi < 0) continue;                          /* empty row */
        int px0 = (int)((float)lo * (float)dw / (float)sw) - 1;
        int px1 = (int)((float)(hi + 1) * (float)dw / (float)sw) + 1;
        if (px0 < 0) px0 = 0;
        if (px1 > dw) px1 = dw;
        for (int px = px0; px < px1; px++) {
            unsigned r = 0, g = 0, b = 0, a = 0;
            for (int ky = 0; ky < BLIT_SS; ky++)
                for (int kx = 0; kx < BLIT_SS; kx++) {
                    const uint8_t* q = rowp[ky] + (size_t)xs[px * BLIT_SS + kx] * 4;
                    r += q[0] * q[3]; g += q[1] * q[3]; b += q[2] * q[3]; a += q[3];
                }
            if (!a) continue;
            int X = x + px, Y = y + py;
            if (X < 0 || Y < 0 || X >= c->w || Y >= c->h) continue;
            uint8_t* d = c->p + ((size_t)Y * (c->stride ? c->stride : c->w) + X) * 4;
            const unsigned n = BLIT_SS * BLIT_SS;
            unsigned ia = 255 - a / n;                 /* over an opaque background, premultiplied */
            unsigned v0 = (r / n + d[0] * ia) / 255, v1 = (g / n + d[1] * ia) / 255,
                     v2 = (b / n + d[2] * ia) / 255;
            d[0] = (uint8_t)(v0 > 255 ? 255 : v0);
            d[1] = (uint8_t)(v1 > 255 ? 255 : v1);
            d[2] = (uint8_t)(v2 > 255 ? 255 : v2);
            d[3] = 255;
        }
    }
}

static uint8_t* s_list_buf;
static int s_list_w, s_list_h;
static uint8_t* s_card[2];
static int s_card_w[2], s_card_h[2], s_card_ver[2] = { -1, -1 };

int sfex_panel_render(uint8_t* rgba, int w, int h, int side, int style,
                      const SfexHistory* hist)
{
    side = side ? 1 : 0;
    draw_background(rgba, w, h, side);
    if (!hist) return 1;                                   /* only the art */
    /* Screens wider than 16:9: the art fills the whole side, but the
     * content does not go over the width it would have in 16:9 and sticks to the game. */
    const int full_w = w;
    uint8_t* base = rgba;
    int cap = h * 2 / 9;
    if (w > cap && cap > 0) {
        if (!side) base = rgba + (size_t)(w - cap) * 4;
        w = cap;
    }
    int pad = w / 32;
    int s = (w - 2 * pad) / (ROW_CELLS * 8);
    if (s < 1 || h < 120) return 1;
    Canvas c = { base, w, h, full_w };
    Rgba acc = side ? C_P2 : C_P1;

    int card_x = pad, card_w = w - 2 * pad;
    int top = h / 14;
    /* the character's name in the space above the card: letters of the width
     * that 8 letters fill (the longest name) and 1.5 times taller, the same
     * for all the characters; fractional size, smoothed */
    const int online = s_player[side][0] != 0;
    const char* name = online ? s_player[side] : s_name[side];
    if (name && name[0]) {
        int n = (int)strlen(name);
        float cw = (float)(w - 2 * pad) / (float)(n > NAME_CHARS ? n : NAME_CHARS);
        float ch = cw * 1.5f;
        if (online && n > NAME_CHARS) {      /* a long name gets narrower before getting smaller */
            const float full = ch * (float)n / NAME_CHARS, most = cw * 2.6f;
            ch = full < most ? full : most;
        }
        float maxh = (float)(top - 2 * s);
        if (ch > maxh) ch = maxh;
        if (ch < 8.0f) ch = 8.0f;
        int nw = (int)(cw * (float)n + 0.5f);
        int nx = side ? w - pad - nw : pad;
        int ny = (int)(((float)top - ch) / 2.0f);
        if (ny < 0) ny = 0;
        draw_text_smooth(&c, nx, ny, cw, ch, name, C_TEXT);
    }
    /* Card (header, title and SFEX_HIST_MAX rows): it is built at a
     * whole-number scale si in a separate buffer and copied reduced to the
     * fractional scale f that fills the width (or the height left, whichever is
     * smaller), so it looks the same in a window and in full screen at any
     * resolution. If f is whole there is no reduction and it stays sharp. */
    int card_y = top;
    float f = (float)(card_w - pad) / (float)(ROW_CELLS * 8);
    const int units_h = 2 + 4 + HEAD_H + 7 + (s_first_to ? SET_H : 0) + 8 + 3 + 1 + 3 + SFEX_HIST_MAX * 10 + 4;
    float fh = (float)(h - 2 * top) / (float)units_h;
    if (fh < f) f = fh;
    if (f < 1.0f) f = 1.0f;
    int si = (int)f;
    if ((float)si < f) si++;
    int bw = (int)((float)card_w * (float)si / f + 0.5f);
    int bh = units_h * si;
    if (!s_list_buf || s_list_w != bw || s_list_h != bh) {
        uint8_t* n = (uint8_t*)realloc(s_list_buf, (size_t)bw * bh * 4);
        if (!n) return 1;
        s_list_buf = n;
        s_list_w = bw;
        s_list_h = bh;
    }
    memset(s_list_buf, 0, (size_t)bw * bh * 4);
    Canvas lc = { s_list_buf, bw, bh, 0 };
    int dh = (int)((float)bh * f / (float)si + 0.5f);
    if (dh > h - card_y) dh = h - card_y;
    /* background of the card over the art: it is kept (the art does not change) */
    if (!s_card[side] || s_card_w[side] != card_w || s_card_h[side] != dh ||
        s_card_ver[side] != s_bg_ver[side]) {
        fill(&c, card_x, card_y, card_w, dh, C_CARD);
        fill(&c, card_x, card_y, card_w, (int)(2.0f * f + 0.5f), acc);   /* top strip */
        uint8_t* n = (uint8_t*)realloc(s_card[side], (size_t)card_w * dh * 4);
        if (n) {
            s_card[side] = n;
            s_card_w[side] = card_w;
            s_card_h[side] = dh;
            s_card_ver[side] = s_bg_ver[side];
            for (int y = 0; y < dh; y++)
                memcpy(n + (size_t)y * card_w * 4,
                       base + ((size_t)(card_y + y) * full_w + card_x) * 4, (size_t)card_w * 4);
        }
    } else {
        for (int y = 0; y < dh; y++)
            memcpy(base + ((size_t)(card_y + y) * full_w + card_x) * 4,
                   s_card[side] + (size_t)y * card_w * 4, (size_t)card_w * 4);
    }
    int content_w = ROW_CELLS * 8 * si;
    int cx = (bw - content_w) / 2;
    int hy = 6 * si;
    draw_header(&lc, side, cx, content_w, hy, si, acc);
    int ly = hy + (HEAD_H + 7 + (s_first_to ? SET_H : 0)) * si;
    draw_text(&lc, cx, ly, si, "INPUTS", C_DIM);
    if (s_motion[side] > 0) {          /* last super / Meteor, on the right */
        char t[16];
        snprintf(t, sizeof(t), "%df", s_motion[side] > 99 ? 99 : s_motion[side]);
        Rgba col = s_motion[side] <= SFEX_MOTION_GOOD ? C_TRI
                 : s_motion[side] <= SFEX_MOTION_EDGE ? C_MED : C_CIR;
        draw_text(&lc, cx + content_w - (int)strlen(t) * 8 * si, ly, si, t, col);
    }
    ly += 8 * si + 3 * si;
    fill(&lc, cx, ly, content_w, si, C_DIM);
    ly += si + 3 * si;
    int rows = hist->count < SFEX_HIST_MAX ? hist->count : SFEX_HIST_MAX;
    for (int i = 0; i < rows; i++)
        draw_row(&lc, &hist->e[i], i, cx, ly + i * 10 * si, si, side, style);
    blit_scaled(&c, s_list_buf, bw, bh, card_x, card_y, card_w, dh);
    return 1;
}

/* --- bottom strip ------------------------------------------------------------- */
static void draw_text_outlined(Canvas* c, int x, int y, int s, const char* t, Rgba col)
{
    static const Rgba k_shadow = { 0, 0, 0, 255 };
    draw_text(c, x + s, y + s, s, t, k_shadow);
    draw_text(c, x, y, s, t, col);
}

/* One-line message in white with a shadow (e.g. "Loading..."), transparent
 * background. Size: sfex_note_size. */
void sfex_note_size(const char* text, int* w, int* h)
{
    *w = (int)strlen(text) * 8 + 1;
    *h = 9;
}

int sfex_note_render(uint8_t* rgba, int w, int h, const char* text)
{
    if (!rgba || w <= 0 || h <= 0) return 0;
    memset(rgba, 0, (size_t)w * h * 4);
    Canvas c = { rgba, w, h, 0 };
    static const Rgba k_white = { 255, 255, 255, 255 };
    draw_text_outlined(&c, 0, 0, 1, text, k_white);
    return 1;
}

/* "5 HITS 34 DMG" in the player's color and the percentage in white: P1 on
 * the left, P2 on the right. Letters of about 2/3 of the strip; smaller if
 * both sides do not fit with a gap of 3 letters between them. */
int sfex_band_render(uint8_t* rgba, int w, int h, const char* left, const char* left_pct,
                     const char* right, const char* right_pct)
{
    if (!rgba || w < 16 || h < 6) return 0;
    memset(rgba, 0, (size_t)w * h * 4);
    Canvas c = { rgba, w, h };
    const char* l = left ? left : "";
    const char* lp = left_pct ? left_pct : "";
    const char* r = right ? right : "";
    const char* rp = right_pct ? right_pct : "";
    int nl = (int)strlen(l) + (lp[0] ? 1 + (int)strlen(lp) : 0);
    int nr = (int)strlen(r) + (rp[0] ? 1 + (int)strlen(rp) : 0);
    int s = (h - 1) * 2 / 3 / 9;
    if (s < 1) s = 1;
    while (s > 1 && (nl + nr + 3) * 8 * s + 2 * (w / 64 + s) > w) s--;
    int y = (h - 9 * s) / 2;
    if (y < 0) y = 0;
    int pad = w / 64 + s;
    if (l[0]) {
        draw_text_outlined(&c, pad, y, s, l, C_P1);
        if (lp[0])
            draw_text_outlined(&c, pad + ((int)strlen(l) + 1) * 8 * s, y, s, lp, C_TEXT);
    }
    if (r[0]) {
        int x = w - pad - nr * 8 * s;
        draw_text_outlined(&c, x, y, s, r, C_P2);
        if (rp[0])
            draw_text_outlined(&c, x + ((int)strlen(r) + 1) * 8 * s, y, s, rp, C_TEXT);
    }
    return 1;
}

/* --- frame meter (sfex_frames.h) ---------------------------------------------
 * The same drawing as KOF XI United's meter (port/src/meter_draw.c): all the
 * cells of the same width, 5 x 7 letters, each stretch's length at the end of the
 * stretch and the advantage always in the right corner. It measures by points of the
 * window, so it takes the same part of the picture in any of them. */
typedef struct MeterSize { int each, line, cell, tall, row, big, head, edge, w, h; } MeterSize;
static MeterSize meter_size(int gh, int cols)
{
    MeterSize z;
    z.each = gh * 7 / 480; if (z.each < 7) z.each = 7;
    z.line = z.each / 7;
    z.cell = z.each - z.line;                   /* without what separates it from the next one */
    z.tall = gh * 10 / 480; if (z.tall < 10) z.tall = 10;
    z.row = z.tall + z.line;
    z.big = z.cell / 5;
    if (z.big > (z.tall - 1) / 7) z.big = (z.tall - 1) / 7;
    if (z.big < 1) z.big = 1;
    z.head = 7 * z.big + 5 * z.line;
    z.edge = 4 * z.line;
    z.w = cols * z.each + 2 * z.edge - z.line;
    z.h = 2 * z.head + 2 * z.row - z.line;
    return z;
}
void sfex_meter_size(int gh, int cols, int* w, int* h)
{
    const MeterSize z = meter_size(gh, cols);
    *w = z.w;
    *h = z.h;
}
static void draw_small(Canvas* c, int x, int y, int s, const char* t, int most, Rgba col)
{
    for (; *t && most > 0; t++, most--, x += 6 * s) {
        const unsigned u = (unsigned char)*t;
        if (u < 32 || u > 126) continue;
        for (int r = 0; r < 8; r++)
            for (int b = 0; b < 5; b++)
                if (kPixelAscii[u - 32][r] & (16 >> b)) fill(c, x + b * s, y + r * s, s, s, col);
    }
}

int sfex_meter_render(uint8_t* rgba, int gh, const SfexFrameMeter* m)
{
    static const Rgba look[] = {
        { 42, 45, 54, 70 },      /* unused */
        { 42, 45, 54, 230 },     /* free */
        { 106, 124, 150, 230 },  /* jump */
        { 24, 176, 144, 230 },   /* start */
        { 232, 56, 56, 230 },    /* active */
        { 58, 120, 232, 230 },   /* recovery */
        { 240, 200, 40, 230 },   /* hit */
        { 232, 128, 32, 230 },   /* blocking */
    };
    static const Rgba white = { 255, 255, 255, 255 }, dark = { 16, 16, 16, 255 };
    static const Rgba plus = { 64, 208, 255, 255 }, minus = { 255, 80, 72, 255 };
    const MeterSize z = meter_size(gh, SFEX_FM_CELLS);
    if (!rgba) return 0;
    memset(rgba, 0, (size_t)z.w * z.h * 4);
    Canvas c = { rgba, z.w, z.h, 0 };
    fill(&c, 0, 0, z.w, z.h, (Rgba){ 14, 15, 19, 166 });
    for (int p = 0; p < 2; p++) {
        const int y = z.head + p * z.row;
        const int words = p ? y + z.tall + (z.head - 7 * z.big) / 2 : (z.head - 7 * z.big) / 2;
        char text[160], adv[16];
        int sign;
        sfex_fm_text(m, p, text, sizeof text);
        sfex_fm_adv_text(m, p, adv, sizeof adv, &sign);
        draw_small(&c, z.edge, words, z.big, p ? "P2" : "P1", 2, p ? C_P2 : C_P1);
        /* the letters that fit without P1 or the advantage */
        draw_small(&c, z.edge + 24 * z.big, words, z.big, text, (z.w - 2 * z.edge) / (6 * z.big) - 4 - 5, white);
        if (adv[0])
            draw_small(&c, z.w - z.edge - (6 * (int)strlen(adv) - 1) * z.big, words, z.big, adv, 5,
                       sign > 0 ? plus : sign < 0 ? minus : white);
        for (int i = 0; i < SFEX_FM_CELLS; i++)
            fill(&c, z.edge + i * z.each, y, z.cell, z.tall, look[i < m->len ? m->cells[p][i] & 7 : 0]);
        for (int i = 0, n = 0; i < m->len; i++) {       /* how long each stretch lasts */
            const int k = m->cells[p][i];
            char t[8];
            n++;
            if (i + 1 < m->len && m->cells[p][i + 1] == k) continue;
            const int d = snprintf(t, sizeof t, "%d", n);
            if (k != SFEX_FM_IDLE && n >= d)
                for (int j = 0; j < d; j++)
                    draw_small(&c, z.edge + (i - (d - 1 - j)) * z.each + (z.cell - 5 * z.big + 1) / 2,
                               y + (z.tall - 7 * z.big) / 2, z.big, t + j, 1, k == SFEX_FM_HIT ? dark : white);
            n = 0;
        }
    }
    return 1;
}
