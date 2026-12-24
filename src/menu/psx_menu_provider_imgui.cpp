// psx_menu_provider_imgui.cpp -- SDL input and Dear ImGui presentation for
// recomp-ui's psxrecomp menu provider (recomp_ui_psx_menu.h). The model and
// its wiring to the runtime live in psx_menu_provider.cpp.
#if defined(__has_include)
#if __has_include("psx_menu_host.h")
#define RUI_PSX_HAS_MENU_HOST 1
#endif
#endif

#if defined(RUI_PSX_HAS_MENU_HOST)
#include "psx_menu_provider_internal.h"
#include <cstdio>

#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "psx_menu_panel.h"

#if defined(LNG_SDL3)
#include <SDL3/SDL.h>
#else
#include <SDL.h>
#endif

#include <cfloat>
#include <cstdint>

namespace rui_psx {
namespace {

ImGuiContext *g_ctx = nullptr;   // GL thread
bool g_gl_ready = false;
uint64_t g_last_ns = 0;

#if defined(LNG_SDL3)
#endif

int key_input(int key) {
    switch (key) {
    case SDLK_UP: return RECOMP_RUNTIME_UI_INPUT_UP;
    case SDLK_DOWN: return RECOMP_RUNTIME_UI_INPUT_DOWN;
    case SDLK_LEFT: return RECOMP_RUNTIME_UI_INPUT_LEFT;
    case SDLK_RIGHT: return RECOMP_RUNTIME_UI_INPUT_RIGHT;
    case SDLK_RETURN: case SDLK_SPACE: case SDLK_KP_ENTER: return RECOMP_RUNTIME_UI_INPUT_ACCEPT;
    case SDLK_ESCAPE: case SDLK_BACKSPACE: return RECOMP_RUNTIME_UI_INPUT_BACK;
    default: return -1;
    }
}

}  // namespace

int sdl_event(const void *p) {
    if (!p) return 0;
    const SDL_Event &e = *static_cast<const SDL_Event *>(p);
    std::lock_guard<std::mutex> lk(lock());
    RecompRuntimeUi *ui = model();
    if (!ui) return 0;
    const bool open = recomp_runtime_ui_is_open(ui) != 0;
#if defined(LNG_SDL3)
    // 0013: hints follow the last device used.
    if (e.type == SDL_EVENT_KEY_DOWN) menu_note_keyboard(1);
    else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) menu_note_keyboard(0);
    else if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && (e.gaxis.value > 20000 || e.gaxis.value < -20000))
        menu_note_keyboard(0);
#endif
    if (open && ctl_event(p)) return 1;   // 0012: capture / quick remap / test
