// psx_menu_panel.cpp -- sfex2p-port: see psx_menu_panel.h.

#include "psx_menu_panel.h"
#include "psx_menu_font.h"
#include "psx_menu_provider_internal.h"
#include "recomp_runtime_ui_internal.h"

extern "C" int sfex_game_width(int height);      // sfex_panel.c

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace rui_psx {
namespace {

const char kRestartSuffix[] = "   (restart)";

unsigned next_code(const char *&s) {
    const unsigned char c = (unsigned char)*s++;
    if (c < 0x80) return c;
    int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    unsigned v = more == 3 ? c & 7u : more == 2 ? c & 15u : c & 31u;
    while (more-- > 0 && ((unsigned char)*s & 0xC0) == 0x80) v = (v << 6) | ((unsigned char)*s++ & 0x3Fu);
    return v;
}
const uint8_t *glyph(unsigned c) {
    if (c == 0x2039) c = '<';
    if (c == 0x203A) c = '>';
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c >= 32 && c < 127) return kPixelAscii[c - 32];
    for (const PixelSymbol &s : kPixelSymbols) if (s.code == c) return s.rows;
    return kPixelAscii['?' - 32];
}
// Cuts a text to n letters.
std::string fit(const char *s, int n) {
    if (pixel_letters(s) <= n) return s;
    std::string out;
    for (int i = 0; i < n - 2 && *s; ++i) { const char *b = s; next_code(s); out.append(b, s); }
    return out + "..";
}
std::vector<std::string> wrap(const char *s, size_t cols, size_t max_lines) {
    std::vector<std::string> lines(1);
    std::string word;
    auto put = [&] {
        if (word.empty()) return;
        std::string &l = lines.back();
        if (!l.empty() && (size_t)pixel_letters(l.c_str()) + 1 + (size_t)pixel_letters(word.c_str()) > cols) lines.push_back(word);
        else l += (l.empty() ? "" : " ") + word;
        word.clear();
    };
    for (;; ++s) {
        if (!*s || *s == ' ' || *s == '\n') { put(); if (!*s) break; }
        else word += *s;
    }
    if (lines.size() > max_lines) {
        lines.resize(max_lines);
        lines.back() = fit((lines.back() + " ...").c_str(), (int)cols);
    }
    return lines;
}

// Lines of Controls that change with Left / Right, as a value does.
bool item_steps(const RecompRuntimeUiItem *item) {
    return item && item->key && (!std::strcmp(item->key, "ctl.dev") || !std::strcmp(item->key, "ctl.player"));
}

struct Hit { float x0, y0, x1, y1; bool left; size_t index; };
std::vector<Hit> g_hits;             // of the last drawn frame
int g_w = 0, g_h = 0;
float g_scroll = 0;                  // first row shown
}  // namespace

int pixel_letters(const char *s) {
    int n = 0;
    while (s && *s) { next_code(s); ++n; }
    return n;
}
void PixelPen::fill(float x, float y, float w, float h, ImU32 c) const {
    d->AddRectFilled(at(x, y), at(x + w, y + h), c);
}
void PixelPen::frame(float x, float y, float w, float h, ImU32 c) const {
    const float t = 1.0f / scale;    // one pixel
    fill(x, y, w, t, c); fill(x, y + h - t, w, t, c);
    fill(x, y, t, h, c); fill(x + w - t, y, t, h, c);
}
void PixelPen::text(float x, float y, const char *s, ImU32 c, int size) const {
    const float px = (float)(scale * size);
    ImVec2 p = at(x, y);
    p.x = (float)(int)p.x; p.y = (float)(int)p.y;      // on the pixel grid
    for (; s && *s; p.x += 6 * px) {
        const uint8_t *g = glyph(next_code(s));
        for (int r = 0; r < 8; ++r)
            for (int i = 0; i < 5;) {
                if (!(g[r] >> (4 - i) & 1)) { ++i; continue; }
                int e = i;
                while (e < 5 && (g[r] >> (4 - e) & 1)) ++e;
                d->AddRectFilled(ImVec2(p.x + i * px, p.y + r * px), ImVec2(p.x + e * px, p.y + (r + 1) * px), c);
                i = e;
            }
    }
}
void PixelPen::text_right(float x, float y, const char *s, ImU32 c, int size) const {
    text(x - (float)(pixel_letters(s) * 6 - 1) * size, y, s, c, size);
}
void PixelPen::text_center(float x, float y, const char *s, ImU32 c) const {
    text(x - (float)(pixel_letters(s) * 6 - 1) * 0.5f, y, s, c);
}

