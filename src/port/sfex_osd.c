/* sfex2p-port: messages on screen, volume bar and the state viewer (F7). Here they are
 * painted in memory; sfex_gl_present.c puts them in the window. */
#include "sfex_osd.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "font8x8_basic.h"
#include "sfex_hotkeys.h"
#include "sfex_sdl.h"
#include "sfex_state.h"

/* A long message, in lines: cut by words and, if it does not fit, ending in "...". */
#define HOST_OSD_COLS   38
#define HOST_OSD_LINES  3
static int host_osd_wrap_fill(const char *text, char lines[][HOST_OSD_COLS + 1],
                                     int first, int *left)
{
    int n = first;
    const char *p = text;
    *left = 0;
    while (*p == ' ') ++p;
    while (*p) {
        if (n == HOST_OSD_LINES) { *left = 1; break; }
        int len = 0;
        while (*p) {
            const char *word = p;
            int w = 0;
            while (word[w] && word[w] != ' ') ++w;
            if (len && len + 1 + w > HOST_OSD_COLS) break;
            if (!len && w > HOST_OSD_COLS) {
                memcpy(lines[n], word, HOST_OSD_COLS);
                len = HOST_OSD_COLS;
                p = word + HOST_OSD_COLS;
                break;
            }
            if (len) lines[n][len++] = ' ';
            memcpy(lines[n] + len, word, (size_t)w);
            len += w;
            p = word + w;
            while (*p == ' ') ++p;
        }
        lines[n][len] = 0;
        ++n;
    }
    return n;
}
static int host_osd_wrap(const char *msg, char lines[HOST_OSD_LINES][HOST_OSD_COLS + 1],
                                int *truncated)
{
    int left = 0, n;
    const size_t total = msg ? strlen(msg) : 0;
    if (truncated) *truncated = 0;
    for (int i = 0; i < HOST_OSD_LINES; ++i) lines[i][0] = 0;
    if (!total) return 0;
    if (total <= HOST_OSD_COLS) { memcpy(lines[0], msg, total + 1); return 1; }
    const char *colon = strstr(msg, ": ");
    if (colon && colon - msg < HOST_OSD_COLS && colon[2]) {
        const size_t head = (size_t)(colon - msg) + 1;
        memcpy(lines[0], msg, head);
        lines[0][head] = 0;
        n = host_osd_wrap_fill(colon + 2, lines, 1, &left);
        if (!left) return n;
    }
    n = host_osd_wrap_fill(msg, lines, 0, &left);
    if (left) {
        char *last = lines[HOST_OSD_LINES - 1];
        size_t len = strlen(last);
        if (len > HOST_OSD_COLS - 3) len = HOST_OSD_COLS - 3;
        memcpy(last + len, "...", 4);
        if (truncated) *truncated = 1;
    }
    return n;
}

typedef struct { uint32_t* px; int w, h; } Image;

static void fill(Image m, int x, int y, int w, int h, uint32_t colour)
{
    const int right = x + w < m.w ? x + w : m.w, bottom = y + h < m.h ? y + h : m.h;
    for (int j = y < 0 ? 0 : y; j < bottom; j++)
        for (int i = x < 0 ? 0 : x; i < right; i++) m.px[j * m.w + i] = colour;
}
static void frame(Image m, int x, int y, int w, int h, uint32_t colour)
{
    fill(m, x, y, w, 1, colour);
    fill(m, x, y + h - 1, w, 1, colour);
    fill(m, x, y, 1, h, colour);
    fill(m, x + w - 1, y, 1, h, colour);
}
static void text(Image m, int x, int y, const char* s, uint32_t colour, int scale)
{
    for (; *s; s++, x += 8 * scale) {
        const unsigned char c = *s < 32 || *s > 126 ? '?' : (unsigned char)*s;
        for (int row = 0; row < 8; row++)
            for (int col = 0; col < 8; col++)
                if (font8x8_basic[c][row] >> col & 1) fill(m, x + col * scale, y + row * scale, scale, scale, colour);
    }
}
static int show(int visible, Image m, const uint32_t** px, int* w, int* h)
{
    *px = visible ? m.px : NULL;
    *w = visible ? m.w : 0;
    *h = visible ? m.h : 0;
    return visible;
}

