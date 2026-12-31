/* sfex_settings.h - the player's settings: settings.toml, next to the executable
 * (sfex_settings.cpp). */
#pragma once

#include <filesystem>
#include <map>
#include <string>

struct MenuPages;

enum PadMode { PAD_MODE_ANALOG = 1, PAD_MODE_DIGITAL = 2, PAD_MODE_NEGCON = 3, PAD_MODE_ANALOG_HOLD = 4 };

/* The names are "section.key", as in the file: "video.vsync". */
class SfexSettings {
public:
    /* Without a file, everything by default. A line that is not understood or a value that
     * is not valid is skipped; the rest applies. */
    static SfexSettings load(const std::filesystem::path& file);
    bool save(const std::filesystem::path& file) const;

    bool        has(const char* id) const { return chosen_.count(id) != 0; }     /* the player chose it */
    std::string text(const char* id) const;                                      /* what was chosen or the default */
    int         number(const char* id) const;
    double      real(const char* id) const;
    bool        flag(const char* id) const { return text(id) == "true"; }
    bool        is(const char* id, const char* value) const { return text(id) == value; }
    bool        set(const char* id, const std::string& value);                   /* false: not valid */

private:
    std::map<std::string, std::string> chosen_;
};

/* The settings shown in the F1 menu, next to the port's options. Each change is saved
 * at once, and sfex_host.cpp applies it (settings_now). */
const MenuPages* sfex_settings_menu(const std::filesystem::path& file, const MenuPages* options);
/* A change made on those pages: 1 saved, 0 not possible, -1 it is not one of theirs. */
int sfex_settings_menu_set(const char* package, const char* id, const char* value);

/* The path as it is saved: relative if it is inside the game's folder, so that it can
 * be moved as a whole. */
std::string sfex_settings_path(const std::filesystem::path& path, const std::filesystem::path& folder);