void panel_size(int *w, int *h) { *w = g_w; *h = g_h; }
void panel_mouse(float x, float y, int how) {
    for (const Hit &t : g_hits)
        if (x >= t.x0 && x < t.x1 && y >= t.y0 && y < t.y1) {
            if (t.left) menu_pick_left((int)t.index, how);
            else menu_pick_row(t.index, how);
            return;
        }
}

void panel_draw(RecompRuntimeUi *ui, int w, int h) {
    g_w = w; g_h = h;
    g_hits.clear();
    // Always inside the game's picture, not over the side panels. The common
    // format's sizes: 62 x 31 lines of 10 units, narrower down to 490 to keep
    // the letters large, at the largest whole scale that fits.
    const int gw = std::min(w, sfex_game_width(h)), room_w = gw - gw / 64;
    constexpr float H = 310, pad = 9, line = 16, col_w = 115, bar_h = 14.5f;
    const int k = std::max(1, std::min((int)(h * 0.88f) / 310, room_w / 490));
    const float W = std::min(620.0f, (float)(room_w / k));
    PixelPen p;
    p.d = ImGui::GetBackgroundDrawList();
    p.scale = k;
    p.ox = (float)(int)((w - W * k) * 0.5f);
    p.oy = (float)(int)((h - H * k) * 0.5f);
    const float side = (float)((w - gw) / 2);
    p.d->AddRectFilled(ImVec2(side, 0), ImVec2(side + gw, (float)h), kColShade);
    p.fill(0, 0, W, H, kColPanel);
    p.frame(0, 0, W, H, kColFrame);
    p.fill(0, 0, W, 2, kColEdge);
    auto hit = [&](float x, float y, float hw, float hh, bool left, size_t index) {
        const ImVec2 a = p.at(x, y), b = p.at(x + hw, y + hh);
        g_hits.push_back({a.x, a.y, b.x, b.y, left, index});
    };

    // Title, and what the menu does with the game (or what waits for a restart).
    // Short name, as the other ports: there must be room for what waits.
    std::string name = ui->config.title ? ui->config.title : "GAME";
    if (!name.compare(0, 15, "Street Fighter ")) name = "SF" + name.substr(15);
    const char *title = name.c_str();
    p.text(pad, 8, title, kColTitle, 2);
    const float tx = pad + pixel_letters(title) * 12.0f;
    p.fill(tx + 3, 15, 3, 3, kColDim);
    p.text(tx + 11, 8, "MENU", kColText, 2);
    p.text_right(W - pad, 13, "F1: close", kColDim);
    const char *sub = ui->config.subtitle ? ui->config.subtitle : "";
    p.text_right(W - pad - 72, 13, sub, std::strstr(sub, "restart") ? kColTag : kColDim);
    p.fill(pad, 29, W - 2 * pad, 1.0f / k, kColFrame);

    // Left column.
    LeftLine left[kMaxLeft];
    const int n_left = menu_left(left), sel_left = menu_left_index();
    const bool right = menu_focus_right();
    float y = 35;
    for (int i = 0; i < n_left; ++i) {
        const LeftLine &l = left[i];
        if (l.kind == 2) { p.fill(pad + 4, y + 3, col_w - 8, 1.0f / k, kColOff); y += 8; continue; }
        const bool lit = i == sel_left;
        if (lit) p.fill(pad, y, col_w, bar_h, right ? kColBarDim : kColBar);
        p.text(pad + 5, y + 4, l.name, !l.enabled ? kColOff : l.warn ? kColTitle : kColText);
        if (l.key[0]) p.text_right(pad + col_w - 5, y + 4, l.key, lit ? kColText : kColDim);
        else if (lit && l.kind == 1) p.text_right(pad + col_w - 5, y + 4, ">", kColText);
        hit(pad, y, col_w, line, true, (size_t)i);
        y += line;
    }
    const float help_y = 260;
    p.fill(pad + col_w + 6, 35, 1.0f / k, help_y - 41, kColOff);

    // Right column: the category's options, dim until they have the focus.
    const float rx = pad + col_w + 13, rw = W - pad - rx, value_end = rx + rw - 7;
    const bool on_category = sel_left >= 0 && sel_left < n_left && left[sel_left].kind == 1;
    const bool net = net_screen(), screen = net || ctl_screen();
    const float rows_y = 54;
    const int fits = (int)((help_y - 4 - rows_y) / line);
    char folder[96] = "";
    const RecompRuntimeUiItem *cur = nullptr;
    if (on_category || right) {
        char where[256];
        if (screen) std::snprintf(where, sizeof where, "%s", net ? net_screen_title() : ctl_screen_title());
        else recomp_runtime_ui_page_title(ui, where, sizeof where);
        const char *shown_section = ui->sections[ui->section_index];
        if (!screen && !std::strcmp(shown_section, "CONTROLS")) {
            char note[96];
            ctl_page_note(note, sizeof note);
            const size_t used = std::strlen(where);
            std::snprintf(where + used, sizeof where - used, " > %s", note);
        }
        if (!screen && !std::strcmp(shown_section, "REPLAYS")) {
            char note[48];
            replay_page_note(note, sizeof note);
            p.text_right(rx + rw - 24, 41, note, kColDim);
        }
        char *deeper = std::strstr(where, " > ");
        if (deeper) *deeper = 0;
        p.text(rx + 2, 34, where, right ? kColTitle : kColDim, 2);
        if (deeper) p.text(rx + 2 + pixel_letters(where) * 12.0f + 4, 39,
                           fit(deeper + 1, (int)(rw / 6) - pixel_letters(where) * 2 - 6).c_str(), kColDim);
    }
    if (screen) {
        if (net) net_screen_draw(p, rx + 2, rows_y + 2, rw - 4);
        else ctl_screen_draw(p, rx + 2, rows_y + 2, rw - 4);
    } else if (on_category || right) {
        const size_t count = recomp_runtime_ui_page_entry_count(ui);
        if (count && ui->row_index >= count) ui->row_index = count - 1;
        int first = (int)g_scroll;
        const int sel = right ? (int)ui->row_index : 0;
        // The title over the chosen line stays in sight with it.
        const int top = sel > 0 && title_row(recomp_runtime_ui_page_entry(ui, (size_t)sel - 1, nullptr, 0)) ? sel - 1 : sel;
        if (top < first) first = top;
        if (sel >= first + fits) first = sel - fits + 1;
        first = std::max(0, std::min(first, (int)count - fits));
        g_scroll = (float)first;
        if (first > 0) p.text(rx + rw - 18, 41, "\xE2\x96\xB2", kColTitle);
        if (first + fits < (int)count) p.text(rx + rw - 10, 41, "\xE2\x96\xBC", kColTitle);
        for (int r = 0; r < fits && first + r < (int)count; ++r) {
            const size_t i = (size_t)(first + r);
            const float ry = rows_y + r * line;
            const bool lit = right && i == ui->row_index;
            RecompRuntimeUiRowView v;
            if (!recomp_runtime_ui_view_row(ui, i, &v)) continue;
            const RecompRuntimeUiItem *item = recomp_runtime_ui_page_entry(ui, i, folder, sizeof folder);
            if (title_row(item)) {
                p.text(rx + 2, ry + 5, v.label, right ? kColTitle : kColDim);
                const float from = rx + 2 + pixel_letters(v.label) * 6.0f + 4;
                p.fill(from, ry + 8, rx + rw - 7 - from, 1.0f / k, kColOff);
                continue;
            }
            if (lit) {
                cur = item;
                p.fill(rx, ry, rw, bar_h, kColSel);
                p.fill(rx, ry, 3, bar_h, kColEdge);
            }
            const bool change = item && (item->type == RECOMP_RUNTIME_UI_BOOL || item->type == RECOMP_RUNTIME_UI_INT ||
                                         item->type == RECOMP_RUNTIME_UI_CHOICE ||
                                         item_steps(item));
            std::string label = v.label, value = item ? v.value : ">";
            if (item && item->type == RECOMP_RUNTIME_UI_ACTION) {   // the callback names it, if it does
                char t[96] = "";
                recomp_runtime_ui_current_text(ui, item, t, sizeof t);
                value = t;
            }
            bool restart = false;
            const size_t ln = label.size(), sn = sizeof kRestartSuffix - 1;
            if (ln > sn && !label.compare(ln - sn, sn, kRestartSuffix)) { label.resize(ln - sn); restart = true; }
            const int room = (int)((value_end - rx - 7) / 6);
            value = fit(value.c_str(), room * 3 / 5);
            const float left_end = value_end - pixel_letters(value.c_str()) * 6.0f - (lit && change ? 24 : 0);
            label = fit(label.c_str(), std::max(8, (int)((left_end - rx - 7) / 6) - (restart ? 9 : 1)));
            const ImU32 col = !v.enabled ? kColOff : right ? kColText : kColDim;
            p.text(rx + 7, ry + 4, label.c_str(), col);
            if (restart) {
                const float bx = rx + 7 + pixel_letters(label.c_str()) * 6.0f + 5;
                p.fill(bx, ry + 2, 45, 11, kColTag);
                p.text(bx + 2, ry + 4, "RESTART", kColInk);
            }
            if (lit && change && v.enabled) {
                p.text_right(value_end, ry + 4, ("< " + value + " >").c_str(), kColTitle);
            } else {
                p.text_right(value_end, ry + 4, value.c_str(), lit && v.enabled ? kColTitle : col);
            }
            hit(rx, ry, rw, line, false, i);
        }
        if (!std::strcmp(ui->sections[ui->section_index], "NETPLAY")) net_page_draw(p, rx + 7, rows_y + count * line + 10, rw - 14);
    }

    // What the highlighted line does, or what just happened; then the keys.
    p.fill(pad, help_y, W - 2 * pad, 1.0f / k, kColFrame);
    const bool said = ui->status_frames && ui->status[0];
    const char *help = "";
    if (said) help = ui->status;
    else if (screen) help = net ? net_screen_help() : ctl_screen_help();
    else if (right) help = cur && cur->description ? cur->description : "Opens its options.";
    else if (sel_left >= 0 && sel_left < n_left) help = left[sel_left].help;
    const auto lines = wrap(help, (size_t)((W - 2 * pad) / 6), 3);
    for (size_t i = 0; i < lines.size(); ++i)
        p.text(pad, help_y + 4 + i * 10.0f, lines[i].c_str(), said ? kColTitle : kColDim);
    if (said) recomp_runtime_ui_advance_status(ui, ImGui::GetIO().DeltaTime * 60.0f);
    const bool kb = menu_keyboard() != 0;
    const bool value_row = cur && (item_steps(cur) || (cur->type != RECOMP_RUNTIME_UI_ACTION && cur->type != RECOMP_RUNTIME_UI_TEXT));
    const char *keys =
        net ? net_screen_keys() : screen ? ctl_screen_keys()
        : !right ? (on_category ? (kb ? "Up/Down choose    Right / Enter open    Esc close"
                                      : "Up/Down choose    Right / \xE2\x9C\x95 open    L1/R1 category    \xE2\x97\x8B close")
                                : (kb ? "Up/Down choose    Enter select    Esc close"
                                      : "Up/Down choose    \xE2\x9C\x95 select    L1/R1 category    \xE2\x97\x8B close"))
        : cur && replay_fight(cur) ? (kb ? "Up/Down choose    Left/Right page    Enter watch    Esc back"
                                         : "Up/Down choose    Left/Right page    \xE2\x9C\x95 watch    \xE2\x97\x8B back")
        : value_row ? (kb ? "Up/Down choose    Left/Right change    Q/E category    Esc back"
                          : "Up/Down choose    Left/Right change    L1/R1 category    \xE2\x97\x8B back")
                    : (kb ? "Up/Down choose    Enter select    Q/E category    Esc back"
                          : "Up/Down choose    \xE2\x9C\x95 select    L1/R1 category    \xE2\x97\x8B back");
    p.text(pad, H - 13, keys, kColText);
}

}  // namespace rui_psx