/* --- notices -------------------------------------------------------------------------- */
#define K        2                                      /* size of the letters */
#define NOTE_W   ((4 + HOST_OSD_COLS * 8) * K)
#define NOTE_H   ((4 + HOST_OSD_LINES * 10) * K)
typedef struct { char msg[256]; uint32_t px[NOTE_W * NOTE_H]; int w, h, dirty; } Note;
static Note     s_toast, s_status;                      /* the message and the fixed line (FPS) */
static uint32_t s_toast_until, s_volume_until;
static int      s_toast_on, s_volume_on, s_volume = 100, s_level = HOST_OSD_ALL, s_split, s_clear;

static Image draw_note(Note* n)
{
    if (n->dirty) {
        char lines[HOST_OSD_LINES][HOST_OSD_COLS + 1];
        const int count = host_osd_wrap(n->msg, lines, NULL);
        size_t widest = 0;
        for (int i = 0; i < count; i++) if (strlen(lines[i]) > widest) widest = strlen(lines[i]);
        n->w = (4 + (int)widest * 8) * K;
        n->h = (4 + (count > 0 ? count * 10 - 2 : 8)) * K;
        const Image m = { n->px, n->w, n->h };
        fill(m, 0, 0, m.w, m.h, 0xFF202020u);
        for (int i = 0; i < count; i++) text(m, 2 * K, (2 + i * 10) * K, lines[i], 0xFFFFFFFFu, K);
        n->dirty = 0;
    }
    return (Image){ n->px, n->w, n->h };
}
static int still_on(int* on, uint32_t until)
{
    if (*on && (int32_t)((uint32_t)SDL_GetTicks() - until) >= 0) {
        *on = 0;
        s_clear = 1;                                    /* one more frame, to erase it */
    }
    return *on;
}

/* A message that something went wrong also passes with "important only". */
static int important(const char* msg)
{
    static const char* const words[] = {
        "fail", "error", "could not", "couldn't", "cannot", "can't", "unable", "not played", "out of sync", "refus",
        "missing", "not found", "warning", "corrupt", "invalid", "denied", "disconnect", "desync", "lost", "too old",
        "not saved", "full",
    };
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) if (SDL_strcasestr(msg, words[i])) return 1;
    return 0;
}
void host_osd_set_level(int level) { s_level = level < HOST_OSD_ALL ? HOST_OSD_ALL : level > HOST_OSD_NONE ? HOST_OSD_NONE : level; }
void host_osd_push(const char* msg, int ms)
{
    if (msg && s_level != HOST_OSD_NONE && (s_level != HOST_OSD_IMPORTANT || important(msg))) host_osd_tell(msg, ms);
}
void host_osd_tell(const char* msg, int ms)
{
    if (!msg || !*msg) return;
    snprintf(s_toast.msg, sizeof s_toast.msg, "%s", msg);
    s_toast.dirty = s_toast_on = 1;
    s_toast_until = (uint32_t)SDL_GetTicks() + (uint32_t)(ms > 0 ? ms : 2000);
}
void host_osd_set_status(const char* msg)
{
    if (!msg) msg = "";
    if (!strcmp(s_status.msg, msg)) return;
    if (!*msg) s_clear = 1;
    snprintf(s_status.msg, sizeof s_status.msg, "%s", msg);
    s_status.dirty = 1;
}
/* 1 = the fixed line goes in its place (the panels); 0 = where the messages go. */
int host_osd_image(const uint32_t** px, int* w, int* h)
{
    if (still_on(&s_toast_on, s_toast_until)) return show(1, draw_note(&s_toast), px, w, h);
    if (s_status.msg[0] && !s_split) return show(1, draw_note(&s_status), px, w, h);
    return show(0, (Image){ 0 }, px, w, h);
}
int host_osd_status_image(const uint32_t** px, int* w, int* h)
{
    const int on = s_split && s_status.msg[0];
    return show(on, on ? draw_note(&s_status) : (Image){ 0 }, px, w, h);
}

