/* sfex_port.c - plugins propios del port (paquete mods/preloaded sfex.port).
 *
 *  sfex.exit-dialog   Esc pausa y pregunta EXIT GAME? NO / YES (NO por
 *                     defecto).
 *  sfex.menu-button   boton del control que abre el menu (SELECT + START...).
 *  sfex.fast-loading  acelera el ritmo de pared mientras el juego lee del CD.
 *  sfex.cd-speed      lector de CD emulado mas rapido (experimental).
 *  sfex.unlock-all    todo desbloqueado.
 *  sfex.wide-overlay  ventana 16:9 con paneles laterales (sfex_wide.c).
 *  sfex.image-position imagen completa y con la proporcion del arcade.
 *  sfex.dummy-record  Practice: L3/F4 graba al dummy con el control de P1,
 *                     R3/F2 lo reproduce (sfex_training.c).
 *
 * Todo con APIs publicas de psxrecomp (mod_plugins.h, host_overlay.h).
 */
#include "sfex_log.h"
#include "sfex_netbench.h"
#include "sfex_exit_dialog.h"
#include "sfex_panel.h"
#include "sfex_hud_gl.h"
#include "sfex_wide.h"

#include "host_overlay.h"
#include "host_osd.h"
#include "sfex_data.h"
#include "mod_plugins.h"
#include "psx_rewind.h"
#include "psx_runtime_menu.h"
#include "psx_savestate_menu.h"
#include "sfex_training.h"
#include "sfex_replay.h"
#include "psx_menu_host.h"
#include "host_keymap.h"
#include "psx_sdl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SFEX_PKG "sfex.port"

#ifndef SDLK_A
#define SDLK_A SDLK_a
#define SDLK_D SDLK_d
#endif

/* --- RAM del juego (docs/RAM_MAP.md), para el registro de entrada -------- */
#define RAM_SCENE      0x801DDEBDu /* 4 = modulo de menus */
#define RAM_MENU_SUB   0x800D0553u /* 0 = grilla principal de MODE SELECT */

/* --- botones PS1 (activos en bajo) ---------------------------------------- */
#define PAD_SELECT 0x0001u
#define PAD_START 0x0008u
#define PAD_ALL   0xFFFFu

/* ========================================================================== *
 *  Dialogo de salida
 * ========================================================================== */
static int s_exit_enabled;      /* feature exit-dialog activa esta sesion */
static int s_paused;            /* empujamos una pausa del host */
static int s_open_request;      /* abrir el dialogo en el proximo vblank */
static int s_latch_pending[2];  /* al cerrar: soltar lo que siga presionado */
static uint32_t s_latch_mask[2];
static uint32_t s_prev_pressed[2];
static int s_axis_dir;          /* stick izquierdo: -1/0/+1 para detectar flanco */

/* Opcion "Hold SELECT": mantenido (solo, sin otro boton) en cualquier pantalla y con
 * cualquier jugador abre el menu F10: sirve en sticks y hitbox sin L3. El
 * juego lo sigue recibiendo: fuera de Practice no lo usa; en Practice SELECT
 * es su reinicio de posicion (se reinicia tambien al mantenerlo). Va por
 * tiempo, no por cuadros: lo revisan los vblank de exit-dialog y de
 * wide-overlay, y cualquiera de los dos basta. */
#define HOLD_MS      1000
#define HOLD_SHOW_MS  200    /* el indicador aparece tras 0,2 s */
static int s_sel_player = -1;   /* quien mantiene SELECT; -1 nadie */
static Uint64 s_sel_t0;
static int s_sel_cancel;        /* lo solto o apreto otro boton */
static int s_sel_shown;         /* el indicador esta en pantalla */

/* Boton de menu del control (opcion "Menu button" en CONTROLS). Guide / PS
 * abre siempre (recomp-ui, psx_menu_provider_imgui.cpp); esto agrega otro.
 * SELECT + START: el juego usa los dos por separado (START pausa y en MODE
 * SELECT vuelve al titulo; SELECT reinicia la posicion en Practice), asi que
 * al apretar uno solo se le oculta al juego 80 ms. Si llega el otro, se abre
 * el menu y no recibe ninguno; si no, lo recibe con ese retraso (si se solto
 * antes, un toque de 60 ms). Con otro boton apretado no se toca nada: el
 * reinicio L1+L2+R1+R2+START+SELECT y START + golpe siguen como siempre. */
enum { MENU_GUIDE, MENU_SELECT_START, MENU_HOLD_SELECT };
static int s_menu_button = MENU_SELECT_START;
#define CHORD_MS 80
#define TAP_MS   60
static struct { uint32_t wait, tap; Uint64 t0, tap_until; } s_chord[2];
static int s_menu_request;      /* abrir el menu en el proximo vblank */

static int menu_is_open(void);
static int training_key(const void* event);
static int other_menu_open(void)
{
    int ss_open = 0, sel = 0, unavail = 0;
    psx_savestate_menu_get_state(&ss_open, &sel, &unavail);
    return ss_open || psx_runtime_menu_is_open() || menu_is_open() || psx_rewind_is_open() ||
           psx_host_pause_depth() > 0;
}

static void dlg_open(void)
{
    if (sfex_dlg_is_open() || other_menu_open()) return;
    if (!psx_host_pause_push("sfex_exit")) return; /* rechazado (p. ej. en red) */
    s_paused = 1;
    psx_host_set_ui_capture(1);
    sfex_dlg_open();
    sfex_hud_publish(1);
}

static void quit_game(void)
{
    SDL_Event e;
    memset(&e, 0, sizeof(e));
#if defined(PSX_SDL3)
    e.type = SDL_EVENT_QUIT;
#else
    e.type = SDL_QUIT;
#endif
    SDL_PushEvent(&e);
}

static void dlg_close(SfexDlgResult r)
{
    sfex_hud_publish(0);
    psx_host_set_ui_capture(0);
    if (s_paused) { psx_host_pause_pop(); s_paused = 0; }
    s_latch_pending[0] = s_latch_pending[1] = 1;
    if (r == SFEX_DLG_CLOSED_YES) quit_game();
}

static void dlg_action(SfexDlgAction a)
{
    SfexDlgResult r = sfex_dlg_input(a);
    if (r == SFEX_DLG_OPEN) sfex_hud_publish(1);
    else dlg_close(r);
}

/* El runtime tiene UNA sola captura de eventos y el menu en pantalla (F10,
 * recomp-ui) usa la misma. Nuestra captura se registra despues que la suya
 * (primer vblank) y le reenvia todo lo que no usa, para no romper F10. */
#if defined(__GNUC__)
extern const PsxMenuProvider* recomp_ui_psx_menu_provider(void) __attribute__((weak));
/* Pagina de atajos del menu F10 (patch recomp-ui 0008): nombres de las teclas
 * configuradas en el runtime (config.ini [KeyMap]). */
extern void recomp_ui_psx_menu_set_hotkey_label(
    const char* (*fn)(int action, char* out, size_t cap)) __attribute__((weak));
static const char* hotkey_label(int action, char* out, size_t cap)
{
    return host_keymap_label((HostKeymapAction)action, out, cap);
}
/* Controles del menu F10 (patch recomp-ui 0012): la distribucion de golpes
 * del propio juego (BUTTON CONFIG, docs/RAM_MAP.md). */
