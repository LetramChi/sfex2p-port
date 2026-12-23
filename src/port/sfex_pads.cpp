/* sfex_pads.cpp - controles en un hilo aparte (ver sfex_pads.h). */
#include "sfex_pads.h"

extern "C" {
#include "sfex_log.h"
}

#include <atomic>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
/* A mano, para no traer windows.h. */
extern "C" __declspec(dllimport) long __stdcall CoInitializeEx(void*, unsigned long);
extern "C" __declspec(dllimport) void __stdcall CoUninitialize(void);
#endif

namespace {

constexpr Uint64 kStaleMs = 200;    /* sin vueltas del hilo: lo leido ya no vale */

struct Pad {
    SDL_JoystickID id = 0;
    SDL_Gamepad* real = nullptr;
    SDL_Joystick* joystick = nullptr;
    SDL_GUID guid{};
    std::string name;
    Uint16 vendor = 0, product = 0;
    Uint32 has_axis = 0;
    std::atomic<bool> connected{true};
    std::atomic<Uint32> buttons{0};
    std::atomic<Sint16> axes[SDL_GAMEPAD_AXIS_COUNT]{};
    /* pedido de vibracion: serie, fuerzas y duracion */
    std::atomic<unsigned> rumble_serial{0};
    std::atomic<Uint32> rumble_power{0}, rumble_ms{0};
    unsigned rumble_done = 0;       /* solo el hilo */
};

struct Hub {
    std::mutex guard;               /* protege `pads`; nunca durante una llamada a SDL */
    std::vector<std::unique_ptr<Pad>> pads;     /* crece hasta parar: el juego guarda punteros */
    std::thread worker;
    std::atomic<bool> running{false}, ready{false}, quit{false}, finished{true};
    std::atomic<Uint64> beat{0};
};

/* Nunca se destruye: al cerrar, el hilo puede estar dentro de Windows. */
Hub& hub()
{
    static Hub* h = new Hub;
    return *h;
}

template <class F> Pad* find(F match)
{
    Hub& h = hub();
    if (!h.ready) return nullptr;
    std::lock_guard<std::mutex> lock(h.guard);
    for (auto& p : h.pads)
        if (match(*p)) return p.get();
    return nullptr;
}
Pad* of(SDL_Gamepad* g) { return g ? find([g](Pad& p) { return p.real == g; }) : nullptr; }
Pad* of(SDL_Joystick* j) { return j ? find([j](Pad& p) { return p.joystick == j; }) : nullptr; }
Pad* of(SDL_JoystickID id) { return find([id](Pad& p) { return p.id == id && p.real; }); }

bool stale()
{
    const Uint64 b = hub().beat, now = SDL_GetTicks();
    return now > b && now - b > kStaleMs;
}

void push(Uint32 type, SDL_JoystickID id)
{
    SDL_Event e;
    SDL_zero(e);
    e.type = type;
    e.gdevice.which = id;
    SDL_PushEvent(&e);
}

void add(Hub& h, SDL_JoystickID id)
{
    auto p = std::make_unique<Pad>();
    p->id = id;
    p->real = SDL_OpenGamepad(id);      /* si falla queda anotado, para no insistir */
    p->guid = SDL_GetGamepadGUIDForID(id);
    if (p->real) {
        p->joystick = SDL_GetGamepadJoystick(p->real);
        if (const char* n = SDL_GetGamepadName(p->real)) p->name = n;
        p->vendor = SDL_GetGamepadVendor(p->real);
        p->product = SDL_GetGamepadProduct(p->real);
        for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT; a++)
            if (SDL_GamepadHasAxis(p->real, (SDL_GamepadAxis)a)) p->has_axis |= 1u << a;
    } else {
        p->connected = false;
    }
    std::lock_guard<std::mutex> lock(h.guard);
    h.pads.push_back(std::move(p));
}

