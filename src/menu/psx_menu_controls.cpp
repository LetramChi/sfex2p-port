// psx_menu_controls.cpp -- sfex2p-port (0012): the in-game menu's Controls
// pages. Per player: the device (keyboard or a connected gamepad), every
// button's mapping (press Cross on a row, then the new button), a quick remap
// of the six attacks in order and a test screen with an arcade panel that
// lights what the game receives. Mappings go to the same files the launcher
// writes (keybinds.ini for the keyboard, input.ini per gamepad GUID) and the
// runtime reloads them at once (PsxMenuHost.reload_bindings); the device goes
// through PsxMenuHost.launcher_settings_apply, which also saves settings.toml.
// One page for both players (the ports' common format): Player says whose
// device and buttons the other lines are. Every function runs with lock() held.
#if defined(__has_include)
#if __has_include("psx_menu_host.h")
#define RUI_PSX_HAS_MENU_HOST 1
#endif
#endif

#if defined(RUI_PSX_HAS_MENU_HOST) && defined(LNG_SDL3)
#include "psx_menu_host.h"
#include "recomp_launcher.h"
#include "recomp_ui_psx_menu.h"
#include "psx_menu_provider_internal.h"
#include "recomp_runtime_ui_internal.h"
#include "psx_menu_panel.h"
#include "psx_binds.h"
#include "psx_pad_binds.h"
#include "pad_binds.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace rui_psx {
namespace {

constexpr int kPlayers = 2;
constexpr int kButtons = 16;          // kPsxPadButtons 0..15 (no stick keys)
constexpr Uint64 kCaptureMs = 5000;   // nothing pressed: keep the old button
constexpr Uint64 kHoldBackMs = 1000;  // test screen: hold Circle to leave

// kPsxPadButtons order (psx_profile.h).
enum { B_UP, B_DOWN, B_LEFT, B_RIGHT, B_TRI, B_CIR, B_CRO, B_SQU,
       B_L1, B_L2, B_R1, B_R2, B_L3, B_R3, B_START, B_SELECT };
const char *const kGlyph[kButtons] = {
    "Up", "Down", "Left", "Right", "\xE2\x96\xB3", "\xE2\x97\x8B", "\xE2\x9C\x95", "\xE2\x96\xA1",
    "L1", "L2", "R1", "R2", "L3", "R3", "START", "SELECT",
};
// Rows of a player's page, in the game's default attack order.
const int kRowButtons[] = { B_SQU, B_TRI, B_R1, B_CRO, B_CIR, B_R2, B_L1, B_L2,
                            B_UP, B_DOWN, B_LEFT, B_RIGHT, B_START, B_SELECT };
constexpr int kRowCount = (int)(sizeof kRowButtons / sizeof kRowButtons[0]);
const char *const kAttackName[10] = {
    "Light Punch", "Medium Punch", "Heavy Punch", "Light Kick", "Medium Kick",
    "Heavy Kick", "Punch \xC3\x97" "3", "Kick \xC3\x97" "3", "Excel", "Guard Break",
};
const char *const kAttackShort[6] = { "LP", "MP", "HP", "LK", "MK", "HK" };
const int kDefaultAttack[6] = { B_SQU, B_TRI, B_R1, B_CRO, B_CIR, B_R2 };

const PsxMenuHost *g_host = nullptr;
recomp_ui_psx_attack_button_fn g_attack_fn = nullptr;
std::string g_keybinds, g_input_ini;

struct Device { int kind; std::string guid, name; };   // kind 0 none, 1 keyboard, 2 pad
std::vector<Device> g_devices;                          // refreshed on open
Device g_dev[kPlayers];
char g_labels[kRowCount][64];                           // "□  Light Punch"

// One capture at a time: a row, or a quick-remap step.
enum Mode { M_NONE, M_CAPTURE, M_QUICK, M_TEST };
Mode g_mode = M_NONE;
int g_player = 0, g_button = -1, g_quick_step = 0;
int g_shown = 0;                                         // the Player line
Uint64 g_deadline = 0;
int g_quick_done[6];                                     // physical label shown when done
char g_quick_label[6][24];
bool g_reset_armed = false;

// Test screen: live state from SDL events (main thread).
bool g_pad_btn[SDL_GAMEPAD_BUTTON_COUNT];
Sint16 g_pad_axis[SDL_GAMEPAD_AXIS_COUNT];
bool g_key[SDL_SCANCODE_COUNT];
int g_last_button = -1;
Uint64 g_back_since = 0;
unsigned g_lit_prev = 0;

int attack_button(int player, int attack) {
    const int b = g_attack_fn ? g_attack_fn(player, attack) : -1;
    if (b >= 0 && b < kButtons) return b;
    return attack < 6 ? kDefaultAttack[attack] : -1;
}

// ---- sources -------------------------------------------------------------
struct Source { int kind = 0, code = 0, dir = 0; };   // kind 1 button, 2 axis

Source parse_source(const char *s) {
    Source r;
    if (!s || !s[0] || !std::strcmp(s, "(unbound)")) return r;
    char name[48];
    std::snprintf(name, sizeof name, "%s", s);
    size_t n = std::strlen(name);
    int dir = 0;
    if (n && (name[n - 1] == '+' || name[n - 1] == '-')) { dir = name[n - 1] == '-' ? -1 : 1; name[--n] = 0; }
    const SDL_GamepadAxis ax = SDL_GetGamepadAxisFromString(name);
    if (ax != SDL_GAMEPAD_AXIS_INVALID) { r.kind = 2; r.code = ax; r.dir = dir ? dir : 1; return r; }
    const SDL_GamepadButton bt = SDL_GetGamepadButtonFromString(name);
    if (bt != SDL_GAMEPAD_BUTTON_INVALID) { r.kind = 1; r.code = bt; }
    return r;
}
bool same(const Source &a, const Source &b) {
    return a.kind && a.kind == b.kind && a.code == b.code && (a.kind != 2 || a.dir == b.dir);
}
// What a pad source looks like on a PlayStation pad (positional names).
void pad_glyph(const Source &s, char *out, size_t cap) {
    if (s.kind == 1) {
        switch (s.code) {
        case SDL_GAMEPAD_BUTTON_SOUTH: std::snprintf(out, cap, "%s", kGlyph[B_CRO]); return;
        case SDL_GAMEPAD_BUTTON_EAST: std::snprintf(out, cap, "%s", kGlyph[B_CIR]); return;
        case SDL_GAMEPAD_BUTTON_WEST: std::snprintf(out, cap, "%s", kGlyph[B_SQU]); return;
        case SDL_GAMEPAD_BUTTON_NORTH: std::snprintf(out, cap, "%s", kGlyph[B_TRI]); return;
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: std::snprintf(out, cap, "L1"); return;
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: std::snprintf(out, cap, "R1"); return;
        case SDL_GAMEPAD_BUTTON_LEFT_STICK: std::snprintf(out, cap, "L3"); return;
        case SDL_GAMEPAD_BUTTON_RIGHT_STICK: std::snprintf(out, cap, "R3"); return;
        case SDL_GAMEPAD_BUTTON_BACK: std::snprintf(out, cap, "SELECT"); return;
        case SDL_GAMEPAD_BUTTON_START: std::snprintf(out, cap, "START"); return;
        case SDL_GAMEPAD_BUTTON_GUIDE: std::snprintf(out, cap, "PS"); return;
        case SDL_GAMEPAD_BUTTON_DPAD_UP: std::snprintf(out, cap, "D-pad Up"); return;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN: std::snprintf(out, cap, "D-pad Down"); return;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT: std::snprintf(out, cap, "D-pad Left"); return;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: std::snprintf(out, cap, "D-pad Right"); return;
        default: break;
        }
        const char *n = SDL_GetGamepadStringForButton((SDL_GamepadButton)s.code);
        std::snprintf(out, cap, "%s", n ? n : "?");
        return;
    }
    if (s.kind == 2) {
        switch (s.code) {
        case SDL_GAMEPAD_AXIS_LEFT_TRIGGER: std::snprintf(out, cap, "L2"); return;
        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: std::snprintf(out, cap, "R2"); return;
        case SDL_GAMEPAD_AXIS_LEFTX: std::snprintf(out, cap, "Stick %s", s.dir < 0 ? "Left" : "Right"); return;
        case SDL_GAMEPAD_AXIS_LEFTY: std::snprintf(out, cap, "Stick %s", s.dir < 0 ? "Up" : "Down"); return;
        case SDL_GAMEPAD_AXIS_RIGHTX: std::snprintf(out, cap, "R-Stick %s", s.dir < 0 ? "Left" : "Right"); return;
        case SDL_GAMEPAD_AXIS_RIGHTY: std::snprintf(out, cap, "R-Stick %s", s.dir < 0 ? "Up" : "Down"); return;
        default: break;
        }
    }
    std::snprintf(out, cap, "(none)");
}
Source pad_source(int player, int b) {
    char lab[64];
    rui_psx_pad_binds_label(g_input_ini.c_str(), g_dev[player].guid.c_str(), b, lab, sizeof lab);
    char *comma = std::strchr(lab, ',');   // several sources: the first one names it
    if (comma) *comma = 0;
    return parse_source(lab);
}
int key_source(int player, int b) {
    return rui_psx_binds_get(g_keybinds.c_str(), player, b);
}
void binding_text(int player, int b, char *out, size_t cap) {
    if (g_dev[player].kind == 1) {
        const int sc = key_source(player, b);
        const char *n = sc > 0 ? SDL_GetScancodeName((SDL_Scancode)sc) : "";
        std::snprintf(out, cap, "%s", n && n[0] ? n : "(none)");
    } else if (g_dev[player].kind == 2) {
        pad_glyph(pad_source(player, b), out, cap);
    } else {
        std::snprintf(out, cap, "-");
    }
}

// ---- devices ---------------------------------------------------------------
void refresh_devices() {
    g_devices.clear();
    g_devices.push_back({1, "", "Keyboard"});
    int n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    for (int i = 0; ids && i < n; ++i) {
        char guid[64];
        SDL_GUIDToString(SDL_GetGamepadGUIDForID(ids[i]), guid, sizeof guid);
        const char *name = SDL_GetGamepadNameForID(ids[i]);
        bool dup = false;
        for (const Device &d : g_devices) dup |= d.kind == 2 && d.guid == guid;
        if (!dup) g_devices.push_back({2, guid, name && name[0] ? name : "Gamepad"});
    }
    SDL_free(ids);
    g_devices.push_back({0, "", "None"});
}
void read_player_devices() {
    RecompLauncherCSettings ls{};
    if (g_host && g_host->launcher_settings_get) g_host->launcher_settings_get(&ls);
    for (int p = 0; p < kPlayers; ++p) {
        Device &d = g_dev[p];
        d.kind = ls.player_src[p] < 0 ? 0 : (ls.player_src[p] > 2 ? 2 : ls.player_src[p]);
        d.guid = d.kind == 2 ? ls.player_gamepad_guid[p] : "";
        d.name = d.kind == 1 ? "Keyboard" : d.kind == 0 ? "None" : "Gamepad";
        for (const Device &x : g_devices)
            if (x.kind == 2 && d.kind == 2 && (x.guid == d.guid || d.guid.empty())) {
                if (d.guid.empty()) d.guid = x.guid;
                d.name = x.name;
                break;
            }
        if (d.kind == 2 && d.name == "Gamepad" && !d.guid.empty()) {
            char nm[64] = "";
            rui_psx_pad_binds_name(g_input_ini.c_str(), d.guid.c_str(), nm, sizeof nm);
            if (nm[0]) d.name = nm;
        }
    }
}
void step_device(int player, int delta) {
    if (!g_host || !g_host->launcher_settings_get || !g_host->launcher_settings_apply) return;
    if (g_host->netplay_active && g_host->netplay_active()) { menu_status("Devices are fixed during an online match."); return; }
    refresh_devices();
    const int n = (int)g_devices.size();
    int cur = 0;
    for (int i = 0; i < n; ++i)
        if (g_devices[i].kind == g_dev[player].kind &&
            (g_devices[i].kind != 2 || g_devices[i].guid == g_dev[player].guid)) cur = i;
    const Device &next = g_devices[(size_t)((cur + delta + n) % n)];
    RecompLauncherCSettings ls{};
    g_host->launcher_settings_get(&ls);
    ls.player_src[player] = next.kind;
    std::snprintf(ls.player_gamepad_guid[player], sizeof ls.player_gamepad_guid[player], "%s", next.guid.c_str());
    ls.player_gamepad_instance[player] = -1;
    g_host->launcher_settings_apply(&ls);
    if (next.kind == 2) rui_psx_pad_binds_remember(g_input_ini.c_str(), next.guid.c_str(), next.name.c_str(), -1);
    g_dev[player] = next;
}

// ---- labels -----------------------------------------------------------------
void refresh_labels() {
    for (int r = 0; r < kRowCount; ++r) {
        const int b = kRowButtons[r];
        const char *action = nullptr;
        for (int a = 0; a < 10 && !action; ++a)
            if (attack_button(g_shown, a) == b) action = kAttackName[a];
        if (b <= B_RIGHT) std::snprintf(g_labels[r], sizeof g_labels[r], "%s", kGlyph[b]);
        else if (action) std::snprintf(g_labels[r], sizeof g_labels[r], "%s%s%s", kGlyph[b], b < B_L1 ? "   " : "  ", action);
        else std::snprintf(g_labels[r], sizeof g_labels[r], "%s", kGlyph[b]);
    }
}

// ---- applying a capture ------------------------------------------------------
void reload() { if (g_host && g_host->reload_bindings) g_host->reload_bindings(); }

// Bind physical `src` (pad) or scancode `sc` (keyboard) to button b. With
// `swap`, a button that already had it takes b's old one.
void bind_pad(int p, int b, const Source &src, bool swap) {
    const char *ini = g_input_ini.c_str(), *guid = g_dev[p].guid.c_str();
    const Source old = pad_source(p, b);
    if (swap) {
        for (int o = 0; o < kButtons; ++o)
            if (o != b && same(pad_source(p, o), src)) {
                if (old.kind) rui_psx_pad_binds_set(ini, guid, o, old.kind, old.code, old.dir);
                else rui_psx_pad_binds_set(ini, guid, o, 0, 0, 0);
            }
    }
    rui_psx_pad_binds_set(ini, guid, b, src.kind, src.code, src.dir);
}
void bind_key(int p, int b, int sc, bool swap) {
    const char *kb = g_keybinds.c_str();
    const int old = key_source(p, b);
    if (swap)
        for (int o = 0; o < kButtons; ++o)
            if (o != b && key_source(p, o) == sc) rui_psx_binds_set(kb, p, o, old);
    rui_psx_binds_set(kb, p, b, sc);
}

void end_mode() {
    g_mode = M_NONE;
    g_button = -1;
}
void quick_next() {
    if (++g_quick_step >= 6) {
        end_mode();
        menu_status("Quick remap done.");
        return;
    }
    g_button = attack_button(g_player, g_quick_step);
    g_deadline = SDL_GetTicks() + kCaptureMs;
}
void captured(const Source *pad, int scancode) {
    const bool quick = g_mode == M_QUICK;
    if (pad) bind_pad(g_player, g_button, *pad, true);
    else bind_key(g_player, g_button, scancode, true);
    reload();
    if (quick) {
        g_quick_done[g_quick_step] = 1;
        quick_next();
    } else {
        end_mode();
    }
}

bool event_is_players(int player, SDL_JoystickID which) {
    if (g_dev[player].kind != 2) return false;
    char guid[64];
    SDL_GUIDToString(SDL_GetGamepadGUIDForID(which), guid, sizeof guid);
    return g_dev[player].guid.empty() || g_dev[player].guid == guid;
}

// Which PSX buttons the player holds now, through the current mapping.
unsigned lit_buttons(int p) {
    unsigned m = 0;
    for (int b = 0; b < kButtons; ++b) {
        bool on = false;
        if (g_dev[p].kind == 1) {
            for (int slot = 0; slot < 2 && !on; ++slot) {
                const int sc = rui_psx_binds_get_slot(g_keybinds.c_str(), p, b, slot);
                on = sc > 0 && sc < SDL_SCANCODE_COUNT && g_key[sc];
            }
        } else if (g_dev[p].kind == 2) {
            char lab[64];
            rui_psx_pad_binds_label(g_input_ini.c_str(), g_dev[p].guid.c_str(), b, lab, sizeof lab);
            for (char *tok = std::strtok(lab, ", "); tok && !on; tok = std::strtok(nullptr, ", ")) {
                const Source s = parse_source(tok);
                if (s.kind == 1) on = g_pad_btn[s.code];
                else if (s.kind == 2) on = s.dir < 0 ? g_pad_axis[s.code] < -16000 : g_pad_axis[s.code] > 16000;
            }
        }
        if (on) m |= 1u << b;
    }
    return m;
}

// ---- the two screens inside the panel ---------------------------------------
// The arcade panel, in the panel's units: lever, LP MP HP / LK MK HK, L1, L2,
// SELECT and START. state(b) -> 0 idle, 1 lit (test) / next (quick), 2 done.
constexpr float kPanelW = 262, kPanelH = 116;
void round_button(const PixelPen &pen, float x, float y, float r, const char *top, const char *bottom,
                  ImU32 border, ImU32 fill, ImU32 text) {
    const ImVec2 c = pen.at(x, y);
    pen.d->AddCircleFilled(c, r * pen.scale, border, 40);
    pen.d->AddCircleFilled(c, (r - 1.5f) * pen.scale, fill, 40);
    if (top[0] && bottom[0]) { pen.text_center(x, y - 9, top, text); pen.text_center(x, y + 1, bottom, text); }
    else pen.text_center(x, y - 3.5f, top[0] ? top : bottom, text);
}
template <class StateFn, class LabelFn>
void draw_panel(const PixelPen &pen, float x0, float y0, int p, StateFn state, LabelFn sub, int dir_x, int dir_y) {
    const ImU32 idle = kColOff, face = kColSel;
    pen.fill(x0, y0, kPanelW, kPanelH, IM_COL32(0x1C, 0x15, 0x28, 255));
    pen.frame(x0, y0, kPanelW, kPanelH, kColFrame);
    const bool test = g_mode == M_TEST;
    // Lever: gate, and the ball pushed toward the held direction.
    const float gx = x0 + 46, gy = y0 + 62;
    pen.d->AddCircle(pen.at(gx, gy), 32.0f * pen.scale, idle, 48, (float)pen.scale);
    const bool moved = dir_x || dir_y;
    const ImVec2 ball = pen.at(gx + dir_x * 18.0f, gy + dir_y * 18.0f);
    if (moved) pen.d->AddLine(pen.at(gx, gy), ball, kColEdge, 4.0f * pen.scale);
    pen.d->AddCircleFilled(ball, 12.0f * pen.scale, moved ? kColEdge : idle, 32);
    static const struct { float x, y; int attack; } pos[6] = {
        {112, 49, 0}, {147, 42, 1}, {182, 42, 2}, {112, 84, 3}, {147, 77, 4}, {182, 77, 5} };
    for (const auto &q : pos) {
        const int b = attack_button(p, q.attack), st = state(b, q.attack);
        round_button(pen, x0 + q.x, y0 + q.y, 15.5f, kAttackShort[q.attack], sub(b, q.attack),
                     st == 1 ? kColTitle : st == 2 ? kColGreen : idle,
                     st == 1 && test ? kColTitle : face, st == 1 && test ? kColInk : kColText);
    }
    static const struct { float x, y; int b; } side[2] = { {222, 46, B_L1}, {222, 81, B_L2} };
    for (const auto &q : side) {
        const bool on = state(q.b, -1) != 0;
        round_button(pen, x0 + q.x, y0 + q.y, 12, "", kGlyph[q.b], on ? kColTitle : idle,
                     on && test ? kColTitle : face, on && test ? kColInk : kColText);
    }
    static const struct { float x; int b; const char *t; } pills[2] = { {150, B_SELECT, "SELECT"}, {200, B_START, "START"} };
    for (const auto &q : pills) {
        const bool on = state(q.b, -1) == 1;
        pen.fill(x0 + q.x, y0 + 6, 45, 13, on ? kColTitle : face);
        pen.frame(x0 + q.x, y0 + 6, 45, 13, on ? kColTitle : idle);
        pen.text_center(x0 + q.x + 22.5f, y0 + 9, q.t, on ? kColInk : kColText);
    }
}

// The player a line is for (the one shown), -1 when it is another line.
int player_of(const RecompRuntimeUiItem *item, const char *prefix) {
    return item && item->key && !std::strncmp(item->key, prefix, std::strlen(prefix)) ? g_shown : -1;
}
void step_player() {
    g_shown = (g_shown + 1) % kPlayers;
    g_reset_armed = false;
    refresh_labels();
}

}  // namespace