#if defined(LNG_SDL3)
    if (e.type == SDL_EVENT_KEY_DOWN) {
        const SDL_Keycode k = e.key.key;
        const bool ctrl = (e.key.mod & SDL_KMOD_CTRL) != 0;
        if (!e.key.repeat && (k == SDLK_F1 || k == SDLK_F10 || (ctrl && k == SDLK_L))) {
            input(RECOMP_RUNTIME_UI_INPUT_TOGGLE);
            return 1;
        }
        if (!open) return 0;
        // sfex2p-port (0009): Q/E, Page Up/Down and Tab change the section.
        if (!recomp_runtime_ui_wants_text_input(ui)) {
            const bool shift = (e.key.mod & SDL_KMOD_SHIFT) != 0;
            if (k == SDLK_Q || k == SDLK_PAGEUP || (k == SDLK_TAB && shift)) { step_section(-1); return 1; }
            if (k == SDLK_E || k == SDLK_PAGEDOWN || k == SDLK_TAB) { step_section(1); return 1; }
        }
        const int in = key_input((int)k);
        if (in >= 0) nav(in, e.key.repeat ? 1 : 0);
        return 1;
    }
    if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
        const bool down = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        // The Guide / PS button always opens and closes the menu, as in the
        // other ports; SELECT + START is the port's (it hides both from the
        // game, sfex_port.c).
        if (e.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE) {
            if (down) input(RECOMP_RUNTIME_UI_INPUT_TOGGLE);
            return 1;
        }
        if (!open) return 0;
        if (down) {
            int in = -1;
            switch (e.gbutton.button) {
            case SDL_GAMEPAD_BUTTON_DPAD_UP: in = RECOMP_RUNTIME_UI_INPUT_UP; break;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN: in = RECOMP_RUNTIME_UI_INPUT_DOWN; break;
            case SDL_GAMEPAD_BUTTON_DPAD_LEFT: in = RECOMP_RUNTIME_UI_INPUT_LEFT; break;
            case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: in = RECOMP_RUNTIME_UI_INPUT_RIGHT; break;
            case SDL_GAMEPAD_BUTTON_SOUTH: in = RECOMP_RUNTIME_UI_INPUT_ACCEPT; break;
            case SDL_GAMEPAD_BUTTON_EAST: in = RECOMP_RUNTIME_UI_INPUT_BACK; break;
            case SDL_GAMEPAD_BUTTON_START: input(RECOMP_RUNTIME_UI_INPUT_TOGGLE); return 1;
            // sfex2p-port (0009): L1 / R1 change the section.
            case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: step_section(-1); return 1;
            case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: step_section(1); return 1;
            default: break;
            }
            if (in >= 0) nav(in, 0);
        }
        return 1;
    }
    if (!open) return 0;
    // Mouse: point, left button to open or change, right button to go back.
    if (e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_WHEEL) {
        if (e.type == SDL_EVENT_MOUSE_WHEEL) {
            if (e.wheel.y != 0) nav(e.wheel.y > 0 ? RECOMP_RUNTIME_UI_INPUT_UP : RECOMP_RUNTIME_UI_INPUT_DOWN, 1);
            return 1;
        }
        const bool move = e.type == SDL_EVENT_MOUSE_MOTION;
        SDL_Window *win = SDL_GetWindowFromID(move ? e.motion.windowID : e.button.windowID);
        int ww = 0, wh = 0, fw = 0, fh = 0;
        panel_size(&fw, &fh);
        if (!win || !SDL_GetWindowSize(win, &ww, &wh) || ww <= 0 || wh <= 0) return 1;
        const float x = (move ? e.motion.x : e.button.x) * fw / ww, y = (move ? e.motion.y : e.button.y) * fh / wh;
        if (move) panel_mouse(x, y, 0);
        else if (e.button.button == SDL_BUTTON_LEFT) panel_mouse(x, y, 1);
        else if (e.button.button == SDL_BUTTON_RIGHT) nav(RECOMP_RUNTIME_UI_INPUT_BACK, 0);
        return 1;
    }
    // 0013: L2 / R2 change the section like L1 / R1; the left stick moves like
    // the d-pad (arcade sticks in LS mode). Edges only, no auto-repeat.
    if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && e.gaxis.axis < SDL_GAMEPAD_AXIS_COUNT) {
        static int s_axis_dir[SDL_GAMEPAD_AXIS_COUNT];
        const int ax = e.gaxis.axis;
        const int dir = e.gaxis.value > 24000 ? 1 : (e.gaxis.value < -24000 ? -1 : 0);
        const int was = s_axis_dir[ax];
        if (dir == was || (dir == 0 && (e.gaxis.value > 12000 || e.gaxis.value < -12000))) return 1;
        s_axis_dir[ax] = dir;
        if (!dir) return 1;
        if (ax == SDL_GAMEPAD_AXIS_LEFT_TRIGGER) step_section(-1);
        else if (ax == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) step_section(1);
        else if (ax == SDL_GAMEPAD_AXIS_LEFTX) nav(dir < 0 ? RECOMP_RUNTIME_UI_INPUT_LEFT : RECOMP_RUNTIME_UI_INPUT_RIGHT, 0);
        else if (ax == SDL_GAMEPAD_AXIS_LEFTY) nav(dir < 0 ? RECOMP_RUNTIME_UI_INPUT_UP : RECOMP_RUNTIME_UI_INPUT_DOWN, 0);
        return 1;
    }
    switch (e.type) {  // the game sees no input while the menu is open
    case SDL_EVENT_KEY_UP: case SDL_EVENT_TEXT_INPUT: case SDL_EVENT_GAMEPAD_AXIS_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        return 1;
    default:
        return 0;
    }
#else
    (void)e; (void)open;
    return 0;  // SDL2 hosts: drive it with recomp_ui_psx_menu_input()
#endif
}

void draw(int w, int h) {
    std::lock_guard<std::mutex> lk(lock());
    RecompRuntimeUi *ui = model();
    if (!ui || !recomp_runtime_ui_is_open(ui) || w <= 0 || h <= 0) return;
    ImGuiContext *prev = ImGui::GetCurrentContext();
    if (!g_ctx) {
        g_ctx = ImGui::CreateContext();
        ImGui::SetCurrentContext(g_ctx);
        ImGui::GetIO().IniFilename = nullptr;
    }
    ImGui::SetCurrentContext(g_ctx);
    if (!g_gl_ready) g_gl_ready = ImGui_ImplOpenGL3_Init(nullptr);
    if (!g_gl_ready) { ImGui::SetCurrentContext(prev); return; }
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)w, (float)h);
    io.DisplayFramebufferScale = ImVec2(1, 1);
    // The panel does its own pointer (panel_mouse): ImGui only draws.
    io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    const uint64_t now = SDL_GetPerformanceCounter();
    const uint64_t frequency = SDL_GetPerformanceFrequency();
    io.DeltaTime = g_last_ns && now > g_last_ns && frequency
        ? (float)((double)(now - g_last_ns) / (double)frequency) : 1.0f / 60.0f;
    g_last_ns = now;
    ctl_tick();
    ImGui_ImplOpenGL3_NewFrame();
    ImGui::NewFrame();
    panel_draw(ui, w, h);
    menu_remember_spot();
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    ImGui::SetCurrentContext(prev);
}

void release_gl() {
    std::lock_guard<std::mutex> lk(lock());
    if (!g_ctx) return;
    ImGuiContext *prev = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(g_ctx);
    if (g_gl_ready) ImGui_ImplOpenGL3_Shutdown();
    ImGui::DestroyContext(g_ctx);
    ImGui::SetCurrentContext(prev == g_ctx ? nullptr : prev);
    g_ctx = nullptr;
    g_gl_ready = false;
    g_last_ns = 0;
}

}  // namespace rui_psx

#endif  // RUI_PSX_HAS_MENU_HOST