void read(Pad& p)
{
    Uint32 buttons = 0;
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT && b < 32; b++)
        if (SDL_GetGamepadButton(p.real, (SDL_GamepadButton)b)) buttons |= 1u << b;
    p.buttons = buttons;
    for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT; a++)
        p.axes[a] = SDL_GetGamepadAxis(p.real, (SDL_GamepadAxis)a);
    const unsigned serial = p.rumble_serial;
    if (serial != p.rumble_done) {
        p.rumble_done = serial;
        const Uint32 power = p.rumble_power;
        SDL_RumbleGamepad(p.real, (Uint16)(power >> 16), (Uint16)power, p.rumble_ms);
    }
}

/* Una vuelta. Solo este hilo cambia la lista, asi que la recorre sin candado. */
void step(Hub& h)
{
    SDL_UpdateJoysticks();
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    for (int i = 0; i < count; i++) {
        bool known = false;
        for (auto& p : h.pads) known = known || p->id == ids[i];
        if (known) continue;
        add(h, ids[i]);
        /* SDL ya aviso, pero antes de que estuviera en la copia. */
        if (h.ready) {
            push(SDL_EVENT_GAMEPAD_ADDED, ids[i]);
            sfex_logf("sfex: control conectado: %s\n", h.pads.back()->name.c_str());
        }
    }
    SDL_free(ids);
    for (auto& p : h.pads) {
        if (!p->connected) continue;
        if (SDL_GamepadConnected(p->real)) { read(*p); continue; }
        /* No se cierra: el juego puede tener el puntero y SDL ya no lo lee. */
        p->buttons = 0;
        for (auto& a : p->axes) a = 0;
        p->connected = false;
        push(SDL_EVENT_GAMEPAD_REMOVED, p->id);
        sfex_logf("sfex: control desconectado: %s\n", p->name.c_str());
    }
}

void loop()
{
    Hub& h = hub();
#ifdef _WIN32
    const bool com = CoInitializeEx(nullptr, 0) >= 0;
#endif
    while (!h.quit) {
        const Uint64 t0 = SDL_GetTicks();
        step(h);
        const Uint64 t1 = SDL_GetTicks();
        if (h.ready && t1 - t0 > kStaleMs)
            sfex_logf("sfex: Windows tardo %u ms en revisar los controles (el juego sigue)\n",
                      (unsigned)(t1 - t0));
        h.beat = t1;
        h.ready = true;
        SDL_DelayNS(1000000);
    }
#ifdef _WIN32
    if (com) CoUninitialize();
#endif
    h.finished = true;
}

}  // namespace

void sfex_pads_vblank(void)
{
    Hub& h = hub();
    if (h.running || !SDL_WasInit(SDL_INIT_GAMEPAD)) return;
    static bool registered;
    if (!registered) { registered = true; std::atexit(sfex_pads_stop); }
    h.running = true;
    h.quit = false;
    h.finished = false;
    SDL_SetHint(SDL_HINT_AUTO_UPDATE_JOYSTICKS, "0");   /* SDL_PollEvent ya no los toca */
    h.beat = SDL_GetTicks();
    h.worker = std::thread(loop);
}

void sfex_pads_stop(void)
{
    Hub& h = hub();
    if (!h.running) return;
    h.quit = true;
    /* Si esta dentro de una busqueda larga, no se espera para cerrar. */
    for (int i = 0; i < 300 && !h.finished; i++) SDL_Delay(1);
    if (!h.finished) { h.ready = false; h.worker.detach(); return; }
    h.worker.join();
    h.ready = false;
    { std::lock_guard<std::mutex> lock(h.guard); h.pads.clear(); }
    SDL_SetHint(SDL_HINT_AUTO_UPDATE_JOYSTICKS, "1");
    h.running = false;
}

