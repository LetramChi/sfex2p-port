/* sfex2p-port: teclas del programa (guardar, pantalla completa, volumen...). Vienen de
 * config.ini, seccion [KeyMap]: Accion=Ctrl+Tecla, Otra. Vacio o None = sin tecla. */
#include "sfex_hotkeys.h"

#include <stdio.h>
#include <string.h>

#include "sfex_sdl.h"

#define MODS (KMOD_CTRL | KMOD_ALT | KMOD_SHIFT)
#define MAX_KEYS 4
typedef struct { int key, scan, mods; } Key;

static const struct { HostKeymapAction action; const char *name, *keys; } k_actions[] = {
    { HOST_KEYMAP_FULLSCREEN, "Fullscreen", "Alt+Return,Ctrl+F" },
    { HOST_KEYMAP_TURBO, "Turbo", "Tab" },
    { HOST_KEYMAP_TURBO_TOGGLE, "TurboToggle", "F9" },
    { HOST_KEYMAP_VOLUME_UP, "VolumeUp", "Keypad +" },
    { HOST_KEYMAP_VOLUME_DOWN, "VolumeDown", "Keypad -" },
    { HOST_KEYMAP_DISPLAY_PERF, "DisplayPerf", "F" },
    { HOST_KEYMAP_SAVE_STATE_MENU, "SaveStateMenu", "F7" },
    { HOST_KEYMAP_QUICK_SAVE, "QuickSave", "F5" },
    { HOST_KEYMAP_QUICK_LOAD, "QuickLoad", "Shift+F5" },
    { HOST_KEYMAP_SCANLINES, "Scanlines", "F6" },
    { HOST_KEYMAP_SWAP_CONTROLLER_PORTS, "SwapControllerPorts", "Ctrl+F6" },
};
#define ACTIONS (sizeof k_actions / sizeof k_actions[0])
static Key s_keys[HOST_KEYMAP_ACTION_COUNT][MAX_KEYS];     /* key 0 = no hay mas */

/* Ctrl, Alt y Shift, sin distinguir izquierda de derecha. */
static int plain(int mods)
{
    return (mods & KMOD_CTRL ? KMOD_CTRL : 0) | (mods & KMOD_ALT ? KMOD_ALT : 0) | (mods & KMOD_SHIFT ? KMOD_SHIFT : 0);
}
static char* trim(char* s)
{
    s += strspn(s, " \t\r\n");
    size_t n = strlen(s);
    while (n && strchr(" \t\r\n", s[n - 1])) s[--n] = 0;
    return s;
}
static void add(HostKeymapAction action, Key key)
{
    for (int i = 0; i < MAX_KEYS; i++)
        if (!s_keys[action][i].key) { s_keys[action][i] = key; return; }
}
static void set(HostKeymapAction action, const char* list)
{
    static const struct { const char* name; int mod; } mods[] = { { "Ctrl+", KMOD_CTRL }, { "Alt+", KMOD_ALT }, { "Shift+", KMOD_SHIFT } };
    char text[256];
    memset(s_keys[action], 0, sizeof s_keys[action]);
    snprintf(text, sizeof text, "%s", list);
    for (char *p = text, *next; p; p = next) {
        Key k = { 0, 0, 0 };
        next = strchr(p, ',');
        if (next) *next++ = 0;
        p = trim(p);
        for (int again = 1; again;) {
            again = 0;
            for (int m = 0; m < 3; m++)
                if (!SDL_strncasecmp(p, mods[m].name, strlen(mods[m].name))) {
                    k.mods |= mods[m].mod;
                    p += strlen(mods[m].name);
                    again = 1;
                }
        }
        p = trim(p);
        if (!*p || !SDL_strcasecmp(p, "None") || !SDL_strcasecmp(p, "(unbound)")) continue;
        k.key = (int)SDL_GetKeyFromName(p);
        k.scan = (int)SDL_GetScancodeFromName(p);
        if (k.key) add(action, k);
        else fprintf(stderr, "sfex: config.ini: unknown key '%s'\n", p);
    }
}

void host_keymap_load(const char* path)
{
    char line[512];
    int here = 0;
    FILE* const f = path && *path ? fopen(path, "rb") : NULL;
    memset(s_keys, 0, sizeof s_keys);
    for (size_t a = 0; a < ACTIONS; a++) set(k_actions[a].action, k_actions[a].keys);
    while (f && fgets(line, sizeof line, f)) {
        char *p = trim(line), *eq = strchr(p, '=');
        if (*p == '[') here = !SDL_strncasecmp(p, "[KeyMap]", 8);
        if (!here || !eq || *p == ';' || *p == '#') continue;
        *eq = 0;
        p = trim(p);
        for (size_t a = 0; a < ACTIONS; a++)
            if (!SDL_strcasecmp(p, k_actions[a].name)) set(k_actions[a].action, eq + 1);
    }
    if (f) fclose(f);
    /* F11 tambien es pantalla completa, salvo que sea otra cosa o se haya quitado. */
    if (!s_keys[HOST_KEYMAP_FULLSCREEN][0].key) return;
    for (int a = 0; a < HOST_KEYMAP_ACTION_COUNT; a++)
        for (int i = 0; i < MAX_KEYS; i++)
            if (s_keys[a][i].key == (int)SDLK_F11 && !s_keys[a][i].mods) return;
    add(HOST_KEYMAP_FULLSCREEN, (Key){ (int)SDLK_F11, (int)SDL_SCANCODE_F11, 0 });
}

int host_keymap_match_event(HostKeymapAction action, int key, int scan, int mods)
{
    for (int i = 0; i < MAX_KEYS && s_keys[action][i].key; i++) {
        const Key* k = &s_keys[action][i];
        if ((k->key == key || (scan > 0 && k->scan == scan)) && plain(mods & MODS) == plain(k->mods)) return 1;
    }
    return 0;
}
int host_keymap_down(HostKeymapAction action, const uint8_t* down, int mods)
{
    for (int i = 0; i < MAX_KEYS && s_keys[action][i].key; i++) {
        const Key* k = &s_keys[action][i];
        if (k->scan > 0 && k->scan < SDL_NUM_SCANCODES && down[k->scan] && plain(mods & MODS) == plain(k->mods)) return 1;
    }
    return 0;
}
/* La primera tecla de la accion, para mostrarla en el menu. */
const char* host_keymap_label(HostKeymapAction action, char* out, size_t cap)
{
    if (!cap) return "";
    out[0] = 0;
    if ((int)action < 0 || action >= HOST_KEYMAP_ACTION_COUNT || !s_keys[action][0].key) return out;
    const Key* k = &s_keys[action][0];
    snprintf(out, cap, "%s%s%s%s", k->mods & KMOD_CTRL ? "Ctrl+" : "", k->mods & KMOD_ALT ? "Alt+" : "",
             k->mods & KMOD_SHIFT ? "Shift+" : "", SDL_GetKeyName((SDL_Keycode)k->key));
    return out;
}