// ---- entry points (psx_menu_provider_internal.h) ----------------------------------
void ctl_attach(const PsxMenuHost *host, const char *keybinds_path) {
    g_host = host;
    g_keybinds = keybinds_path && keybinds_path[0] ? keybinds_path : "keybinds.ini";
    char ini[1024];
    rui_pad_binds_sibling_path(g_keybinds.c_str(), "input.ini", ini, sizeof ini);
    g_input_ini = ini;
    end_mode();
}
void ctl_set_attack_fn(recomp_ui_psx_attack_button_fn fn) { g_attack_fn = fn; }

bool ctl_screen() { return g_mode == M_QUICK || g_mode == M_TEST; }
void ctl_screen_draw(const PixelPen &pen, float x, float y, float w) {
    const int p = g_player;
    char t[96];
    const float px = x + (w - kPanelW) * 0.5f;
    if (g_mode == M_QUICK) {
        const int step = g_quick_step;
        pen.text(x + 5, y + 2, "Press", kColText, 2);
        pen.text(x + 77, y + 2, kAttackName[step], kColTitle, 2);
        std::snprintf(t, sizeof t, "%d of 6", step + 1);
        pen.text_right(x + w - 5, y + 6, t, kColDim);
        draw_panel(pen, px, y + 26, p,
                   [&](int, int attack) { return attack < 0 ? 0 : attack == step ? 1 : g_quick_done[attack] ? 2 : 0; },
                   [&](int b, int attack) -> const char * {
                       if (attack < 0 || b < 0) return "";
                       if (!g_quick_done[attack]) return attack == step ? "?" : "";
                       binding_text(p, b, g_quick_label[attack], sizeof g_quick_label[attack]);   // a later swap can move it
                       if (pixel_letters(g_quick_label[attack]) > 4) g_quick_label[attack][4] = 0;
                       return g_quick_label[attack];
                   }, 0, 0);
        const Uint64 now = SDL_GetTicks();
        const int secs = (int)((g_deadline > now ? g_deadline - now : 0) / 1000 + 1);
        std::snprintf(t, sizeof t, "Next one in %d s", secs > 5 ? 5 : secs);
        pen.text(px, y + 26 + kPanelH + 8, t, kColDim);
        return;
    }
    const unsigned lit = lit_buttons(p);
    const int dx = (lit & (1u << B_RIGHT) ? 1 : 0) - (lit & (1u << B_LEFT) ? 1 : 0);
    const int dy = (lit & (1u << B_DOWN) ? 1 : 0) - (lit & (1u << B_UP) ? 1 : 0);
    draw_panel(pen, px, y + 2, p, [&](int b, int) { return b >= 0 && (lit & (1u << b)) ? 1 : 0; },
               [&](int b, int) -> const char * { return b >= 0 ? kGlyph[b] : ""; }, dx, dy);
    float ty = y + 2 + kPanelH + 12;
    pen.text(px, ty, "Last press", kColDim);
    if (g_last_button >= 0) {
        const char *action = nullptr;
        for (int a = 0; a < 10 && !action; ++a)
            if (attack_button(p, a) == g_last_button) action = kAttackName[a];
        std::snprintf(t, sizeof t, "%s%s%s", kGlyph[g_last_button], action ? "  " : "", action ? action : "");
    } else {
        std::snprintf(t, sizeof t, "-");
    }
    pen.text_right(px + kPanelW, ty, t, kColText);
    ty += 16;
    static const char *const kDir[9] = { "Up-back (7)", "Up (8)", "Up-forward (9)", "Back (4)", "Neutral (5)",
                                         "Forward (6)", "Down-back (1)", "Down (2)", "Down-forward (3)" };
    pen.text(px, ty, "Direction", kColDim);
    pen.text_right(px + kPanelW, ty, kDir[(dy + 1) * 3 + (dx + 1)], kColText);
}
const char *ctl_screen_title() {
    static char t[96];
    std::snprintf(t, sizeof t, "CONTROLS > %s > Player %d",
                  g_mode == M_QUICK ? "Quick remap" : "Test controller", g_player + 1);
    return t;
}
const char *ctl_screen_help() {
    return g_mode == M_QUICK
        ? "One press per attack, in order. A button already used moves here. Nothing in 5 seconds keeps the current one."
        : "The panel lights up what the game receives, after your mapping.";
}
const char *ctl_screen_keys() {
    return g_mode == M_QUICK ? "Esc stop and keep    F1 close"
         : menu_keyboard() ? "Esc back    F1 close" : "Hold \xE2\x97\x8B one second: back    F1 close";
}

