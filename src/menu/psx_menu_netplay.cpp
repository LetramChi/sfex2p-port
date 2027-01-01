// psx_menu_netplay.cpp -- sfex2p-port: the NETPLAY tab: a room by code, for this
// network or for the internet (src/net/sfex_net.h). The room itself runs with
// the game; here is only what is seen and pressed.
extern "C" {
#include "../net/room/room.h"
}
#include "../net/sfex_net.h"
#include "../port/sfex_overlay.h"
#include "../port/sfex_sdl.h"
#include "psx_menu_panel.h"
#include "psx_menu_provider_internal.h"
#include "recomp_runtime_ui_internal.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" const char *sfex_setting_text(const char *id);
extern "C" int sfex_net_can_start(void);

namespace rui_psx {
namespace {

const PsxMenuHost *g_host;
SfexNetRoom g_room;
int g_was;                               // the state of the last drawn frame
char g_name[ROOM_NAME + 1] = "Player";
int g_delay = -1, g_rollback = 6, g_set;
char g_label[3][96];                     // 1: the rival, 2: READY

char g_leave[32];
bool g_go_ready;                         // the cursor goes to READY when it is drawn
const char *const kReady[] = {"NOT READY", "READY"};
const char *const kSets[] = {"No set", "FT3", "FT5", "FT10"};
const char *const kDelay[] = {"Auto", "0", "1", "2", "3", "4", "5"};

// ---- writing a code or a name ----
enum { E_NONE, E_CODE, E_NAME };
int g_edit, g_at;
char g_text[ROOM_NAME + 1];
const char kNameLetters[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.|";

int room_of() { return g_edit == E_CODE ? ROOM_CODE : ROOM_NAME; }
const char *letters() { return g_edit == E_CODE ? room_letters : kNameLetters; }

bool code_from(const char *s, char *out) {       // "K7Q-M2X", with spaces around: a code and nothing else
    int n = 0;
    for (; s && *s; ++s) {
        if (*s == ' ' || *s == '-' || *s == '\n' || *s == '\r' || *s == '\t') continue;
        const char c = room_letter(*s);
        if (!c || n == ROOM_CODE) return false;
        out[n++] = c;
    }
    out[n] = 0;
    return n == ROOM_CODE;
}
void edit(int what, const char *text) {
    g_edit = what;
    std::snprintf(g_text, sizeof g_text, "%s", text);
    g_at = std::min((int)std::strlen(g_text), room_of() - 1);
    if (SDL_Window *w = SDL_GetKeyboardFocus()) { if (what == E_NAME) SDL_StartTextInput(w); }
}
void edit_end() {
    if (g_edit == E_NAME) if (SDL_Window *w = SDL_GetKeyboardFocus()) SDL_StopTextInput(w);
    g_edit = E_NONE;
}
void save(const char *id, const char *value) {
    if (g_host && g_host->mod_set) g_host->mod_set("psx.runtime.settings", "", id, value);
}
bool start(int how) {
    SfexNetConfig c{};
    c.room = how;
    c.name = g_name;
    c.set = g_set;
    c.delay = g_delay;
    c.rollback = g_rollback;
    const bool ok = sfex_net_start(&c) != 0;
    sfex_net_room(&g_room);
    if (!ok) menu_status(g_room.text[0] ? g_room.text : "Netplay cannot start now.");
    else menu_unpause();                 // the room lives with the game
    return ok;
}
void accept() {
    if (g_edit == E_CODE) {
        const char *code = !g_text[0] && g_room.near_count ? g_room.near_code[0] : g_text;
        if (!sfex_net_call(code)) { menu_status("The code has 6 letters and numbers."); return; }
        edit_end();
        return;
    }
    while (g_text[0] && g_text[std::strlen(g_text) - 1] == ' ') g_text[std::strlen(g_text) - 1] = 0;
    const char *first = g_text;
    while (*first == ' ') ++first;
    if (*first) {
        std::snprintf(g_name, sizeof g_name, "%s", first);
        save("netplay.name", g_name);
    }
    edit_end();
}
void cancel() {
    if (g_edit == E_CODE) sfex_net_leave();
    edit_end();
}
void put(char c) {
    const int n = (int)std::strlen(g_text);
    if (g_at > n) g_at = n;
    if (g_at == n && n < room_of()) { g_text[n] = c; g_text[n + 1] = 0; }
    else if (g_at < n) g_text[g_at] = c;
    g_at = std::min(g_at + 1, room_of() - 1);
    if (g_edit == E_CODE && (int)std::strlen(g_text) == ROOM_CODE && n == ROOM_CODE - 1) accept();   // complete: go
}
void erase() {
    const int n = (int)std::strlen(g_text);
    int at = g_at < n ? g_at : n - 1;
    if (g_at < n && g_at > 0 && g_at < room_of() - 1) at = g_at - 1;
    if (at < 0) return;
    std::memmove(g_text + at, g_text + at + 1, (size_t)(n - at));
    g_at = at;
}
void turn(int step) {                            // with a controller: the next letter here
    const char *all = letters();
    const int many = (int)std::strlen(all), n = (int)std::strlen(g_text);
    if (g_at > n) g_at = n;
    const char *is = g_at < n ? std::strchr(all, g_text[g_at]) : nullptr;
    const int i = is ? (int)(is - all) : step > 0 ? -1 : 0;
    if (g_at == n) g_text[n + 1] = 0;
    g_text[g_at] = all[(i + step + many) % many];
}
void move(int step) { g_at = std::max(0, std::min({g_at + step, (int)std::strlen(g_text), room_of() - 1})); }
void paste() {
    char *clip = SDL_GetClipboardText();
    char code[ROOM_CODE + 1];
    if (g_edit == E_CODE) {
        if (code_from(clip, code)) { std::snprintf(g_text, sizeof g_text, "%s", code); accept(); }
        else menu_status("There is no room code in the clipboard.");
    } else if (clip) {
        for (const char *s = clip; *s && *s != '\n' && (int)std::strlen(g_text) < ROOM_NAME; ++s)
            if (*s >= ' ' && *s <= '~') { g_at = (int)std::strlen(g_text); put(*s); }
    }
    SDL_free(clip);
}

bool key(const RecompRuntimeUiItem *item, const char *name) { return item && item->key && !std::strcmp(item->key, name); }
}  // namespace

void net_attach(const PsxMenuHost *host) {
    g_host = host;
    std::snprintf(g_name, sizeof g_name, "%s", sfex_setting_text("netplay.name"));
    g_delay = std::atoi(sfex_setting_text("netplay.delay"));
    g_rollback = std::atoi(sfex_setting_text("netplay.rollback"));
    g_set = std::atoi(sfex_setting_text("netplay.set")) & 3;
}
void net_add_items(std::vector<RecompRuntimeUiItem> &items) {
    auto add = [&](const char *k, const char *label, const char *desc, RecompRuntimeUiItemType type) -> RecompRuntimeUiItem & {
        RecompRuntimeUiItem it{};
        it.key = k; it.section = "NETPLAY"; it.label = label; it.description = desc; it.type = type;
        items.push_back(it);
        return items.back();
    };
    add("net.create", "Create a room (you are P1)", "It gives a code of 6 letters for your rival, who can be anywhere in the world. You can keep playing while you wait.", RECOMP_RUNTIME_UI_ACTION);
    add("net.join", "Join with a code (you are P2)", "Write or paste the code your rival sent you.", RECOMP_RUNTIME_UI_ACTION);
    add("net.code", "Copy the code again", "It is already copied: paste it in the chat you use with your rival.", RECOMP_RUNTIME_UI_ACTION);
    add("net.ready", g_label[2], "When you both are READY, 3 seconds are counted and the match starts in MODE SELECT. P1 chooses the mode.", RECOMP_RUNTIME_UI_ACTION);
    RecompRuntimeUiItem &f = add("net.set", "Match set", "FT3: the first to win 3 matches in VERSUS wins the set, and you both come back here. If you change it, you both choose READY again.", RECOMP_RUNTIME_UI_CHOICE);
    f.minimum = 0; f.maximum = 3; f.step = 1; f.choices = kSets; f.choice_count = 4;
    add("net.rule", "Match set", "P1 chooses it. FT3: the first to win 3 matches in VERSUS wins the set, and you both come back here.", RECOMP_RUNTIME_UI_ACTION);
    add("net.rival", g_label[1], "Your rival. After the match you both come back here, with the same code.", RECOMP_RUNTIME_UI_ACTION);
    add("net.ping", "Ping", "How long it takes to go and come back between the two PCs. Up to 100 ms feels like at home; from 200 it is felt.", RECOMP_RUNTIME_UI_ACTION);
    add("net.name", "Your name", "What the other player sees. Up to 24 letters.", RECOMP_RUNTIME_UI_ACTION);
    RecompRuntimeUiItem &d = add("net.delay", "Input delay", "Frames between your press and the game. Auto follows the ping: 0 at home, 1 to 3 between countries. More is steadier; less answers sooner, and the rival jumps more.", RECOMP_RUNTIME_UI_CHOICE);
    d.minimum = 0; d.maximum = 6; d.step = 1; d.choices = kDelay; d.choice_count = 7;
    RecompRuntimeUiItem &r = add("net.rollback", "Max rollback", "How many frames can be played before the rival's buttons arrive. 6 is good for any distance; lower it only if this PC is slow.", RECOMP_RUNTIME_UI_INT);
    r.minimum = 3; r.maximum = 8; r.step = 1;
    add("net.leave", g_leave, "Leave the match: you both go back to the room. Leave the room: the connection ends, and the other player is told.", RECOMP_RUNTIME_UI_ACTION);
}
static bool net_at_tab(const RecompRuntimeUi *ui) {
    return ui && ui->section_index < ui->section_count && !std::strcmp(ui->sections[ui->section_index], "NETPLAY");
}
// Once per drawn frame: what there is now, and which lines are of use.
void net_tick(RecompRuntimeUi *ui) {
    sfex_net_room(&g_room);
    const int s = g_room.state;
    if (s != g_was) {
        if (s == SFEX_ROOM_NONE && g_room.text[0]) menu_status(g_room.text);
        if (s == SFEX_ROOM_NONE && g_edit == E_CODE) edit_end();
        g_was = s;
        if (s == SFEX_ROOM_PLAYS) { edit_end(); menu_close(); return; }
        if (s == SFEX_ROOM_MET) {
            edit_end();
            g_go_ready = true;
            char t[96];
            std::snprintf(t, sizeof t, "%s is here: NETPLAY > READY", g_room.rival);
            if (!net_at_tab(ui)) menu_status(t);
        }
        else if (net_at_tab(ui)) ui->row_index = 0;   // the lines are others
    }
    const bool idle = s == SFEX_ROOM_NONE || s == SFEX_ROOM_LOOKS;
    const bool met = s == SFEX_ROOM_MET;
    std::snprintf(g_label[1], sizeof g_label[1], "%s (P%d)", g_room.rival, g_room.host ? 2 : 1);
    std::snprintf(g_label[2], sizeof g_label[2], "%s", !g_room.at_menu ? "Go to MODE SELECT" : g_room.ready ? "You are READY (choose it again to cancel)" : "READY to play");
    std::snprintf(g_leave, sizeof g_leave, "%s", s >= SFEX_ROOM_PREPARES ? "Leave the match" : met && !g_room.host ? "Leave the room" : met || s == SFEX_ROOM_WAITS ? "Close the room" : "Cancel");
    for (size_t i = 0; ui && ui->owned_items && i < ui->config.item_count; ++i) {
        RecompRuntimeUiItem &it = ui->owned_items[i];
        if (!it.key || std::strncmp(it.key, "net.", 4)) continue;
        bool shown = true;
        if (key(&it, "net.create") || key(&it, "net.join")) shown = idle;
        else if (key(&it, "net.code")) shown = s == SFEX_ROOM_WAITS && g_room.code[0];
        else if (key(&it, "net.leave")) shown = !idle;
        else if (key(&it, "net.set")) shown = g_room.host && (met || (s == SFEX_ROOM_WAITS && g_room.code[0]));
        else if (key(&it, "net.rule")) shown = met && !g_room.host;
        else if (key(&it, "net.ready") || key(&it, "net.rival") || key(&it, "net.ping")) shown = met;
        else if (key(&it, "net.name")) shown = idle;
        else shown = idle || (met && key(&it, "net.delay"));
        it.section = shown ? "NETPLAY" : "(none)";
    }
    if (met && g_go_ready && net_at_tab(ui)) {
        g_go_ready = false;
        for (size_t r = 0; r < recomp_runtime_ui_page_entry_count(ui); ++r)
            if (key(recomp_runtime_ui_page_entry(ui, r, nullptr, 0), "net.ready")) ui->row_index = r;
    }
}
int net_get_text(const RecompRuntimeUiItem *item, char *buf, size_t size) {
    if (!item || !item->key || std::strncmp(item->key, "net.", 4)) return 0;
    if (key(item, "net.ping")) std::snprintf(buf, size, g_room.ping < 0 ? "..." : "%d ms", g_room.ping);
    else std::snprintf(buf, size, "%s", key(item, "net.ready") ? (g_room.at_menu ? kReady[g_room.ready != 0] : "") : key(item, "net.name") ? g_name : key(item, "net.rule") ? kSets[g_room.set & 3] : key(item, "net.rival") ? kReady[g_room.he_is != 0] : "");
    return 1;
}
int net_get(const RecompRuntimeUiItem *item, int *out) {
    if (key(item, "net.delay")) *out = g_delay + 1;
    else if (key(item, "net.rollback")) *out = g_rollback;
    else if (key(item, "net.set")) *out = g_set;
    else return 0;
    return 1;
}
int net_set(const RecompRuntimeUiItem *item, int v) {
    char t[16];
    if (key(item, "net.delay")) { g_delay = v - 1; std::snprintf(t, sizeof t, "%d", g_delay); save("netplay.delay", t); }
    else if (key(item, "net.rollback")) { g_rollback = v; std::snprintf(t, sizeof t, "%d", v); save("netplay.rollback", t); }
    else if (key(item, "net.set")) { g_set = v; std::snprintf(t, sizeof t, "%d", v); save("netplay.set", t); sfex_net_choose_set(v); return 1; }
    else return 0;
    sfex_net_tune(g_delay, g_rollback);
    return 1;
}
void net_opened() { g_go_ready = true; }
bool net_wants_menu() { sfex_net_room(&g_room); return sfex_net_take_menu() || g_room.state == SFEX_ROOM_MET; }
int net_enabled(const RecompRuntimeUiItem *item) {        // -1: not of here
    if (!item || !item->key || std::strncmp(item->key, "net.", 4)) return -1;
    if (key(item, "net.create") || key(item, "net.join")) return sfex_net_can_start();
    return 1;
}
int net_action(const RecompRuntimeUiItem *item) {         // -1: not of here
    if (!item || !item->key || std::strncmp(item->key, "net.", 4)) return -1;
    if (key(item, "net.create")) start(SFEX_NET_CREATE);
    else if (key(item, "net.join")) {
        char code[ROOM_CODE + 1] = "";
        if (g_room.state != SFEX_ROOM_LOOKS && !start(SFEX_NET_JOIN)) return 0;
        char *clip = SDL_GetClipboardText();
        if (!code_from(clip, code)) code[0] = 0;          // one that is already copied, ready to accept
        SDL_free(clip);
        edit(E_CODE, code);
    }
    else if (key(item, "net.ready")) {
        if (g_room.at_menu) sfex_net_ready(!g_room.ready);
        else menu_close();                               // it opens again by itself there
    }
    else if (key(item, "net.code")) { SDL_SetClipboardText(g_room.code); menu_status("Copied. Send it to your rival."); }
    else if (key(item, "net.leave")) sfex_net_leave();
    else if (key(item, "net.name")) edit(E_NAME, std::strcmp(g_name, "Player") ? g_name : "");
    return 0;
}

int net_busy() { return g_edit != E_NONE; }
void net_on_close() { if (g_edit) cancel(); }
int net_event(const void *ev) {
    if (!g_edit) return 0;
    const SDL_Event &e = *static_cast<const SDL_Event *>(ev);
    if (e.type == SDL_EVENT_KEY_DOWN) {
        const SDL_Keycode k = e.key.key;
        if (k == SDLK_F1) return 0;                       // the menu's own key
        if ((e.key.mod & SDL_KMOD_CTRL) && k == SDLK_V) { if (!e.key.repeat) paste(); return 1; }
        switch (k) {
        case SDLK_ESCAPE: cancel(); return 1;
        case SDLK_RETURN: case SDLK_KP_ENTER: if (!e.key.repeat) accept(); return 1;
        case SDLK_BACKSPACE: case SDLK_DELETE: erase(); return 1;
        case SDLK_LEFT: move(-1); return 1;
        case SDLK_RIGHT: move(1); return 1;
        case SDLK_UP: turn(1); return 1;
        case SDLK_DOWN: turn(-1); return 1;
        default: break;
        }
        if (g_edit == E_CODE && k > ' ' && k < 127 && room_letter((char)k)) put(room_letter((char)k));
        return 1;
    }
    if (e.type == SDL_EVENT_TEXT_INPUT) {
        if (g_edit == E_NAME)
            for (const char *s = e.text.text; *s; ++s) if (*s >= ' ' && *s <= '~') put(*s);
        return 1;
    }
    if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        switch (e.gbutton.button) {
        case SDL_GAMEPAD_BUTTON_GUIDE: return 0;
        case SDL_GAMEPAD_BUTTON_DPAD_UP: turn(1); break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN: turn(-1); break;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT: move(-1); break;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: move(1); break;
        case SDL_GAMEPAD_BUTTON_WEST: erase(); break;
        case SDL_GAMEPAD_BUTTON_NORTH: paste(); break;
        case SDL_GAMEPAD_BUTTON_EAST: cancel(); break;
        case SDL_GAMEPAD_BUTTON_SOUTH: case SDL_GAMEPAD_BUTTON_START: accept(); break;
        default: break;
        }
        return 1;
    }
    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_RIGHT) { cancel(); return 1; }
    return 1;
}

