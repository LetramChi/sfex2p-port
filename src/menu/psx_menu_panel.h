// psx_menu_panel.h -- sfex2p-port: the in-game menu's panel, in the format
// every port shares (zn-fighters, KOF XI Atomiswave and KOF XI PS2): actions
// and categories on the left, the category's options on the right, one help
// line, 5 x 8 pixel letters at a whole-number scale. Only the colours are
// this game's (from its arcade poster). docs/MENU.md in sfex2p-port.
#pragma once

#include "imgui.h"
#include <cstddef>

struct RecompRuntimeUi;

namespace rui_psx {

// Colours. Red and violet only fill bars and edges; text is light or gold.
constexpr ImU32 kColPanel = IM_COL32(0x12, 0x0D, 0x1A, 236), kColFrame = IM_COL32(0x6C, 0x60, 0x82, 255),
                kColEdge = IM_COL32(0xE8, 0x45, 0x2E, 255), kColTitle = IM_COL32(0xFF, 0xA0, 0x46, 255),
                kColText = IM_COL32(0xE2, 0xE5, 0xEC, 255), kColDim = IM_COL32(0x9A, 0x96, 0xAA, 255),
                kColOff = IM_COL32(0x56, 0x4E, 0x68, 255), kColBar = IM_COL32(0xA8, 0x2E, 0x20, 255),
                kColBarDim = IM_COL32(0x5C, 0x1E, 0x18, 255), kColSel = IM_COL32(0x32, 0x24, 0x42, 255),
                kColTag = IM_COL32(0x78, 0xC8, 0xFF, 255), kColInk = IM_COL32(0x12, 0x0D, 0x1A, 255),
                kColGreen = IM_COL32(0x46, 0xE3, 0x9B, 255), kColShade = IM_COL32(0, 0, 0, 128);

// Draws in the panel's units (1 unit = `scale` pixels), text in capitals.
struct PixelPen {
    ImDrawList *d = nullptr;
    float ox = 0, oy = 0;
    int scale = 1;
    ImVec2 at(float x, float y) const { return ImVec2(ox + x * scale, oy + y * scale); }
    void fill(float x, float y, float w, float h, ImU32 c) const;
    void frame(float x, float y, float w, float h, ImU32 c) const;
    void text(float x, float y, const char *s, ImU32 c, int size = 1) const;
    void text_right(float x, float y, const char *s, ImU32 c, int size = 1) const;
    void text_center(float x, float y, const char *s, ImU32 c) const;
};
int pixel_letters(const char *s);            // letters of a UTF-8 text (6 units each)

// The left column, built by the provider (psx_menu_provider.cpp).
struct LeftLine {
    int kind = 0;                            // 0 action, 1 category, 2 gap
    const char *name = "", *key = "", *help = "";
    bool enabled = true, warn = false;
};
constexpr int kMaxLeft = 24;
int  menu_left(LeftLine *out);               // count
int  menu_left_index();
bool menu_focus_right();
// Mouse (caller holds lock()): the line or row under the pointer. how: 0 the
// pointer moved onto it, 1 left button, -1 right button.
void menu_pick_left(int line, int how);
void menu_pick_row(size_t row, int how);

// Controls' own screens inside the right column (psx_menu_controls.cpp).
bool ctl_screen();                           // one is open
void ctl_screen_draw(const PixelPen &pen, float x, float y, float w);
const char *ctl_screen_title();
const char *ctl_screen_help();
const char *ctl_screen_keys();

void panel_draw(RecompRuntimeUi *ui, int w, int h);   // inside an ImGui frame
// Pointer at (x, y) of the last drawn framebuffer size; how as above.
void panel_mouse(float x, float y, int how);
void panel_size(int *w, int *h);

// The NETPLAY tab's screen to write a code or a name.
bool net_screen();
const char *net_screen_title();
const char *net_screen_help();
const char *net_screen_keys();
void net_screen_draw(const PixelPen &pen, float x, float y, float w);
void net_page_draw(const PixelPen &pen, float x, float y, float w);    // under the tab's lines: what to do now
}  // namespace rui_psx
