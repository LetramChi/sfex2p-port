/* sfex_options.cpp - las opciones del port y sus enganches con el juego.
 *
 * Reemplaza mod_runtime.cpp, mod_packages.cpp, iso_reader_c.cpp y la biblioteca
 * recomp-mod-core de psxrecomp (12.000 lineas para instalar, comprobar y mezclar paquetes de
 * mods) con lo que este port usa: una lista fija de funciones, lo que el jugador
 * eligio y a quien avisar.
 *
 *  - kFeatures es la lista, en el orden en que se activan. El orden importa: las
 *    repeticiones grabadas dependen de el.
 *  - Lo elegido se guarda en mods/state.toml, el mismo archivo y formato de antes.
 *  - Cada funcion se engancha con los psx_mod_register_* de mod_plugins.h, desde su
 *    propio archivo (sfex_port.c, sfex_blood.c...).
 *  - Lo que rige en la partida (`run`) se fija al arrancar; el menu cambia lo elegido
 *    (`pick`) y, si la funcion lo admite, tambien lo que rige. */
#include "sfex_rollback.h"
#ifdef _WIN32
#include <windows.h>
#endif
#include "sfex_cpu.h"
#include "sfex_image.h"
#include "sfex_log.h"
#include "sfex_game.h"
#include "sfex_options.h"
#include "sfex_path.h"
#include "sfex_wide.h"
#include "../menu/menu_data.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

extern "C" {
int      sfex_game_started(void);
uint8_t  psx_read_byte(uint32_t);
uint16_t psx_read_half(uint32_t);
uint32_t psx_read_word(uint32_t);
void     psx_host_write_byte(uint32_t, uint8_t);
void     psx_host_write_half(uint32_t, uint16_t);
void     psx_host_write_word(uint32_t, uint32_t);
void     dirty_ram_mark_executable_range(uint32_t phys, uint32_t len);
uint32_t g_psx_mod_function_entry_hooks, g_psx_mod_instruction_hooks;
}

