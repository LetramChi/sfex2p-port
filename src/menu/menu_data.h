/* sfex2p-port: lo que el menu F1 muestra y no es suyo: los controles de cada jugador y las paginas de
 * opciones. Las llenan sfex_options.cpp (opciones del port) y sfex_settings.cpp (settings.toml). */
#ifndef SFEX_MENU_DATA_H
#define SFEX_MENU_DATA_H
#include <stdint.h>

enum { MENU_PLAYERS = 2 };

typedef struct MenuDevices {
    int  kind[MENU_PLAYERS];            /* 0 nada, 1 teclado, 2 control */
    char guid[MENU_PLAYERS][64];        /* que modelo de control */
    int  instance[MENU_PLAYERS];        /* cual de ellos, si hay dos iguales; -1 = cualquiera */
} MenuDevices;

enum { MENU_BOOLEAN, MENU_CHOICE, MENU_INTEGER, MENU_TEXT };

typedef struct MenuFeature {
    char id[96], package_id[96], name[128], description[512], group[96];
    int  enabled, option_count;
} MenuFeature;
typedef struct MenuOption {
    char id[96], label[128], description[512], group[96], value[128], default_value[128];
    int  type;
    int64_t min_value, max_value, step;
    int  choice_count;
} MenuOption;
typedef struct MenuChoice { char value[128], label[128]; } MenuChoice;

/* Devuelven 0 si no hay tal cosa. */
typedef struct MenuPages {
    int (*count)(void);
    int (*feature)(int index, MenuFeature *out);
    int (*option)(const char *package, const char *feature, int index, MenuOption *out);
    int (*choice)(const char *package, const char *feature, const char *option, int index, MenuChoice *out);
} MenuPages;

typedef struct MenuInfo {
    const char *title, *keybinds_path;
    const MenuPages *pages;
} MenuInfo;
#endif