void ctl_add_items(std::vector<RecompRuntimeUiItem> &items, const char *(*keep_fn)(const std::string &)) {
    refresh_labels();
    auto add = [&](const char *sec, const std::string &key, const char *label, const char *desc) {
        RecompRuntimeUiItem it{};
        it.key = keep_fn(key);
        it.section = sec;
        it.label = label;
        it.description = desc;
        it.type = RECOMP_RUNTIME_UI_ACTION;
        items.push_back(it);
    };
    const char *const top = "Controls", *const page = "Controls/Change buttons";
    add(top, "ctl.player", "Player", "Whose device and buttons the lines below are for.");
    add(top, "ctl.dev", "Device", "The keyboard or a connected controller. Saved like the launcher's choice.");
    for (int r = 0; r < kRowCount; ++r)
        add(page, "ctl.btn." + std::to_string(kRowButtons[r]), g_labels[r],
            "Cross or Enter, then press the new button. Nothing in 5 seconds keeps the current one; "
            "a button already in use moves here.");
    add(page, "ctl.reset", "Reset this device", "Back to the default buttons of this device.");
    add(top, "ctl.quick", "Quick remap", "Press the six attacks in order: Light, Medium and Heavy Punch, then the kicks.");
    add(top, "ctl.test", "Test controller", "An arcade panel that lights up what the game receives.");
}
// Whose buttons the open page is about (after its title).
void ctl_page_note(char *out, size_t cap) {
    std::snprintf(out, cap, "Player %d - %s", g_shown + 1, g_dev[g_shown].name.c_str());
}