namespace {

const char kPackage[] = "sfex.port";

/* ---- la lista ------------------------------------------------------------------- */
struct Choice { const char *value, *label; };
struct Option {
    const char *id, *def;
    const char *label, *help;           /* sin label: fija, no se ofrece */
    std::vector<Choice> choices;        /* vacia: si / no */
    std::string pick, run;
    bool chosen = false;                /* lo eligio el jugador */
};
struct Feature {
    const char *id;
    bool def, fixed;                    /* fixed: viene de fabrica, sin interruptor */
    const char *name, *help;
    std::vector<const char*> plugins;
    std::vector<Option> options;
    std::string artwork;                /* solo wide-overlay: imagen propia de los lados */
    bool pick = false, run = false, chosen = false;
};

const std::vector<Choice> kOnOff = {{"on", "On"}, {"off", "Off"}};

std::vector<Choice> stages()
{
    static char text[19][2][12];
    std::vector<Choice> list = {{"original", "Original"}, {"random", "Random"}};
    for (int i = 0; i < 19; i++) {
        std::snprintf(text[i][0], sizeof text[i][0], "%d", i + 1);
        std::snprintf(text[i][1], sizeof text[i][1], "Stage %d", i + 1);
        list.push_back({text[i][0], text[i][1]});
    }
    return list;
}

std::vector<Feature>& features()
{
    static std::vector<Feature> list = {
        {"exit-dialog", true, true, "", "", {"sfex.exit-dialog"}, {}},
        {"menu-button", true, false, "Menu button",
         "What opens the menu from a controller, besides the PS / Guide button (always). F1 opens it from the keyboard.",
         {"sfex.menu-button"},
         {{"button", "select-start", "Menu button",
           "What opens this menu from a controller, besides the PS / Guide button (always). With SELECT + START, each one alone still reaches the game.",
           {{"guide", "PS / Guide only"}, {"select-start", "SELECT + START"}, {"hold-select", "Hold SELECT"}}}}},
        {"no-loading", true, true, "", "", {"sfex.no-loading"}, {}},
        {"unlock-all", true, false, "Everything unlocked",
         "All characters (Hayate included), Maniac Mode and every extra are available from the start, whatever your save holds. Turn it Off to unlock them by playing. In netplay it is always on, for both players.",
         {"sfex.unlock-all"}, {}},
        {"blood", true, true, "", "", {"sfex.blood"}, {}},
        {"jp-voice", true, true, "", "", {"sfex.jp-voice"}, {}},
        {"jp-stage", true, true, "", "", {"sfex.jp-stage"}, {}},
        {"shadow-clones", true, true, "", "", {"sfex.shadow-clones"}, {}},
        {"auto-save", true, true, "", "", {"sfex.auto-save", "sfex.director-saves"}, {}},
        {"secret-challengers", false, false, "Secret challengers always",
         "Arcade only. Shadowgeist and Kairi always challenge you after your 2nd and 3rd wins, and Bison II appears after beating Bison, as if you had met the game's conditions (no lost rounds, special finishes...). Losing to a challenger or continuing cancels them, as in the original. In netplay it is always off.",
         {"sfex.secret-challengers"}, {}},
        {"wide-overlay", true, false, "16:9 window with overlay",
         "Widens the window to 16:9 keeping the game in its original 4:3 shape, with original side artwork and P1 / P2 panels (input history). Choose 4:3 for the classic window (no side panels; the frame meter and the hits and damage line stay). Changing the window applies after Restart game. Button style: Arcade shows LP MP HP LK MK HK (factory button layout), Console shows the PS1 symbols.",
         {"sfex.wide-overlay"},
         {{"layout", "16:9", "Shape", "16:9 has the input history and the art at the sides. 4:3 is only the game.", {{"16:9", "16:9 with side panels"}, {"4:3", "4:3 classic"}}},
          {"input-history", "on", "Input history", "", kOnOff},
          {"buttons", "arcade", "Button style", "", {{"arcade", "Arcade"}, {"console", "Console"}}},
          {"frame-meter", "off", "Frame meter",
           "What each player does, a cell a frame: green startup, red active, blue recovery, yellow hit, orange guard. Each player's last move in numbers, 3(4)2 when it hits in parts, and at the right the advantage. Hit stop is not counted.",
           {{"off", "Off"}, {"on", "On"}}},
          /* El id y los valores son de cuando habia una franja negra abajo: respetan lo guardado. */
          {"bottom-band", "info", "Hits and damage",
           "Hits, damage and percentage of each player's last combo, at the bottom of the picture.",
           {{"empty", "Off"}, {"info", "On"}}}}},
        {"dummy-record", true, true, "Practice: record dummy",
         "In Practice with PARTNER ACTION set to HUMAN: L3 (or F4) records the dummy with your controller, press again to stop; R3 (or F2) plays it back. Directions follow the side the dummy is on.",
         {"sfex.dummy-record"},
         {{"mode", "off", "Practice: record dummy",
           "In Practice with PARTNER ACTION set to HUMAN: L3 (or F4) records the dummy with your controller, press again to stop; R3 (or F2) plays it back, once or in a loop. Directions follow the side the dummy is on.",
           {{"off", "Off"}, {"once", "Play once"}, {"loop", "Loop"}}},
          {"length", "30", "Max recording", "Longest recording; L3 (or F4) stops it earlier.",
           {{"15", "15 s"}, {"30", "30 s"}, {"60", "60 s"}}}}},
        {"practice-stage", true, false, "Practice stage",
         "Stage used in Practice instead of the plain black one. The numbers are the ones in Director's stage select (Camera Edit). Random: a different one each time. Applies the next time you enter Practice.",
         {"sfex.practice-stage"}, {{"stage", "original", "Practice stage", "", stages()}}},
        {"image-position", true, true, "", "", {"sfex.image-position"},
         {{"full", "true", nullptr, "", {}}, {"arcade-shape", "true", nullptr, "", {}}}},
        {"notifications", true, true, "Notifications",
         "The short messages at the top left (Replay saved, Speed 2x, State saved...). Important only keeps the ones about something that went wrong: a replay out of sync, something that could not be saved or played.",
         {"sfex.notifications"},
         {{"show", "all", "Notifications", "", {{"all", "All"}, {"important", "Important only"}, {"none", "None"}}},
          {"loading", "true", nullptr, "", {}}}},
        {"fight-replays", true, true, "Replays",
         "Every fight you play (Arcade, Versus, Practice, Bonus VS Bison II, Director) is saved by itself with both players' buttons, in saves/replays next to the game; the last 50 are kept. Pick one below to watch it: at the end, or with Stop replay, you are back where you were.",
         {"sfex.fight-replays"},
         {{"save", "false", "Save replays",
           "Records every fight you play (Arcade, Versus, Practice, Bonus VS Bison II, Director) from the next one on, in saves/replays next to the game; the last 50 are kept. The ones already saved can be watched below even while this is Off.",
           {}}}},
    };
    return list;
}

Feature* feature(const char* package, const char* id)
{
    if (!package || !id || std::strcmp(package, kPackage)) return nullptr;
    for (Feature& f : features()) if (!std::strcmp(f.id, id)) return &f;
    return nullptr;
}
Option* option(Feature* f, const char* id)
{
    if (f && id) for (Option& o : f->options) if (!std::strcmp(o.id, id)) return &o;
    return nullptr;
}
bool valid(const Option& o, const std::string& value)
{
    if (o.choices.empty()) return value == "true" || value == "false";
    return std::any_of(o.choices.begin(), o.choices.end(), [&](const Choice& c) { return value == c.value; });
}
/* Lo que se ofrece en el menu. */
std::vector<Option*> offered(Feature& f)
{
    std::vector<Option*> list;
    for (Option& o : f.options) if (o.label) list.push_back(&o);
    return list;
}
bool listed(Feature& f) { return !f.fixed || !offered(f).empty(); }

/* ---- mods/state.toml -------------------------------------------------------------- */
std::filesystem::path s_root;
std::string s_error;

std::string quoted(const std::string& v)
{
    std::string out = "\"";
    for (char c : v) { if (c == '"' || c == '\\') out += '\\'; out += c; }
    return out + '"';
}
std::string trimmed(const std::string& v)
{
    const size_t a = v.find_first_not_of(" \t\r"), b = v.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
}
/* "texto", 'texto', true o 30; lo que sigue (un comentario) no cuenta. */
std::string scalar(const std::string& v)
{
    if (v.empty()) return v;
    if (v[0] != '"' && v[0] != '\'') return trimmed(v.substr(0, v.find('#')));
    std::string out;
    for (size_t i = 1; i < v.size() && v[i] != v[0]; i++) {
        if (v[0] == '"' && v[i] == '\\' && i + 1 < v.size()) i++;
        out += v[i];
    }
    return out;
}

void load()
{
    for (Feature& f : features()) {
        f.pick = f.def;
        f.chosen = false;
        f.artwork.clear();
        for (Option& o : f.options) { o.pick = o.def; o.chosen = false; }
    }
    std::ifstream in(s_root / "state.toml");
    std::string line, package, id, enabled;
    int part = 0;                       /* 1 [[feature]], 2 sus valores, 3 sus archivos */
    Feature* f = nullptr;
    auto resolve = [&] {
        f = feature(package.c_str(), id.c_str());
        if (f && !f->fixed && !enabled.empty()) { f->pick = enabled == "true"; f->chosen = true; }
    };
    while (std::getline(in, line)) {
        line = trimmed(line);
        if (line.empty() || line[0] == '#') continue;
        if (line[0] == '[') {
            if (part == 1) resolve();
            if (line.rfind("[[feature]]", 0) == 0) { part = 1; f = nullptr; package.clear(); id.clear(); enabled.clear(); }
            else part = line.rfind("[feature.values]", 0) == 0 ? 2 : line.rfind("[feature.resources]", 0) == 0 ? 3 : 0;
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = scalar(trimmed(line.substr(0, eq))), value = scalar(trimmed(line.substr(eq + 1)));
        if (part == 1) {
            if (key == "package_id") package = value;
            if (key == "id") id = value;
            if (key == "enabled") enabled = value;
        } else if (part == 2) {
            Option* o = option(f, key.c_str());
            if (o && o->label && valid(*o, value)) { o->pick = value; o->chosen = true; }
        } else if (part == 3 && f && key == "artwork") f->artwork = value;
    }
    if (part == 1) resolve();
}

bool save()
{
    std::error_code ec;
    std::filesystem::create_directories(s_root, ec);
    const auto temp = s_root / "state.toml.tmp", path = s_root / "state.toml";
    {
        std::ofstream out(temp, std::ios::trunc);
        out << "format_version = 2\n\n[[package]]\nid = " << quoted(kPackage) << "\nversion = \"1.0.0\"\n";
        for (const Feature& f : features()) {
            bool values = false;
            for (const Option& o : f.options) values |= o.chosen;
            if (!f.chosen && !values && f.artwork.empty()) continue;
            out << "\n[[feature]]\npackage_id = " << quoted(kPackage) << "\nid = " << quoted(f.id)
                << "\nenabled = " << (f.pick ? "true" : "false") << "\n";
            if (values) {
                out << "[feature.values]\n";
                for (const Option& o : f.options) if (o.chosen) out << o.id << " = " << quoted(o.pick) << "\n";
            }
            if (!f.artwork.empty()) out << "[feature.resources]\nartwork = " << quoted(f.artwork) << "\n";
        }
        out.close();
        if (!out) { s_error = "Could not write " + path_utf8(temp); return false; }
    }
    std::filesystem::rename(temp, path, ec);
    if (ec) { std::filesystem::remove(path, ec); ec.clear(); std::filesystem::rename(temp, path, ec); }
    if (ec) { s_error = "Could not write " + path_utf8(path); return false; }
    s_error.clear();
    return true;
}

int set_enabled(const char* package, const char* id, int on)
{
    Feature* f = feature(package, id);
    if (!f || f->fixed) { s_error = "This is part of the game"; return 0; }
    f->pick = on != 0;
    f->chosen = true;
    return save();
}
int set_option(const char* package, const char* id, const char* name, const char* value)
{
    Option* o = option(feature(package, id), name);
    if (!o || !o->label || !value || !valid(*o, value)) { s_error = "That value is not valid"; return 0; }
    o->pick = value;
    o->chosen = true;
    return save();
}

/* ---- quien se engancho ------------------------------------------------------------- */
struct Plugin {
    std::string id;
    void (*activate)(void) = nullptr;
    void (*vblank)(void) = nullptr;
    bool host = false;              // lo de cada cuadro no toca el juego: no se repite
    void (*reset)(void) = nullptr;
    void (*state_loaded)(void) = nullptr;
    PSXModOptionChangedCallback changed = nullptr;
    Feature* owner = nullptr;
};
struct Hook {
    uint32_t key, expected;             /* expected: solo en instrucciones */
    PSXModFunctionEntryCallback call;
    const char* id;
    Plugin* plugin;
};
std::deque<Plugin>& registered() { static std::deque<Plugin> list; return list; }   /* no mueve lo ya guardado */
std::vector<Hook>& entries()      { static std::vector<Hook> list; return list; }
std::vector<Hook>& instructions() { static std::vector<Hook> list; return list; }

std::vector<Plugin*> s_active;          /* en orden de activacion */
std::vector<Hook> s_entries, s_instructions;    /* los de las funciones activas, por direccion */
bool s_ready;                           /* las opciones de esta partida estan fijadas */

Plugin* plugin(const char* id)
{
    for (Plugin& p : registered()) if (p.id == id) return &p;
    registered().push_back({});
    registered().back().id = id;
    return &registered().back();
}

/* Funciones del juego que hace otra nuestra. */
struct Replacement { uint32_t key; PSXModFunctionReplacement call; };
std::vector<Replacement> s_replacements;
uint32_t s_replacing;

/* A quien se esta llamando. El juego puede saltar fuera de una llamada (cambio de tarea,
 * longjmp): sfex_irq.c y sfex_threads.c guardan y reponen esto, asi que no puede depender de
 * destructores. */
struct { const Plugin* plugin; CPUState* cpu; unsigned depth; bool finished; } s_call;

template <class F> bool invoke(const Plugin* p, CPUState* cpu, bool entry, F call)
{
    const auto before = s_call;
    s_call.plugin = p;
    s_call.cpu = cpu;
    s_call.finished = false;
    if (entry) ++s_call.depth;
    const bool result = call();
    s_call = before;
    return result;
}

uint32_t key_of(uint32_t address) { return address & 0x1FFFFFFFu; }
const Hook* first_hook(const std::vector<Hook>& list, uint32_t key)
{
    const auto it = std::lower_bound(list.begin(), list.end(), key, [](const Hook& h, uint32_t k) { return h.key < k; });
    return it == list.end() ? nullptr : &*it;
}
void bind_hooks(const std::vector<Hook>& from, std::vector<Hook>& to)
{
    to.clear();
    for (Plugin* p : s_active)
        for (Hook h : from) if (p->id == h.id) { h.plugin = p; to.push_back(h); }
    std::stable_sort(to.begin(), to.end(), [](const Hook& a, const Hook& b) { return a.key < b.key; });
}

/* ---- menu --------------------------------------------------------------------------- */
template <size_t N> void copy(char (&out)[N], const std::string& text) { std::snprintf(out, N, "%s", text.c_str()); }

Feature* listed_at(int index)
{
    for (Feature& f : features()) if (listed(f) && index-- == 0) return &f;
    return nullptr;
}
int menu_count(void)
{
    int n = 0;
    for (Feature& f : features()) n += listed(f);
    return n;
}
int menu_feature(int index, MenuFeature* out)
{
    Feature* f = listed_at(index);
    if (!f || !out) return 0;
    *out = {};
    copy(out->id, f->id);
    copy(out->package_id, kPackage);
    copy(out->name, f->name);
    copy(out->description, f->help);
    copy(out->group, "Street Fighter EX2 Plus");
    out->enabled = f->pick;
    out->option_count = (int)offered(*f).size();
    return 1;
}
int menu_option(const char* package, const char* id, int index, MenuOption* out)
{
    Feature* f = feature(package, id);
    if (!f || !out || index < 0) return 0;
    const auto list = offered(*f);
    if ((size_t)index >= list.size()) return 0;
    const Option& o = *list[(size_t)index];
    *out = {};
    copy(out->id, o.id);
    copy(out->label, o.label);
    copy(out->description, o.help);
    copy(out->value, o.pick);
    copy(out->default_value, o.def);
    out->type = o.choices.empty() ? MENU_BOOLEAN : MENU_CHOICE;
    out->choice_count = (int)o.choices.size();
    return 1;
}
int menu_choice(const char* package, const char* id, const char* name, int index, MenuChoice* out)
{
    const Option* o = option(feature(package, id), name);
    if (!o || !out || index < 0 || (size_t)index >= o->choices.size()) return 0;
    *out = {};
    copy(out->value, o->choices[(size_t)index].value);
    copy(out->label, o->choices[(size_t)index].label);
    return 1;
}

/* ---- los archivos del juego (data/ o la imagen) --------------------------------------- */
std::filesystem::path s_disc;
SfexImage* s_mounted;                   /* el que abrio sfex_disc.c */
SfexImage s_early;                      /* antes de eso, para lo que lee al activarse */

SfexImage* files()
{
    if (s_mounted) return s_mounted;
    if (!s_early.is_open() && !s_early.open(s_disc).empty()) return nullptr;
    return &s_early;
}

}  // namespace

/* ---- lo que pide el arranque (sfex_host.cpp) --------------------------------------------- */
void sfex_options_initialize(const std::filesystem::path& root)
{
    s_root = root;
    load();
}
/* Desde aqui rige lo elegido; lo que cambie el menu vale en vivo o al reiniciar. */
void sfex_options_commit(const std::filesystem::path& disc)
{
    s_disc = disc;
    s_active.clear();
    s_entries.clear();
    s_instructions.clear();
    for (Feature& f : features()) {
        f.run = f.pick;
        for (Option& o : f.options) o.run = o.pick;
        if (!f.run && std::strcmp(f.id, "unlock-all")) continue;    /* en red va siempre: lo decide sfex_port.c */
        for (const char* id : f.plugins) {
            Plugin* p = plugin(id);
            p->owner = &f;
            s_active.push_back(p);
        }
    }
    s_ready = true;
}
/* Va en las repeticiones, para dejar dicho en el registro si las opciones que tocan la
 * partida eran otras. */
const std::string& sfex_options_fingerprint()
{
    static std::string text;
    text = kPackage;
    for (const Feature& f : features()) if (!f.fixed && f.run && f.options.empty()) text += std::string("+") + f.id;
    return text;
}
const MenuPages* sfex_options_pages()
{
    static const MenuPages pages = { menu_count, menu_feature, menu_option, menu_choice };
    return &pages;
}

extern "C" {

void sfex_options_activate(void)
{
    /* El reinicio de cada una, por orden de nombre como siempre. */
    std::vector<Plugin*> all;
    for (Plugin& p : registered()) all.push_back(&p);
    std::sort(all.begin(), all.end(), [](Plugin* a, Plugin* b) { return a->id < b->id; });
    for (Plugin* p : all) if (p->reset) p->reset();
    s_replacements.clear();
    s_entries.clear();
    s_instructions.clear();
    for (Plugin* p : s_active)
        if (p->activate) invoke(p, nullptr, false, [&] { p->activate(); return false; });
    bind_hooks(entries(), s_entries);
    bind_hooks(instructions(), s_instructions);
    g_psx_mod_function_entry_hooks = (uint32_t)s_entries.size();
    g_psx_mod_instruction_hooks = (uint32_t)s_instructions.size();
}
void sfex_options_vblank(void)
{
    if (g_sfex_resimulating) sfex_wide_count_again();
    for (Plugin* p : s_active)
        if (p->vblank && !(p->host && g_sfex_resimulating)) invoke(p, nullptr, false, [&] { p->vblank(); return false; });
}
void sfex_options_state_loaded(void)
{
    for (Plugin* p : s_active)
        if (p->state_loaded) invoke(p, nullptr, false, [&] { p->state_loaded(); return false; });
}

/* ---- enganches: registro ------------------------------------------------------------------- */
int psx_mod_register_activation_plugin(const char* id, void (*f)(void))    { plugin(id)->activate = f; return 1; }
int psx_mod_register_vblank_plugin(const char* id, void (*f)(void))        { plugin(id)->vblank = f; return 1; }
int psx_mod_register_host_vblank_plugin(const char* id, void (*f)(void))   { plugin(id)->host = true; return psx_mod_register_vblank_plugin(id, f); }
int psx_mod_register_session_reset_plugin(const char* id, void (*f)(void)) { plugin(id)->reset = f; return 1; }
int psx_mod_register_savestate_plugin(const char* id, void (*f)(void))     { plugin(id)->state_loaded = f; return 1; }
int psx_mod_register_option_changed_plugin(const char* id, PSXModOptionChangedCallback f)
{
    plugin(id)->changed = f;
    return 1;
}
int psx_mod_register_function_entry_plugin(const char* id, uint32_t address, PSXModFunctionEntryCallback f)
{
    entries().push_back({key_of(address), 0, f, id, nullptr});
    return 1;
}
int psx_mod_register_instruction_plugin(const char* id, uint32_t address, uint32_t expected, PSXModFunctionEntryCallback f)
{
    instructions().push_back({key_of(address), expected, f, id, nullptr});
    return 1;
}

/* ---- enganches: las llamadas desde el codigo del juego ----------------------------------------- */
/* Al entrar a una funcion. 1 = el enganche ya hizo su trabajo y la funcion no corre. */
int psx_mod_function_entry(CPUState* cpu, uint32_t address)
{
    if (!g_psx_mod_function_entry_hooks) return 0;
    const uint32_t key = key_of(address);
    const Hook* const end = s_entries.data() + s_entries.size();
    for (const Hook* h = first_hook(s_entries, key); h && h != end && h->key == key; ++h)
        if (invoke(h->plugin, cpu, true, [&] { h->call(cpu, address); return s_call.finished; })) {
            cpu->pc = cpu->gpr[31];
            return 1;
        }
    return 0;
}
int psx_mod_finish_function(CPUState* cpu)
{
    if (!cpu || s_call.cpu != cpu) return 0;
    s_call.finished = true;
    return 1;
}
int psx_mod_function_entry_active(void) { return s_call.depth || s_replacing; }

int psx_mod_set_function_replacement(uint32_t address, PSXModFunctionReplacement call)
{
    const uint32_t key = key_of(address);
    const auto it = std::find_if(s_replacements.begin(), s_replacements.end(), [&](const Replacement& r) { return r.key == key; });
    if (it != s_replacements.end()) it->call = call;
    else s_replacements.push_back({key, call});
    return 1;
}
/* 1 = la nuestra ya hizo el trabajo; 0 = corre la del juego. */
int psx_mod_try_function_replacement(CPUState* cpu, uint32_t address)
{
    const uint32_t key = key_of(address);
    for (const Replacement& r : s_replacements) {
        if (r.key != key) continue;
        const uint32_t back = cpu->gpr[31], before = s_replacing;
        s_replacing = before + 1;
        const int done = r.call(cpu, address);
        s_replacing = before;
        if (done) cpu->pc = back;
        return done != 0;
    }
    return 0;
}

/* Antes de una instruccion, si es la que el enganche espera. */
void psx_mod_instruction(CPUState* cpu, uint32_t address, uint32_t instruction)
{
    if (!g_psx_mod_instruction_hooks) return;
    const uint32_t key = key_of(address);
    const Hook* const end = s_instructions.data() + s_instructions.size();
    for (const Hook* h = first_hook(s_instructions, key); h && h != end && h->key == key; ++h) {
        if (h->expected != instruction || psx_read_word(address) != instruction) continue;
        invoke(h->plugin, nullptr, false, [&] { h->call(cpu, address); return false; });
        cpu->gpr[0] = 0;
    }
}
uint32_t psx_mod_memory_address(const CPUState*, uint32_t, uint32_t, uint32_t address) { return address; }

void mod_runtime_function_entry_context_save(ModFunctionEntryContext* out)
{
    out->depth = s_call.depth;
    out->replacement_depth = s_replacing;
    out->plugin = s_call.plugin;
    out->cpu = s_call.cpu;
    out->finished = s_call.finished;
}
void mod_runtime_function_entry_context_restore(const ModFunctionEntryContext* in)
{
    s_call.depth = in->depth;
    s_replacing = in->replacement_depth;
    s_call.plugin = static_cast<const Plugin*>(in->plugin);
    s_call.cpu = in->cpu;
    s_call.finished = in->finished != 0;
}

/* ---- opciones --------------------------------------------------------------------------------------- */
int psx_mod_feature_enable(const char* package, const char* id, int on) { return set_enabled(package, id, on); }
int psx_mod_feature_set_option(const char* package, const char* id, const char* name, const char* value)
{
    return set_option(package, id, name, value);
}
int psx_mod_save_selection(void) { return save(); }
int psx_mod_feature_active(const char* package, const char* id)
{
    const Feature* f = feature(package, id);
    return s_ready && f && f->run;
}
int psx_mod_option_live_capable(const char* package, const char* id)
{
    const Feature* f = feature(package, id);
    if (f) for (const Plugin* p : s_active) if (p->owner == f && p->changed) return 1;
    return 0;
}
/* Cambia lo que rige ahora, si la funcion lo acepta. */
int psx_mod_set_option_live(const char* package, const char* id, const char* name, const char* value)
{
    Feature* f = feature(package, id);
    Option* o = option(f, name);
    if (!s_ready || !o || !value || !psx_mod_option_live_capable(package, id)) return 0;
    const std::string before = o->run;
    o->run = value;
    int live = 0;
    for (Plugin* p : s_active)
        if (p->owner == f && p->changed && invoke(p, nullptr, false, [&] { return p->changed(name, value) != 0; })) live = 1;
    if (!live) o->run = before;
    return live;
}
int psx_mod_option_value(const char* package, const char* id, const char* name, char* out, uint32_t size)
{
    if (out && size) out[0] = 0;
    const Option* o = option(feature(package, id), name);
    if (!s_ready || !o || !out || o->run.size() + 1 > size) return 0;
    std::memcpy(out, o->run.c_str(), o->run.size() + 1);
    return 1;
}
int psx_mod_current_option_value(const char* name, char* out, uint32_t size)
{
    if (out && size) out[0] = 0;
    return s_call.plugin && s_call.plugin->owner ? psx_mod_option_value(kPackage, s_call.plugin->owner->id, name, out, size) : 0;
}
/* La imagen propia para los lados; una ruta suelta es relativa a mods/. */
int psx_mod_current_resource_path(const char* name, char* out, uint32_t size)
{
    if (out && size) out[0] = 0;
    const Feature* f = s_call.plugin ? s_call.plugin->owner : nullptr;
    if (!f || !name || std::strcmp(name, "artwork") || f->artwork.empty()) return 0;
    const std::string text = path_utf8(s_root / std::filesystem::u8path(f->artwork));
    if (text.size() + 1 > size) return 0;
    std::memcpy(out, text.c_str(), text.size() + 1);
    return 1;
}

/* ---- memoria del juego ------------------------------------------------------------------------------- */
int      psx_mod_game_started(void) { return sfex_game_started(); }
uint8_t  psx_mod_read_byte(uint32_t a) { return psx_read_byte(a); }
uint16_t psx_mod_read_half(uint32_t a) { return psx_read_half(a); }
uint32_t psx_mod_read_word(uint32_t a) { return psx_read_word(a); }
void     psx_mod_write_byte(uint32_t a, uint8_t v)  { psx_host_write_byte(a, v); }
void     psx_mod_write_half(uint32_t a, uint16_t v) { psx_host_write_half(a, v); }
void     psx_mod_write_word(uint32_t a, uint32_t v) { psx_host_write_word(a, v); }
void     psx_mod_write_code_word(uint32_t a, uint32_t v)
{
    psx_host_write_word(a, v);
    dirty_ram_mark_executable_range(key_of(a), 4u);
}

/* ---- archivos del juego -------------------------------------------------------------------------------- */
/* El juego lee musica y archivos en plena pelea: desde un pendrive o un disco dormido cada lectura
 * lo frena. Al abrir el disco se lee todo una vez, aparte, y queda en la memoria que Windows usa
 * para archivos. */
}  // extern "C"
namespace {
class ReadAhead {
public:
    ~ReadAhead() { finish(); }
    void start(const std::filesystem::path& path)
    {
        finish();
        stop_ = false;
        thread_ = std::thread([this, path] { run(path); });
    }
private:
    void finish() { stop_ = true; if (thread_.joinable()) thread_.join(); }
    /* El codigo del juego son 70 MB y Windows lo trae del .exe recien cuando se usa: desde un
     * pendrive, un super que sale por primera vez frena. Se toca una vez cada pagina. */
    void program()
    {
#ifdef _WIN32
        const auto* const base = (const uint8_t*)GetModuleHandleW(nullptr);
        const auto* const nt = (const IMAGE_NT_HEADERS*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
        const IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
        const auto began = std::chrono::steady_clock::now();
        size_t pages = 0;
        for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++s) {
            if (!(s->Characteristics & IMAGE_SCN_MEM_READ) || (s->Characteristics & IMAGE_SCN_MEM_DISCARDABLE) || !s->SizeOfRawData) continue;
            for (uint32_t at = 0; at < s->Misc.VirtualSize && !stop_; at += 4096, ++pages) {
                (void)*(const volatile uint8_t*)(base + s->VirtualAddress + at);
                if (pages % 1024 == 1023) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        if (!stop_) sfex_logf("sfex: programa leido por adelantado: %u MB en %.1f s\n", (unsigned)(pages >> 8),
                              std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
#endif
    }
    void run(const std::filesystem::path& path)
    {
        program();
        namespace fs = std::filesystem;
        const auto began = std::chrono::steady_clock::now();
        std::error_code ec;
        std::vector<fs::path> all;
        if (path.extension() == ".map") {
            for (fs::recursive_directory_iterator it(path.parent_path(), ec), end; !ec && it != end; it.increment(ec))
                if (it->is_regular_file(ec)) all.push_back(it->path());
        } else all.push_back(sfex_image_data(path));
        std::vector<char> part(1u << 20);
        uint64_t bytes = 0;
        for (const fs::path& p : all) {
            std::ifstream in(p, std::ios::binary);
            while (!stop_ && in) {
                in.read(part.data(), (std::streamsize)part.size());
                bytes += (uint64_t)in.gcount();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));   /* primero, el juego */
            }
        }
        if (!stop_) sfex_logf("sfex: disco leido por adelantado: %u MB en %.1f s\n", (unsigned)(bytes >> 20),
                              std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
    }
    std::thread thread_;
    std::atomic<bool> stop_{false};
};
ReadAhead s_ahead;
/* Lo que el juego espero al disco (sfex_rollback.c lo informa). */
struct DiscClock {
    std::chrono::steady_clock::time_point t = std::chrono::steady_clock::now();
    ~DiscClock() { g_sfex_disc_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); }
};
}  // namespace
extern "C" {
double g_sfex_disc_ms;
void* iso_open(const char* path)
{
    auto* disc = new SfexImage();
    if (!disc->open(path).empty()) { delete disc; return nullptr; }
    s_early.close();
    s_ahead.start(path);
    return s_mounted = disc;
}
void iso_close(void* disc)
{
    if (disc == s_mounted) s_mounted = nullptr;
    delete static_cast<SfexImage*>(disc);
}
int iso_mounted_read_raw(uint32_t lba, uint8_t* out) { DiscClock c; return s_mounted && s_mounted->raw(lba, out); }

int psx_mod_disc_file_extent(const char* path, uint32_t* lba, uint32_t* size)
{
    SfexImage* disc = path && *path ? files() : nullptr;
    SfexImage::File f;
    const bool found = disc && disc->find(path, f) && !f.folder && f.bytes;
    *lba = found ? f.lba : 0;
    *size = found ? f.bytes : 0;
    return found;
}
/* Sin destino: solo el tamano. */
int psx_mod_read_disc_file(const char* path, void* out, uint32_t room, uint32_t* size)
{
    SfexImage::File f;
    DiscClock clock;
    *size = 0;
    if (!psx_mod_disc_file_extent(path, &f.lba, &f.bytes)) return 0;
    if (out && (room < f.bytes || !files()->read(f, (uint8_t*)out))) return 0;
    *size = f.bytes;
    return 1;
}

}  // extern "C"
