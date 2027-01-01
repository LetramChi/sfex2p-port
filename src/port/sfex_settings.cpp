/* sfex_settings.cpp - see sfex_settings.h
 *
 * It replaces psxrecomp's config_loader.cpp (4,000 lines that read game.toml,
 * settings.toml and the translator's configuration), host_enhancements.c and the settings
 * pages of its launcher. What belongs to this game is no longer read from game.toml: it is the
 * default value of each row of kSettings, or it is in sfex_host.cpp. */
#include "sfex_settings.h"

#include "sfex_card.h"
#include "sfex_window.h"
#include "sfex_path.h"
#include "../menu/menu_data.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <vector>

namespace {

enum Kind { Flag, Integer, Number, Choice, Text };
struct Setting {
    const char *id, *def;
    Kind kind;
    double low, high;
    const char* choices;                /* separated by commas; "value=Text" if something else is shown */
    const char *page, *label, *heading, *help;      /* without a page: not on these pages */
};

const char kScales[] = "default,1x,2x,3x,4x,5x,6x,7x,8x,9x,10x,11x,12x,13x,14x,15x,16x,17x,18x,19x,20x,21x,22x,"
                       "23x,24x,25x,26x,27x,28x,29x,30x,31x,32x,native,720p,1080p,1440p,4k,5k,8k,display,auto";

/* In the order in which they are saved and offered. */
const Setting kSettings[] = {
    {"video.renderer", "opengl", Choice, 0, 0, "software,opengl"},
    {"video.window_width", "0", Integer, 320, 7680},
    {"video.fullscreen", "0", Integer, 0, 2},
    /* On monitors of 120 Hz or more, letting vsync set the pace makes the game run at
     * double speed: off, the internal clock rules at 59.94 Hz. */
    {"video.vsync", "off", Choice, 0, 0, "off,on,adaptive,vrr"},
    {"video.low_latency_input", "true", Flag, 0, 0, "", "System", "Low latency input", "",
     "Reads the controller as late as possible and shows each frame as soon as it is ready."},
    {"video.internal_resolution", "4x", Choice, 0, 0, kScales, "Display", "Internal resolution", "",
     "1x is native; 4x is used until you choose. Hardware and memory limits may reduce the effective scale."},
    /* sfex_card.h. Outside Windows it is not offered. */
#ifdef _WIN32
    {"video.gpu", "auto", Choice, 0, 0, "auto=Auto,integrated=Integrated (saves battery),dedicated=Dedicated (performance)", "System", "Graphics card", "",
     "For laptops with two graphics cards. Auto lets Windows choose. It changes when you close the game and open it again."},
#else
    {"video.gpu", "auto", Choice, 0, 0, "auto,integrated,dedicated"},
#endif
    {"video.texture_filtering", "stable", Choice, 0, 0, "nearest=Sharp,stable=Smooth 3D,bilinear=Smooth,xbr=xBR", "Display", "Texture filter", "",
     "Sharp is the console's look. Smooth 3D leaves texts and drawings sharp. xBR rounds the edges of the pixels."},
    {"video.geometry_correction", "true", Flag, 0, 0, "", "Display", "3D correction", "",
     "The 3D does not tremble and its textures are not bent, as they are on the console."},
    {"video.antialiasing_mode", "fxaa", Choice, 0, 0, "off=Off,fxaa=FXAA,fxaa_hq=FXAA high quality", "Display", "Antialiasing", "",
     "Smooths the jagged edges of the finished picture."},
    {"video.screen", "off", Choice, 0, 0, "off=Off,light=Light scanlines,scanlines=Scanlines,strong=Strong scanlines,crt=CRT TV", "Display",
     "Screen filter", "", "Dark lines between those of the picture, as on an old TV. CRT TV adds its coloured dots. F6 turns it on and off."},
    {"video.texture_detail", "standard", Choice, 0, 0, "off=Console,standard=Standard,high=High", "Display", "Distant textures", "",
     "Floors and walls seen from the side or from far away: Console shimmers, High is the cleanest."},
    {"video.dithering", "off", Choice, 0, 0, "off=Off,on=Console,fine=Fine", "Display", "Dithering", "",
     "The console's pattern of dots. Off shows all the colours; Fine makes the dots smaller."},
    {"video.antialiasing", "true", Flag, 0, 0, "", "Display", "Smooth scaling", "",
     "How the picture is fitted to the window: smooth, or with hard pixels."},
    {"video.bloom", "0", Choice, 0, 0, "0=Off,0.5=Low,1=Medium,2=High", "Display", "Glow", "", "Light around flashes and fire."},
    {"audio.volume", "100", Integer, 0, 100},
    /* 60 ms: 50-60 queued and no cuts in fights; on powerful PCs 40 is clean too. */
    {"audio.buffer_ms", "60", Choice, 0, 0, "30=30 ms,40=40 ms,60=60 ms,80=80 ms,120=120 ms,180=180 ms", "System", "Audio buffer", "",
     "Shorter is less delay in the sound. If it crackles, a longer one."},
    {"runtime.port_log", "true", Flag, 0, 0, "", "System", "Save log", "",
     "What happens in the game is written in sfex_port.log, to send it if something fails. It changes the next time the game opens."},   /* sfex_log.c reads it */
#ifdef _WIN32
    {"updates.check", "true", Flag, 0, 0, "", "System", "Tell about new versions", "",
     "When the game opens, it asks GitHub if there is a newer version. It only tells: nothing is downloaded."},     /* sfex_update.c */
#else
    {"updates.check", "true", Flag},
#endif
    {"hotkeys.save_state_menu_pad", "0", Integer, 0, 1e9},
    {"hotkeys.fast_forward_speed", "4", Number, 1, 5},
    {"hotkeys.fast_forward_mode", "hold", Choice, 0, 0, "hold,toggle"},
    {"hotkeys.fast_forward_pad", "0", Integer, 0, 1e9},
    {"hotkeys.fast_forward_toggle_pad", "0", Integer, 0, 1e9},
    {"netplay.name", "Player", Text},
    {"netplay.delay", "-1", Integer, -1, 8},                 /* -1: by the ping */
    {"netplay.rollback", "6", Integer, 1, 8},
    {"netplay.set", "0", Integer, 0, 3},                    /* 0 no set, FT3, FT5, FT10 */
    {"netplay.open_port", "true", Flag},                     /* asking the router to open the port */
    {"disc.path", "", Text},
    {"memcard.card1", "", Text},
    {"memcard.card2", "", Text},
    {"controller.p1_device", "keyboard", Text},
    {"controller.p1_deadzone", "3277", Integer, 0, 32767},
    {"controller.p2_device", "none", Text},
    {"controller.p2_deadzone", "3277", Integer, 0, 32767},
};
const char* const kPages[][2] = {{"Display", "Picture"}, {"System", "The program"}};
constexpr int kPageCount = 2;
const char kPackage[] = "psx.runtime.settings";     /* the name src/menu expects */

const Setting* setting(const char* id)
{
    for (const Setting& s : kSettings) if (id && !std::strcmp(s.id, id)) return &s;
    return nullptr;
}

std::vector<std::string> split(const char* list)
{
    std::vector<std::string> out(1);
    for (; list && *list; ++list) if (*list == ',') out.emplace_back(); else out.back() += *list;
    return out;
}

bool valid(const Setting& s, const std::string& value)
{
    if (value.size() >= 1024 || value.find_first_of("\r\n") != std::string::npos) return false;
    if (s.kind == Flag) return value == "true" || value == "false";
    if (s.kind == Text) return !value.empty();
    if (s.kind == Choice) {
        for (const std::string& c : split(s.choices)) if (c.substr(0, c.find('=')) == value) return true;
        return false;
    }
    char* end = nullptr;
    const double n = std::strtod(value.c_str(), &end);
    return end != value.c_str() && !*end && std::isfinite(n) && n >= s.low && n <= s.high &&
           (s.kind != Integer || std::floor(n) == n);
}

/* What earlier versions wrote. */
std::string current(const std::string& id, const std::string& value)
{
    if (id == "video.vsync") return value == "immediate" ? "off" : value == "vsync" ? "on" : value;
    if (id == "video.renderer" && value == "vulkan") return "opengl";
    if (id == "video.fullscreen") return value == "true" ? "1" : value == "false" ? "0" : value;
    return value;
}

std::string trimmed(const std::string& v)
{
    const size_t a = v.find_first_not_of(" \t\r"), b = v.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
}
/* "text", 'text', true or 30; what follows (a comment) does not count. */
std::string scalar(const std::string& v)
{
    if (v.empty() || (v[0] != '"' && v[0] != '\'')) return trimmed(v.substr(0, v.find('#')));
    std::string out;
    for (size_t i = 1; i < v.size() && v[i] != v[0]; i++) {
        if (v[0] == '"' && v[i] == '\\' && i + 1 < v.size()) i++;
        out += v[i];
    }
    return out;
}
std::string quoted(const std::string& v)
{
    std::string out = "\"";
    for (char c : v) { if (c == '"' || c == '\\') out += '\\'; out += c; }
    return out + '"';
}

}  // namespace