void ctl_on_open() {
    end_mode();
    g_reset_armed = false;
    rui_psx_binds_init(g_keybinds.c_str());
    rui_psx_pad_binds_init(g_input_ini.c_str());
    refresh_devices();
    read_player_devices();
    refresh_labels();
}

int ctl_get_text(const RecompRuntimeUiItem *item, char *buf, size_t size) {
    int p;
    if (player_of(item, "ctl.player") >= 0) { std::snprintf(buf, size, "%d", g_shown + 1); return 1; }
    if ((p = player_of(item, "ctl.dev")) >= 0) { std::snprintf(buf, size, "%s", g_dev[p].name.c_str()); return 1; }
    if (player_of(item, "ctl.quick") >= 0 || player_of(item, "ctl.test") >= 0) {
        std::snprintf(buf, size, "\xE2\x80\xBA"); return 1;
    }
    if (player_of(item, "ctl.reset") >= 0) { buf[0] = 0; return 1; }
    if ((p = player_of(item, "ctl.btn.")) >= 0) {
        const int b = std::atoi(item->key + 8);
        if (g_mode == M_CAPTURE && g_player == p && g_button == b) {
            const Uint64 now = SDL_GetTicks();
            const int secs = (int)((g_deadline > now ? g_deadline - now : 0) / 1000 + 1);
            std::snprintf(buf, size, "Press a button... %d", secs > 5 ? 5 : secs);
        } else {
            binding_text(p, b, buf, size);
        }
        return 1;
    }
    return 0;
}

