/* psx_menu_provider_internal.h -- shared between the provider's model logic
 * (psx_menu_provider.cpp, no SDL/ImGui) and its SDL+ImGui presentation
 * (psx_menu_provider_imgui.cpp). */
#pragma once

#include "recomp_runtime_ui.h"
#include "recomp_ui_psx_menu.h"

#include <cstddef>
#include <mutex>
#include <string>
#include <vector>

struct PsxMenuHost;

namespace rui_psx {

std::mutex &lock();
RecompRuntimeUi *model();           // NULL when not attached
void input(int recomp_runtime_ui_input);  // caller holds lock()
// sfex2p-port: moves the focus in the panel (psx_menu_panel.h); step_section
// goes to the previous / next category (L1 / R1).
void nav(int recomp_runtime_ui_input, int repeat);  // caller holds lock()
void step_section(int delta);                       // caller holds lock()
void menu_status(const char *text);                 // footer / description message
// sfex2p-port: last input device (the panel names its keys).
void menu_note_keyboard(int keyboard);
int  menu_keyboard();
// Where the player was (section, folder, row): saved every drawn frame and
// restored when the menu opens again (caller holds lock()).
void menu_remember_spot();

// sfex2p-port (0012): Controls pages (psx_menu_controls.cpp).
void ctl_attach(const PsxMenuHost *host, const char *keybinds_path);
void ctl_set_attack_fn(recomp_ui_psx_attack_button_fn fn);
void ctl_add_items(std::vector<RecompRuntimeUiItem> &items,
                   const char *(*keep_fn)(const std::string &));
void ctl_on_open();
int  ctl_get_text(const RecompRuntimeUiItem *item, char *buf, size_t size);  // 0: not ours
int  ctl_action(const RecompRuntimeUiItem *item);   // -1: not a Controls row
int  ctl_nav(const RecompRuntimeUiItem *item, int input);  // 1: handled
int  ctl_busy();                                    // capture, quick remap or test running
int  ctl_event(const void *sdl_event);              // 1: consumed
void ctl_tick();                                    // per drawn frame
void ctl_page_note(char *out, size_t cap);          // "Player 1 - Keyboard"
// The NETPLAY tab (psx_menu_netplay.cpp).
void net_attach(const PsxMenuHost *host);
void net_add_items(std::vector<RecompRuntimeUiItem> &items);
void net_tick(RecompRuntimeUi *ui);                 // per drawn frame
int  net_get_text(const RecompRuntimeUiItem *item, char *buf, size_t size);  // 0: not ours
int  net_get(const RecompRuntimeUiItem *item, int *out);
int  net_set(const RecompRuntimeUiItem *item, int v);
int  net_enabled(const RecompRuntimeUiItem *item);  // -1: not ours
int  net_action(const RecompRuntimeUiItem *item);   // -1: not ours
void net_opened();
bool net_wants_menu();                              // the menu opens at NETPLAY: there is a rival in the room
int  net_busy();                                    // a code or a name is being written
int  net_event(const void *sdl_event);              // 1: consumed
void net_on_close();
void menu_close();
void menu_unpause();                                // the game goes on behind the menu
// The replay list (psx_menu_provider.cpp): "Page 1 / 3", "" without pages;
// and whether a row is one of its fights.
void replay_page_note(char *out, size_t cap);
bool replay_fight(const RecompRuntimeUiItem *item);
bool title_row(const RecompRuntimeUiItem *item);      // heads the lines below it; never chosen

// Presentation side (psx_menu_provider_imgui.cpp; tests stub these).
int  sdl_event(const void *sdl_event);      // main thread
void draw(int framebuffer_w, int framebuffer_h);  // GL thread
void release_gl();                          // detach, GL current

}  // namespace rui_psx