/* --- volume --------------------------------------------------------------------------- */
int  host_volume_get(void) { return s_volume; }
void host_volume_set(int percent) { s_volume = percent < 0 ? 0 : percent > 100 ? 100 : percent; }
int  host_volume_adjust(int by)
{
    host_volume_set(s_volume + by);
    s_volume_until = (uint32_t)SDL_GetTicks() + 2000u;
    s_volume_on = 1;
    return s_volume;
}
int host_osd_volume_image(const uint32_t** px, int* w, int* h)
{
    static uint32_t bar[32 * 240];
    const Image m = { bar, 32, 240 };
    if (!still_on(&s_volume_on, s_volume_until)) return show(0, m, px, w, h);
    const int level = (232 * s_volume + 50) / 100;
    fill(m, 0, 0, 32, 240, 0xFFE0E0E0u);
    fill(m, 4, 4, 24, 232, 0xFF202020u);
    fill(m, 4, 236 - level, 24, level, 0xFFFFFFFFu);
    return show(1, m, px, w, h);
}

/* Does the picture need to be shown again even if the game has not changed it? */
int host_osd_needs_present(void)
{
    const int notes = still_on(&s_toast_on, s_toast_until), volume = still_on(&s_volume_on, s_volume_until);
    return notes || volume || s_status.msg[0] || s_clear || psx_savestate_menu_needs_present();
}
void host_osd_present_done(void) { s_clear = 0; }

/* --- state viewer ---------------------------------------------------------------------- */
#define ROWS 3
#define GOLD 0xFFFFD24Du
#define BAR  0xFF171B25u
#define TEXT 0xFFE2E5EBu
static uint32_t s_panel[640 * 480];
static int      s_open, s_slot, s_panel_dirty = 1;

/* The PlayStation buttons, at the foot: 0 d-pad, 1 X, 2 square, 3 circle. */
static void button(Image m, int x, int y, int which)
{
    for (int j = 0; j < 18; j++)
        for (int i = 0; i < 18; i++) {
            const int r = (i - 9) * (i - 9) + (j - 9) * (j - 9), a = i - j, b = i + j - 18, in = i >= 4 && i <= 14 && j >= 4 && j <= 14;
            if (which == 0 && ((i >= 7 && i < 12 && j >= 2 && j < 17) || (j >= 7 && j < 12 && i >= 2 && i < 17))) fill(m, x + i, y + j, 1, 1, 0xFFD7DCE6u);
            if (which == 1 && in && ((a >= -1 && a <= 1) || (b >= -1 && b <= 1))) fill(m, x + i, y + j, 1, 1, 0xFF5FA8FFu);
            if (which == 3 && r <= 64 && r > 25) fill(m, x + i, y + j, 1, 1, 0xFFFF6B6Bu);
        }
    if (which == 2) {
        frame(m, x + 3, y + 3, 13, 13, 0xFFFF7EB6u);
        frame(m, x + 4, y + 4, 11, 11, 0xFFFF7EB6u);
    }
}
static void draw_states(void)
{
    static uint32_t thumb[SAVESTATE_THUMB_W * SAVESTATE_THUMB_H];
    static const char* const foot[] = { "SLOT", "LOAD", "SAVE", "BACK" };
    static const int foot_x[] = { 32, 132, 230, 328 };
    const Image m = { s_panel, 640, 480 };
    char buf[96], key[32];
    int first = s_slot - 1;
    if (first > SAVESTATE_SLOTS - ROWS) first = SAVESTATE_SLOTS - ROWS;
    if (first < 0) first = 0;
    fill(m, 0, 0, 640, 480, 0xFF0F1118u);
    fill(m, 0, 0, 640, 46, BAR);
    text(m, 24, 14, "SAVE STATES", GOLD, 2);
    host_keymap_label(HOST_KEYMAP_SAVE_STATE_MENU, key, sizeof key);
    snprintf(buf, sizeof buf, "%s MENU", key[0] ? key : "F7");
    text(m, 432, 18, buf, 0xFFB8BDC8u, 1);
    snprintf(buf, sizeof buf, "%02d-%02d / %02d", first + 1, first + ROWS, SAVESTATE_SLOTS);
    text(m, 24, 42, buf, 0xFF7F8796u, 1);
    for (int i = first; i < first + ROWS; i++) {
        const int y = 58 + (i - first) * 114, on = i == s_slot;
        int64_t when = 0;
        fill(m, 28, y, 584, 108, on ? 0xFF2B2830u : 0xFF191D27u);
        frame(m, 28, y, 584, 108, on ? GOLD : 0xFF303746u);
        snprintf(buf, sizeof buf, "SLOT %02d", i + 1);
        text(m, 46, y + 18, buf, on ? GOLD : TEXT, 1);
        if (savestate_read_thumb(i, thumb, SAVESTATE_THUMB_W, SAVESTATE_THUMB_H)) {
            for (int j = 0; j < 102; j++)
                for (int k = 0; k < 136; k++)
                    m.px[(y + 3 + j) * 640 + 146 + k] = 0xFF000000u |
                        thumb[j * SAVESTATE_THUMB_H / 102 * SAVESTATE_THUMB_W + k * SAVESTATE_THUMB_W / 136];
        } else {
            fill(m, 146, y + 3, 136, 102, 0xFF242A35u);
            frame(m, 146, y + 3, 136, 102, 0xFF3A4352u);
            text(m, 197, y + 46, "NEW", 0xFF707887u, 1);
        }
        snprintf(buf, sizeof buf, "NEW SLOT");
        if (savestate_slot_mtime(i, &when)) {
            const time_t t = (time_t)when;
            const struct tm* const at = localtime(&t);
            if (at) strftime(buf, sizeof buf, "%Y-%m-%d %H:%M", at);
        }
        text(m, 306, y + 42, buf, on ? 0xFFFFFFFFu : 0xFFB2B8C2u, 1);
        if (on) text(m, 524, y + 82, "SELECT", GOLD, 1);
    }
    fill(m, 0, 410, 640, 70, BAR);
    for (int i = 0; i < 4; i++) {
        button(m, foot_x[i], 424, i);
        text(m, foot_x[i] + 24, 428, foot[i], TEXT, 1);
    }
    text(m, 32, 454, "KEYS: ARROWS SLOT  ENTER/L LOAD  SHIFT+ENTER/S SAVE  ESC BACK", 0xFFB8BDC8u, 1);
}
void psx_savestate_menu_set_state(int open, int slot)
{
    s_panel_dirty |= !s_open != !open || s_slot != slot;
    s_open = open != 0;
    s_slot = slot < 0 ? 0 : slot >= SAVESTATE_SLOTS ? SAVESTATE_SLOTS - 1 : slot;
}
void psx_savestate_menu_get_state(int* open, int* slot, int* unavailable) { *open = s_open; *slot = s_slot; *unavailable = 0; }
void psx_savestate_menu_note_slots_changed(void) { s_panel_dirty = 1; }
int  psx_savestate_menu_needs_present(void) { return s_open; }
int  psx_savestate_menu_overlay_image(const uint32_t** px, int* w, int* h)
{
    if (s_open && s_panel_dirty) {
        draw_states();
        s_panel_dirty = 0;
    }
    return show(s_open, (Image){ s_panel, 640, 480 }, px, w, h);
}