int ctl_action(const RecompRuntimeUiItem *item) {
    int p;
    if (!item || !item->key || std::strncmp(item->key, "ctl.", 4)) return -1;
    if ((p = player_of(item, "ctl.reset")) < 0) g_reset_armed = false;
    if (player_of(item, "ctl.player") >= 0) { step_player(); return 0; }
    if ((p = player_of(item, "ctl.dev")) >= 0) { step_device(p, 1); return 0; }
    if (g_dev[g_shown].kind == 0) { menu_status("Choose a device for this player first."); return 0; }
    if ((p = player_of(item, "ctl.quick")) >= 0) {
        g_player = p; g_mode = M_QUICK; g_quick_step = -1;
        std::memset(g_quick_done, 0, sizeof g_quick_done);
        quick_next();
        return 0;
    }
    if ((p = player_of(item, "ctl.test")) >= 0) {
        g_player = p; g_mode = M_TEST;
        std::memset(g_pad_btn, 0, sizeof g_pad_btn);
        std::memset(g_pad_axis, 0, sizeof g_pad_axis);
        std::memset(g_key, 0, sizeof g_key);
        g_last_button = -1; g_back_since = 0; g_lit_prev = 0;
        return 0;
    }
    if ((p = player_of(item, "ctl.btn.")) >= 0) {
        g_player = p; g_mode = M_CAPTURE;
        g_button = std::atoi(item->key + 8);
        g_deadline = SDL_GetTicks() + kCaptureMs;
        return 0;
    }
    if ((p = player_of(item, "ctl.reset")) >= 0) {
        if (!g_reset_armed) { g_reset_armed = true; menu_status("Press again to reset this player's buttons."); return 0; }
        g_reset_armed = false;
        if (g_dev[p].kind == 2) rui_psx_pad_binds_reset(g_input_ini.c_str(), g_dev[p].guid.c_str());
        else for (int b = 0; b < kButtons; ++b)
            rui_psx_binds_set(g_keybinds.c_str(), p, b, rui_psx_binds_default_key(p, b, 0));
        reload();
        menu_status("Buttons reset.");
        return 0;
    }
    return 0;
}

