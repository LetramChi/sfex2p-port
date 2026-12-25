/* sfex_settings.h - los ajustes del jugador: settings.toml, junto al ejecutable
 * (sfex_settings.cpp). */
#pragma once

#include <filesystem>
#include <map>
#include <string>

struct RecompLauncherCModProvider;

enum PadMode { PAD_MODE_ANALOG = 1, PAD_MODE_DIGITAL = 2, PAD_MODE_NEGCON = 3, PAD_MODE_ANALOG_HOLD = 4 };

/* Los nombres son "seccion.clave", como en el archivo: "video.vsync". */
class SfexSettings {
public:
    /* Sin archivo, todo de fabrica. Una linea que no se entiende o un valor que
     * no vale se saltan; el resto rige. */
    static SfexSettings load(const std::filesystem::path& file);
    bool save(const std::filesystem::path& file) const;

    bool        has(const char* id) const { return chosen_.count(id) != 0; }     /* lo eligio el jugador */
    std::string text(const char* id) const;                                      /* lo elegido o lo de fabrica */
    int         number(const char* id) const;
    double      real(const char* id) const;
    bool        flag(const char* id) const { return text(id) == "true"; }
    bool        is(const char* id, const char* value) const { return text(id) == value; }
    bool        set(const char* id, const std::string& value);                   /* false: no vale */

private:
    std::map<std::string, std::string> chosen_;
};

/* Las paginas General, Display y PGXP del menu F1, junto a las opciones del port. Cada
 * cambio se guarda en el momento y vale al volver a abrir el juego. */
const RecompLauncherCModProvider* sfex_settings_menu(const std::filesystem::path& file,
                                                     const RecompLauncherCModProvider* options);
/* Un cambio hecho en esas paginas: 1 guardado, 0 no se pudo, -1 no es de ellas. */
int sfex_settings_menu_set(const char* package, const char* id, const char* value);

/* La ruta tal como se guarda: relativa si esta dentro de la carpeta del juego, para que se
 * pueda mover entera. */
std::string sfex_settings_path(const std::filesystem::path& path, const std::filesystem::path& folder);