extern void recomp_ui_psx_menu_set_attack_buttons(int (*fn)(int player, int attack))
    __attribute__((weak));
#define RAM_BTN_CFG 0x801F54A0u
/* Valor del juego = boton PS1 >> 8 -> indice de boton del menu (kPsxPadButtons). */
static int cfg_to_button(uint8_t v)
{
    switch (v) {
    case 0x01: return 9;   /* L2 */
    case 0x02: return 11;  /* R2 */
    case 0x04: return 8;   /* L1 */
    case 0x08: return 10;  /* R1 */
    case 0x10: return 4;   /* triangulo */
    case 0x20: return 5;   /* circulo */
    case 0x40: return 6;   /* X */
    case 0x80: return 7;   /* cuadrado */
    default:   return -1;
    }
}
static int attack_button(int player, int attack)
{
    if (player < 0 || player > 1 || attack < 0 || attack > 9) return -1;
    const uint32_t base = RAM_BTN_CFG + (uint32_t)player * 10u;
    const uint8_t v = psx_mod_read_byte(base + (uint32_t)attack);
    if (attack >= 6) {
        /* Los 4 atajos siempre tienen un boton; solo vale el que no se repite. */
        int same = 0;
        for (uint32_t i = 6; i < 10; i++) same += psx_mod_read_byte(base + i) == v;
        if (same != 1) return -1;
    }
    return cfg_to_button(v);
}
#endif
static const PsxMenuProvider* menu_provider(void)
{
    const PsxMenuProvider* p = psx_menu_provider();
#if defined(__GNUC__)
    if (!p && recomp_ui_psx_menu_provider) p = recomp_ui_psx_menu_provider();
#endif
    return p;
}
static int forward_to_menu(const void* event)
{
    const PsxMenuProvider* p = menu_provider();
    return (p && p->event) ? p->event(p->ctx, event) : 0;
}
static int menu_is_open(void)
{
    const PsxMenuProvider* p = menu_provider();
    return p && p->is_open && p->is_open(p->ctx);
}
static int sink_inner(const void* event);
/* Alt+Enter (pantalla completa del runtime): Enter tambien es START en el
 * teclado. Al cambiar de ventana a pantalla completa Windows quita y devuelve
 * el foco: SDL suelta las teclas y, si Enter sigue abajo, la vuelve a
 * presionar unos cuadros despues (sin Alt). Por eso, tras un Alt+Enter, START
 * queda oculto al juego al menos ALT_ENTER_GUARD_MS y, despues, mientras Enter
 * siga presionado; si START esta presionado al terminar, se suelta recien
 * cuando el jugador lo suelta. */
#define ALT_ENTER_GUARD_MS 1000
static int s_alt_enter_hold;
static Uint64 s_alt_enter_until;
static void note_alt_enter(const void* event)
{
    const SDL_Event* e = (const SDL_Event*)event;
#if defined(PSX_SDL3)
    if (e->type != SDL_EVENT_KEY_DOWN || e->key.repeat) return;
    SDL_Keycode key = e->key.key;
    int alt = (e->key.mod & SDL_KMOD_ALT) != 0;
#else
    if (e->type != SDL_KEYDOWN || e->key.repeat) return;
    SDL_Keycode key = e->key.keysym.sym;
    int alt = (e->key.keysym.mod & KMOD_ALT) != 0;
#endif
    if (alt && (key == SDLK_RETURN || key == SDLK_KP_ENTER)) {
        s_alt_enter_hold = 1;
        s_alt_enter_until = (Uint64)SDL_GetTicks() + ALT_ENTER_GUARD_MS;
    }
}

static int enter_key_down(void)
{
    const Uint8* k = SDL_GetKeyboardState(NULL);   /* psx_sdl.h lo unifica */
    return k && (k[SDL_SCANCODE_RETURN] || k[SDL_SCANCODE_KP_ENTER]);
}

/* El estado del teclado puede actualizarse antes de que el evento KEYDOWN
 * llegue a nuestro sink (SDL bombea eventos tambien al presentar): por eso el
 * transform tambien mira en vivo si Alt y Enter estan abajo. */
static int alt_enter_live(void)
{
#if defined(PSX_SDL3)
    int alt = (SDL_GetModState() & SDL_KMOD_ALT) != 0;
#else
    int alt = (SDL_GetModState() & KMOD_ALT) != 0;
#endif
    return alt && enter_key_down();
}

/* Visor de repeticiones: mientras corre, el control y el teclado no llegan
 * al juego, asi que sus botones manejan el visor (sfex_replay.h). Solo sin
 * otro menu abierto; la unica pausa permitida es la del propio visor. */