int ctl_nav(const RecompRuntimeUiItem *item, int input) {
    if (input != RECOMP_RUNTIME_UI_INPUT_LEFT && input != RECOMP_RUNTIME_UI_INPUT_RIGHT) return 0;
    if (player_of(item, "ctl.player") >= 0) { step_player(); return 1; }
    const int p = player_of(item, "ctl.dev");
    if (p < 0) return 0;
    step_device(p, input == RECOMP_RUNTIME_UI_INPUT_LEFT ? -1 : 1);
    return 1;
}

int ctl_busy() { return g_mode != M_NONE; }

int ctl_event(const void *ev) {
    if (g_mode == M_NONE) return 0;
    const SDL_Event &e = *static_cast<const SDL_Event *>(ev);
    const bool keyboard = g_dev[g_player].kind == 1;
    if (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP) {
        const bool down = e.type == SDL_EVENT_KEY_DOWN;
        if (down && (e.key.key == SDLK_F1 || e.key.key == SDLK_F10)) return 0;           // the menu's own toggle
        const SDL_Scancode sc = e.key.scancode;
        if (sc < SDL_SCANCODE_COUNT) g_key[sc] = down;
        if (!down || e.key.repeat) return 1;
        if (sc == SDL_SCANCODE_ESCAPE) {                       // stop, keep what is set
            if (g_mode == M_QUICK) menu_status("Quick remap stopped.");
            end_mode();
            return 1;
        }
        if ((g_mode == M_CAPTURE || g_mode == M_QUICK) && keyboard) captured(nullptr, (int)sc);
        return 1;
    }
    if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
        if (!event_is_players(g_player, e.gbutton.which)) return 1;
        const bool down = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        if (e.gbutton.button < SDL_GAMEPAD_BUTTON_COUNT) g_pad_btn[e.gbutton.button] = down;
        if (down && (g_mode == M_CAPTURE || g_mode == M_QUICK)) {
            if (e.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE) return 0;   // the menu's own
            Source s; s.kind = 1; s.code = e.gbutton.button;
            captured(&s, 0);
        }
        return 1;
    }
    if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
        if (!event_is_players(g_player, e.gaxis.which)) return 1;
        const int ax = e.gaxis.axis;
        const Sint16 before = ax < SDL_GAMEPAD_AXIS_COUNT ? g_pad_axis[ax] : 0;
        if (ax < SDL_GAMEPAD_AXIS_COUNT) g_pad_axis[ax] = e.gaxis.value;
        const bool crossed = (e.gaxis.value > 20000 && before <= 20000) || (e.gaxis.value < -20000 && before >= -20000);
        if (crossed && (g_mode == M_CAPTURE || g_mode == M_QUICK)) {
            Source s; s.kind = 2; s.code = ax; s.dir = e.gaxis.value < 0 ? -1 : 1;
            const bool trigger = ax == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || ax == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
            if (!trigger || s.dir > 0) captured(&s, 0);
        }
        return 1;
    }
    return 0;
}

