/* sfex_settings.cpp - ver sfex_settings.h
 *
 * Reemplaza config_loader.cpp de psxrecomp (4.000 lineas que leen game.toml,
 * settings.toml y la configuracion del traductor), host_enhancements.c y las paginas
 * de ajustes de su launcher. Lo propio de este juego ya no se lee de game.toml: es el
 * valor de fabrica de cada fila de kSettings, o esta en sfex_host.cpp. */
#include "sfex_settings.h"

#include "internal_resolution.h"
#include "psx_path_utf8.h"
#include "recomp_launcher.h"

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
    const char* choices;                /* separadas por comas */
    const char *page, *label, *heading, *help;      /* sin page: no sale en estas paginas */
};

const char kScales[] = "default,1x,2x,3x,4x,5x,6x,7x,8x,9x,10x,11x,12x,13x,14x,15x,16x,17x,18x,19x,20x,21x,22x,"
                       "23x,24x,25x,26x,27x,28x,29x,30x,31x,32x,native,720p,1080p,1440p,4k,5k,8k,display,auto";
const char kModes[] = "analog,digital,negcon,analog_hold";

/* En el orden en que se guardan y se ofrecen. */
const Setting kSettings[] = {
    {"video.renderer", "opengl", Choice, 0, 0, "software,opengl"},
    {"video.window_width", "0", Integer, 320, 7680},
    {"video.fullscreen", "0", Integer, 0, 2},
    /* En monitores de 120 Hz o mas, dejar que el vsync marque el ritmo hace que el juego corra al
     * doble: apagado, manda el reloj interno a 59.94 Hz. */
    {"video.vsync", "off", Choice, 0, 0, "off,on,adaptive,vrr"},
    {"video.low_latency_input", "true", Flag, 0, 0, "", "General", "Low latency input", "",
     "Reads the controller again right before each frame, so buttons answer sooner."},
    {"video.internal_resolution", "4x", Choice, 0, 0, kScales, "Display", "Internal resolution", "",
     "1x is native; 4x is used until you choose. Hardware and memory limits may reduce the effective scale."},
    {"video.antialiasing_mode", "fxaa", Choice, 0, 0, "off,fxaa,fxaa_hq", "Display", "Post-process antialiasing"},
    {"video.bloom", "0", Number, 0, 2, "", "Display", "Bloom strength (0-2)"},
    {"video.texture_lod", "mipmap", Choice, 0, 0, "off,mipmap", "Display", "Texture mipmaps"},
    {"video.anisotropic_filtering", "4", Integer, 1, 16, "", "Display", "Anisotropic filtering (1-16)"},
    {"video.dithering", "off", Choice, 0, 0, "off,on,fine", "Display", "Dithering"},
    {"video.crt_filter", "raw", Choice, 0, 0, "raw,crt,composite,trinitron", "Display", "Screen model", "CRT filter",
     "raw shows the picture unfiltered."},
    {"video.scanlines", "false", Flag, 0, 0, "", "Display", "Scanlines", "CRT filter"},
    {"video.scanline_strength", "0.5", Number, 0, 1, "", "Display", "Scanline strength (0-1)", "CRT filter"},
    {"video.antialiasing", "true", Flag, 0, 0, "", "Display", "Smooth scaling", "Image filtering"},
    {"video.texture_filtering", "stable", Choice, 0, 0, "nearest,bilinear,stable,xbr", "Display", "Texture filtering",
     "Image filtering",
     "Stable 3D filters recognized 3D geometry on OpenGL and keeps untracked UI nearest. Other backends use bilinear, including UI."},
    {"video.geometry_correction", "true", Flag, 0, 0, "", "PGXP", "PGXP vertex correction"},
    {"video.perspective_texturing", "true", Flag, 0, 0, "", "PGXP", "Perspective-correct textures"},
    {"audio.volume", "100", Integer, 0, 100},
    /* 60 ms: 50-60 en cola y sin cortes en peleas; en PCs potentes 40 tambien anda limpio. */
    {"audio.buffer_ms", "60", Integer, 30, 500, "", "General", "Audio buffer (milliseconds)"},
    {"runtime.port_log", "true", Flag, 0, 0, "", "General", "Save log (sfex_port.log)"},     /* lo lee sfex_log.c */
    {"hotkeys.rewind_pad", "0", Integer, 0, 1e9},
    {"hotkeys.save_state_menu_pad", "0", Integer, 0, 1e9},
    {"hotkeys.fast_forward_speed", "4", Number, 1, 5},
    {"hotkeys.fast_forward_mode", "hold", Choice, 0, 0, "hold,toggle"},
    {"hotkeys.fast_forward_pad", "0", Integer, 0, 1e9},
    {"hotkeys.fast_forward_toggle_pad", "0", Integer, 0, 1e9},
    {"disc.path", "", Text},
    {"memcard.card1", "", Text},
    {"memcard.card2", "", Text},
    {"memcard.enable1", "true", Flag},
    {"memcard.enable2", "true", Flag},
    /* El juego es de control digital: en modo analogo ignora todos los botones. */
    {"controller.p1_device", "keyboard", Text},
    {"controller.p1_mode", "digital", Choice, 0, 0, kModes},
    {"controller.p1_deadzone", "3277", Integer, 0, 32767},
    {"controller.p2_device", "none", Text},
    {"controller.p2_mode", "digital", Choice, 0, 0, kModes},
    {"controller.p2_deadzone", "3277", Integer, 0, 32767},
};
const char* const kPages[][2] = {{"General", "Startup and input preferences"},
                                 {"Display", "Advanced graphics"},
                                 {"PGXP", "PGXP preferences"}};