static int replay_viewer_event(const void* event)
{
    if (!sfex_replay_viewer_active() || sfex_dlg_is_open() || menu_is_open()) return 0;
    int ss_open = 0, sel = 0, unavail = 0;
    psx_savestate_menu_get_state(&ss_open, &sel, &unavail);
    if (ss_open || psx_runtime_menu_is_open() || psx_rewind_is_open()) return 0;
    if (psx_host_pause_depth() != (sfex_replay_viewer_paused() ? 1 : 0)) return 0;
    const SDL_Event* e = (const SDL_Event*)event;
    int action = -1, down = 0;
#if defined(PSX_SDL3)
    if (e->type == SDL_EVENT_KEY_DOWN || e->type == SDL_EVENT_KEY_UP) {
        const SDL_Keycode key = e->key.key;
        const int repeat = e->key.repeat;
        down = e->type == SDL_EVENT_KEY_DOWN && (!repeat || key == SDLK_RIGHT);
#else
    if (e->type == SDL_KEYDOWN || e->type == SDL_KEYUP) {
        const SDL_Keycode key = e->key.keysym.sym;
        const int repeat = e->key.repeat;
        down = e->type == SDL_KEYDOWN && (!repeat || key == SDLK_RIGHT);
#endif
        switch (key) {
        case SDLK_SPACE: case SDLK_P: action = SFEX_RV_PAUSE; break;
        case SDLK_RIGHT:              action = SFEX_RV_STEP; break;
        case SDLK_UP:                 action = SFEX_RV_FASTER; break;
        case SDLK_DOWN:               action = SFEX_RV_SLOWER; break;
        case SDLK_N:                  action = SFEX_RV_NEXT_ROUND; break;
        case SDLK_BACKSPACE:          action = SFEX_RV_STOP; break;
        case SDLK_1:                  action = SFEX_RV_TAKE_P1; break;
        case SDLK_2:                  action = SFEX_RV_TAKE_P2; break;
        default: return 0;
        }
    }
#if defined(PSX_SDL3)
    else if (e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e->type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
        down = e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        switch (e->gbutton.button) {
        case SDL_GAMEPAD_BUTTON_START:          action = SFEX_RV_PAUSE; break;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:     action = SFEX_RV_STEP; break;
        case SDL_GAMEPAD_BUTTON_DPAD_UP:        action = SFEX_RV_FASTER; break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN:      action = SFEX_RV_SLOWER; break;
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: action = SFEX_RV_NEXT_ROUND; break;
        case SDL_GAMEPAD_BUTTON_NORTH:          action = SFEX_RV_STOP; break;
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:  action = SFEX_RV_TAKE_P1; break;
        default: return 0;
        }
    }
    else if (e->type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {   /* L2 es un eje */
        if (e->gaxis.axis != SDL_GAMEPAD_AXIS_LEFT_TRIGGER) return 0;
        static int s_l2_down;
        const int pressed = e->gaxis.value > 16000;
        if (pressed == s_l2_down) return 1;
        s_l2_down = pressed;
        down = pressed;
        action = SFEX_RV_TAKE_P2;
    }
#else
    else if (e->type == SDL_CONTROLLERBUTTONDOWN || e->type == SDL_CONTROLLERBUTTONUP) {
        down = e->type == SDL_CONTROLLERBUTTONDOWN;
        switch (e->cbutton.button) {
        case SDL_CONTROLLER_BUTTON_START:         action = SFEX_RV_PAUSE; break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:    action = SFEX_RV_STEP; break;
        case SDL_CONTROLLER_BUTTON_DPAD_UP:       action = SFEX_RV_FASTER; break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:     action = SFEX_RV_SLOWER; break;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: action = SFEX_RV_NEXT_ROUND; break;
        case SDL_CONTROLLER_BUTTON_Y:             action = SFEX_RV_STOP; break;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:  action = SFEX_RV_TAKE_P1; break;
        default: return 0;
        }
    }
    else if (e->type == SDL_CONTROLLERAXISMOTION) {          /* L2 es un eje */
        if (e->caxis.axis != SDL_CONTROLLER_AXIS_TRIGGERLEFT) return 0;
        static int s_l2_down;
        const int pressed = e->caxis.value > 16000;
        if (pressed == s_l2_down) return 1;
        s_l2_down = pressed;
        down = pressed;
        action = SFEX_RV_TAKE_P2;
    }
#endif
    else {
        return 0;
    }
    if (down) sfex_replay_viewer_action(action);
    return 1;                                  /* la tecla es del visor (tambien al soltarla) */
}

static int sink(const void* event, void* ctx)
{
    (void)ctx;
    note_alt_enter(event);
    if (!sfex_dlg_is_open() && menu_is_open()) return forward_to_menu(event);
    if (replay_viewer_event(event)) return 1;
    if (!sfex_dlg_is_open() && !other_menu_open() && training_key(event)) return 1;
    if (sink_inner(event)) return 1;
    return sfex_dlg_is_open() ? 0 : forward_to_menu(event);
}

/* F4 / F2 en una pelea de Practice: grabar / reproducir al dummy. */
static int training_key(const void* event)
{
    const SDL_Event* e = (const SDL_Event*)event;
#if defined(PSX_SDL3)
    if (e->type != SDL_EVENT_KEY_DOWN && e->type != SDL_EVENT_KEY_UP) return 0;
    return sfex_training_key((int)e->key.key, e->type == SDL_EVENT_KEY_DOWN, e->key.repeat);
#else
    if (e->type != SDL_KEYDOWN && e->type != SDL_KEYUP) return 0;
    return sfex_training_key((int)e->key.keysym.sym, e->type == SDL_KEYDOWN, e->key.repeat);
#endif
}

/* Captura de eventos del host: ve todo antes que el runtime (hilo principal),
 * tambien dentro del bucle de pausa. Devolver 1 consume el evento. */
static int sink_inner(const void* event)
{
    const SDL_Event* e = (const SDL_Event*)event;
    if (!s_exit_enabled) return 0;
#if defined(PSX_SDL3)
    const Uint32 KEYDOWN = SDL_EVENT_KEY_DOWN, KEYUP = SDL_EVENT_KEY_UP;
    const Uint32 PADDOWN = SDL_EVENT_GAMEPAD_BUTTON_DOWN, PADUP = SDL_EVENT_GAMEPAD_BUTTON_UP;
    const Uint32 AXIS = SDL_EVENT_GAMEPAD_AXIS_MOTION;
#else
    const Uint32 KEYDOWN = SDL_KEYDOWN, KEYUP = SDL_KEYUP;
    const Uint32 PADDOWN = SDL_CONTROLLERBUTTONDOWN, PADUP = SDL_CONTROLLERBUTTONUP;
    const Uint32 AXIS = SDL_CONTROLLERAXISMOTION;
#endif

    if (e->type == KEYDOWN || e->type == KEYUP) {
#if defined(PSX_SDL3)
        SDL_Keycode key = e->key.key;
        int repeat = e->key.repeat;
#else
        SDL_Keycode key = e->key.keysym.sym;
        int repeat = e->key.repeat;
#endif
        if (!sfex_dlg_is_open()) {
            if (e->type == KEYDOWN && !repeat && key == SDLK_ESCAPE && !other_menu_open()) {
                dlg_open();
                return sfex_dlg_is_open();
            }
            return 0;
        }
        if (e->type == KEYDOWN && !repeat) {
            switch (key) {
            case SDLK_LEFT:  case SDLK_A: dlg_action(SFEX_DLG_LEFT); break;
            case SDLK_RIGHT: case SDLK_D: dlg_action(SFEX_DLG_RIGHT); break;
            case SDLK_UP: case SDLK_DOWN: case SDLK_TAB: dlg_action(SFEX_DLG_TOGGLE); break;
            case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE: dlg_action(SFEX_DLG_ACCEPT); break;
            case SDLK_ESCAPE: case SDLK_BACKSPACE: dlg_action(SFEX_DLG_CANCEL); break;
            default: break;
            }
        }
        return 1; /* con el dialogo abierto el teclado es del dialogo */
    }

    if (!sfex_dlg_is_open()) return 0;

    if (e->type == PADDOWN) {
#if defined(PSX_SDL3)
        int b = e->gbutton.button;
        switch (b) {
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT:  dlg_action(SFEX_DLG_LEFT); break;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: dlg_action(SFEX_DLG_RIGHT); break;
        case SDL_GAMEPAD_BUTTON_DPAD_UP: case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
            dlg_action(SFEX_DLG_TOGGLE); break;
        case SDL_GAMEPAD_BUTTON_SOUTH: case SDL_GAMEPAD_BUTTON_START:
            dlg_action(SFEX_DLG_ACCEPT); break;
        case SDL_GAMEPAD_BUTTON_EAST: case SDL_GAMEPAD_BUTTON_BACK:
            dlg_action(SFEX_DLG_CANCEL); break;
        default: break;
        }
#else
        int b = e->cbutton.button;
        switch (b) {
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:  dlg_action(SFEX_DLG_LEFT); break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: dlg_action(SFEX_DLG_RIGHT); break;
        case SDL_CONTROLLER_BUTTON_DPAD_UP: case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
            dlg_action(SFEX_DLG_TOGGLE); break;
        case SDL_CONTROLLER_BUTTON_A: case SDL_CONTROLLER_BUTTON_START:
            dlg_action(SFEX_DLG_ACCEPT); break;
        case SDL_CONTROLLER_BUTTON_B: case SDL_CONTROLLER_BUTTON_BACK:
            dlg_action(SFEX_DLG_CANCEL); break;
        default: break;
        }
#endif
        return 1;
    }
    if (e->type == PADUP) return 1;
    if (e->type == AXIS) {
#if defined(PSX_SDL3)
        int axis = e->gaxis.axis, v = e->gaxis.value;
        const int AX_X = SDL_GAMEPAD_AXIS_LEFTX;
#else
        int axis = e->caxis.axis, v = e->caxis.value;
        const int AX_X = SDL_CONTROLLER_AXIS_LEFTX;
#endif
        if (axis == AX_X) {
            int dir = v < -16000 ? -1 : (v > 16000 ? 1 : 0);
            if (dir != s_axis_dir && dir != 0)
                dlg_action(dir < 0 ? SFEX_DLG_LEFT : SFEX_DLG_RIGHT);
            s_axis_dir = dir;
        }
        return 1;
    }
    return 0;
}

/* Transform de pad (hilo principal, antes de que el juego lea el control):
 *  - START recien presionado en MODE SELECT: se lo oculta al juego y se pide
 *    abrir el dialogo en el proximo vblank (ahi se pausa).
 *  - Al cerrar el dialogo: lo que siga presionado (START, X...) se oculta
 *    hasta soltarlo, para que no le llegue al juego. */
static unsigned s_diag_calls;
static int s_diag_on; /* SFEX_DEBUG_INPUT=1 para ver el log de botones */
static int transform_inner(const PSXModPadFrame* f, PSXModPadOutput* out);
static int transform_common(const PSXModPadFrame* f, PSXModPadOutput* out)
{
    uint32_t in_buttons = f->buttons, in_type = f->type, stock = out->buttons;
    int r = transform_inner(f, out);
    unsigned n = ++s_diag_calls;
    static uint32_t s_diag_last_in = 0xFFFFFFFFu;
    int in_changed = in_buttons != s_diag_last_in;
    s_diag_last_in = in_buttons;
    if (s_diag_on && (n <= 4 || n % 600 == 0 || in_changed))
        sfex_logf("sfex: pad[%u] #%u in=0x%04x type=%u stock=0x%04x -> %s out=0x%04x type=%u"
                " (dlg=%d req=%d latch=0x%04x escena=%u sub=%u)\n",
                (unsigned)f->player, n, (unsigned)in_buttons, (unsigned)in_type,
                (unsigned)stock, r ? "aplica" : "stock", (unsigned)out->buttons,
                (unsigned)out->type, sfex_dlg_is_open(), s_open_request,
                (unsigned)s_latch_mask[f->player & 1u],
                (unsigned)psx_mod_read_byte(RAM_SCENE), (unsigned)psx_mod_read_byte(RAM_MENU_SUB));
    return r;
}
/* SELECT + START. Devuelve lo que se le oculta al juego en esta lectura (el
 * control se lee mas de una vez por cuadro: todo va por reloj). */
static uint32_t chord_filter(uint32_t p, uint32_t pressed, uint32_t newly, PSXModPadOutput* out)
{
    const uint32_t both = PAD_START | PAD_SELECT, held = pressed & both;
    const Uint64 now = (Uint64)SDL_GetTicks();
    uint32_t hide = 0;
    if (s_menu_button != MENU_SELECT_START || sfex_dlg_is_open() || other_menu_open()) {
        s_chord[p].wait = s_chord[p].tap = 0;
        return 0;
    }
    if (pressed & ~both) {
        s_chord[p].wait = 0;                        /* con otro boton: pasa todo */
    } else if (held == both && (newly & both)) {
        s_chord[p].wait = s_chord[p].tap = 0;
        s_latch_mask[p] |= both;                    /* ocultos hasta soltarlos */
        s_menu_request = 1;
        hide = both;
    } else {
        if (newly & both) { s_chord[p].wait = newly & both; s_chord[p].t0 = now; }
        if (s_chord[p].wait) {
            if (!(s_chord[p].wait & pressed)) {     /* toque corto */
                s_chord[p].tap = s_chord[p].wait;
                s_chord[p].tap_until = now + TAP_MS;
                s_chord[p].wait = 0;
            } else if (now - s_chord[p].t0 >= CHORD_MS) {
                s_chord[p].wait = 0;
            } else {
                hide = s_chord[p].wait;
            }
        }
    }
    if (s_chord[p].tap) {
        if (now < s_chord[p].tap_until) { out->buttons &= ~s_chord[p].tap; }
        else s_chord[p].tap = 0;
    }
    out->buttons |= hide;
    return hide;
}

static int transform_inner(const PSXModPadFrame* f, PSXModPadOutput* out)
{
    uint32_t p = f->player & 1u;
    uint32_t pressed = ~f->buttons & PAD_ALL;
    uint32_t newly = pressed & ~s_prev_pressed[p];
    s_prev_pressed[p] = pressed;
    int changed = 0;

    if (s_latch_pending[p]) {
        s_latch_mask[p] = pressed;
        s_latch_pending[p] = 0;
    }
    /* Sin lecturas un rato: el juego estuvo detenido (menu). El START o SELECT
     * con que se cerro no le llega. */
    static Uint64 s_last_read[2];
    const Uint64 read_at = (Uint64)SDL_GetTicks();
    if (s_last_read[p] && read_at - s_last_read[p] > 150) {
        s_latch_mask[p] |= pressed & (PAD_START | PAD_SELECT);
        s_chord[p].wait = s_chord[p].tap = 0;
    }
    s_last_read[p] = read_at;
    s_latch_mask[p] &= pressed;          /* se libera al soltar */
    /* El Enter puede ser START de los dos jugadores (teclado compartido en la
     * configuracion de P2): el resguardo vale para ambos. */
    if (!s_alt_enter_hold && alt_enter_live()) {
        s_alt_enter_hold = 1;            /* llego antes que el evento */
        s_alt_enter_until = (Uint64)SDL_GetTicks() + ALT_ENTER_GUARD_MS;
    }
    if (s_alt_enter_hold) {
        s_latch_mask[0] |= PAD_START & (p == 0 ? pressed : 0);
        s_latch_mask[1] |= PAD_START & (p == 1 ? pressed : 0);
        if ((Uint64)SDL_GetTicks() >= s_alt_enter_until && !enter_key_down())
            s_alt_enter_hold = 0;        /* el latch cae cuando se suelte START */
    }
    newly &= ~s_latch_mask[p];
    const uint32_t hidden = chord_filter(p, pressed & ~s_latch_mask[p], newly, out);
    const uint32_t tap = s_chord[p].tap;            /* toque corto entregado tarde */
    if (hidden || tap) changed = 1;
    /* Practice: grabando al dummy, el control de P1 maneja a P2
     * (sfex_training.c) y P1 queda quieto; START sigue pausando. */
    if (sfex_training_transform((int)p, ~out->buttons & PAD_ALL, pressed)) {
        const uint32_t keep = (pressed & PAD_START & ~(hidden | s_latch_mask[p])) | (tap & PAD_START);
        sfex_wide_feed(p, keep);
        out->buttons = ~keep & PAD_ALL;
        out->type = PSX_MOD_PAD_DIGITAL;
        return 1;
    }
    /* historial: lo que ve el juego (sin el START retenido) */
    sfex_wide_feed(p, (pressed & ~(s_latch_mask[p] & PAD_START) & ~hidden) | tap);

    if (s_menu_button == MENU_HOLD_SELECT && s_sel_player < 0 && (newly & PAD_SELECT) && !(pressed & ~PAD_SELECT) &&
        !sfex_dlg_is_open() && !other_menu_open()) {
        s_sel_player = (int)p;
        s_sel_t0 = (Uint64)SDL_GetTicks();
        s_sel_cancel = 0;
    }
    if (s_sel_player == (int)p && (!(pressed & PAD_SELECT) || (pressed & ~PAD_SELECT)))
        s_sel_cancel = 1;
    /* SF EX2 Plus es un juego de control digital: si el control se presenta
     * como DualShock (analog) el juego ignora todos los botones. Al haber un
     * transform registrado el runtime deja de cambiar el modo por su cuenta,
     * asi que el port fija siempre el tipo digital. */
    if (out->type != PSX_MOD_PAD_DIGITAL) {
        out->type = PSX_MOD_PAD_DIGITAL;
        changed = 1;
    }
    if (sfex_dlg_is_open() || s_open_request) {
        out->buttons = PAD_ALL;          /* nada presionado mientras tanto */
        return 1;
    }
    if (s_latch_mask[p]) {
        out->buttons |= s_latch_mask[p];
        changed = 1;
    }
    return changed;
}

/* Se aceptan todos los tipos de control y nunca se cambia el tipo: solo se
 * tocan los botones. Si allowed_types no incluye el tipo actual del control
 * (p. ej. DualShock), el runtime descarta la salida y entrega un control
 * neutro en cada cuadro: el juego se queda sin entrada. */
#define SFEX_ALL_PAD_TYPES (PSX_MOD_PAD_TYPE_BIT(PSX_MOD_PAD_DIGITAL) |   \
                            PSX_MOD_PAD_TYPE_BIT(PSX_MOD_PAD_DUALSHOCK) | \
                            PSX_MOD_PAD_TYPE_BIT(PSX_MOD_PAD_JOGCON) |    \
                            PSX_MOD_PAD_TYPE_BIT(PSX_MOD_PAD_NEGCON))
static const PSXModPadTransform s_transform = {
    sizeof(PSXModPadTransform),
    SFEX_ALL_PAD_TYPES,
    PSX_MOD_PAD_DIGITAL,
    transform_common
};

static int s_hooks_bound;
/* Compartido por exit-dialog y wide-overlay. Se llama al activar (para dibujar
 * "Loading..." desde el primer cuadro) y en cada vblank. Las teclas se toman de nuevo
 * siempre: el menu F1 se monta despues de activar y pone lo suyo (recomp_overlay_setup
 * en main.cpp); sink le pasa lo que no es del port. */
void sfex_hooks_ensure(void)
{
    psx_host_set_input_sink(sink, NULL);
    if (s_hooks_bound) return;
    psx_host_set_hud_draw_cb(sfex_hud_draw, NULL);
    s_hooks_bound = 1;
}

/* La sesion nueva parte sin registros (el runtime los limpia al reiniciar). */
void sfex_hooks_session_start(void) { s_hooks_bound = 0; }

void sfex_pad_transform_ensure(int players)
{
    for (int p = 0; p < players && p < 2; p++) {
        int ok = psx_mod_set_pad_transform((uint32_t)p, &s_transform);
        if (!ok) sfex_logf("sfex: no se pudo registrar el transform P%d\n", p + 1);
    }
}

static void open_f10_menu(void)
{
    const PsxMenuProvider* m = menu_provider();
    if (m && m->set_open && m->is_open) {
        if (!m->is_open(m->ctx)) m->set_open(m->ctx, 1);
        return;
    }
    psx_runtime_menu_open();
}

void sfex_select_hold_vblank(void)
{
    if (s_menu_request) {
        s_menu_request = 0;
        if (!sfex_dlg_is_open() && !other_menu_open()) open_f10_menu();
    }
    if (s_sel_player < 0) return;
    const Uint64 held = (Uint64)SDL_GetTicks() - s_sel_t0;
    const int done = held >= HOLD_MS;
    if (s_sel_cancel || done || sfex_dlg_is_open() || other_menu_open()) {
        const int open = done && !s_sel_cancel && !sfex_dlg_is_open() && !other_menu_open();
        s_sel_player = -1;
        if (s_sel_shown) { sfex_hud_publish(0); s_sel_shown = 0; }
        if (open) open_f10_menu();
        return;
    }
    if (held >= HOLD_SHOW_MS) {
        sfex_dlg_render_hold("HOLD SELECT: MENU",
                             (int)((held - HOLD_SHOW_MS) * 100 / (HOLD_MS - HOLD_SHOW_MS)));
        sfex_hud_publish(1);
        s_sel_shown = 1;
    }
}

/* Practice: grabar y reproducir al dummy (sfex_training.c). Necesita el
 * transform de P1 (ahi se ven L3 / R3 y se deja quieto a P1 al grabar) y la
 * captura de teclado (F4 / F2), como exit-dialog y wide-overlay. */
static void training_activate(void)
{
    sfex_training_activate();
    sfex_pad_transform_ensure(1);
}

static void training_vblank(void)
{
    sfex_hooks_ensure();
    sfex_select_hold_vblank();
    sfex_training_vblank();
}

static void menu_button_read(void)
{
    char v[24];
    s_menu_button = MENU_SELECT_START;
    if (!psx_mod_current_option_value("button", v, sizeof v)) return;
    if (strcmp(v, "guide") == 0) s_menu_button = MENU_GUIDE;
    else if (strcmp(v, "hold-select") == 0) s_menu_button = MENU_HOLD_SELECT;
}
static void menu_button_activate(void)
{
    menu_button_read();
    memset(s_chord, 0, sizeof s_chord);
    s_menu_request = 0;
    sfex_pad_transform_ensure(2);
}
static int menu_button_changed(const char* option_id, const char* value)
{
    (void)value;
    if (!option_id || strcmp(option_id, "button") != 0) return 0;
    menu_button_read();
    return 1;
}
static void menu_button_vblank(void)
{
    sfex_hooks_ensure();
    sfex_select_hold_vblank();
}

static void exit_vblank(void)
{
    sfex_hooks_ensure();
    sfex_data_vblank();
    sfex_select_hold_vblank();
    if (s_open_request) {
        s_open_request = 0;
        dlg_open();
        if (!sfex_dlg_is_open()) s_latch_pending[0] = 1; /* no se pudo: soltar igual */
    }
}

static void exit_activate(void)
{
    memset(s_prev_pressed, 0, sizeof(s_prev_pressed));
    memset(s_latch_mask, 0, sizeof(s_latch_mask));
    s_latch_pending[0] = s_latch_pending[1] = 0;
    s_open_request = 0;
    s_sel_player = -1;
    s_hooks_bound = 0;
    s_diag_on = getenv("SFEX_DEBUG_INPUT") != NULL;
    s_exit_enabled = 1;
    sfex_pad_transform_ensure(1);
    s_diag_calls = 0;
    sfex_logf("sfex: exit-dialog activo (Esc)\n");
}

static void exit_reset(void)
{
    s_exit_enabled = 0;
    if (sfex_dlg_is_open()) { sfex_dlg_input(SFEX_DLG_CANCEL); }
    sfex_hud_publish(0);
    if (s_paused) { psx_host_pause_pop(); s_paused = 0; }
    if (s_hooks_bound) {
        psx_host_set_input_sink(NULL, NULL);
        psx_host_set_hud_draw_cb(NULL, NULL);
        s_hooks_bound = 0;
    }
}

/* ========================================================================== *
 *  Cargas rapidas
 * ========================================================================== */
static void fast_loading_activate(void)
{
    char v[16];
    uint32_t mult = 8;
    if (psx_mod_current_option_value("speed", v, sizeof(v)))
        mult = (uint32_t)strtoul(v, NULL, 10); /* 0 = sin limite */
    if (mult > PSX_MOD_LOAD_ACCEL_MAX) mult = PSX_MOD_LOAD_ACCEL_MAX;
    psx_mod_set_load_acceleration(mult, 0);
    sfex_logf("sfex: carga acelerada %s%u\n", mult ? "x" : "sin limite ", mult);
}

/* ========================================================================== *
 *  Notificaciones (avisos arriba a la izquierda, host_osd_set_level)
 * ========================================================================== */
static void notifications_activate(void)
{
    char v[16];
    int level = HOST_OSD_ALL;
    if (psx_mod_current_option_value("show", v, sizeof(v))) {
        if (strcmp(v, "important") == 0) level = HOST_OSD_IMPORTANT;
        if (strcmp(v, "none") == 0)      level = HOST_OSD_NONE;
    }
    host_osd_set_level(level);
    sfex_logf("sfex: notificaciones: %s\n", level == HOST_OSD_ALL ? "todas"
                                         : level == HOST_OSD_IMPORTANT ? "solo importantes" : "ninguna");
    /* "Loading..." al abrir. Al arrancar la activacion corre mas de una vez
     * (cada una precedida de su reset, que lo apaga): se vuelve a pedir en
     * cada una; sfex_wide no lo muestra de nuevo una vez terminado. */
    const int note = !psx_mod_current_option_value("loading", v, sizeof(v)) || strcmp(v, "false") != 0;
    sfex_wide_loading_note_option(note);
}

static void notifications_reset(void)
{
    host_osd_set_level(HOST_OSD_ALL);
    sfex_wide_loading_note(0);
}

static int notifications_option_changed(const char* option_id, const char* value)
{
    (void)value;
    if (option_id && strcmp(option_id, "loading") == 0) return 1;   /* vale al abrir */
    if (!option_id || strcmp(option_id, "show") != 0) return 0;
    notifications_activate();
    return 1;
}

static void cd_speed_activate(void)
{
    char v[16];
    uint32_t div = 2;
    if (psx_mod_current_option_value("multiplier", v, sizeof(v)))
        div = (uint32_t)strtoul(v, NULL, 10);
    if (div < 1) div = 1;
    if (div > 8) div = 8;
    psx_mod_set_disc_speed(div, 0);
    sfex_logf("sfex: lector de CD x%u\n", div);
}

/* ========================================================================== *
 *  Todo desbloqueado (docs/RAM_MAP.md, verificado con una tarjeta completa)
 *
 *  0x801F4ED0..0x801F4EFF  combo sets completados, 2 bytes x 24 personajes
 *                          (FFFF = completo): habilita Hayate y MANIAC MODE
 *  0x801F4F08..0x801F4F0B  bits de desbloqueo: FF FF E3 43
 *  0x801EEB20..0x801EEB23  modos extra: 01 01 01 01 (MANIAC MODE en
 *                          0x801EEB20, SAMPLE DATA en 0x801EEB23)
 *  0x801F53D0              01 con MANIAC MODE completo
 *  0x801F53D2 + 2*i        MANIAC MODE completado por personaje (24): bit 0
 *                          del primer byte de cada entrada (el resto del valor
 *                          no se toca)
 *
 *  El juego inicializa y vuelve a cargar estos datos (arranque, LOAD de la
 *  memory card), asi que se revisan en cada vblank y se reescriben solo si
 *  cambiaron. Es determinista: en red ambos lados quedan iguales.
 * ========================================================================== */
#define UNLOCK_COMBO_ADDR 0x801F4ED0u
#define UNLOCK_COMBO_LEN  48u
#define UNLOCK_MASK_ADDR  0x801F4F08u
static const uint8_t UNLOCK_MASK[4] = { 0xFF, 0xFF, 0xE3, 0x43 };
#define UNLOCK_MODES_ADDR 0x801EEB20u
static const uint8_t UNLOCK_MODES[4] = { 0x01, 0x01, 0x01, 0x01 };
#define MANIAC_ALL_ADDR   0x801F53D0u
#define MANIAC_CHARS_ADDR 0x801F53D2u
#define MANIAC_CHARS      24u

/* Paletas del texto de menus: tabla de 16 CLUT en 0x801F5400 (paleta i =
 * 0x78D0 + i, VRAM x = 256 + 16*i, y = 483), armada por el juego al iniciar.
 * La funcion de texto (0x801464D8) recibe el indice de paleta en a3.
 * Con MANIAC completo el juego reemplaza la entrada 0 (texto normal) por
 * 0x78D1, la misma que la entrada 1, que BUTTON CONFIG usa para la fila
 * elegida (0x801B8B3C: a3 = cursor == fila): la seleccion deja de verse.
 * Con menus dorados la entrada 1 pasa a la paleta azul 0x78D4, el mismo azul
 * de la seleccion en los demas menus; sin dorado se devuelve el amarillo. */
#define TEXT_CLUT_TABLE   0x801F5400u
#define TEXT_CLUT_NORMAL  0x78D0u
#define TEXT_CLUT_GOLD    0x78D1u
#define TEXT_CLUT_BLUE    0x78D4u

static uint16_t read_u16(uint32_t a)
{
    return (uint16_t)(psx_mod_read_byte(a) | (psx_mod_read_byte(a + 1) << 8));
}

static void write_u16(uint32_t a, uint16_t v)
{
    uint8_t b[2] = { (uint8_t)v, (uint8_t)(v >> 8) };
    psx_mod_host_write_ram(a, b, 2);
}

static void gold_highlight_vblank(void)
{
    uint16_t normal = read_u16(TEXT_CLUT_TABLE);
    uint16_t sel    = read_u16(TEXT_CLUT_TABLE + 2);
    if (normal == TEXT_CLUT_GOLD && sel == TEXT_CLUT_GOLD)
        write_u16(TEXT_CLUT_TABLE + 2, TEXT_CLUT_BLUE);
    else if (normal == TEXT_CLUT_NORMAL && sel == TEXT_CLUT_BLUE)
        write_u16(TEXT_CLUT_TABLE + 2, TEXT_CLUT_GOLD);
}

static void unlock_vblank(void)
{
    for (uint32_t i = 0; i < UNLOCK_COMBO_LEN; i++) {
        if (psx_mod_read_byte(UNLOCK_COMBO_ADDR + i) != 0xFF) {
            uint8_t ff[UNLOCK_COMBO_LEN];
            memset(ff, 0xFF, sizeof(ff));
            psx_mod_host_write_ram(UNLOCK_COMBO_ADDR, ff, sizeof(ff));
            break;
        }
    }
    for (uint32_t i = 0; i < 4; i++) {
        if (psx_mod_read_byte(UNLOCK_MASK_ADDR + i) != UNLOCK_MASK[i]) {
            psx_mod_host_write_ram(UNLOCK_MASK_ADDR, UNLOCK_MASK, sizeof(UNLOCK_MASK));
            break;
        }
    }
    for (uint32_t i = 0; i < 4; i++) {
        if (psx_mod_read_byte(UNLOCK_MODES_ADDR + i) != UNLOCK_MODES[i]) {
            psx_mod_host_write_ram(UNLOCK_MODES_ADDR, UNLOCK_MODES, sizeof(UNLOCK_MODES));
            break;
        }
    }
    if (psx_mod_read_byte(MANIAC_ALL_ADDR) != 0x01) {
        const uint8_t one = 0x01;
        psx_mod_host_write_ram(MANIAC_ALL_ADDR, &one, 1);
    }
    for (uint32_t i = 0; i < MANIAC_CHARS; i++) {
        uint32_t a = MANIAC_CHARS_ADDR + 2u * i;
        uint8_t v = psx_mod_read_byte(a);
        if (!(v & 1u)) {
            v |= 1u;
            psx_mod_host_write_ram(a, &v, 1);
        }
    }
    gold_highlight_vblank();
}

static void unlock_activate(void)
{
    sfex_logf("sfex: todo desbloqueado\n");
}

/* ========================================================================== *
 *  Posicion vertical de la imagen
 *
 *  El juego dibuja su imagen en las filas 12..227 de un campo que se muestra
 *  desde la fila 0 (medido en VRAM de los savestates): queda una franja negra
 *  de 12 filas arriba y nada abajo. Arriba / centrada / abajo corren la
 *  imagen 12 / 6 / 0 filas hacia arriba, misma escala, sin recortar contenido
 *  (la franja negra queda abajo, repartida o arriba).
 * ========================================================================== */
#define IMAGE_BAND_ROWS 12   /* filas negras que deja el juego arriba */

/* Sin Full picture la franja sigue: queda abajo si hay linea de info, o
 * repartida si no. Se decide en el primer vblank, cuando ya corrio la
 * activacion de wide-overlay. */
static int s_pos_applied;
static int s_shift_rows;     /* filas aplicadas (franja negra de abajo) */

int sfex_image_shift_rows(void) { return s_shift_rows; }

/* Imagen completa, sin la franja negra (como el arcade): el juego arma el
 * cuadro desde la linea 0 pero lo recorta a 216 lineas desde la 12 (0x80143360,
 * buffers en 0 y 240, 228 visibles). La GPU dibuja tambien esas 12, que estan
 * libres en VRAM. Las 12 de abajo (228..239 y 468..479) no: ahi van las paletas
 * de escenarios y personajes. No toca la RAM: las repeticiones no cambian. */
static int s_full_image;
int sfex_image_full(void) { return s_full_image; }

/* Proporcion del arcade: las 228 lineas que muestra la consola llenaban un 4:3
 * pensado para 240, y todo quedaba 5 % mas alto. */
void sfex_image_shape_refresh(void)
{
    char v[16];
    const int on = !psx_mod_option_value("sfex.port", "image-position", "arcade-shape", v, sizeof(v)) ||
                   strcmp(v, "false") != 0;
    sfex_set_arcade_shape(on);
    psx_mod_set_picture_aspect(on ? SFEX_ARCADE_NUM : 0, on ? SFEX_ARCADE_DEN : 0);
}

static void image_position_activate(void)
{
    char v[16];
    sfex_image_shape_refresh();
    s_full_image = !psx_mod_current_option_value("full", v, sizeof(v)) || strcmp(v, "false") != 0;
    s_pos_applied = 0;
}

void sfex_image_position_refresh(void) { s_pos_applied = 0; }

/* Opcion cambiada desde el menu: se aplica al momento. */
static int image_position_option_changed(const char* option_id, const char* value)
{
    if (!option_id || (strcmp(option_id, "full") != 0 &&
                       strcmp(option_id, "arcade-shape") != 0)) return 0;
    (void)value;
    image_position_activate();           /* relee la opcion (ya tiene el valor nuevo) */
    return 1;
}

static void image_position_vblank(void)
{
    if (s_pos_applied) return;
    s_pos_applied = 1;
    /* El marco de la pantalla VS (VSMOVE.OVL 0x8011A684) mide una linea mas que
     * su textura y dejaba una linea negra en la union. */
    psx_mod_set_whole_page_rects(1);
    psx_mod_set_reveal_top_rows(IMAGE_BAND_ROWS, 240 + IMAGE_BAND_ROWS, 228 - IMAGE_BAND_ROWS,
                                s_full_image ? IMAGE_BAND_ROWS : 0);
    if (s_full_image) {
        psx_mod_set_present_shift_y(0);
        s_shift_rows = 0;
        sfex_logf("sfex: imagen completa (sin franja negra)\n");
        return;
    }
    const int rows = sfex_wide_band_mode() != SFEX_BAND_EMPTY ? IMAGE_BAND_ROWS : IMAGE_BAND_ROWS / 2;
    psx_mod_set_present_shift_y(rows);
    s_shift_rows = rows;
    sfex_logf("sfex: imagen %s (%d filas)\n", rows == IMAGE_BAND_ROWS ? "arriba" : "centrada", rows);
}

/* ========================================================================== *
 *  Retadores secretos del arcade (docs/RAM_MAP.md, savestates A1-A7, B, K)
 *
 *  Al ganar cada pelea el juego (0x80108F40) revisa, para el lado humano, unas
 *  banderas por jugador (gs+0x24 / +0x26 = 0x801E6694 / 96) y dos contadores
 *  (0x801EEB0C+lado, 0x801EEB0E+lado; umbrales 2T-1 / 2T / 3T, T segun la
 *  dificultad, maximo 3):
 *    - tras la 2a o 3a victoria: Shadowgeist (0x13) con 0x40|0x80|0x100 y el
 *      contador +0x5E; Kairi (0x12) con 0x40|0x200|0x400 y el contador +0x5C
 *    - tras la 7a (Bison): Bison II (0x1B) si ya vencio a un retador
 *      (0x08 / 0x10) y tiene 0x40|0x80|0x800
 *  El juego quita bits al perder un round, al continuar, etc. Con la opcion
 *  activa se mantienen puestos y los contadores al maximo durante las peleas
 *  de arcade: el propio juego decide y monta las peleas como si se hubieran
 *  cumplido las condiciones. Perder contra un retador lo cancela igual que en
 *  el original (no se tocan los bits de retador pendiente / vencido).
 * ========================================================================== */
#define GS_BASE          0x801E6670u
#define GS_FLAGS         (GS_BASE + 0x2Cu)   /* bit 2: lado humano */
#define GS_CHALLENGE     (GS_BASE + 0x24u)   /* u16 por jugador */
#define CHALLENGE_BITS   0x0FC0u
#define ARCADE_COUNTERS  0x801EEAB0u         /* +0x5C / +0x5E + lado */
#define COUNTER_MAX      9u                  /* 3T con T = 3 */
#define RAM_GAME_MODE    0x801EEAB0u
#define RAM_FIGHT_CHAR1  0x801E589Cu
#define RAM_FIGHT_CHAR2  0x801E589Eu
#define CHAR_BISON_BOSS  0x1Au               /* Bison como jefe (0x15 jugable) */

static void challengers_activate(void)
{
    sfex_logf("sfex: retadores secretos siempre (Shadowgeist, Kairi, Bison II)\n");
}

static void challengers_vblank(void)
{
    if (psx_mod_read_byte(RAM_GAME_MODE) != 0) return;          /* solo arcade */
    if (psx_mod_read_byte(RAM_FIGHT_CHAR1) >= 0x1F ||
        psx_mod_read_byte(RAM_FIGHT_CHAR2) >= 0x1F) return;      /* en pelea */
    uint32_t side = (psx_mod_read_word(GS_FLAGS) >> 2) & 1u;
    uint32_t fa = GS_CHALLENGE + 2u * side;
    uint16_t f = read_u16(fa);
    if ((f & CHALLENGE_BITS) != CHALLENGE_BITS) write_u16(fa, (uint16_t)(f | CHALLENGE_BITS));
    /* Bison II: al ganar un round contra Bison jefe (0x1A) sin remate Super
     * (0x801F4399 & 2) el juego quita 0x800 en el mismo cuadro en que decide,
     * asi que mantener el bit no alcanza. Si la decision fallo (gano a Bison:
     * victorias >= 7, bit 0x2000 = final, sin 4 ni 0x20) se corrige: pendiente
     * Bison II en vez del final, antes de que la pantalla siguiente lo lea. */
    uint8_t cpu = psx_mod_read_byte(side ? RAM_FIGHT_CHAR1 : RAM_FIGHT_CHAR2);
    f = read_u16(fa);
    if (cpu == CHAR_BISON_BOSS && psx_mod_read_byte(GS_BASE + 0x16u + side) >= 7 &&
        (f & 0x2000u) && !(f & 0x0024u)) {
        write_u16(fa, (uint16_t)((f | 0x0004u) & ~0x2000u));
        sfex_logf("sfex: Bison II activado (banderas %04x)\n", f);
    }
    for (uint32_t off = 0x5C; off <= 0x5E; off += 2) {
        uint32_t a = ARCADE_COUNTERS + off + side;
        if (psx_mod_read_byte(a) < COUNTER_MAX) {
            uint8_t v = COUNTER_MAX;
            psx_mod_host_write_ram(a, &v, 1);
        }
    }
}

/* ========================================================================== *
 *  Registro (constructor estatico: el paquete elige que se activa)
 * ========================================================================== */
void sfex_blood_register(void);    /* sfex_blood.c */
void sfex_jp_voice_register(void); /* sfex_jp_voice.c */
void sfex_jp_stage_register(void); /* sfex_jp_stage.c */
void sfex_practice_stage_register(void); /* sfex_practice_stage.c */
void sfex_clones_register(void); /* sfex_clones.c */
void sfex_director_register(void); /* sfex_director.c */
void sfex_autosave_register(void); /* sfex_autosave.c */
void sfex_loads_register(void);    /* sfex_loads.c */

#if defined(_MSC_VER)
#pragma section(".CRT$XCU", read)
static void sfex_register(void);
__declspec(allocate(".CRT$XCU")) static void (*sfex_register_ptr)(void) = sfex_register;
static void sfex_register(void)
#else
__attribute__((constructor)) static void sfex_register(void)
#endif
{
    psx_mod_register_activation_plugin("sfex.exit-dialog", exit_activate);
    psx_mod_register_session_reset_plugin("sfex.exit-dialog", exit_reset);
    psx_mod_register_vblank_plugin("sfex.exit-dialog", exit_vblank);
    psx_mod_register_activation_plugin("sfex.menu-button", menu_button_activate);
    psx_mod_register_vblank_plugin("sfex.menu-button", menu_button_vblank);
    psx_mod_register_option_changed_plugin("sfex.menu-button", menu_button_changed);
    psx_mod_register_activation_plugin("sfex.fast-loading", fast_loading_activate);
    psx_mod_register_activation_plugin("sfex.cd-speed", cd_speed_activate);
    psx_mod_register_activation_plugin("sfex.notifications", notifications_activate);
    psx_mod_register_session_reset_plugin("sfex.notifications", notifications_reset);
    psx_mod_register_option_changed_plugin("sfex.notifications", notifications_option_changed);
    psx_mod_register_vblank_plugin("sfex.notifications", sfex_wide_note_vblank);
    psx_mod_register_activation_plugin("sfex.unlock-all", unlock_activate);
    psx_mod_register_vblank_plugin("sfex.unlock-all", unlock_vblank);
    psx_mod_register_activation_plugin("sfex.secret-challengers", challengers_activate);
    psx_mod_register_vblank_plugin("sfex.secret-challengers", challengers_vblank);
    psx_mod_register_activation_plugin("sfex.image-position", image_position_activate);
    psx_mod_register_vblank_plugin("sfex.image-position", image_position_vblank);
    psx_mod_register_activation_plugin("sfex.dummy-record", training_activate);
    psx_mod_register_vblank_plugin("sfex.dummy-record", training_vblank);
    psx_mod_register_session_reset_plugin("sfex.dummy-record", sfex_training_reset);
    psx_mod_register_option_changed_plugin("sfex.dummy-record", sfex_training_option_changed);
    psx_mod_register_activation_plugin("sfex.fight-replays", sfex_replay_init);
    psx_mod_register_session_reset_plugin("sfex.fight-replays", sfex_replay_reset);
    psx_mod_register_option_changed_plugin("sfex.fight-replays", sfex_replay_option_changed);
    psx_mod_register_activation_plugin("sfex.wide-overlay", sfex_wide_activate);
    psx_mod_register_vblank_plugin("sfex.wide-overlay", sfex_wide_vblank);
    psx_mod_register_session_reset_plugin("sfex.wide-overlay", sfex_wide_reset);
    /* Opciones que el menu F10 cambia en vivo. */
    psx_mod_register_option_changed_plugin("sfex.image-position", image_position_option_changed);
    psx_mod_register_option_changed_plugin("sfex.wide-overlay", sfex_wide_option_changed);
    sfex_blood_register();               /* sangre como en JP (sfex_blood.c) */
    sfex_jp_voice_register();            /* voz de Sagat como en JP (sfex_jp_voice.c) */
    sfex_jp_stage_register();            /* escenario que falta en US (sfex_jp_stage.c) */
    sfex_practice_stage_register();      /* escenario de Practice (sfex_practice_stage.c) */
    sfex_clones_register();              /* clones de Shadowgeist (sfex_clones.c) */
    sfex_director_register();            /* 7 guardados de Director (sfex_director.c) */
    sfex_autosave_register();            /* guardado automatico (sfex_autosave.c) */
    sfex_loads_register();               /* sin pantallas de carga (sfex_loads.c) */
    sfex_netbench_install();             /* SFEX_NET_BENCH=1: prueba del rollback */
#if defined(PSX_SDL3) && defined(__GNUC__)
    /* Menu F10 completo (recomp-ui): registrado por el titulo, se muestra
     * tambien en juegos de un disco (por defecto recomp-ui solo aparece en
     * multidisco y queda el menu basico del runtime). */
    if (recomp_ui_psx_menu_provider) psx_menu_set_provider(recomp_ui_psx_menu_provider());
    if (recomp_ui_psx_menu_set_hotkey_label) recomp_ui_psx_menu_set_hotkey_label(hotkey_label);
    if (recomp_ui_psx_menu_set_attack_buttons) recomp_ui_psx_menu_set_attack_buttons(attack_button);
#endif
}