/* They used to be any number: the closest of the ones there are now. */
static std::string nearest(const Setting& s, const std::string& value)
{
    const double want = std::strtod(value.c_str(), nullptr);
    std::string best = s.def;
    double far = 1e9;
    for (const std::string& c : split(s.choices)) {
        const double d = std::fabs(std::strtod(c.c_str(), nullptr) - want);
        if (d < far) { far = d; best = c.substr(0, c.find('=')); }
    }
    return best;
}

SfexSettings SfexSettings::load(const std::filesystem::path& file)
{
    SfexSettings out;
    std::ifstream in(file);
    std::string line, section;
    bool lines = false;
    double strength = 0.5;
    while (std::getline(in, line)) {
        line = trimmed(line);
        if (line.empty() || line[0] == '#') continue;
        if (line[0] == '[') { section = trimmed(line.substr(1, line.find(']') - 1)); continue; }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string id = section + "." + trimmed(line.substr(0, eq));
        const std::string value = scalar(trimmed(line.substr(eq + 1)));
        if (id == "video.scanlines" && value == "true") lines = true;
        else if (id == "video.scanline_strength") strength = std::strtod(value.c_str(), nullptr);
        else if (id == "video.anisotropic_filtering" && !out.has("video.texture_detail"))
            out.set("video.texture_detail", std::atoi(value.c_str()) > 4 ? "high" : "standard");
        else if (id == "video.texture_lod" && value == "off") out.set("video.texture_detail", "off");
        else if (id == "audio.buffer_ms" || id == "video.bloom") out.set(id.c_str(), nearest(*setting(id.c_str()), value));
        else out.set(id.c_str(), current(id, value));
    }
    /* The scanlines were two settings. */
    if (lines && !out.has("video.screen")) out.set("video.screen", strength < 0.4 ? "light" : strength > 0.6 ? "strong" : "scanlines");
    return out;
}