void ctl_tick() {
    const Uint64 now = SDL_GetTicks();
    if ((g_mode == M_CAPTURE || g_mode == M_QUICK) && now >= g_deadline) {
        if (g_mode == M_QUICK) quick_next();   // nothing pressed: keep this one
        else end_mode();
    }
    if (g_mode == M_TEST) {
        const unsigned lit = lit_buttons(g_player);
        const unsigned newly = lit & ~g_lit_prev;
        for (int b = 0; b < kButtons; ++b)
            if (newly & (1u << b) && b > B_RIGHT) g_last_button = b;
        g_lit_prev = lit;
        if (lit & (1u << B_CIR)) {
            if (!g_back_since) g_back_since = now;
            else if (now - g_back_since >= kHoldBackMs) end_mode();
        } else {
            g_back_since = 0;
        }
    }
}

}  // namespace rui_psx

extern "C" void recomp_ui_psx_menu_set_attack_buttons(recomp_ui_psx_attack_button_fn fn) {
    rui_psx::ctl_set_attack_fn(fn);
}

#endif

#if defined(RUI_PSX_HAS_MENU_HOST) && !defined(LNG_SDL3)
// SDL2 hosts: no Controls pages (the provider has no SDL2 input either).
#include "psx_menu_provider_internal.h"
#include "psx_menu_panel.h"
namespace rui_psx {
bool ctl_screen() { return false; }
void ctl_screen_draw(const PixelPen &, float, float, float) {}
const char *ctl_screen_title() { return ""; }
const char *ctl_screen_help() { return ""; }
const char *ctl_screen_keys() { return ""; }
void ctl_attach(const PsxMenuHost *, const char *) {}
void ctl_set_attack_fn(recomp_ui_psx_attack_button_fn) {}
void ctl_add_items(std::vector<RecompRuntimeUiItem> &, const char *(*)(const std::string &)) {}
void ctl_on_open() {}
void ctl_page_note(char *out, size_t cap) { if (cap) out[0] = 0; }
int ctl_get_text(const RecompRuntimeUiItem *, char *, size_t) { return 0; }
int ctl_action(const RecompRuntimeUiItem *) { return -1; }
int ctl_nav(const RecompRuntimeUiItem *, int) { return 0; }
int ctl_busy() { return 0; }
int ctl_event(const void *) { return 0; }
void ctl_tick() {}
}  // namespace rui_psx
extern "C" void recomp_ui_psx_menu_set_attack_buttons(recomp_ui_psx_attack_button_fn) {}
#endif
