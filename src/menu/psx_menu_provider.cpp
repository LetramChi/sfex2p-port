// psx_menu_provider.cpp -- recomp-ui as a psxrecomp in-game menu provider
// (recomp_ui_psx_menu.h): the menu model and its wiring to PsxMenuHost.
// Every value shown comes from the host and every change goes back through
// it, so the runtime's policies (live apply, restart bits, pause refusal in
// netplay, tray, exits) are the same ones any other provider gets.
#if defined(__has_include)
#if __has_include("psx_menu_host.h")
#define RUI_PSX_HAS_MENU_HOST 1
#endif
#endif

#if defined(RUI_PSX_HAS_MENU_HOST)
#include "psx_menu_host.h"
#include "recomp_launcher.h"
#include "recomp_ui_psx_menu.h"
#include "psx_menu_provider_internal.h"
#include "psx_menu_panel.h"
#include "recomp_runtime_ui_internal.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

namespace rui_psx {
// sfex2p-port: the panel's two columns. g_left_line indexes menu_left()'s
// lines; g_right is the focus on the options; g_armed the action asked once.
static int g_left_line;
static bool g_right;
static int g_armed = -1;

namespace {

const PsxMenuHost *g_host = nullptr;
RecompRuntimeUi *g_ui = nullptr;
PsxHostVideoSettings g_video{};    // the menu's working copy, from video_get
unsigned g_restart = 0;            // restart-only edits made while open
constexpr unsigned kSessionRestart = 1u << 16;  // a session row saved for the restart
bool g_restart_armed = false;      // Restart game: the first press asks again
bool g_pause_in_menu = true;
bool g_paused = false;
int g_disc = 1;
char g_status[160];
char g_subtitle[160];

// The game's look comes from the runtime's look rows (psxrecomp's bundled
// mods and [video] settings) when it has them; FMV filtering stays on the
// Mods page.
const char* const kRenderers[] = {"Software", "OpenGL", "Vulkan"};
const int kRendererValues[] = {0, 1, 2};
const char* const kVsync[] = {"Off", "On", "Adaptive", "VRR"};
const int kVsyncValues[] = {0, 1, -1, 2};
int g_renderers = 2;
bool g_vsync_overridden = false;
enum { RENDERER,
#ifdef PSX_HOST_VIDEO_HAS_VSYNC
       VSYNC,
#endif
       DISC, INSERT };
RecompRuntimeUiItem g_extra[] = {
    {"graphics.renderer", "Graphics", "Renderer", "Applies with a restart when the menu closes.",
     RECOMP_RUNTIME_UI_CHOICE, 0, 1, 1, kRenderers, 2, kRendererValues},
#ifdef PSX_HOST_VIDEO_HAS_VSYNC
    {"graphics.vsync", "Graphics", "VSync", "Driver synchronization and variable-refresh presentation.",
     RECOMP_RUNTIME_UI_CHOICE, 0, 2, 1, kVsync, 3, kVsyncValues},
#endif
    {"media.disc", "Disc", "Selected disc", "Choose a disc, then Insert disc and resume.",
     RECOMP_RUNTIME_UI_INT, 1, 1, 1, nullptr, 0, nullptr},
    {"media.insert", "Disc", "Insert disc and resume", "Change the disc while the game keeps running.",
     RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr},
};

// Session rows: only when the runtime offers them (PsxMenuHost session_*).
const char *const kPortChoices[] = {"Port 1", "Port 2"};
const char *const kIresChoices[] = {"1x (Native)", "2x", "3x", "4x", "5x", "6x", "8x", "Match display"};
const char *const kAaChoices[] = {"Off", "FXAA", "FXAA (high quality)"};
const char *const kSmoothChoices[] = {"Game default", "Smooth", "Sharp"};
const char *const kTextureChoices[] = {"Game default", "Nearest", "Bilinear", "xBR"};
const char *const kDitherChoices[] = {"Off (true colour)", "Console", "Fine"};
enum { REINSERT, CONTROLLER_PORT, LOOK_FIRST };
const RecompRuntimeUiItem g_session_rows[] = {
    {"media.reinsert", "Disc", "Reinsert current disc", "Open and close the lid with the same disc.",
     RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr},
    {"input.controller_port", "Input", "Controller 1 port",
     "Move controller 1 to console port 2 or back, as if the plug were moved. Some games ask for it.",
     RECOMP_RUNTIME_UI_CHOICE, 0, 1, 1, kPortChoices, 2, nullptr},
    // Look rows: only when the runtime has them (PSX_MENU_HOST_HAS_LOOK_ROWS).
    {"system.restart_game", "System", "Restart game",
     "Reset the console: the game starts again from its boot screen. Unsaved progress is lost.",
     RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr},
    {"graphics.internal_resolution", "Graphics", "Internal resolution",
     "Render the 3D picture at a higher scale. Higher is sharper and uses more GPU.",
     RECOMP_RUNTIME_UI_CHOICE, 0, 7, 1, kIresChoices, 8, nullptr},
    {"graphics.pgxp", "Graphics", "PGXP precision",
     "Steadier 3D: polygons stop wobbling and textures stop warping. Applies with a quick restart.",
     RECOMP_RUNTIME_UI_BOOL, 0, 1, 1, nullptr, 0, nullptr},
    {"graphics.antialiasing", "Graphics", "Antialiasing",
     "Smooth jagged edges of the finished picture.",
     RECOMP_RUNTIME_UI_CHOICE, 0, 2, 1, kAaChoices, 3, nullptr},
    {"graphics.crt_filter", "Graphics", "CRT filter",
     "A period TV look (colour and scanlines). Applies with a quick restart.",
     RECOMP_RUNTIME_UI_BOOL, 0, 1, 1, nullptr, 0, nullptr},
    {"display.scanlines", "Display", "Scanlines",
     "Dark gaps between display lines, like a CRT. Uses the CRT filter.",
     RECOMP_RUNTIME_UI_BOOL, 0, 1, 1, nullptr, 0, nullptr},
    {"display.smoothing", "Display", "Smoothing",
     "How the picture is scaled to the window: Smooth blends pixels, Sharp keeps hard edges.",
     RECOMP_RUNTIME_UI_CHOICE, 0, 2, 1, kSmoothChoices, 3, nullptr},
    {"display.texture_filtering", "Display", "Texture filtering",
     "Nearest is the console's look; Bilinear softens; xBR rounds pixel-art edges.",
     RECOMP_RUNTIME_UI_CHOICE, 0, 3, 1, kTextureChoices, 4, nullptr},
    {"display.dithering", "Display", "Dithering",
     "The console's dither pattern. Off shows true colour; Fine dithers at the internal resolution.",
     RECOMP_RUNTIME_UI_CHOICE, 0, 2, 1, kDitherChoices, 3, nullptr},
};
constexpr size_t kSessionRowCount = sizeof g_session_rows / sizeof g_session_rows[0];
RecompRuntimeUiItem g_items[sizeof g_extra / sizeof g_extra[0] + kSessionRowCount];

#if defined(PSX_MENU_HOST_HAS_SESSION)
bool has_session() { return g_host && g_host->session_get && g_host->session_set && g_host->session_enabled; }
int session_of(const RecompRuntimeUiItem *item) {
    if (!item || !item->key) return 0;
    if (!std::strcmp(item->key, RECOMP_RUNTIME_UI_KEY_WINDOW_SCALE)) return PSX_MENU_SESSION_WINDOW_SCALE;
    if (!std::strcmp(item->key, RECOMP_RUNTIME_UI_KEY_VOLUME)) return PSX_MENU_SESSION_VOLUME;
    if (!std::strcmp(item->key, "input.controller_port")) return PSX_MENU_SESSION_CONTROLLER_PORT;
    if (!std::strcmp(item->key, "media.reinsert")) return PSX_MENU_SESSION_REINSERT_DISC;
#if defined(PSX_MENU_HOST_HAS_LOOK_ROWS)
    static const struct { const char *key; int setting; } kLook[] = {
        {"system.restart_game", PSX_MENU_SESSION_RESTART_GAME},
        {"graphics.pgxp", PSX_MENU_SESSION_PGXP},
        {"graphics.antialiasing", PSX_MENU_SESSION_ANTIALIASING},
        {"graphics.crt_filter", PSX_MENU_SESSION_CRT_FILTER},
        {"display.scanlines", PSX_MENU_SESSION_SCANLINES},
        {"display.smoothing", PSX_MENU_SESSION_SMOOTHING},
        {"display.texture_filtering", PSX_MENU_SESSION_TEXTURE_FILTERING},
        {"display.dithering", PSX_MENU_SESSION_DITHERING},
    };
    for (const auto &l : kLook)
        if (!std::strcmp(item->key, l.key)) return l.setting;
#endif
    return 0;
}
#else
bool has_session() { return false; }
#endif

bool is(const RecompRuntimeUiItem *item, const char *key) { return item && item->key && !std::strcmp(item->key, key); }
int disc_count() { return g_host && g_host->disc_count ? g_host->disc_count() : 0; }
bool netplay() { return g_host && g_host->netplay_active && g_host->netplay_active(); }

void status(const char *text) {
    std::snprintf(g_status, sizeof g_status, "%s", text);
    recomp_runtime_ui_set_status(g_ui, g_status);
}

void apply_video() {
    if (!g_host || !g_host->video_apply) return;
    const unsigned bits = g_host->video_apply(&g_video);
    if (bits & PSX_MENU_RESTART_AFTER_MATCH) {
        status("Applies after the match");
        return;  // never relaunch during netplay
    }
    g_restart = (g_restart & kSessionRestart) |
                (bits & PSX_VIDEO_RESTART_RENDERER);   // sfex2p-port: the resolution always applies live
    if (g_restart) status("Applies with a quick restart when you close the menu");
}


// ---- sfex2p-port: launcher settings and mods as menu rows ------------------
// The launcher's Settings pages (General / Display / PGXP: the runtime's
// "psx.runtime.settings" package) and every mod feature with its options come
// from the same provider the launcher uses (GameInfo.mods), read once when the
// menu attaches. A change goes back through PsxMenuHost.mod_set, which saves
// it on the main thread exactly as the launcher would (settings.toml or
// mods/state.toml) and hands mod options to a live-capable plugin.
const char kPlayerPackage[] = "psx.runtime.settings";
struct DynRow {
    std::string pkg, feat, opt;      // opt empty: the feature's on/off switch
    int type = 0;                    // RecompLauncherCModOptionType, -1 = switch
    std::vector<std::string> values; // CHOICE values, in order
    std::string value;               // current (posted) value
    bool player = false;             // a Settings page: applies on next launch
    bool disabled = false;
    // sfex2p-port (0008): value at game start, and whether a change waits for
    // a restart (Settings pages and mod switches always; mod options when
    // their plugin could not apply them live).
    std::string orig;
    const char *label = nullptr, *label_restart = nullptr;
    bool restart = false;
    // sfex2p-port: type -2 joins a feature's switch and its one option in a
    // single row: values[0] "off" is the switch off, the rest are option
    // values with the switch on (Fast loading: Off / x4 / x8 ...).
    bool orig_on = false;
    // An option shown under a merged row (Max recording under Practice:
    // record dummy): grey and skipped while that row is Off.
    bool follows_merged = false;
};
// Settings rows the menu shows as live session rows (antialiasing, dithering):
// kept for the picture presets, which save them like the launcher does.
struct HiddenRow { std::string pkg, feat, opt; };
std::vector<HiddenRow> g_hidden;
char g_subtitle_base[64];
void refresh_restart();
int hotkey_text(const RecompRuntimeUiItem *item, char *buf, size_t size);
std::vector<DynRow> g_dyn;
std::deque<std::string> g_dyn_text;                 // stable C strings
std::deque<std::vector<const char *>> g_dyn_choices;
std::vector<RecompRuntimeUiItem> g_all_items;
const char *keep(const std::string &text) {
    g_dyn_text.push_back(text);
    return g_dyn_text.back().c_str();
}
DynRow *dyn_of(const RecompRuntimeUiItem *item) {
    if (!item || !item->key || std::strncmp(item->key, "dyn.", 4)) return nullptr;
    const size_t i = (size_t)std::strtoul(item->key + 4, nullptr, 10);
    return i < g_dyn.size() ? &g_dyn[i] : nullptr;
}
// sfex2p-port: port features shown without folder nor switch while they are
// on (turning them off is the same as one of their choices: 4:3 classic,
// Bottom). Off, they keep their folder so the switch can turn them back on.
bool flat_port_feature(const RecompLauncherCModFeature &f) {
    return f.enabled && !std::strcmp(f.package_id, "sfex.port") &&
           (!std::strcmp(f.id, "image-position") || !std::strcmp(f.id, "wide-overlay") ||
            !std::strcmp(f.id, "notifications") || !std::strcmp(f.id, "practice-stage") ||
            !std::strcmp(f.id, "menu-button") || !std::strcmp(f.id, "dummy-record") ||
            !std::strcmp(f.id, "fight-replays"));
}
// Port features whose switch and single option are one row (Off / values).
bool merged_port_feature(const RecompLauncherCModFeature &f) {
    return !std::strcmp(f.package_id, "sfex.port") &&
           (!std::strcmp(f.id, "fast-loading") || !std::strcmp(f.id, "cd-speed"));
}
// sfex2p-port: the port's features in the tabs every port uses (the KOF XI
// PS2 port's layout): MAIN, VIDEO, ON-SCREEN INFO, TRAINING, GAME, CONTROLS,
// SYSTEM, ADVANCED, then this port's REPLAYS (and NETPLAY later).
const char *port_feature_tab(const RecompLauncherCModFeature &f) {
    const char *id = f.id;
    if (!std::strcmp(id, "exit-dialog")) return "SYSTEM";
    if (!std::strcmp(id, "notifications")) return "ON-SCREEN INFO";
    if (!std::strcmp(id, "wide-overlay") || !std::strcmp(id, "image-position")) return "VIDEO";
    if (!std::strcmp(id, "dummy-record") || !std::strcmp(id, "practice-stage")) return "TRAINING";
    if (!std::strcmp(id, "fight-replays")) return "REPLAYS";
    if (!std::strcmp(id, "menu-button")) return "CONTROLS";
    return "GAME";   // unlocks, secret challengers, fast loading, fast CD
}
// The 16:9 overlay's options, while it is on (no folder), go where they
// belong: what the panels show to ON-SCREEN INFO, the frame meter to
// TRAINING; the window and the art stay in VIDEO.
const char *port_option_tab(const RecompLauncherCModFeature &f, const char *opt) {
    if (std::strcmp(f.id, "wide-overlay") || !f.enabled) return nullptr;
    if (!std::strcmp(opt, "input-history") || !std::strcmp(opt, "buttons") ||
        !std::strcmp(opt, "bottom-band"))
        return "ON-SCREEN INFO";
    if (!std::strcmp(opt, "frame-meter") || !std::strcmp(opt, "meter-position")) return "TRAINING";
    return nullptr;
}

// Settings the menu already shows as live session rows (kept: they apply now).
bool shown_as_session_row(const char *id) {
    static const char *const kIds[] = {"video.internal_resolution", "video.antialiasing_mode",
                                       "video.scanlines", "video.antialiasing",
                                       "video.texture_filtering", "video.dithering"};
    for (const char *k : kIds) if (!std::strcmp(id, k)) return true;
    return false;
}
std::string trimmed(const char *text, size_t max) {
    std::string s = text ? text : "";
    if (s.size() > max) s = s.substr(0, max - 3) + "...";
    return s;
}
void dyn_add(DynRow row, const std::string &section, const char *label, const char *desc,
             RecompRuntimeUiItemType type, int mn, int mx, int step,
             const std::vector<std::string> &labels) {
    RecompRuntimeUiItem it{};
    it.key = keep("dyn." + std::to_string(g_dyn.size()));
    it.section = keep(section);
    it.label = keep(trimmed(label, 60));
    it.description = keep(trimmed(desc, 300));
    it.type = type;
    it.minimum = mn; it.maximum = mx; it.step = step;
    if (type == RECOMP_RUNTIME_UI_CHOICE) {
        g_dyn_choices.emplace_back();
        for (const auto &l : labels) g_dyn_choices.back().push_back(keep(l));
        it.choices = g_dyn_choices.back().data();
        it.choice_count = labels.size();
        it.minimum = 0; it.maximum = (int)labels.size() - 1; it.step = 1;
    }
    row.orig = row.value;
    row.orig_on = row.value != "off";
    row.label = it.label;
    row.label_restart = keep(std::string(it.label) + "   (restart)");
    row.restart = row.player || row.type == -1;
    g_dyn.push_back(std::move(row));
    g_all_items.push_back(it);
}
void dyn_build(const RecompLauncherCModProvider *mods) {
    g_dyn.clear();
    g_hidden.clear();
    if (!mods || !mods->feature_count || !mods->feature_get || !mods->feature_option_get) return;
    const int count = mods->feature_count(mods->ctx);
    // Settings pages first (General, Display, PGXP), then the mods.
    for (int pass = 0; pass < 2; ++pass)
    for (int i = 0; i < count; ++i) {
        RecompLauncherCModFeature f{};
        if (!mods->feature_get(mods->ctx, i, &f)) continue;
        const bool player = !std::strcmp(f.package_id, kPlayerPackage);
        if (player != (pass == 0)) continue;
        if (!player && f.hidden && !f.enabled) continue;
        std::string base = player ? std::string(f.group[0] ? f.group : "Settings")
                                  : std::string("Mods/") + (f.group[0] ? f.group : "Other");
        // sfex2p-port: the port's own options in the common tabs.
        if (!player && !std::strcmp(f.package_id, "sfex.port")) base = port_feature_tab(f);
        // A merged feature's other options sit right under its row (no
        // folder), grey while it is Off: Practice record dummy -> Max recording.
        bool merged = false;
        std::string merged_opt;
        if (!player && merged_port_feature(f)) {
            // One row: Off, then each value of its option.
            RecompLauncherCModOption o{};
            bool have = false;
            for (int k = 0; k < f.option_count && !have; ++k)
                have = mods->feature_option_get(mods->ctx, f.package_id, f.id, k, &o) &&
                       (o.type == RECOMP_MOD_OPTION_CHOICE || o.type == RECOMP_MOD_OPTION_INTEGER);
            if (have) {
                DynRow r; r.pkg = f.package_id; r.feat = f.id; r.opt = o.id; r.type = -2;
                std::vector<std::string> labels{"Off"};
                r.values.push_back("off");
                if (o.type == RECOMP_MOD_OPTION_CHOICE && mods->feature_choice_get) {
                    for (int c = 0; c < o.choice_count; ++c) {
                        RecompLauncherCModChoice ch{};
                        if (!mods->feature_choice_get(mods->ctx, f.package_id, f.id, o.id, c, &ch)) break;
                        r.values.push_back(ch.value);
                        labels.push_back(ch.label[0] ? ch.label : ch.value);
                    }
                } else {
                    const int64_t step = o.step > 0 ? o.step : 1;
                    for (int64_t v = o.min_value; v <= o.max_value && labels.size() < 33; v += step) {
                        r.values.push_back(std::to_string(v));
                        labels.push_back("x" + std::to_string(v));
                    }
                }
                const std::string cur = o.value[0] ? o.value : o.default_value;
                r.value = f.enabled ? cur : "off";
                if (f.enabled && std::find(r.values.begin(), r.values.end(), cur) == r.values.end())
                    r.values.push_back(cur), labels.push_back(cur);
                if (labels.size() > 1) {
                    dyn_add(r, base, f.name, f.description, RECOMP_RUNTIME_UI_CHOICE, 0, 0, 1, labels);
                    merged = true;   // its other options follow, grey while Off
                    merged_opt = o.id;
                }
            }
        }
        if (!player && !merged) {
            // A mod with options is one folder: its switch first, then the
            // options. A mod without options is just its switch.
            int shown = 0;
            for (int k = 0; k < f.option_count; ++k) {
                RecompLauncherCModOption o{};
                if (mods->feature_option_get(mods->ctx, f.package_id, f.id, k, &o) &&
                    o.type != RECOMP_MOD_OPTION_BINDING) ++shown;
            }
            DynRow r; r.pkg = f.package_id; r.feat = f.id; r.type = -1;
            r.value = f.enabled ? "true" : "false";
            // 0011: a port feature that only positions something (Picture
            // position) has no reason to be off: while it is on, its options
            // sit directly in the tab, without a folder or an Enabled switch.
            if (shown && flat_port_feature(f)) {}
            else if (shown) dyn_add(r, base + "/" + f.name, "Enabled", f.description,
                               RECOMP_RUNTIME_UI_BOOL, 0, 1, 1, {});
            else dyn_add(r, base, f.name, f.description, RECOMP_RUNTIME_UI_BOOL, 0, 1, 1, {});
        }
        for (int k = 0; k < f.option_count; ++k) {
            RecompLauncherCModOption o{};
            if (!mods->feature_option_get(mods->ctx, f.package_id, f.id, k, &o)) continue;
            if (o.type == RECOMP_MOD_OPTION_BINDING) continue;
            if (merged && merged_opt == o.id) continue;
            if (player && shown_as_session_row(o.id)) {
                g_hidden.push_back({f.package_id, f.id, o.id});
                continue;
            }
            std::string section = base;
            if (player) {
                // "Saved to [video] x. Applies next launch. Explicit ... win." is
                // for developers: keep what the setting does, say when it applies.
                std::string d = o.description;
                const size_t cut = d.find("overrides win.");
                if (cut != std::string::npos) d = d.substr(cut + 14);
                while (!d.empty() && d[0] == ' ') d.erase(0, 1);
                d = d.empty() ? "Applies when the game restarts." : "Applies when the game restarts. " + d;
                std::snprintf(o.description, sizeof o.description, "%s", d.c_str());
                // A heading with a single row (Rewind) needs no folder.
                int same = 0;
                for (int j = 0; j < f.option_count && same < 2; ++j) {
                    RecompLauncherCModOption other{};
                    if (mods->feature_option_get(mods->ctx, f.package_id, f.id, j, &other) &&
                        !std::strcmp(other.group, o.group)) ++same;
                }
                if (same > 1 && o.group[0] && std::strcmp(o.group, f.group))
                    section += std::string("/") + o.group;
            } else if (!flat_port_feature(f) && !merged) {
                section += std::string("/") + f.name;
            } else if (const char *tab = port_option_tab(f, o.id)) {
                section = tab;
            }
            DynRow r; r.pkg = f.package_id; r.feat = f.id; r.opt = o.id; r.type = o.type;
            r.value = o.value[0] ? o.value : o.default_value;
            r.player = player; r.disabled = o.disabled != 0;
            r.follows_merged = merged;
            if (o.type == RECOMP_MOD_OPTION_BOOLEAN) {
                dyn_add(r, section, o.label, o.description, RECOMP_RUNTIME_UI_BOOL, 0, 1, 1, {});
            } else if (o.type == RECOMP_MOD_OPTION_CHOICE && mods->feature_choice_get) {
                std::vector<std::string> labels;
                for (int c = 0; c < o.choice_count; ++c) {
                    RecompLauncherCModChoice ch{};
                    if (!mods->feature_choice_get(mods->ctx, f.package_id, f.id, o.id, c, &ch)) break;
                    r.values.push_back(ch.value);
                    labels.push_back(ch.label[0] ? ch.label : ch.value);
                }
                if (labels.empty()) continue;
                dyn_add(r, section, o.label, o.description, RECOMP_RUNTIME_UI_CHOICE, 0, 0, 1, labels);
            } else if (o.type == RECOMP_MOD_OPTION_INTEGER) {
                const int64_t lo = o.min_value < -1000000000 ? -1000000000 : o.min_value;
                const int64_t hi = o.max_value > 1000000000 ? 1000000000 : o.max_value;
                dyn_add(r, section, o.label, o.description, RECOMP_RUNTIME_UI_INT,
                        (int)lo, (int)(hi > lo ? hi : lo), o.step > 0 ? (int)o.step : 1, {});
            } else if (o.type == RECOMP_MOD_OPTION_TEXT) {
                dyn_add(r, section, o.label, o.description, RECOMP_RUNTIME_UI_TEXT, 0, 0, 0, {});
            }
        }
    }
}
// ---- sfex2p-port: the tabs every port uses ------------------------------
// MAIN (resume, restart, quit), VIDEO (Display / Graphics, PGXP as its
// folder), ON-SCREEN INFO, TRAINING, GAME (Disc and the game's own options),
// CONTROLS, SYSTEM (System and Audio), ADVANCED (Hotkeys, other mods,
// General), REPLAYS. The port's options are placed in dyn_build.
std::string remap_section(const char *section) {
    const std::string p = section && *section ? section : "Settings";
    const size_t slash = p.find('/');
    const std::string first = p.substr(0, slash);
    const std::string rest = slash == std::string::npos ? std::string() : p.substr(slash);
    if (first == "System") return (rest.rfind("/Hotkeys", 0) == 0 ? "ADVANCED" : "SYSTEM") + rest;
    if (first == "Disc") return "GAME" + rest;
    if (first == "Display" || first == "Graphics") return "VIDEO" + rest;
    if (first == "PGXP") return "VIDEO/PGXP" + rest;
    if (first == "Audio") return "SYSTEM" + rest;
    if (first == "Input" || first == "Controls") return "CONTROLS" + rest;
    if (first == "Mods") return "ADVANCED/Mods" + rest;
    if (first == "General" || first == "Settings" || first == "Other") return "ADVANCED" + rest;
    return p;
}
bool main_action(const RecompRuntimeUiItem &it) {
    return is(&it, "system.resume") || is(&it, "system.restart_game") ||
           is(&it, "system.quit");
}
// Reorders the rows directly in one section (not its folders) by rank,
// keeping each row's confirm prompt with it and the order within a rank.
template <typename Rank> void sort_section(const char *name, Rank rank) {
    const size_t n = g_ui->config.item_count;
    std::vector<size_t> slots;
    for (size_t i = 0; i < n; ++i)
        if (!std::strcmp(g_ui->owned_items[i].section, name)) slots.push_back(i);
    std::vector<size_t> order = slots;
    std::stable_sort(order.begin(), order.end(), [&](size_t x, size_t y) {
        return rank(g_ui->owned_items[x]) < rank(g_ui->owned_items[y]);
    });
    std::vector<RecompRuntimeUiItem> items;
    std::vector<const char *> prompts;
    for (size_t i : order) {
        items.push_back(g_ui->owned_items[i]);
        prompts.push_back(g_ui->owned_confirm_prompts ? g_ui->owned_confirm_prompts[i] : nullptr);
    }
    for (size_t j = 0; j < slots.size(); ++j) {
        g_ui->owned_items[slots[j]] = items[j];
        if (g_ui->owned_confirm_prompts) g_ui->owned_confirm_prompts[slots[j]] = prompts[j];
    }
}
void remap_sections() {
    if (!g_ui || !g_ui->owned_items) return;
    const size_t n = g_ui->config.item_count;
    for (size_t i = 0; i < n; ++i) {
        RecompRuntimeUiItem &it = g_ui->owned_items[i];
        it.section = keep(main_action(it) ? std::string("MAIN") : remap_section(it.section));
    }
    // VIDEO: the picture settings, then the port's window, position and art.
    sort_section("VIDEO", [](const RecompRuntimeUiItem &it) {
        const DynRow *d = dyn_of(&it);
        if (!d || d->pkg != "sfex.port") return 0;
        if (d->feat == "wide-overlay" && d->opt == "layout") return 5;
        if (d->feat == "image-position") return 6;
        return 7;
    });
    sort_section("ON-SCREEN INFO", [](const RecompRuntimeUiItem &it) {
        const DynRow *d = dyn_of(&it);
        if (!d) return 9;
        if (d->opt == "input-history") return 0;
        if (d->opt == "buttons") return 1;
        if (d->opt == "bottom-band") return 2;
        if (d->feat == "notifications") return 3;
        return 4;
    });
    sort_section("TRAINING", [](const RecompRuntimeUiItem &it) {
        const DynRow *d = dyn_of(&it);
        if (!d) return 9;
        if (d->opt == "frame-meter") return 0;
        if (d->opt == "meter-position") return 1;
        if (d->feat == "dummy-record") return 2;
        return 3;
    });
    // GAME: what changes the game first, then loading, then the disc.
    sort_section("GAME", [](const RecompRuntimeUiItem &it) {
        const DynRow *d = dyn_of(&it);
        if (!d) return 9;
        if (d->feat == "unlock-all") return 0;
        if (d->feat == "secret-challengers") return 1;
        if (d->feat == "auto-save") return 2;
        if (d->feat == "no-loading") return 3;
        if (d->feat == "fast-loading") return 4;
        if (d->feat == "cd-speed") return 5;
        return 6;
    });
    // SYSTEM: sound and the rest of the runtime's settings, then the menu's
    // own behaviour.
    sort_section("SYSTEM", [](const RecompRuntimeUiItem &it) {
        if (is(&it, "system.pause_in_menu")) return 5;
        if (const DynRow *d = dyn_of(&it))
            if (d->feat == "exit-dialog") return 6;
        return 0;
    });
    // CONTROLS: the button of this menu, then the console port.
    sort_section("CONTROLS", [](const RecompRuntimeUiItem &it) {
        if (is(&it, "input.controller_port")) return 9;
        if (const DynRow *d = dyn_of(&it)) return d->feat == "menu-button" ? 5 : 6;
        return 0;
    });
    // REPLAYS (sfex2p-port): the Save replays switch, Stop replay, the list.
    sort_section("REPLAYS", [](const RecompRuntimeUiItem &it) {
        if (dyn_of(&it)) return 0;
        if (is(&it, "replay.stop")) return 1;
        return 3;
    });
    for (size_t i = 0; i < g_ui->section_count; ++i) std::free((void *)g_ui->sections[i]);
    g_ui->section_count = 0;
    for (size_t i = 0; i < n; ++i) {   // first path components, first-seen order
        const char *p = g_ui->owned_items[i].section;
        const size_t len = std::strcspn(p, "/");
        bool known = false;
        for (size_t j = 0; j < g_ui->section_count && !known; ++j)
            known = std::strlen(g_ui->sections[j]) == len && !std::strncmp(g_ui->sections[j], p, len);
        if (known) continue;
        char *name = static_cast<char *>(std::malloc(len + 1));
        if (!name) continue;
        std::memcpy(name, p, len);
        name[len] = 0;
        g_ui->sections[g_ui->section_count++] = name;
    }
}

// Existing rows, in the launcher's sections.
const char *launcher_section(const RecompRuntimeUiItem &it) {
    static const struct { const char *key, *section; } kMap[] = {
        {"graphics.vsync", "Display"},
        {"graphics.internal_resolution", "Display"}, {"graphics.antialiasing", "Display"},
        {"display.scanlines", "Display/CRT filter"}, {"display.smoothing", "Display/Image filtering"},
        {"display.texture_filtering", "Display/Image filtering"}, {"display.dithering", "Display"},
    };
    for (const auto &m : kMap) if (it.key && !std::strcmp(it.key, m.key)) return m.section;
    return it.section;
}
bool replaced_by_settings_row(const RecompRuntimeUiItem &it) {
    // The Settings pages show these in full (screen model, every PGXP option).
    // The renderer is not offered: the panels and the picture's shape need OpenGL
    // (software: renderer = "software" in settings.toml, or --renderer software).
    return it.key && (!std::strcmp(it.key, "graphics.crt_filter") || !std::strcmp(it.key, "graphics.pgxp") ||
                      !std::strcmp(it.key, "graphics.renderer"));
}
void dyn_status(const DynRow &r, int live) {
    if (r.player) status("Saved. Applies the next time the game starts (Restart game).");
    else if (r.type == -1) status("Saved. Applies the next time the game starts.");
    else if (live) status("Applied.");
    else status("Saved. Applies the next time the game starts.");
}
// The runtime reports an option as live whenever its plugin takes live
// changes, whatever the option; the plugin applies it a moment later and may
// ignore it. These port options are read only when the game starts (the
// window shape is set once): say so instead of "Applied".
bool option_needs_restart(const DynRow &r) {
    return r.pkg == "sfex.port" && r.feat == "wide-overlay" && r.opt == "layout";
}
int dyn_post(DynRow &r, const std::string &value) {
    if (!g_host || !g_host->mod_set) return 0;
    if (netplay()) { status("Unavailable online"); return 0; }
    if (r.type == -2) {
        // Off: the switch. A value: the option, and the switch on if it was off.
        const bool was_on = r.value != "off", on = value != "off";
        int live = 1;
        if (on) live = g_host->mod_set(r.pkg.c_str(), r.feat.c_str(), r.opt.c_str(), value.c_str());
        if (on != was_on) g_host->mod_set(r.pkg.c_str(), r.feat.c_str(), nullptr, on ? "true" : "false");
        r.value = value;
        r.restart = on != r.orig_on || !live;
        dyn_status(r, on == r.orig_on && live);
        refresh_restart();
        return 1;
    }
    const int live = g_host->mod_set(r.pkg.c_str(), r.feat.c_str(),
                                     r.opt.empty() ? nullptr : r.opt.c_str(), value.c_str()) &&
                     !option_needs_restart(r);
    r.value = value;
    if (!r.player && r.type != -1) r.restart = !live;
    dyn_status(r, live);
    refresh_restart();
    return 1;
}
int dyn_get(DynRow &r, int *out) {
    if (r.type == -1 || r.type == RECOMP_MOD_OPTION_BOOLEAN) *out = r.value == "true" ? 1 : 0;
    else if (r.type == RECOMP_MOD_OPTION_CHOICE || r.type == -2) {
        *out = 0;
        for (size_t i = 0; i < r.values.size(); ++i) if (r.values[i] == r.value) *out = (int)i;
    } else *out = std::atoi(r.value.c_str());
    return 1;
}
int dyn_set(DynRow &r, int v) {
    std::string value;
    if (r.type == -1 || r.type == RECOMP_MOD_OPTION_BOOLEAN) value = v ? "true" : "false";
    else if (r.type == RECOMP_MOD_OPTION_CHOICE || r.type == -2) {
        if (v < 0 || (size_t)v >= r.values.size()) return 0;
        value = r.values[(size_t)v];
    } else value = std::to_string(v);
    return dyn_post(r, value);
}
const char *replay_time(const RecompRuntimeUiItem *item);
int cb_get_text(void *, const RecompRuntimeUiItem *item, char *buf, size_t size) {
    if (!buf || !size) return 0;
    if (item && item->key && !std::strncmp(item->key, "ctl.", 4)) return ctl_get_text(item, buf, size);
    if (replay_fight(item)) { std::snprintf(buf, size, "%s", replay_time(item)); return 1; }
    if (item && item->key && !std::strncmp(item->key, "hotkey.", 7)) return hotkey_text(item, buf, size);
    DynRow *r = dyn_of(item);
    if (!r || !buf || !size) return 0;
    std::snprintf(buf, size, "%s", r->value.c_str());
    return 1;
}
int cb_set_text(void *, const RecompRuntimeUiItem *item, const char *value) {
    DynRow *r = dyn_of(item);
    return r && value ? dyn_post(*r, value) : 0;
}

// ---- sfex2p-port (0008): restart notice ----------------------------------
// A changed row that waits for a restart says so after its label, and the
// title bar counts them until Game > Restart game (or the next start).
int restart_pending() {
    int n = 0;
    for (const DynRow &r : g_dyn) n += r.restart && r.value != r.orig;
    return n;
}
void refresh_subtitle() {
    const int n = restart_pending();
    if (!n) std::snprintf(g_subtitle, sizeof g_subtitle, "%s", g_subtitle_base);
    else std::snprintf(g_subtitle, sizeof g_subtitle, "%d change%s wait%s for restart",
                       n, n == 1 ? "" : "s", n == 1 ? "s" : "");
}
void refresh_restart() {
    if (g_ui && g_ui->owned_items) {
        for (size_t i = 0; i < g_ui->config.item_count; ++i) {
            RecompRuntimeUiItem &it = g_ui->owned_items[i];
            DynRow *r = dyn_of(&it);
            if (!r) continue;
            it.label = r->restart && r->value != r->orig ? r->label_restart : r->label;
        }
    }
    refresh_subtitle();
}

// ---- sfex2p-port (0008): picture presets -------------------------------
// The launcher's Faithful / Best / Modern (patch 0003), as one Display row.
// A null value leaves that option alone in that preset.
struct PresetValue { const char *pkg, *feat, *opt; const char *v[3]; };
const PresetValue kPresets[] = {
    {kPlayerPackage, nullptr, "video.antialiasing", {"false", "true", "true"}},
    {kPlayerPackage, nullptr, "video.texture_filtering", {"nearest", "bilinear", "stable"}},
    {kPlayerPackage, nullptr, "video.fmv_filter", {"nearest", "bicubic", "nearest"}},
    {kPlayerPackage, nullptr, "video.geometry_correction", {"false", "true", "true"}},
    {kPlayerPackage, nullptr, "video.perspective_texturing", {"false", "true", "true"}},
    {kPlayerPackage, nullptr, "video.antialiasing_mode", {"off", "fxaa_hq", "fxaa"}},
    {kPlayerPackage, nullptr, "video.dithering", {"on", "fine", "off"}},
    {kPlayerPackage, nullptr, "video.texture_lod", {"off", "mipmap", "mipmap"}},
    {kPlayerPackage, nullptr, "video.anisotropic_filtering", {"1", "16", "4"}},
    {kPlayerPackage, nullptr, "video.fmv_chroma_smoothing", {"false", "true", "false"}},
    {kPlayerPackage, nullptr, "video.accurate_blending", {"true", "true", "true"}},
    {kPlayerPackage, nullptr, "video.bloom", {"0", "0", "0"}},
    {kPlayerPackage, nullptr, "video.post_shader", {"", "", ""}},
    {kPlayerPackage, nullptr, "video.crt_filter", {"raw", "raw", "raw"}},
    {kPlayerPackage, nullptr, "video.scanlines", {"false", "false", "false"}},
    {kPlayerPackage, nullptr, "video.supersample", {"1", "1", "1"}},
    {kPlayerPackage, nullptr, "video.pgxp_color_correction", {nullptr, nullptr, "true"}},
    {kPlayerPackage, nullptr, "video.pgxp_preserve_projection", {nullptr, nullptr, "true"}},
    {kPlayerPackage, nullptr, "video.internal_resolution", {"1x", "4x", "4x"}},
};
const char *const kPresetChoices[] = {"Faithful", "Best", "Modern", "Custom"};
const char kPresetKey[] = "display.picture_preset";
DynRow *find_dyn(const char *pkg, const char *feat, const char *opt) {
    for (DynRow &r : g_dyn)
        if (r.pkg == pkg && r.opt == opt && (!feat || r.feat == feat)) return &r;
    return nullptr;
}
// The rows shown as live session rows: their preset value as a session value.
int session_value(const char *opt, const char *value, int *setting) {
#if defined(PSX_MENU_HOST_HAS_LOOK_ROWS)
    if (!std::strcmp(opt, "video.antialiasing_mode")) {
        *setting = PSX_MENU_SESSION_ANTIALIASING;
        return !std::strcmp(value, "fxaa_hq") ? 2 : !std::strcmp(value, "fxaa") ? 1 : 0;
    }
    if (!std::strcmp(opt, "video.dithering")) {
        *setting = PSX_MENU_SESSION_DITHERING;
        return !std::strcmp(value, "fine") ? 2 : !std::strcmp(value, "on") ? 1 : 0;
    }
#endif
    (void)opt; (void)value;
    *setting = 0;
    return 0;
}
// sfex2p-port: Internal resolution goes through the video settings (applied
// live and saved), not a mod package. Values as in internal_resolution.h.
constexpr int kIresDisplay = 7;
const int kIresScales[] = {1, 2, 3, 4, 5, 6, 8};
int ires_value(int index) { return index == kIresDisplay ? -1 : -100 - kIresScales[index]; }
int ires_index() {
    const int v = g_video.internal_resolution;
    int scale = v <= -101 ? -100 - v : v == 0 ? g_video.supersampling : v > 1 ? v / 240 : v;
    if (scale < 0) return kIresDisplay;
    int best = 0;
    for (int i = 0; i < kIresDisplay; ++i) if (kIresScales[i] <= scale) best = i;
    return best;
}
int ires_index_of(const char *id) {
    const int scale = std::atoi(id);
    for (int i = 0; i < kIresDisplay; ++i) if (kIresScales[i] == scale) return i;
    return 0;
}
bool preset_matches(int preset) {
    for (const PresetValue &p : kPresets) {
        const char *want = p.v[preset];
        if (!want) continue;
        if (!std::strcmp(p.opt, "video.internal_resolution")) {
            if (ires_index() != ires_index_of(want)) return false;
            continue;
        }
        int setting = 0;
        const int sv = session_value(p.opt, want, &setting);
        if (setting && has_session()) {
            int cur = 0;
            if (g_host->session_get(setting, &cur) && cur != sv) return false;
            continue;
        }
        if (const DynRow *r = find_dyn(p.pkg, p.feat, p.opt))
            if (r->value != want) return false;
    }
    return true;
}
int preset_current() {
    for (int k = 0; k < 3; ++k) if (preset_matches(k)) return k;
    return 3;
}
int preset_apply(int preset) {
    if (preset < 0 || preset > 2) {
        status("Choose Faithful, Best or Modern.");
        return 0;
    }
    if (!g_host || !g_host->mod_set) return 0;
    if (netplay()) { status("Unavailable online"); return 0; }
    for (const PresetValue &p : kPresets) {
        const char *want = p.v[preset];
        if (!want) continue;
        if (!std::strcmp(p.opt, "video.internal_resolution")) {
            g_video.internal_resolution = ires_value(ires_index_of(want));
            apply_video();
            continue;
        }
        if (DynRow *r = find_dyn(p.pkg, p.feat, p.opt)) {
            if (r->value != want) dyn_post(*r, want);
        } else {
            for (const HiddenRow &h : g_hidden)
                if (h.pkg == p.pkg && h.opt == p.opt)
                    g_host->mod_set(h.pkg.c_str(), h.feat.c_str(), h.opt.c_str(), want);
        }
        int setting = 0;
        const int sv = session_value(p.opt, want, &setting);
        if (setting && has_session()) g_host->session_set(setting, sv);   // live now
    }
    refresh_restart();
    const int n = restart_pending();
    char msg[160];
    if (n) std::snprintf(msg, sizeof msg, "%s applied. The rest applies with Restart game.",
                         kPresetChoices[preset]);
    else std::snprintf(msg, sizeof msg, "%s applied.", kPresetChoices[preset]);
    status(msg);
    return 1;
}

// ---- sfex2p-port (0008): hotkeys page ------------------------------------
// The host's keyboard shortcuts with their current binds (config.ini
// [KeyMap]), read-only: they are changed in that file.
// The host fills the key names through recomp_ui_psx_menu_set_hotkey_label
// (host_keymap_label); without it the rows show the runtime's defaults.
recomp_ui_psx_hotkey_label_fn g_hotkey_label = nullptr;
struct HotkeyRow { const char *label, *desc; int action; const char *fallback; };
const HotkeyRow kHotkeys[] = {   // action = HostKeymapAction, -1 = fixed key
    {"Game menu", "This menu. On a controller: the PS / Guide button, or the one chosen in Controls > Menu button.", -1, "F1 / F10"},
    {"Record dummy", "Practice: records the dummy with your controller (also L3). Again: stop.", -1, "F4"},
    {"Play dummy", "Practice: plays the recording (also R3).", -1, "F2"},
    {"Save states", "Save and load slots with pictures.", 6, "F7"},
    {"Quick save", "Saves to the quick slot.", 11, "F5"},
    {"Quick load", "Loads the quick slot.", 12, "Shift+F5"},
    {"Fast forward (hold)", "Runs faster while held.", 1, "Tab"},
    {"Fast forward (toggle)", "Press again to return to normal speed.", 8, "F9"},
    {"Fullscreen", "Switch between window and fullscreen. F11 works too.", 0, "Alt+Return"},
    {"Scanlines", "Turn the scanlines on or off.", 7, "F6"},
    {"Performance info", "Frame rate and timings on screen.", 4, "F"},
    {"Volume up", "", 2, "Keypad +"},
    {"Volume down", "", 3, "Keypad -"},
    {"Swap controller ports", "Controller 1 to port 2 and back.", 15, "Ctrl+F6"},
    {"Exit dialog", "Asks before closing the game (Mode Select / title).", -1, "Esc"},
};
const size_t kHotkeyCount = sizeof kHotkeys / sizeof kHotkeys[0];
int hotkey_of(const RecompRuntimeUiItem *item) {
    if (!item || !item->key || std::strncmp(item->key, "hotkey.", 7)) return -1;
    const int i = std::atoi(item->key + 7);
    return i >= 0 && (size_t)i < kHotkeyCount ? i : -1;
}
int hotkey_text(const RecompRuntimeUiItem *item, char *buf, size_t size) {
    const int i = hotkey_of(item);
    if (i < 0) return 0;
    const HotkeyRow &h = kHotkeys[i];
    char label[64] = "";
    if (h.action >= 0 && g_hotkey_label) g_hotkey_label(h.action, label, sizeof label);
    std::snprintf(buf, size, "%s", label[0] ? label : h.fallback);
    return 1;
}
void add_hotkey_rows() {
    for (size_t i = 0; i < kHotkeyCount; ++i) {
        RecompRuntimeUiItem it{};
        it.key = keep("hotkey." + std::to_string(i));
        it.section = "System/Hotkeys";
        it.label = kHotkeys[i].label;
        it.description = kHotkeys[i].desc;
        it.type = RECOMP_RUNTIME_UI_ACTION;
        g_all_items.push_back(it);
    }
}
void add_preset_row() {
    RecompRuntimeUiItem it{};
    it.key = kPresetKey;
    it.section = "Display";
    it.label = "Picture preset";
    it.description = "Faithful: the console's look. Best: smooth and detailed. "
                     "Modern: 4x, sharp 2D, stable 3D, no dithering, light FXAA (competitive).";
    it.type = RECOMP_RUNTIME_UI_CHOICE;
    it.minimum = 0; it.maximum = 3; it.step = 1;
    it.choices = kPresetChoices;
    it.choice_count = 4;
    g_all_items.push_back(it);
}

// ---- sfex2p-port: fight replays (their own tab, Replays) -----------------
// The game's replay list (PsxReplayMenu, registered by the port): ten rows
// per page, newest first. The row labels are buffers rewritten when the menu
// opens or the page changes.
constexpr int kReplayRows = 10;
constexpr int kReplayPages = 5;
char g_rp_label[kReplayRows][96], g_rp_time[kReplayRows][16];
int g_rp_page = 0;
int replay_pages();
const PsxReplayMenu *replays() { return g_host && g_host->replay_menu ? g_host->replay_menu() : nullptr; }
int replay_row(const RecompRuntimeUiItem *item) {
    if (!item || !item->key || std::strncmp(item->key, "replay.row.", 11)) return -1;
    return std::atoi(item->key + 11);
}
int replay_count() { const PsxReplayMenu *m = replays(); return m ? m->count() : 0; }
int replay_pages() { return std::max(1, std::min(kReplayPages, (replay_count() + kReplayRows - 1) / kReplayRows)); }
bool replay_playing() { const PsxReplayMenu *m = replays(); return m && m->playing(); }
void replay_refresh() {
    const PsxReplayMenu *m = replays();
    const int n = m ? m->count() : 0;
    g_rp_page = std::min(g_rp_page, replay_pages() - 1);
    for (int i = 0; i < kReplayRows; ++i) {
        const int idx = g_rp_page * kReplayRows + i;
        g_rp_time[i][0] = 0;
        if (!m || idx >= n || !m->label(idx, g_rp_label[i], sizeof g_rp_label[i])) {
            std::snprintf(g_rp_label[i], sizeof g_rp_label[i], "No replays yet");
            continue;
        }
        // "date  mode  names  1:23": the length goes to the value's place.
        char *cut = nullptr;
        for (char *c = std::strstr(g_rp_label[i], "  "); c; c = std::strstr(c + 1, "  ")) cut = c;
        if (cut && std::strchr(cut, ':') && std::strlen(cut + 2) < sizeof g_rp_time[i]) {
            std::snprintf(g_rp_time[i], sizeof g_rp_time[i], "%s", cut + 2);
            *cut = 0;
        }
    }
    // Only the lines there are: the fights of this page, and Stop replay
    // while one plays. A line in no category is not drawn.
    for (size_t i = 0; g_ui && g_ui->owned_items && i < g_ui->config.item_count; ++i) {
        RecompRuntimeUiItem &it = g_ui->owned_items[i];
        const int row = replay_row(&it);
        if (row >= 0) it.section = row == 0 || g_rp_page * kReplayRows + row < n ? "REPLAYS" : "(none)";
        else if (is(&it, "replay.stop")) it.section = replay_playing() ? "REPLAYS" : "(none)";
    }
}
const char *replay_time(const RecompRuntimeUiItem *item) {
    const int row = replay_row(item);
    return row >= 0 ? g_rp_time[row] : "";
}
// Another page of the list, from one of its fights: its first one.
bool replay_step(int delta) {
    const int next = g_rp_page + delta;
    if (next < 0 || next >= replay_pages()) return false;
    g_rp_page = next;
    replay_refresh();
    for (size_t r = 0; r < recomp_runtime_ui_page_entry_count(g_ui); ++r)
        if (replay_row(recomp_runtime_ui_page_entry(g_ui, r, nullptr, 0)) == 0) g_ui->row_index = r;
    return true;
}
void add_replay_rows() {
    // The port registers its list when its feature activates, which may be
    // after the menu attaches: the rows exist whenever the host can say.
    if (!g_host || !g_host->replay_menu) return;
    replay_refresh();
    RecompRuntimeUiItem it{};
    it.key = "replay.stop";
    it.section = "REPLAYS";
    it.label = "Stop replay";
    it.description = "Back to the game, where you were before the replay.";
    it.type = RECOMP_RUNTIME_UI_ACTION;
    g_all_items.push_back(it);
    for (int i = 0; i < kReplayRows; ++i) {
        it = RecompRuntimeUiItem{};
        it.key = keep("replay.row." + std::to_string(i));
        it.section = "REPLAYS";
        it.label = g_rp_label[i];
        it.description = "Watch this fight. At the end you are back on this list, and your game stays where it was. Newest first; the last 50 are kept.";
        it.type = RECOMP_RUNTIME_UI_ACTION;
        g_all_items.push_back(it);
    }
}

int cb_get(void *, const RecompRuntimeUiItem *item, int *out) {
    if (DynRow *r = dyn_of(item)) return dyn_get(*r, out);
    if (is(item, kPresetKey)) { *out = preset_current(); return 1; }
#if defined(PSX_MENU_HOST_HAS_SESSION)
    if (const int s = session_of(item)) return has_session() ? g_host->session_get(s, out) : 0;
#endif
    if (is(item, RECOMP_RUNTIME_UI_KEY_FULLSCREEN)) *out = g_video.fullscreen;
    else if (is(item, "graphics.renderer")) *out = g_video.renderer;
    else if (is(item, "graphics.internal_resolution")) *out = ires_index();
#ifdef PSX_HOST_VIDEO_HAS_VSYNC
    else if (is(item, "graphics.vsync")) *out = g_video.vsync;
#endif
    else if (is(item, RECOMP_RUNTIME_UI_KEY_PAUSE_IN_MENU)) *out = g_pause_in_menu ? 1 : 0;
    else if (is(item, "media.disc")) *out = g_disc;
    else return 0;
    return 1;
}

int cb_set(void *, const RecompRuntimeUiItem *item, int v) {
    if (DynRow *r = dyn_of(item)) return dyn_set(*r, v);
    if (is(item, kPresetKey)) return preset_apply(v);
#if defined(PSX_MENU_HOST_HAS_SESSION)
    if (const int s = session_of(item)) {
        const int rc = has_session() ? g_host->session_set(s, v) : 0;
#if defined(PSX_MENU_HOST_HAS_LOOK_ROWS)
        if (rc == PSX_MENU_SESSION_AT_RESTART) {
            g_restart |= kSessionRestart;
            status("Applies with a quick restart when you close the menu");
        }
#endif
        if (!rc && netplay()) status("Unavailable online");
        return rc != 0;
    }
#endif
    if (is(item, RECOMP_RUNTIME_UI_KEY_FULLSCREEN)) g_video.fullscreen = v;
    else if (is(item, "graphics.renderer")) {
        if (v < 0 || v >= g_renderers) return 0;
        g_video.renderer = v;
    }
    else if (is(item, "graphics.internal_resolution")) {
        if (v < 0 || v > kIresDisplay) return 0;
        if (netplay()) { status("Unavailable online"); return 0; }
        g_video.internal_resolution = ires_value(v);
    }
#ifdef PSX_HOST_VIDEO_HAS_VSYNC
    else if (is(item, "graphics.vsync")) g_video.vsync = v;
#endif
    else if (is(item, RECOMP_RUNTIME_UI_KEY_PAUSE_IN_MENU)) {
        g_pause_in_menu = v != 0;
        const bool want = g_pause_in_menu && recomp_runtime_ui_is_open(g_ui);
        if (g_host && g_host->set_paused) {
            if (want && !g_paused) g_paused = g_host->set_paused(1) != 0;
            else if (!want && g_paused) { g_host->set_paused(0); g_paused = false; }
        }
        return 1;
    } else if (is(item, "media.disc")) {
        if (v < 1 || v > disc_count()) return 0;
        g_disc = v;
        return 1;
    } else {
        return 0;
    }
    apply_video();
    return 1;
}

void close_menu() { menu_remember_spot(); recomp_runtime_ui_close(g_ui); }

int restart_pending();
int cb_action(void *, const RecompRuntimeUiItem *item) {
    if (!g_host) return 0;
    if (const int c = ctl_action(item); c >= 0) return c;   // 0012: Controls rows
#if defined(PSX_MENU_HOST_HAS_LOOK_ROWS)
    if (is(item, "system.restart_game")) {
        if (!has_session() || !g_host->session_enabled(PSX_MENU_SESSION_RESTART_GAME)) {
            status("Restart is unavailable online.");
            return 0;
        }
        if (!g_restart_armed) {
            g_restart_armed = true;
            status("Press again to restart the game. Unsaved progress is lost.");
            return 0;
        }
        g_restart_armed = false;
        // Refusal must keep this session and its menu: otherwise a relaunch
        // could reload the original state/replay instead of performing a reset.
        // sfex2p-port: 2 = same window, when no change waits for a new process.
        if (!g_host->session_set(PSX_MENU_SESSION_RESTART_GAME, restart_pending() || g_restart ? 1 : 2)) {
            status("Restart is unavailable in this game mode.");
            return 0;
        }
        g_restart = 0;
        close_menu();
        g_host->request_exit(PSX_MENU_EXIT_RELAUNCH);
        return 0;
    }
#endif
    g_restart_armed = false;
    if (const PsxReplayMenu *m = replays()) {
        const int row = replay_row(item);
        if (row >= 0) {
            if (!m->play(g_rp_page * kReplayRows + row)) {
                status("That replay cannot be played now.");
                return 0;
            }
            close_menu();
            return 0;
        }
        if (is(item, "replay.stop")) {
            m->stop();
            close_menu();
            return 0;
        }
    }
    if (hotkey_of(item) >= 0) {
        status("Hotkeys are changed in config.ini, next to the game ([KeyMap]).");
        return 0;
    }
    if (is(item, RECOMP_RUNTIME_UI_KEY_RESUME)) {
        close_menu();
    } else if (is(item, RECOMP_RUNTIME_UI_KEY_QUIT)) {
        close_menu();
        g_host->request_exit(PSX_MENU_EXIT_QUIT);
#if defined(PSX_MENU_HOST_HAS_SESSION)
    } else if (is(item, "media.reinsert")) {
        if (!has_session() || !g_host->session_set(PSX_MENU_SESSION_REINSERT_DISC, 1)) {
            status("Disc changes are unavailable in this game mode.");
            return 0;
        }
        close_menu();  // the lid cycle runs in the game
#endif
    } else if (is(item, "media.insert")) {
        const int rc = g_host->disc_insert ? g_host->disc_insert(g_disc) : -1;
        if (rc != 0) {
            status(rc == 3 ? "Disc changes are unavailable in this game mode." : "That disc could not be inserted.");
            return 0;
        }
        close_menu();  // the lid cycle runs in the game
    }
    return 0;  // keep our own status instead of the generic "Done"
}

// The merged row (Off / values) of the feature an option belongs to is on.
bool merged_row_on(const DynRow &opt) {
    for (const DynRow &m : g_dyn)
        if (m.type == -2 && m.pkg == opt.pkg && m.feat == opt.feat) return m.value != "off";
    return true;
}
// Input history and Button style belong to the 16:9 side panels: grey while
// Window is 4:3 classic.
bool side_panel_option_off(const DynRow &r) {
    if (r.pkg != "sfex.port" || r.feat != "wide-overlay" ||
        (r.opt != "input-history" && r.opt != "buttons"))
        return false;
    for (const DynRow &w : g_dyn)
        if (w.pkg == r.pkg && w.feat == r.feat && w.opt == "layout") return w.value == "4:3";
    return false;
}
// Max recording: grey while Practice: record dummy is Off.
bool dummy_option_off(const DynRow &r) {
    if (r.pkg != "sfex.port" || r.feat != "dummy-record" || r.opt == "mode") return false;
    for (const DynRow &w : g_dyn)
        if (w.pkg == r.pkg && w.feat == r.feat && w.opt == "mode") return w.value == "off";
    return false;
}
int cb_enabled(void *, const RecompRuntimeUiItem *item) {
    if (const DynRow *r = dyn_of(item))
        return !r->disabled && !netplay() && (!r->follows_merged || merged_row_on(*r)) &&
               !side_panel_option_off(*r) && !dummy_option_off(*r);
#if defined(PSX_MENU_HOST_HAS_SESSION)
    if (const int s = session_of(item)) return has_session() && g_host->session_enabled(s);
#endif
    if (replay_row(item) >= 0)
        return !replay_playing() && g_rp_page * kReplayRows + replay_row(item) < replay_count();
    if (is(item, "replay.stop")) return replay_playing();
    if (is(item, "graphics.internal_resolution")) return g_video.renderer == 1 && !netplay();
    if (is(item, "graphics.vsync")) return !g_vsync_overridden;
    if (item && item->key && !std::strncmp(item->key, "media.", 6)) return disc_count() > 1 && !netplay();
    return 1;
}

void cb_visibility(void *, int open) {
    if (!g_host) return;
    if (open) {
        // First section, in the list; open_menu() then puts the player back
        // where they left it (MenuSpot).
        recomp_runtime_ui_enter_section(g_ui, 0);   // 0009: one focus, in the list
        g_left_line = 0;                            // RESUME
        g_right = false;
        g_armed = -1;
        ctl_on_open();
        replay_refresh();   // sfex2p-port: replays saved since the last opening
        if (g_host->video_get) g_host->video_get(&g_video);
        g_restart = 0;
        g_restart_armed = false;
        const int mounted = g_host->disc_mounted ? g_host->disc_mounted() : 0;
        g_disc = mounted > 0 ? mounted : 1;
        if (disc_count() > 1) std::snprintf(g_subtitle_base, sizeof g_subtitle_base, "Mounted: Disc %d", mounted);
        else std::snprintf(g_subtitle_base, sizeof g_subtitle_base, "%s", g_paused || g_pause_in_menu ? "Game paused" : "");
        refresh_subtitle();
        g_paused = false;
        if (g_pause_in_menu && g_host->set_paused) {
            g_paused = g_host->set_paused(1) != 0;
            if (!g_paused) status("Online: the game keeps running");
        }
    } else {
        if (g_paused && g_host->set_paused) g_host->set_paused(0);
        g_paused = false;
        if (g_restart) {
            g_restart = 0;
            g_host->request_exit(PSX_MENU_EXIT_RELAUNCH);
        }
    }
}

int p_attach(void *, void *, void *, const PsxMenuHost *host) {
    std::lock_guard<std::mutex> lk(lock());
    if (!host || host->abi_version != PSX_MENU_ABI_VERSION) return 0;
    // Chosen by default (the title chose no provider): keep the title's
    // presentation -- recomp-ui's game menu is for multi-disc titles.
#if defined(PSX_MENU_HOST_HAS_DEFAULT_SELECTION)
    if (host->default_selection && (!host->disc_count || host->disc_count() < 2)) return 0;
#endif
    g_host = host;
    if (g_ui) recomp_runtime_ui_destroy(g_ui);
    g_ui = nullptr;
    const int discs = disc_count();
    g_extra[DISC].maximum = discs > 1 ? discs : 1;
    RecompLauncherCGameInfo gi{};
    if (host->launcher_game_info) host->launcher_game_info(&gi);
    g_renderers = gi.num_renderers > 0 && gi.num_renderers <= 3 ? gi.num_renderers : 2;
    g_extra[RENDERER].choice_count = g_renderers;
    g_extra[RENDERER].maximum = g_renderers - 1;
    g_extra[RENDERER].choices = gi.renderer_labels ? gi.renderer_labels : kRenderers;
#ifdef PSX_HOST_VIDEO_HAS_VSYNC
    g_extra[VSYNC].choice_count = gi.has_vsync_vrr ? 4 : 3;
    g_extra[VSYNC].maximum = gi.has_vsync_vrr ? 3 : 2;
#endif
    g_vsync_overridden = false;
    if (gi.mods && gi.mods->feature_count && gi.mods->feature_get) {
        const int count = gi.mods->feature_count(gi.mods->ctx);
        for (int i = 0; i < count; ++i) {
            RecompLauncherCModFeature feature{};
            if (gi.mods->feature_get(gi.mods->ctx, i, &feature) &&
                feature.enabled && feature.forces_vsync_off) g_vsync_overridden = true;
        }
    }
    RecompRuntimeUiStandardConfig cfg{};
    cfg.menu.title = gi.name && gi.name[0] ? gi.name : "Game menu";
    cfg.menu.subtitle = g_subtitle;
    cfg.menu.theme = "psx";
    cfg.menu.accept_label = "Enter / Cross";
    cfg.menu.back_label = "Esc / Circle";
    cfg.menu.callbacks.get_value = cb_get;
    cfg.menu.callbacks.set_value = cb_set;
    cfg.menu.callbacks.run_action = cb_action;
    cfg.menu.callbacks.is_enabled = cb_enabled;
    cfg.menu.callbacks.visibility_changed = cb_visibility;
    cfg.features = RECOMP_RUNTIME_UI_STANDARD_FULLSCREEN | RECOMP_RUNTIME_UI_STANDARD_PAUSE_IN_MENU |
                   RECOMP_RUNTIME_UI_STANDARD_RESUME |
                   RECOMP_RUNTIME_UI_STANDARD_QUIT;
    // Window size, volume, the controller 1 port, a same-disc reinsert and
    // the look rows come from the runtime's session rows when it has them.
    const bool session = has_session();
    if (session)
        cfg.features |= RECOMP_RUNTIME_UI_STANDARD_WINDOW_SCALE | RECOMP_RUNTIME_UI_STANDARD_VOLUME;
    cfg.window_scale_max = 4;
    size_t n = 0;
    const size_t base = discs > 1 ? INSERT + 1 : DISC;
    for (size_t i = 0; i < base; ++i) g_items[n++] = g_extra[i];
    if (session) {
        if (discs > 1) g_items[n++] = g_session_rows[REINSERT];   // one disc: nothing to change
        g_items[n++] = g_session_rows[CONTROLLER_PORT];
#if defined(PSX_MENU_HOST_HAS_LOOK_ROWS)
        for (size_t i = LOOK_FIRST; i < kSessionRowCount; ++i) g_items[n++] = g_session_rows[i];
#endif
    }
    // sfex2p-port: the launcher's sections, then its Settings pages and mods.
    g_all_items.clear();
    g_dyn_text.clear();
    g_dyn_choices.clear();
    ctl_attach(host, gi.keybinds_path);
    ctl_add_items(g_all_items, keep);    // 0012: Controls > Player 1 / 2 lead their tab
    add_preset_row();                    // first row of Display
    for (size_t i = 0; i < n; ++i) {
        if (replaced_by_settings_row(g_items[i])) continue;
        RecompRuntimeUiItem it = g_items[i];
        it.section = launcher_section(it);
        g_all_items.push_back(it);
    }
    dyn_build(gi.mods);
    add_hotkey_rows();                   // System > Hotkeys
    add_replay_rows();                   // sfex2p-port: Replays tab
    cfg.menu.callbacks.get_text = cb_get_text;
    cfg.menu.callbacks.set_text = cb_set_text;
    cfg.extra_items = g_all_items.data();
    cfg.extra_item_count = g_all_items.size();
    g_ui = recomp_runtime_ui_create_standard(&cfg);
    // sfex2p-port: System first, General last (the rest as the launcher).
    if (g_ui) {
        remap_sections();
        static const char *const kOrder[] = {"MAIN", "VIDEO", "ON-SCREEN INFO", "TRAINING",
                                             "GAME", "CONTROLS", "SYSTEM", "ADVANCED",
                                             "REPLAYS", "NETPLAY"};
        size_t next = 0;
        for (const char *want : kOrder)
            for (size_t i = next; i < g_ui->section_count; ++i)
                if (!std::strcmp(g_ui->sections[i], want)) {
                    const char *t = g_ui->sections[i];
                    for (size_t j = i; j > next; --j) g_ui->sections[j] = g_ui->sections[j - 1];
                    g_ui->sections[next++] = t;
                    break;
                }
        g_ui->section_index = 0;
        g_subtitle_base[0] = 0;
        refresh_restart();
    }
    if (!g_ui) { g_host = nullptr; return 0; }
    return 1;
}

int p_event(void *, const void *ev) { return sdl_event(ev); }
int p_is_open(void *) {
    std::lock_guard<std::mutex> lk(lock());
    return g_ui && recomp_runtime_ui_is_open(g_ui);
}
// The menu opens where the player left it: same section (kept by the model),
// same folder and row. Opening resets folder and row, so they are put back.
struct MenuSpot {
    bool valid = false;
    size_t section = 0, row = 0, depth = 0;
    int in_section = 0;
    bool right = false;
    char page[sizeof(((RecompRuntimeUi *)nullptr)->page)] = {0};
    size_t stack[RECOMP_RUNTIME_UI_MAX_DEPTH] = {0};
};
MenuSpot g_spot;
}  // namespace
namespace { int line_of_section(size_t section); }
namespace {
void open_menu() {
    recomp_runtime_ui_open(g_ui);   // cb_visibility puts it on the first section
    if (g_ui->section_count > 1) recomp_runtime_ui_enter_section(g_ui, 1);   // the first category
    if (!g_spot.valid || g_spot.section >= g_ui->section_count) return;
    if (!g_spot.right) {                   // closed on the left: RESUME, that category shown
        recomp_runtime_ui_enter_section(g_ui, g_spot.section);
        return;
    }
    recomp_runtime_ui_enter_section(g_ui, g_spot.section);
    std::memcpy(g_ui->page, g_spot.page, sizeof g_ui->page);
    g_ui->page_depth = g_spot.depth;
    std::memcpy(g_ui->row_stack, g_spot.stack, sizeof g_ui->row_stack);
    g_ui->in_section = g_spot.in_section;
    const size_t count = recomp_runtime_ui_page_entry_count(g_ui);
    if (!count) {   // that folder is gone (a mod switched off): section root
        g_ui->page[0] = 0;
        g_ui->page_depth = 0;
        g_ui->row_index = 0;
    } else {
        g_ui->row_index = g_spot.row < count ? g_spot.row : count - 1;
    }
    g_right = true;
    g_left_line = line_of_section(g_spot.section);
}
void p_set_open(void *, int open) {
    std::lock_guard<std::mutex> lk(lock());
    if (!g_ui) return;
    if (open) open_menu();
    else close_menu();
}
void p_draw(void *, int w, int h) { draw(w, h); }
void p_detach(void *) {
    release_gl();
    std::lock_guard<std::mutex> lk(lock());
    if (g_ui) {
        recomp_runtime_ui_close(g_ui);   // drops a held pause
        recomp_runtime_ui_destroy(g_ui);
    }
    g_ui = nullptr;
    g_host = nullptr;
}

}  // namespace
const char *assets_dir() { return g_host && g_host->assets_dir ? g_host->assets_dir : nullptr; }
namespace {
const PsxMenuProvider g_provider = {
    PSX_MENU_ABI_VERSION, "recomp-ui", nullptr,
    p_attach, p_event, p_is_open, p_set_open, p_draw, p_detach,
};

}  // namespace

std::mutex &lock() {
    static std::mutex m;
    return m;
}
RecompRuntimeUi *model() { return g_ui; }
void input(int in) {
    if (!g_ui) return;
    if (in == RECOMP_RUNTIME_UI_INPUT_TOGGLE) {
        if (recomp_runtime_ui_is_open(g_ui)) close_menu();
        else open_menu();
        return;
    }
    nav(in, 0);
}
void menu_status(const char *text) { status(text); }
void menu_remember_spot() {
    if (!g_ui || !recomp_runtime_ui_is_open(g_ui)) return;
    g_spot.valid = true;
    g_spot.section = g_ui->section_index;
    g_spot.row = g_ui->row_index;
    g_spot.right = g_right;
    g_spot.in_section = g_ui->in_section;
    g_spot.depth = g_ui->page_depth;
    std::memcpy(g_spot.page, g_ui->page, sizeof g_spot.page);
    std::memcpy(g_spot.stack, g_ui->row_stack, sizeof g_spot.stack);
}
// ---- sfex2p-port: the panel's left column and its focus ---------------------
static int g_keyboard = 0;
void menu_note_keyboard(int keyboard) { g_keyboard = keyboard; }
int menu_keyboard() { return g_keyboard; }
namespace {
struct Action { const char *key, *name, *ask, *shortcut, *help, *help_ask; };
const Action kActions[] = {
    {RECOMP_RUNTIME_UI_KEY_RESUME, "RESUME", nullptr, "F1", "Back to the game.", ""},
    {"system.restart_game", "RESTART GAME", "REALLY RESTART?", "",
     "The game starts again from its boot screen, with the changes that wait for a restart. The fight in course is lost.",
     "Again: the game restarts and the fight in course is lost. Anything else: no."},
    {RECOMP_RUNTIME_UI_KEY_QUIT, "QUIT GAME", "REALLY QUIT?", "",
     "Closes the game.", "Again: the game closes. Anything else: no."},
};
const struct { const char *section, *help; } kCategoryHelp[] = {
    {"VIDEO", "Picture preset, resolution, filters, window and what is drawn at its sides."},
    {"ON-SCREEN INFO", "What the port shows besides the game: input history, bottom band and notifications."},
    {"TRAINING", "Frame meter, recording the dummy and the stage of Practice."},
    {"GAME", "What the port changes in the game, saves and loading."},
    {"CONTROLS", "Device and buttons of each player, a test screen, and the button that opens this menu."},
    {"SYSTEM", "Sound, pause and closing the game."},
    {"ADVANCED", "Latency, sound buffer, log, threads, mods and keyboard shortcuts."},
    {"REPLAYS", "The fights saved by themselves, to watch them again."},
};
const RecompRuntimeUiItem *find_item(const char *key) {
    for (size_t i = 0; g_ui && g_ui->owned_items && i < g_ui->config.item_count; ++i)
        if (is(&g_ui->owned_items[i], key)) return &g_ui->owned_items[i];
    return nullptr;
}
// Lines of the left column and what each one is: an action (index in
// kActions) or a section of the model (MAIN holds the actions: not shown).
struct Line { int action = -1; size_t section = 0; bool gap = false; };
std::vector<Line> left_lines() {
    std::vector<Line> l;
    auto act = [&](int a) { if (find_item(kActions[a].key)) { Line x; x.action = a; l.push_back(x); } };
    auto gap = [&] { Line x; x.gap = true; l.push_back(x); };
    act(0);
    gap();
    for (size_t i = 0; g_ui && i < g_ui->section_count; ++i)
        if (std::strcmp(g_ui->sections[i], "MAIN")) { Line x; x.section = i; l.push_back(x); }
    gap();
    for (int a = 1; a < (int)(sizeof kActions / sizeof *kActions); ++a) act(a);
    return l;
}
size_t g_row_of[16];      // where each section's cursor was
void show_section(size_t section) {
    if (g_ui->in_section && !g_ui->page[0] && g_ui->section_index < 16) g_row_of[g_ui->section_index] = g_ui->row_index;
    recomp_runtime_ui_enter_section(g_ui, section);
    const size_t n = recomp_runtime_ui_page_entry_count(g_ui);
    if (section < 16 && g_row_of[section] < n) g_ui->row_index = g_row_of[section];
}
void select_left(int line) {
    const auto l = left_lines();
    if (line < 0 || line >= (int)l.size() || l[line].gap) return;
    if (line != g_left_line) { g_armed = -1; g_ui->status_frames = 0; }
    g_left_line = line;
    if (l[line].action < 0 && g_ui->section_index != l[line].section) show_section(l[line].section);
}
void run_left(int line) {
    const auto l = left_lines();
    if (line < 0 || line >= (int)l.size() || l[line].gap) return;
    if (l[line].action < 0) { g_right = true; return; }
    const Action &a = kActions[l[line].action];
    const RecompRuntimeUiItem *item = find_item(a.key);
    if (!recomp_runtime_ui_item_enabled(g_ui, item)) { status("Unavailable online"); return; }
    if (a.ask && g_armed != line) { g_armed = line; g_ui->status_frames = 0; return; }
    g_armed = -1;
    g_restart_armed = true;       // asked here
    cb_action(nullptr, item);
    g_restart_armed = false;
}
int line_of_section(size_t section) {
    const auto l = left_lines();
    for (size_t i = 0; i < l.size(); ++i) if (l[i].action < 0 && !l[i].gap && l[i].section == section) return (int)i;
    return 0;
}
void leave_right() {
    if (recomp_runtime_ui_leave_folder(g_ui)) return;
    g_right = false;
    g_left_line = line_of_section(g_ui->section_index);
}
}  // namespace

int menu_left(LeftLine *out) {
    static char restart_help[200];
    const auto l = left_lines();
    int n = 0;
    for (const Line &x : l) {
        if (n >= kMaxLeft) break;
        LeftLine &o = out[n];
        o = LeftLine{};
        if (x.gap) o.kind = 2;
        else if (x.action >= 0) {
            const Action &a = kActions[x.action];
            const bool asked = g_armed == n;
            o.name = asked ? a.ask : a.name;
            o.key = a.shortcut;
            o.help = asked ? a.help_ask : a.help;
            o.warn = asked;
            o.enabled = recomp_runtime_ui_item_enabled(g_ui, find_item(a.key)) != 0;
            const int wait = restart_pending();
            if (x.action == 1 && wait && !asked) {
                std::snprintf(restart_help, sizeof restart_help, "%d change%s wait%s for this. %s",
                              wait, wait == 1 ? "" : "s", wait == 1 ? "s" : "", a.help);
                o.help = restart_help;
            }
        } else {
            o.kind = 1;
            o.name = g_ui->sections[x.section];
            for (const auto &h : kCategoryHelp) if (!std::strcmp(h.section, o.name)) o.help = h.help;
        }
        ++n;
    }
    return n;
}
void replay_page_note(char *out, size_t cap) {
    const int pages = replay_pages();
    if (pages > 1) std::snprintf(out, cap, "Page %d / %d", g_rp_page + 1, pages);
    else if (cap) out[0] = 0;
}
bool replay_fight(const RecompRuntimeUiItem *item) { return replay_row(item) >= 0; }
int menu_left_index() { return g_left_line; }
bool menu_focus_right() { return g_right; }

void menu_pick_left(int line, int how) {
    if (ctl_busy() || how < 0) { if (how < 0) nav(RECOMP_RUNTIME_UI_INPUT_BACK, 0); return; }
    g_right = false;
    const bool same = line == g_left_line;
    if (!same) select_left(line);
    if (how > 0) run_left(line);
}
void menu_pick_row(size_t row, int how) {
    if (ctl_busy()) return;
    if (how == 0 && !g_right) return;    // crossing the options does not enter them
    if (row >= recomp_runtime_ui_page_entry_count(g_ui)) return;
    RecompRuntimeUiRowView v;
    if (!recomp_runtime_ui_view_row(g_ui, row, &v) || !v.enabled) return;
    g_right = true;
    g_left_line = line_of_section(g_ui->section_index);
    if (g_ui->row_index != row) g_ui->status_frames = 0;
    g_ui->row_index = row;
    if (how > 0) recomp_runtime_ui_handle_input(g_ui, RECOMP_RUNTIME_UI_INPUT_ACCEPT, 1, 0);
    else if (how < 0) nav(RECOMP_RUNTIME_UI_INPUT_LEFT, 0);
}

void nav(int in, int repeat) {
    if (!g_ui) return;
    if (ctl_busy()) return;   // 0012: a capture or a Controls screen owns the input
    if (!recomp_runtime_ui_is_open(g_ui)) {
        recomp_runtime_ui_handle_input(g_ui, (RecompRuntimeUiInput)in, 1, repeat);
        return;
    }
    if (g_ui->editing_text) {
        recomp_runtime_ui_handle_input(g_ui, (RecompRuntimeUiInput)in, 1, repeat);
        return;
    }
    // Moving on: the last message gives way to the new line's description.
    if (in == RECOMP_RUNTIME_UI_INPUT_UP || in == RECOMP_RUNTIME_UI_INPUT_DOWN || in == RECOMP_RUNTIME_UI_INPUT_BACK)
        g_ui->status_frames = 0;
    if (!g_right) {
        const auto l = left_lines();
        const int n = (int)l.size();
        switch (in) {
        case RECOMP_RUNTIME_UI_INPUT_UP:
        case RECOMP_RUNTIME_UI_INPUT_DOWN: {
            const int step = in == RECOMP_RUNTIME_UI_INPUT_UP ? n - 1 : 1;
            int i = g_left_line;
            do i = (i + step) % n; while (l[i].gap);
            select_left(i);
            return;
        }
        case RECOMP_RUNTIME_UI_INPUT_RIGHT:
            if (l[g_left_line].action < 0) g_right = true;
            return;
        case RECOMP_RUNTIME_UI_INPUT_ACCEPT: if (!repeat) run_left(g_left_line); return;
        case RECOMP_RUNTIME_UI_INPUT_BACK:
            if (repeat) return;
            if (g_armed >= 0) g_armed = -1;
            else close_menu();
            return;
        case RECOMP_RUNTIME_UI_INPUT_LEFT: g_armed = -1; return;
        default: return;
        }
    }
    const RecompRuntimeUiItem *cur = recomp_runtime_ui_page_entry(g_ui, g_ui->row_index, nullptr, 0);
    if (cur && ctl_nav(cur, in)) return;
    if (replay_fight(cur)) {      // Left on the first page goes back, as a line without value
        if (in == RECOMP_RUNTIME_UI_INPUT_RIGHT) { replay_step(1); return; }
        if (in == RECOMP_RUNTIME_UI_INPUT_LEFT && replay_step(-1)) return;
    }
    const bool no_value = !cur || cur->type == RECOMP_RUNTIME_UI_ACTION;
    if (in == RECOMP_RUNTIME_UI_INPUT_BACK || (in == RECOMP_RUNTIME_UI_INPUT_LEFT && no_value)) {
        if (!repeat) leave_right();
        return;
    }
    if (in == RECOMP_RUNTIME_UI_INPUT_RIGHT && no_value) {
        if (!cur && !repeat) recomp_runtime_ui_enter_folder(g_ui, g_ui->row_index);
        return;
    }
    recomp_runtime_ui_handle_input(g_ui, (RecompRuntimeUiInput)in, 1, repeat);
}
void step_section(int delta) {
    if (ctl_busy()) return;
    if (!g_ui || !recomp_runtime_ui_is_open(g_ui) || g_ui->editing_text) return;
    const auto l = left_lines();
    std::vector<size_t> cats;
    size_t at = 0;
    for (const Line &x : l) if (!x.gap && x.action < 0) {
        if (x.section == g_ui->section_index) at = cats.size();
        cats.push_back(x.section);
    }
    if (cats.empty()) return;
    const bool on_action = !g_right && l[g_left_line].action >= 0;
    if (on_action) at = delta > 0 ? cats.size() - 1 : 0;    // from an action: the first or the last one
    const size_t next = cats[(at + cats.size() + (size_t)(delta + (int)cats.size())) % cats.size()];
    g_armed = -1;
    g_ui->status_frames = 0;
    show_section(next);
    g_left_line = line_of_section(next);
}

}  // namespace rui_psx

extern "C" const PsxMenuProvider *recomp_ui_psx_menu_provider(void) { return &rui_psx::g_provider; }
extern "C" void recomp_ui_psx_menu_set_hotkey_label(recomp_ui_psx_hotkey_label_fn fn) {
    rui_psx::g_hotkey_label = fn;
}
extern "C" void recomp_ui_psx_menu_input(int in) {
    std::lock_guard<std::mutex> lk(rui_psx::lock());
    rui_psx::input(in);
}

#endif  // RUI_PSX_HAS_MENU_HOST