/* Written apart and swapped in one go: a cut while saving loses nothing. */
bool SfexSettings::save(const std::filesystem::path& file) const
{
    std::filesystem::path temp = file;
    temp += ".tmp";
    std::string section;
    {
        std::ofstream out(temp, std::ios::trunc);
        out << "# Street Fighter EX2 Plus: your settings, saved by the F1 menu. Safe to edit by hand.\n";
        for (const Setting& s : kSettings) {
            const auto it = chosen_.find(s.id);
            if (it == chosen_.end()) continue;
            const char* const dot = std::strchr(s.id, '.');
            const std::string in(s.id, dot);
            if (in != section) { section = in; out << "\n[" << section << "]\n"; }
            out << dot + 1 << " = " << (s.kind == Choice || s.kind == Text ? quoted(it->second) : it->second) << "\n";
        }
        out.close();
        if (!out) return false;
    }
    std::error_code ec;
    std::filesystem::rename(temp, file, ec);
    return !ec;
}

std::string SfexSettings::text(const char* id) const
{
    const auto it = chosen_.find(id);
    if (it != chosen_.end()) return it->second;
    const Setting* s = setting(id);
    return s ? s->def : "";
}
double SfexSettings::real(const char* id) const { return std::strtod(text(id).c_str(), nullptr); }
int    SfexSettings::number(const char* id) const { return (int)real(id); }
bool   SfexSettings::set(const char* id, const std::string& value)
{
    const Setting* s = setting(id);
    if (!s || !valid(*s, value)) return false;
    chosen_[id] = value;
    return true;
}