SDL_JoystickID* sfex_pads_list(int* count)
{
    Hub& h = hub();
    if (!h.ready) return SDL_GetGamepads(count);
    std::lock_guard<std::mutex> lock(h.guard);
    auto* out = (SDL_JoystickID*)SDL_calloc(h.pads.size() + 1, sizeof(SDL_JoystickID));
    int n = 0;
    for (auto& p : h.pads)
        if (out && p->connected) out[n++] = p->id;
    if (count) *count = n;
    return out;
}
bool sfex_pads_is_gamepad(SDL_JoystickID id)
{
    if (!hub().ready) return SDL_IsGamepad(id);
    Pad* p = of(id);
    return p && p->connected;
}
SDL_Gamepad* sfex_pads_open(SDL_JoystickID id)
{
    if (!hub().ready) return SDL_OpenGamepad(id);
    Pad* p = of(id);
    return p && p->connected ? p->real : nullptr;
}
SDL_Gamepad* sfex_pads_from_id(SDL_JoystickID id)
{
    return hub().ready ? sfex_pads_open(id) : SDL_GetGamepadFromID(id);
}
void sfex_pads_close(SDL_Gamepad* g)
{
    if (!of(g)) SDL_CloseGamepad(g);    /* los de la copia los suelta SDL_Quit */
}
bool sfex_pads_connected(SDL_Gamepad* g)
{
    Pad* p = of(g);
    return p ? p->connected.load() : SDL_GamepadConnected(g);
}
bool sfex_pads_button(SDL_Gamepad* g, SDL_GamepadButton b)
{
    Pad* p = of(g);
    if (!p) return SDL_GetGamepadButton(g, b);
    return b >= 0 && b < 32 && !stale() && (p->buttons >> b & 1u);
}
Sint16 sfex_pads_axis(SDL_Gamepad* g, SDL_GamepadAxis a)
{
    Pad* p = of(g);
    if (!p) return SDL_GetGamepadAxis(g, a);
    return a >= 0 && a < SDL_GAMEPAD_AXIS_COUNT && !stale() ? p->axes[a].load() : (Sint16)0;
}
bool sfex_pads_has_axis(SDL_Gamepad* g, SDL_GamepadAxis a)
{
    Pad* p = of(g);
    if (!p) return SDL_GamepadHasAxis(g, a);
    return a >= 0 && a < SDL_GAMEPAD_AXIS_COUNT && (p->has_axis >> a & 1u);
}
const char* sfex_pads_name(SDL_Gamepad* g)
{
    Pad* p = of(g);
    if (!p) return SDL_GetGamepadName(g);
    return p->name.empty() ? nullptr : p->name.c_str();
}
const char* sfex_pads_name_for_id(SDL_JoystickID id)
{
    if (!hub().ready) return SDL_GetGamepadNameForID(id);
    Pad* p = of(id);
    return p && !p->name.empty() ? p->name.c_str() : nullptr;
}
Uint16 sfex_pads_vendor(SDL_Gamepad* g)
{
    Pad* p = of(g);
    return p ? p->vendor : SDL_GetGamepadVendor(g);
}
Uint16 sfex_pads_product(SDL_Gamepad* g)
{
    Pad* p = of(g);
    return p ? p->product : SDL_GetGamepadProduct(g);
}
SDL_GUID sfex_pads_guid_for_id(SDL_JoystickID id)
{
    if (!hub().ready) return SDL_GetJoystickGUIDForID(id);
    Pad* p = of(id);
    return p ? p->guid : SDL_GUID{};
}
SDL_Joystick* sfex_pads_joystick(SDL_Gamepad* g)
{
    Pad* p = of(g);
    return p ? p->joystick : SDL_GetGamepadJoystick(g);
}
SDL_JoystickID sfex_pads_joystick_id(SDL_Joystick* j)
{
    Pad* p = of(j);
    return p ? p->id : SDL_GetJoystickID(j);
}
SDL_GUID sfex_pads_joystick_guid(SDL_Joystick* j)
{
    Pad* p = of(j);
    return p ? p->guid : SDL_GetJoystickGUID(j);
}
bool sfex_pads_rumble(SDL_Gamepad* g, Uint16 low, Uint16 high, Uint32 ms)
{
    Pad* p = of(g);
    if (!p) return SDL_RumbleGamepad(g, low, high, ms);
    p->rumble_power = (Uint32)low << 16 | high;
    p->rumble_ms = ms;
    p->rumble_serial++;
    return true;
}
void sfex_pads_update(void)
{
    if (!hub().running) SDL_UpdateGamepads();
}
void sfex_pads_destroy_window(SDL_Window* window)
{
    sfex_pads_stop();
    SDL_DestroyWindow(window);
}
void sfex_pads_sdl_quit(void)
{
    sfex_pads_stop();
    SDL_Quit();
}
