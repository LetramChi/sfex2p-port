/* sfex_pads.h - controllers in a separate thread.
 *
 * SDL looks for, opens and reads the controllers inside SDL_PollEvent, holding a
 * lock. On Windows, plugging one in or out goes through all the
 * devices again and the game stays stopped for up to several seconds. Here a thread
 * of our own does that (sfex_pads.cpp) and the game reads a copy. Same fix as in
 * Hyper SFA MAX (pad_thread.h) and KOF XI: it is shared by all the ports.
 *
 * CMakeLists.txt puts this file (-include) before the sources that read
 * controllers during the game: main.cpp, ImGui's SDL3 backend and the menu's
 * Controls page. The SDL names become the functions below; while
 * the thread is not running (launcher, first time) they call SDL as is. The pointers
 * handed out are SDL's. */
#ifndef SFEX_PADS_H
#define SFEX_PADS_H

#ifndef SDL_ENABLE_OLD_NAMES
#define SDL_ENABLE_OLD_NAMES                    /* like psx_sdl.h */
#endif
#ifndef SDL_FUNCTION_POINTER_IS_VOID_POINTER
#define SDL_FUNCTION_POINTER_IS_VOID_POINTER
#endif
#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

void sfex_pads_vblank(void);    /* starts it on the game's first frame */
void sfex_pads_stop(void);

SDL_JoystickID* sfex_pads_list(int* count);     /* SDL_GetJoysticks / SDL_GetGamepads */
bool sfex_pads_is_gamepad(SDL_JoystickID id);
SDL_Gamepad* sfex_pads_open(SDL_JoystickID id);
SDL_Gamepad* sfex_pads_from_id(SDL_JoystickID id);
void sfex_pads_close(SDL_Gamepad* pad);
bool sfex_pads_connected(SDL_Gamepad* pad);
bool sfex_pads_button(SDL_Gamepad* pad, SDL_GamepadButton button);
Sint16 sfex_pads_axis(SDL_Gamepad* pad, SDL_GamepadAxis axis);
bool sfex_pads_has_axis(SDL_Gamepad* pad, SDL_GamepadAxis axis);
const char* sfex_pads_name(SDL_Gamepad* pad);
const char* sfex_pads_name_for_id(SDL_JoystickID id);
Uint16 sfex_pads_vendor(SDL_Gamepad* pad);
Uint16 sfex_pads_product(SDL_Gamepad* pad);
SDL_GUID sfex_pads_guid_for_id(SDL_JoystickID id);
SDL_Joystick* sfex_pads_joystick(SDL_Gamepad* pad);
SDL_JoystickID sfex_pads_joystick_id(SDL_Joystick* joystick);
SDL_GUID sfex_pads_joystick_guid(SDL_Joystick* joystick);
bool sfex_pads_rumble(SDL_Gamepad* pad, Uint16 low, Uint16 high, Uint32 ms);
void sfex_pads_update(void);
/* When the game window closes (back to the launcher, which reads SDL directly) or all of
 * SDL, the thread stops first. */
void sfex_pads_destroy_window(SDL_Window* window);
void sfex_pads_sdl_quit(void);

#ifdef __cplusplus
}
#endif

#ifdef SFEX_PADS_REPLACE        /* only in the sources listed in CMakeLists.txt */
#define SDL_GetJoysticks         sfex_pads_list
#define SDL_GetGamepads          sfex_pads_list
#define SDL_IsGamepad            sfex_pads_is_gamepad
#define SDL_OpenGamepad          sfex_pads_open
#define SDL_GetGamepadFromID     sfex_pads_from_id
#define SDL_CloseGamepad         sfex_pads_close
#define SDL_GamepadConnected     sfex_pads_connected
#define SDL_GetGamepadButton     sfex_pads_button
#define SDL_GetGamepadAxis       sfex_pads_axis
#define SDL_GamepadHasAxis       sfex_pads_has_axis
#define SDL_GetGamepadName       sfex_pads_name
#define SDL_GetGamepadNameForID  sfex_pads_name_for_id
#define SDL_GetGamepadVendor     sfex_pads_vendor
#define SDL_GetGamepadProduct    sfex_pads_product
#define SDL_GetGamepadGUIDForID  sfex_pads_guid_for_id
#define SDL_GetJoystickGUIDForID sfex_pads_guid_for_id
#define SDL_GetGamepadJoystick   sfex_pads_joystick
#define SDL_GetJoystickID        sfex_pads_joystick_id
#define SDL_GetJoystickGUID      sfex_pads_joystick_guid
#define SDL_RumbleGamepad        sfex_pads_rumble
#define SDL_UpdateGamepads       sfex_pads_update
#define SDL_UpdateJoysticks      sfex_pads_update
#define SDL_DestroyWindow        sfex_pads_destroy_window
#define SDL_Quit                 sfex_pads_sdl_quit
#endif

#endif
