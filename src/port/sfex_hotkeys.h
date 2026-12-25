/* sfex2p-port: teclas de atajos, [KeyMap] de config.ini (sfex_hotkeys.c). */
#ifndef SFEX_HOTKEYS_H
#define SFEX_HOTKEYS_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef enum HostKeymapAction {
    HOST_KEYMAP_FULLSCREEN = 0,
    HOST_KEYMAP_TURBO,
    HOST_KEYMAP_VOLUME_UP,
    HOST_KEYMAP_VOLUME_DOWN,
    HOST_KEYMAP_DISPLAY_PERF,
    HOST_KEYMAP_REWIND,
    HOST_KEYMAP_SAVE_STATE_MENU,
    HOST_KEYMAP_SCANLINES,
    HOST_KEYMAP_TURBO_TOGGLE,
    HOST_KEYMAP_CAPTURE_MARK,
    HOST_KEYMAP_OPEN_LAUNCHER,
    HOST_KEYMAP_QUICK_SAVE,
    HOST_KEYMAP_QUICK_LOAD,
    HOST_KEYMAP_ANALOG_MODE,
    HOST_KEYMAP_MOUSE_CAPTURE,
    HOST_KEYMAP_SWAP_CONTROLLER_PORTS,
    HOST_KEYMAP_ACTION_COUNT
} HostKeymapAction;
void host_keymap_load(const char *config_ini_path);
int host_keymap_match_event(HostKeymapAction action, int keycode,
                            int scancode, int mod);
int host_keymap_down(HostKeymapAction action, const uint8_t *keys, int mod);
const char *host_keymap_label(HostKeymapAction action, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
#endif
