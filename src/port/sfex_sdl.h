/* sfex2p-port: SDL3 con los nombres de SDL2 que usa el port. */
#ifndef SFEX_SDL_H
#define SFEX_SDL_H
#include <stdbool.h>
#include <stdint.h>
#define SDL_ENABLE_OLD_NAMES
#define SDL_FUNCTION_POINTER_IS_VOID_POINTER
#include <SDL3/SDL.h>
#ifdef __cplusplus
extern "C" {
#endif

#define SDL_WINDOW_SHOWN 0
#define SDL_WINDOW_FULLSCREEN_DESKTOP SDL_WINDOW_FULLSCREEN
#define SDL_RENDERER_ACCELERATED 0x00000001u
#define SDL_RENDERER_PRESENTVSYNC 0x00000002u
#define SDL_HINT_RENDER_SCALE_QUALITY "SDL_RENDER_SCALE_QUALITY"
static inline int psx_sdl_init(SDL_InitFlags flags)
{
    return SDL_Init(flags) ? 0 : -1;
}
static inline int psx_sdl_init_subsystem(SDL_InitFlags flags)
{
    return SDL_InitSubSystem(flags) ? 0 : -1;
}
static inline SDL_Window *psx_sdl_create_window(
    const char *title, int x, int y, int w, int h, Uint64 flags)
{
    (void)x;
    (void)y;
    return SDL_CreateWindow(title, w, h, (SDL_WindowFlags)flags);
}
static inline SDL_Renderer *psx_sdl_create_renderer(
    SDL_Window *window, int driver_index, Uint32 flags)
{
    (void)driver_index;
    SDL_Renderer *renderer = SDL_CreateRenderer(window, NULL);
    if (renderer && (flags & SDL_RENDERER_PRESENTVSYNC)) {
        (void)SDL_SetRenderVSync(renderer, 1);
    }
    return renderer;
}
static inline int psx_sdl_render_set_logical_size(
    SDL_Renderer *renderer, int w, int h)
{
    return SDL_SetRenderLogicalPresentation(
               renderer, w, h, SDL_LOGICAL_PRESENTATION_LETTERBOX)
               ? 0
               : -1;
}
static inline int psx_sdl_render_copy(
    SDL_Renderer *renderer, SDL_Texture *texture,
    const SDL_Rect *src, const SDL_Rect *dst)
{
    SDL_FRect srcf;
    SDL_FRect dstf;
    const SDL_FRect *srcp = NULL;
    const SDL_FRect *dstp = NULL;
    if (src) {
        srcf.x = (float)src->x;
        srcf.y = (float)src->y;
        srcf.w = (float)src->w;
        srcf.h = (float)src->h;
        srcp = &srcf;
    }
    if (dst) {
        dstf.x = (float)dst->x;
        dstf.y = (float)dst->y;
        dstf.w = (float)dst->w;
        dstf.h = (float)dst->h;
        dstp = &dstf;
    }
    return SDL_RenderTexture(renderer, texture, srcp, dstp) ? 0 : -1;
}
static inline int psx_sdl_render_set_vsync(
    SDL_Renderer *renderer, int enabled)
{
    return SDL_SetRenderVSync(renderer, enabled) ? 0 : -1;
}
static inline int psx_sdl_gl_make_current(
    SDL_Window *window, SDL_GLContext context)
{
    return SDL_GL_MakeCurrent(window, context) ? 0 : -1;
}
static inline int psx_sdl_gl_set_swap_interval(int interval)
{
    return SDL_GL_SetSwapInterval(interval) ? 0 : -1;
}
static inline void psx_sdl_gl_get_drawable_size(
    SDL_Window *window, int *w, int *h)
{
    (void)SDL_GetWindowSizeInPixels(window, w, h);
}
static inline int psx_sdl_get_display_usable_bounds(
    SDL_DisplayID display, SDL_Rect *bounds)
{
    if (!display) display = SDL_GetPrimaryDisplay();
    return SDL_GetDisplayUsableBounds(display, bounds) ? 0 : -1;
}
static inline int psx_sdl_get_current_display_mode(
    SDL_DisplayID display, SDL_DisplayMode *mode)
{
    if (!display) display = SDL_GetPrimaryDisplay();
    const SDL_DisplayMode *current = SDL_GetCurrentDisplayMode(display);
    if (!current) return -1;
    *mode = *current;
    return 0;
}
static inline double psx_sdl_display_max_refresh(SDL_DisplayID display)
{
    if (!display) display = SDL_GetPrimaryDisplay();
    const SDL_DisplayMode *cur = SDL_GetCurrentDisplayMode(display);
    double best = cur ? (double)cur->refresh_rate : 0.0;
    int count = 0;
    SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(display, &count);
    if (modes) {
        for (int i = 0; i < count; ++i)
            if (modes[i] && cur && modes[i]->w == cur->w && modes[i]->h == cur->h &&
                (double)modes[i]->refresh_rate > best)
                best = (double)modes[i]->refresh_rate;
        SDL_free(modes);
    }
    return best;
}
#define PSX_SDL_WINDOW_HIGH_DENSITY SDL_WINDOW_HIGH_PIXEL_DENSITY
static inline int psx_sdl_display_pixel_height(SDL_Window *window)
{
    SDL_DisplayID display = window ? SDL_GetDisplayForWindow(window) : 0;
    if (!display) display = SDL_GetPrimaryDisplay();
    if (!display) return 0;
    const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(display);
    if (!mode || mode->h <= 0) return 0;
    float density = mode->pixel_density > 0.0f ? mode->pixel_density : 1.0f;
    return (int)((float)mode->h * density + 0.5f);
}
static inline const Uint8 *psx_sdl_get_keyboard_state(int *count)
{
    return (const Uint8 *)(const void *)SDL_GetKeyboardState(count);
}
static inline SDL_JoystickID psx_sdl_joystick_id_for_index(int index)
{
    int count = 0;
    SDL_JoystickID result = 0;
    SDL_JoystickID *ids = SDL_GetJoysticks(&count);
    if (ids && index >= 0 && index < count) result = ids[index];
    SDL_free(ids);
    return result;
}
static inline int psx_sdl_num_joysticks(void)
{
    int count = 0;
    SDL_JoystickID *ids = SDL_GetJoysticks(&count);
    SDL_free(ids);
    return count;
}
static inline bool psx_sdl_is_game_controller(int index)
{
    SDL_JoystickID id = psx_sdl_joystick_id_for_index(index);
    return id && SDL_IsGamepad(id);
}
static inline SDL_Gamepad *psx_sdl_game_controller_open(int index)
{
    SDL_JoystickID id = psx_sdl_joystick_id_for_index(index);
    return id ? SDL_OpenGamepad(id) : NULL;
}
static inline SDL_GUID psx_sdl_joystick_get_device_guid(int index)
{
    return SDL_GetJoystickGUIDForID(psx_sdl_joystick_id_for_index(index));
}
static inline SDL_JoystickID psx_sdl_joystick_get_device_instance_id(int index)
{
    return psx_sdl_joystick_id_for_index(index);
}
static inline void psx_sdl_joystick_get_guid_string(
    SDL_GUID guid, char *buffer, int buffer_size)
{
    SDL_GUIDToString(guid, buffer, buffer_size);
}
/* SDL_oldnames.h ya dio a estos nombres los de SDL3; aca van con el comportamiento de antes. */
#undef SDL_RenderSetLogicalSize
#undef SDL_RenderCopy
#undef SDL_RenderSetVSync
#undef SDL_IsGameController
#undef SDL_GameControllerOpen
#define SDL_Init psx_sdl_init
#define SDL_InitSubSystem psx_sdl_init_subsystem
#define SDL_CreateWindow psx_sdl_create_window
#define SDL_CreateRenderer psx_sdl_create_renderer
#define SDL_RenderSetLogicalSize psx_sdl_render_set_logical_size
#define SDL_RenderCopy psx_sdl_render_copy
#define SDL_RenderSetVSync psx_sdl_render_set_vsync
#define SDL_GL_MakeCurrent psx_sdl_gl_make_current
#define SDL_GL_SetSwapInterval psx_sdl_gl_set_swap_interval
#define SDL_GL_GetDrawableSize psx_sdl_gl_get_drawable_size
#define SDL_GetDisplayUsableBounds psx_sdl_get_display_usable_bounds
#define SDL_GetCurrentDisplayMode psx_sdl_get_current_display_mode
#define SDL_GetKeyboardState psx_sdl_get_keyboard_state
#define SDL_NumJoysticks psx_sdl_num_joysticks
#define SDL_IsGameController psx_sdl_is_game_controller
#define SDL_GameControllerOpen psx_sdl_game_controller_open
#define SDL_JoystickGetDeviceGUID psx_sdl_joystick_get_device_guid
#define SDL_JoystickGetDeviceInstanceID psx_sdl_joystick_get_device_instance_id
#define SDL_JoystickGetGUIDString psx_sdl_joystick_get_guid_string

#ifdef __cplusplus
}
#endif
#endif