bool net_screen() { return g_edit != E_NONE; }
const char *net_screen_title() { return g_edit == E_CODE ? "NETPLAY > Join with a code" : "NETPLAY > Your name"; }
const char *net_screen_help() {
    if (g_edit == E_NAME) return "What the other player sees.";
    return g_room.near_count && !g_text[0] ? "Accept without a code joins the room of this network."
                                           : "The code your rival sent you. There is no zero nor one, no O nor I.";
}
const char *net_screen_keys() {
    if (menu_keyboard()) return g_edit == E_CODE ? "Type it    Ctrl+V paste    Enter join    Esc cancel" : "Type it    Enter save    Esc cancel";
    return "\xE2\x96\xB2\xE2\x96\xBC letter    Left/Right move    \xE2\x96\xA1 delete    \xE2\x96\xB3 paste    \xE2\x9C\x95 accept    \xE2\x97\x8B cancel";
}
// Under the lines of the tab: what there is to do now, in order, with what is already done.
void net_page_draw(const PixelPen &pen, float x, float y, float w) {
    enum { TODO, NOW, DONE };
    int n = 0;
    auto head = [&](const char *s, ImU32 c) {
        const int size = pixel_letters(s) * 12 <= (int)w ? 2 : 1;
        pen.text(x, y, s, c, size);
        y += size == 2 ? 22 : 16;
    };
    auto step = [&](int how, const char *what, const char *more) {
        char no[8];
        std::snprintf(no, sizeof no, "%d", ++n);
        pen.fill(x, y - 2, 12, 12, how == DONE ? kColGreen : how == NOW ? kColTitle : kColOff);
        pen.text(x + 3, y, no, kColInk);
        pen.text(x + 19, y, what, how == NOW ? kColText : kColDim);
        if (how == DONE) pen.text_right(x + w, y, "DONE", kColGreen);
        if (how == NOW && more) { y += 11; pen.text(x + 19, y, more, kColTitle); }
        y += 17;
    };
    char t[96];
    pen.fill(x, y - 6, w, 1, kColOff);
    y += 3;
    switch (g_room.state) {
    case SFEX_ROOM_NONE: case SFEX_ROOM_LOOKS:
        head("HOW TO PLAY ONLINE", kColDim);
        step(NOW, "One of you creates a room and sends its code.", nullptr);
        step(NOW, "The other one joins with that code.", nullptr);
        step(NOW, "You both choose READY, and the match starts.", nullptr);
        break;
    case SFEX_ROOM_WAITS: {
        if (!g_room.code[0]) { head(g_room.text, kColTitle); break; }
        const float box = 26, gap = 5;
        char one[2] = "";
        for (int i = 0; i < ROOM_CODE; ++i) {
            const float bx = x + i * (box + gap);
            pen.fill(bx, y, box, 31, kColInk);
            pen.frame(bx, y, box, 31, kColTitle);
            one[0] = g_room.code[i];
            pen.text(bx + 5, y + 5, one, kColText, 3);
        }
        const float beside = x + ROOM_CODE * (box + gap) + 8;
        pen.text(beside, y, "YOUR ROOM CODE", kColTitle);
        // What it is doing, in the room that is left: it may need some lines.
        const size_t cols = (size_t)((x + w - beside) / 6);
        float ty = y + 12;
        for (std::string rest = g_room.text; !rest.empty(); ty += 10) {
            size_t cut = rest.size();
            if (cut > cols) {
                cut = rest.rfind(' ', cols);
                if (cut == std::string::npos || !cut) cut = cols;
            }
            pen.text(beside, ty, rest.substr(0, cut).c_str(), kColDim);
            rest.erase(0, cut < rest.size() && rest[cut] == ' ' ? cut + 1 : cut);
        }
        y += 45;
        step(NOW, "Send the code to your rival. It is already copied.", nullptr);
        step(g_room.at_menu ? DONE : NOW, "Go to MODE SELECT: the match starts from there.", "Close this menu and press START until you see it.");
        step(g_room.at_menu ? NOW : TODO, "Keep playing: this menu opens when your rival comes.", nullptr);
        break;
    }
    case SFEX_ROOM_MET:
        head(g_room.text, kColTitle);
        if (g_room.last_set[0]) { pen.text(x, y, g_room.last_set, kColGreen); y += 16; }
        if (g_room.host) step(g_room.at_menu ? DONE : NOW, "Go to MODE SELECT: the match starts from there.", "Close this menu and press START until you see it.");
        step(!g_room.at_menu ? TODO : g_room.ready ? DONE : NOW, "Choose READY.", nullptr);
        std::snprintf(t, sizeof t, "%s chooses READY.", g_room.rival);
        step(g_room.he_is ? DONE : g_room.ready ? NOW : TODO, t, nullptr);
        break;
    default: head(g_room.text, kColTitle);
    }
}
void net_screen_draw(const PixelPen &pen, float x, float y, float w) {
    const int n = (int)std::strlen(g_text);
    char one[2] = "";
    if (g_edit == E_CODE) {
        const float box = 40, gap = 8, left = x + (w - 6 * box - 5 * gap) * 0.5f;
        for (int i = 0; i < ROOM_CODE; ++i) {
            const float bx = left + i * (box + gap);
            const bool here = i == std::min(g_at, ROOM_CODE - 1);
            pen.fill(bx, y + 20, box, 46, kColInk);
            pen.frame(bx, y + 20, box, 46, here ? kColTitle : kColFrame);
            if (here) pen.fill(bx + 6, y + 60, box - 12, 2, kColTitle);
            one[0] = i < n ? g_text[i] : 0;
            pen.text(bx + 10, y + 31, one, kColText, 4);
        }
        float ry = y + 86;
        if (g_room.near_count) { pen.text(x + 4, ry, "Rooms of this network:", kColDim); ry += 14; }
        for (int i = 0; i < g_room.near_count; ++i, ry += 13) {
            pen.text(x + 12, ry, g_room.near_code[i], kColTitle);
            pen.text(x + 60, ry, g_room.near_name[i], kColText);
        }
        return;
    }
    pen.fill(x + 4, y + 20, w - 8, 26, kColInk);
    pen.frame(x + 4, y + 20, w - 8, 26, kColFrame);
    pen.text(x + 12, y + 25, g_text, kColText, 2);
    pen.fill(x + 12 + std::min(g_at, n) * 12.0f, y + 42, 10, 2, kColTitle);
}
}  // namespace rui_psx