std::string sfex_settings_path(const std::filesystem::path& path, const std::filesystem::path& folder)
{
    std::error_code ec, ec2;
    std::filesystem::path out = path;
    if (path.is_absolute()) {
        const auto full = std::filesystem::weakly_canonical(path, ec), base = std::filesystem::weakly_canonical(folder, ec2);
        const auto inside = ec || ec2 ? std::filesystem::path() : full.lexically_relative(base);
        if (!inside.empty() && *inside.begin() != "..") out = inside;
    }
    std::string text = path_utf8(out);
#ifdef _WIN32
    for (char& c : text) if (c == '\\') c = '/';
#endif
    return text;
}

/* ---- the menu's pages --------------------------------------------------------------------- */
namespace {

std::filesystem::path s_file;
SfexSettings s_values;
const MenuPages* s_options;        /* the port's options, which go first */

template <size_t N> void copy(char (&out)[N], const char* text) { std::snprintf(out, N, "%s", text ? text : ""); }
bool ours(const char* package) { return package && !std::strcmp(package, kPackage); }

int page_rows(const char* page)
{
    int n = 0;
    for (const Setting& s : kSettings) n += s.page && !std::strcmp(s.page, page);
    return n;
}
int menu_count(void) { return s_options->count() + kPageCount; }
int menu_feature(int index, MenuFeature* out)
{
    const int page = index - s_options->count();
    if (page < 0) return s_options->feature(index, out);
    if (!out || page >= kPageCount) return 0;
    *out = {};
    copy(out->package_id, kPackage);
    copy(out->id, kPages[page][0]);
    copy(out->group, kPages[page][0]);
    copy(out->name, kPages[page][1]);
    out->enabled = 1;
    out->option_count = page_rows(kPages[page][0]);
    return 1;
}
int menu_option(const char* package, const char* page, int index, MenuOption* out)
{
    if (!ours(package)) return s_options->option(package, page, index, out);
    for (const Setting& s : kSettings) {
        if (!page || !out || !s.page || std::strcmp(s.page, page) || index-- != 0) continue;
        *out = {};
        copy(out->id, s.id);
        copy(out->label, s.label);
        copy(out->group, s.heading && *s.heading ? s.heading : s.page);
        copy(out->value, s_values.text(s.id).c_str());
        copy(out->description, s.help);
        out->type = s.kind == Flag ? MENU_BOOLEAN : s.kind == Choice ? MENU_CHOICE
                  : s.kind == Integer ? MENU_INTEGER : MENU_TEXT;
        if (s.kind == Choice) out->choice_count = (int)split(s.choices).size();
        if (s.kind == Integer) {
            out->min_value = (int64_t)s.low;
            out->max_value = (int64_t)s.high;
            out->step = 1;
        }
        return 1;
    }
    return 0;
}
int menu_choice(const char* package, const char* page, const char* id, int index, MenuChoice* out)
{
    if (!ours(package)) return s_options->choice(package, page, id, index, out);
    const Setting* s = setting(id);
    if (!s || s->kind != Choice || !out || index < 0) return 0;
    const auto list = split(s->choices);
    if ((size_t)index >= list.size()) return 0;
    const std::string& both = list[(size_t)index];
    const std::string value = both.substr(0, both.find('='));
    const char* label = both.c_str() + (value.size() < both.size() ? value.size() + 1 : 0);
    if (!std::strcmp(id, "video.internal_resolution")) {
        if (value == "default") label = "Game default";
        for (const auto& preset : k_psx_ir_presets) if (value == preset.id) label = preset.label;
    }
    *out = {};
    copy(out->value, value.c_str());
    copy(out->label, label);
    return 1;
}

}  // namespace

const MenuPages* sfex_settings_menu(const std::filesystem::path& file, const MenuPages* options)
{
    static const MenuPages pages = { menu_count, menu_feature, menu_option, menu_choice };
    s_file = file;
    s_values = SfexSettings::load(file);
    s_options = options;
    return &pages;
}

/* For the menu: a setting that is not on those pages. Valid until the next call. */
extern "C" const char* sfex_setting_text(const char* id)
{
    static std::string text;
    text = s_values.text(id);
    return text.c_str();
}

int sfex_settings_menu_set(const char* package, const char* id, const char* value)
{
    if (!ours(package)) return -1;
    SfexSettings now = SfexSettings::load(s_file);      /* another part of the menu may have changed it */
    if (!value || !now.set(id, value)) return 0;
    if (!now.save(s_file)) return 0;
    if (!std::strcmp(id, "video.gpu")) sfex_card_set(value);
    s_values = now;
    return 1;
}