/* --- without OpenGL -------------------------------------------------------------------- */
static void blit(SDL_Renderer* r, const uint32_t* px, int w, int h, float x, float y, float dw, float dh)
{
    SDL_Texture* const t = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    const SDL_FRect to = { x, y, dw, dh };
    if (!t) return;
    SDL_UpdateTexture(t, NULL, px, w * 4);
    SDL_SetTextureScaleMode(t, SDL_SCALEMODE_NEAREST);
    SDL_RenderTexture(r, t, NULL, &to);
    SDL_DestroyTexture(t);
}
void host_osd_draw_sdl(SDL_Renderer* r)
{
    const uint32_t* px;
    int w, h, lw = 0, lh = 0;
    SDL_RendererLogicalPresentation mode;
    if (!r) return;
    if (!SDL_GetRenderLogicalPresentation(r, &lw, &lh, &mode) || lw <= 0 || lh <= 0) SDL_GetRenderOutputSize(r, &lw, &lh);
    const int k = lh / 480 < 1 ? 1 : lh / 480 > 8 ? 8 : lh / 480, margin = 8 * k;
    if (host_osd_image(&px, &w, &h)) blit(r, px, w, h, (float)margin, (float)margin, (float)(w * k), (float)(h * k));
    if (host_osd_volume_image(&px, &w, &h))
        blit(r, px, w, h, (float)(lw - w * k - margin), (float)((lh - h * k) / 2), (float)(w * k), (float)(h * k));
    if (psx_savestate_menu_overlay_image(&px, &w, &h)) blit(r, px, w, h, 0, 0, (float)lw, (float)lh);
    host_osd_present_done();
}