constexpr int kPageCount = 3;
const char kPackage[] = "psx.runtime.settings";     /* el nombre que espera src/menu */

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
        for (const std::string& c : split(s.choices)) if (c == value) return true;
        return false;
    }
    char* end = nullptr;
    const double n = std::strtod(value.c_str(), &end);
    return end != value.c_str() && !*end && std::isfinite(n) && n >= s.low && n <= s.high &&
           (s.kind != Integer || std::floor(n) == n);
}

/* Lo que escribian versiones anteriores. */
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
/* "texto", 'texto', true o 30; lo que sigue (un comentario) no cuenta. */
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

SfexSettings SfexSettings::load(const std::filesystem::path& file)
{
    SfexSettings out;
    std::ifstream in(file);
    std::string line, section;
    while (std::getline(in, line)) {
        line = trimmed(line);
        if (line.empty() || line[0] == '#') continue;
        if (line[0] == '[') { section = trimmed(line.substr(1, line.find(']') - 1)); continue; }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string id = section + "." + trimmed(line.substr(0, eq));
        out.set(id.c_str(), current(id, scalar(trimmed(line.substr(eq + 1)))));
    }
    return out;
}

/* Se escribe aparte y se cambia de una vez: un corte a medio guardar no pierde nada. */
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
    std::string text = psx_path::utf8(out);
#ifdef _WIN32
    for (char& c : text) if (c == '\\') c = '/';
#endif
    return text;
}

/* ---- las paginas del menu ------------------------------------------------------------------ */
namespace {

std::filesystem::path s_file;
SfexSettings s_values;
std::string s_error;
const RecompLauncherCModProvider* s_options;        /* las opciones del port, que van primero */

template <size_t N> void copy(char (&out)[N], const char* text) { std::snprintf(out, N, "%s", text ? text : ""); }
bool ours(const char* package) { return package && !std::strcmp(package, kPackage); }

int page_rows(const char* page)
{
    int n = 0;
    for (const Setting& s : kSettings) n += s.page && !std::strcmp(s.page, page);
    return n;
}
int menu_count(void* c) { return s_options->feature_count(c) + kPageCount; }
int menu_feature(void* c, int index, RecompLauncherCModFeature* out)
{
    const int page = index - s_options->feature_count(c);
    if (page < 0) return s_options->feature_get(c, index, out);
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
int menu_option(void* c, const char* package, const char* page, int index, RecompLauncherCModOption* out)
{
    if (!ours(package)) return s_options->feature_option_get(c, package, page, index, out);
    for (const Setting& s : kSettings) {
        if (!page || !out || !s.page || std::strcmp(s.page, page) || index-- != 0) continue;
        *out = {};
        copy(out->id, s.id);
        copy(out->label, s.label);
        copy(out->group, s.heading && *s.heading ? s.heading : s.page);
        copy(out->value, s_values.text(s.id).c_str());
        copy(out->description, s.help);
        out->type = s.kind == Flag ? RECOMP_MOD_OPTION_BOOLEAN : s.kind == Choice ? RECOMP_MOD_OPTION_CHOICE
                  : s.kind == Integer ? RECOMP_MOD_OPTION_INTEGER : RECOMP_MOD_OPTION_TEXT;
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
int menu_choice(void* c, const char* package, const char* page, const char* id, int index, RecompLauncherCModChoice* out)
{
    if (!ours(package)) return s_options->feature_choice_get(c, package, page, id, index, out);
    const Setting* s = setting(id);
    if (!s || s->kind != Choice || !out || index < 0) return 0;
    const auto list = split(s->choices);
    if ((size_t)index >= list.size()) return 0;
    const std::string& value = list[(size_t)index];
    const char* label = value.c_str();
    if (!std::strcmp(id, "video.internal_resolution")) {
        if (value == "default") label = "Game default";
        for (const auto& preset : k_psx_ir_presets) if (value == preset.id) label = preset.label;
    } else if (!std::strcmp(id, "video.texture_filtering")) {
        label = value == "nearest" ? "Nearest" : value == "bilinear" ? "Bilinear"
              : value == "stable" ? "Stable 3D (OpenGL)" : "xBR";
    }
    *out = {};
    copy(out->value, value.c_str());
    copy(out->label, label);
    return 1;
}
int menu_set(void* c, const char* package, const char* page, const char* id, const char* value)
{
    const int done = sfex_settings_menu_set(package, id, value);
    return done >= 0 ? done : s_options->feature_set_option(c, package, page, id, value);
}
int menu_enable(void* c, const char* package, const char* id, int on)
{
    return ours(package) ? on != 0 : s_options->feature_enable(c, package, id, on);
}
const char* menu_error(void* c) { return s_error.empty() ? s_options->last_error(c) : s_error.c_str(); }

}  // namespace

const RecompLauncherCModProvider* sfex_settings_menu(const std::filesystem::path& file,
                                                     const RecompLauncherCModProvider* options)
{
    static RecompLauncherCModProvider provider;
    s_file = file;
    s_values = SfexSettings::load(file);
    s_options = options;
    provider = *options;
    provider.feature_count = menu_count;
    provider.feature_get = menu_feature;
    provider.feature_option_get = menu_option;
    provider.feature_choice_get = menu_choice;
    provider.feature_set_option = menu_set;
    provider.feature_enable = menu_enable;
    provider.last_error = menu_error;
    return &provider;
}

int sfex_settings_menu_set(const char* package, const char* id, const char* value)
{
    s_error.clear();
    if (!ours(package)) return -1;
    SfexSettings now = SfexSettings::load(s_file);      /* pudo cambiar por otra parte del menu */
    if (!value || !now.set(id, value)) { s_error = "That setting value is not valid."; return 0; }
    if (!now.save(s_file)) { s_error = "Could not save settings.toml."; return 0; }
    s_values = now;
    return 1;
}
