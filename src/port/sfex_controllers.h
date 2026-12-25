/* sfex2p-port: cuando abrir, cerrar o adoptar un control. Solo para sfex_host.cpp. */
#ifndef SFEX_CONTROLLERS_H
#define SFEX_CONTROLLERS_H
#include <cstdint>
#include <cstring>

inline bool psx_controller_handle_needs_close(bool controller_selected,
                                               bool handle_open,
                                               bool handle_attached,
                                               const char* selected_guid,
                                               const char* active_guid) {
    if (!controller_selected) return true;
    if (!handle_open) return false;
    if (!handle_attached) return true;
    return selected_guid && selected_guid[0] && active_guid && active_guid[0] &&
           std::strcmp(selected_guid, active_guid) != 0;
}
inline bool psx_controller_recovery_needed(bool selected, bool open,
                                         bool attached, uint64_t now_ms,
                                         uint64_t last_retry_ms) {
    return selected && ((open && !attached) ||
                        (!open && now_ms - last_retry_ms >= 500));
}
inline bool psx_controller_is_physical_valve_pad(unsigned vendor,
                                                 unsigned product) {
    return vendor == 0x28DEu && product != 0x11FFu;
}
inline bool psx_keyboard_seat_should_adopt_pad(int seat, int seat_kind,
                                               bool other_seat_has_pad,
                                               bool netplay) {
    return seat == 0 && seat_kind == 1 && !other_seat_has_pad && !netplay;
}
inline bool psx_steam_desktop_echo_active(bool p1_physical_valve_pad,
                                          bool pad_input_held,
                                          unsigned long long now_ms,
                                          unsigned long long last_held_ms,
                                          unsigned long long window_ms) {
    if (!p1_physical_valve_pad) return false;
    if (pad_input_held) return true;
    return last_held_ms != 0 && now_ms >= last_held_ms &&
           now_ms - last_held_ms <= window_ms;
}
#endif
