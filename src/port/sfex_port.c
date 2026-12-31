/* sfex_port.c - the port's own features (the list, in sfex_options.cpp).
 *
 *  sfex.exit-dialog   Esc pauses and asks EXIT GAME? NO / YES (NO by
 *                     default).
 *  sfex.menu-button   controller button that opens the menu (SELECT + START...).
 *  sfex.unlock-all    everything unlocked.
 *  sfex.wide-overlay  16:9 window with side panels (sfex_wide.c).
 *  sfex.image-position full picture with the arcade's proportions.
 *  sfex.dummy-record  Practice: L3/F4 records the dummy with P1's controller,
 *                     R3/F2 plays it back (sfex_training.c).
 *
 * All with psxrecomp's public APIs (mod_plugins.h, host_overlay.h).
 */
#include "sfex_log.h"
#include "sfex_exit_dialog.h"
#include "sfex_panel.h"
#include "sfex_hud_gl.h"
#include "sfex_wide.h"

#include "sfex_overlay.h"
#include "sfex_osd.h"
#include "sfex_data.h"
#include "sfex_game.h"
#include "sfex_training.h"
#include "sfex_replay.h"
#include "sfex_hotkeys.h"
#include "sfex_sdl.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SFEX_PKG "sfex.port"

#ifndef SDLK_A
#define SDLK_A SDLK_a
#define SDLK_D SDLK_d
#endif

/* --- the game's RAM (docs/RAM_MAP.md), for the input log ----------------- */
#define RAM_SCENE      0x801DDEBDu /* 4 = menu module */
#define RAM_MENU_SUB   0x800D0553u /* 0 = main MODE SELECT grid */

/* --- PS1 buttons (active low) --------------------------------------------- */
#define PAD_SELECT 0x0001u
#define PAD_START 0x0008u
#define PAD_ALL   0xFFFFu

/* ========================================================================== *
 *  Exit dialog
 * ========================================================================== */
static int s_exit_enabled;      /* exit-dialog feature active in this session */
static int s_paused;            /* we pushed a pause of the host */
static int s_open_request;      /* open the dialog at the next vblank */
static int s_latch_pending[2];  /* on closing: release whatever is still pressed */
static uint32_t s_latch_mask[2];
static uint32_t s_prev_pressed[2];
static int s_axis_dir;          /* left stick: -1/0/+1 to detect the edge */

/* "Hold SELECT" option: held (alone, without another button) on any screen and with
 * any player it opens the F1 menu: good for sticks and hitboxes without L3. The
 * game still receives it: outside Practice it does not use it; in Practice SELECT
 * is its position reset (it also resets when held). It goes by
 * time, not by frames: the vblanks of exit-dialog and of
 * wide-overlay check it, and either of the two is enough. */
#define HOLD_MS      1000
#define HOLD_SHOW_MS  200    /* the indicator appears after 0.2 s */
static int s_sel_player = -1;   /* who holds SELECT; -1 nobody */
static Uint64 s_sel_t0;
static int s_sel_cancel;        /* it was released or another button was pressed */
static int s_sel_shown;         /* the indicator is on screen */

/* The controller's menu button ("Menu button" option in CONTROLS). Guide / PS
 * always opens it (recomp-ui, psx_menu_provider_imgui.cpp); this adds another one.
 * SELECT + START: the game uses both separately (START pauses and in MODE
 * SELECT goes back to the title; SELECT resets the position in Practice), so
 * when only one is pressed it is hidden from the game for 80 ms. If the other arrives, the
 * menu opens and the game gets neither; if not, it gets it with that delay (if it was released
 * earlier, a 60 ms tap). With another button pressed nothing is touched: the
 * L1+L2+R1+R2+START+SELECT reset and START + attack work as always. */
enum { MENU_GUIDE, MENU_SELECT_START, MENU_HOLD_SELECT };
static int s_menu_button = MENU_SELECT_START;
#define CHORD_MS 80
#define TAP_MS   60
static struct { uint32_t wait, tap; Uint64 t0, tap_until; } s_chord[2];
static int s_menu_request;      /* open the menu at the next vblank */

static int menu_is_open(void);
static int training_key(const void* event);
static int other_menu_open(void)
{
    int ss_open = 0, sel = 0, unavail = 0;
    psx_savestate_menu_get_state(&ss_open, &sel, &unavail);
    return ss_open || menu_is_open() ||
           psx_host_pause_depth() > 0;
}

int sfex_menu_on_screen(void) { return menu_is_open(); }

static void dlg_open(void)
{
    if (sfex_dlg_is_open() || other_menu_open()) return;
    if (!psx_host_pause_push("sfex_exit")) return; /* rejected (e.g. online) */
    s_paused = 1;
    psx_host_set_ui_capture(1);
    sfex_dlg_open();
    sfex_hud_publish(1);
}

static void quit_game(void)
{
    SDL_Event e;
    memset(&e, 0, sizeof(e));
    e.type = SDL_EVENT_QUIT;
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

/* There is only ONE event capture and the F1 menu (src/menu) uses the same one. The one here is registered
 * later (first vblank) and passes on everything it does not use. */
extern const PsxMenuProvider* recomp_ui_psx_menu_provider(void);
/* Shortcuts page of the F1 menu: names of the keys in config.ini [KeyMap]. */
extern void recomp_ui_psx_menu_set_hotkey_label(
    const char* (*fn)(int action, char* out, size_t cap));
static const char* hotkey_label(int action, char* out, size_t cap)
{
    return host_keymap_label((HostKeymapAction)action, out, cap);
}
/* CONTROLS page of the F1 menu: the attack layout
 * of the game itself (BUTTON CONFIG, docs/RAM_MAP.md). */
extern void recomp_ui_psx_menu_set_attack_buttons(int (*fn)(int player, int attack));
#define RAM_BTN_CFG 0x801F54A0u
/* The game's value = PS1 button >> 8 -> the menu's button index (kPsxPadButtons). */
static int cfg_to_button(uint8_t v)
{
    switch (v) {
    case 0x01: return 9;   /* L2 */
    case 0x02: return 11;  /* R2 */
    case 0x04: return 8;   /* L1 */
    case 0x08: return 10;  /* R1 */
    case 0x10: return 4;   /* triangle */
    case 0x20: return 5;   /* circle */
    case 0x40: return 6;   /* X */
    case 0x80: return 7;   /* square */
    default:   return -1;
    }
}
static int attack_button(int player, int attack)
{
    if (player < 0 || player > 1 || attack < 0 || attack > 9) return -1;
    const uint32_t base = RAM_BTN_CFG + (uint32_t)player * 10u;
    const uint8_t v = psx_mod_read_byte(base + (uint32_t)attack);
    if (attack >= 6) {
        /* The 4 shortcuts always have a button; only the one that is not repeated counts. */
        int same = 0;
        for (uint32_t i = 6; i < 10; i++) same += psx_mod_read_byte(base + i) == v;
        if (same != 1) return -1;
    }
    return cfg_to_button(v);
}
static const PsxMenuProvider* menu_provider(void)
{
    return recomp_ui_psx_menu_provider();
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
/* Alt+Enter (the runtime's full screen): Enter is also START on the
 * keyboard. When switching from a window to full screen Windows takes the focus away and gives it
 * back: SDL releases the keys and, if Enter is still down, presses it
 * again a few frames later (without Alt). That is why, after an Alt+Enter, START
 * stays hidden from the game for at least ALT_ENTER_GUARD_MS and, after that, while Enter
 * is still pressed; if START is pressed when it ends, it is released only
 * when the player releases it. */
#define ALT_ENTER_GUARD_MS 1000
static int s_alt_enter_hold;
static Uint64 s_alt_enter_until;
static void note_alt_enter(const void* event)
{
    const SDL_Event* e = (const SDL_Event*)event;
    if (e->type != SDL_EVENT_KEY_DOWN || e->key.repeat) return;
    SDL_Keycode key = e->key.key;
    int alt = (e->key.mod & SDL_KMOD_ALT) != 0;
    if (alt && (key == SDLK_RETURN || key == SDLK_KP_ENTER)) {
        s_alt_enter_hold = 1;
        s_alt_enter_until = (Uint64)SDL_GetTicks() + ALT_ENTER_GUARD_MS;
    }
}

static int enter_key_down(void)
{
    const Uint8* k = SDL_GetKeyboardState(NULL);   /* psx_sdl.h unifies it */
    return k && (k[SDL_SCANCODE_RETURN] || k[SDL_SCANCODE_KP_ENTER]);
}

/* The state of the keyboard can be updated before the KEYDOWN event
 * reaches our sink (SDL also pumps events when presenting): that is why the
 * transform also looks live at whether Alt and Enter are down. */
static int alt_enter_live(void)
{
    int alt = (SDL_GetModState() & SDL_KMOD_ALT) != 0;
    return alt && enter_key_down();
}

/* Replay viewer: while it runs, the controller and the keyboard do not reach
 * the game, so their buttons drive the viewer (sfex_replay.h). Only without
 * another menu open; the only pause allowed is the viewer's own. */
static int replay_viewer_event(const void* event)
{
    {
        const SDL_Event* e = (const SDL_Event*)event;
        const int key = e->type == SDL_EVENT_KEY_DOWN || e->type == SDL_EVENT_KEY_UP;
        const int pad = e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e->type == SDL_EVENT_GAMEPAD_BUTTON_UP;
        const int down = e->type == SDL_EVENT_KEY_DOWN || e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        if (!down && ((key && e->key.key == SDLK_LEFT) || (pad && e->gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_LEFT)))
            sfex_replay_viewer_back(0);        /* releasing it always counts */
        if (down && !(key && e->key.repeat) && !sfex_dlg_is_open() && !menu_is_open() &&
            ((key && e->key.key == SDLK_F8) || (pad && e->gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_STICK)) &&
            sfex_replay_try_again()) return 1;
    }
    if (!sfex_replay_viewer_active() || sfex_dlg_is_open() || menu_is_open()) return 0;
    int ss_open = 0, sel = 0, unavail = 0;
    psx_savestate_menu_get_state(&ss_open, &sel, &unavail);
    if (ss_open) return 0;
    if (psx_host_pause_depth() != (sfex_replay_viewer_paused() ? 1 : 0)) return 0;
    const SDL_Event* e = (const SDL_Event*)event;
    int action = -1, down = 0;
    if (e->type == SDL_EVENT_KEY_DOWN || e->type == SDL_EVENT_KEY_UP) {
        const SDL_Keycode key = e->key.key;
        const int repeat = e->key.repeat;
        down = e->type == SDL_EVENT_KEY_DOWN && (!repeat || key == SDLK_RIGHT);
        switch (key) {
        case SDLK_RETURN:                      /* START on the keyboard; with Alt it is full screen */
            if (e->key.mod & SDL_KMOD_ALT) return 0;
            action = SFEX_RV_PAUSE; break;
        case SDLK_SPACE: case SDLK_P: action = SFEX_RV_PAUSE; break;
        case SDLK_RIGHT:              action = SFEX_RV_STEP; break;
        case SDLK_LEFT:               if (down) sfex_replay_viewer_back(1); return 1;
        case SDLK_UP:                 action = SFEX_RV_FASTER; break;
        case SDLK_DOWN:               action = SFEX_RV_SLOWER; break;
        case SDLK_N:                  action = SFEX_RV_NEXT_ROUND; break;
        case SDLK_BACKSPACE:          action = SFEX_RV_STOP; break;
        case SDLK_1:                  action = SFEX_RV_TAKE_P1; break;
        case SDLK_2:                  action = SFEX_RV_TAKE_P2; break;
        default: return 0;
        }
    }
    else if (e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e->type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
        down = e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        switch (e->gbutton.button) {
        case SDL_GAMEPAD_BUTTON_START:          action = SFEX_RV_PAUSE; break;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:     action = SFEX_RV_STEP; break;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT:      if (down) sfex_replay_viewer_back(1); return 1;
        case SDL_GAMEPAD_BUTTON_DPAD_UP:        action = SFEX_RV_FASTER; break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN:      action = SFEX_RV_SLOWER; break;
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: action = SFEX_RV_NEXT_ROUND; break;
        case SDL_GAMEPAD_BUTTON_NORTH:          action = SFEX_RV_STOP; break;
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:  action = SFEX_RV_TAKE_P1; break;
        default: return 0;
        }
    }
    else if (e->type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {   /* L2 is an axis */
        if (e->gaxis.axis != SDL_GAMEPAD_AXIS_LEFT_TRIGGER) return 0;
        static int s_l2_down;
        const int pressed = e->gaxis.value > 16000;
        if (pressed == s_l2_down) return 1;
        s_l2_down = pressed;
        down = pressed;
        action = SFEX_RV_TAKE_P2;
    }
    else {
        return 0;
    }
    if (down) sfex_replay_viewer_action(action);
    return 1;                                  /* the key belongs to the viewer (also when released) */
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

/* F4 / F2 in a Practice fight: record / play back the dummy. */
static int training_key(const void* event)
{
    const SDL_Event* e = (const SDL_Event*)event;
    if (e->type != SDL_EVENT_KEY_DOWN && e->type != SDL_EVENT_KEY_UP) return 0;
    return sfex_training_key((int)e->key.key, e->type == SDL_EVENT_KEY_DOWN, e->key.repeat);
}

/* Event capture of the host: it sees everything before the runtime (main thread),
 * also inside the pause loop. Returning 1 consumes the event. */
static int sink_inner(const void* event)
{
    const SDL_Event* e = (const SDL_Event*)event;
    if (!s_exit_enabled) return 0;
    const Uint32 KEYDOWN = SDL_EVENT_KEY_DOWN, KEYUP = SDL_EVENT_KEY_UP;
    const Uint32 PADDOWN = SDL_EVENT_GAMEPAD_BUTTON_DOWN, PADUP = SDL_EVENT_GAMEPAD_BUTTON_UP;
    const Uint32 AXIS = SDL_EVENT_GAMEPAD_AXIS_MOTION;

    if (e->type == KEYDOWN || e->type == KEYUP) {
        SDL_Keycode key = e->key.key;
        int repeat = e->key.repeat;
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
        return 1; /* with the dialog open the keyboard belongs to the dialog */
    }

    if (!sfex_dlg_is_open()) return 0;

    if (e->type == PADDOWN) {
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
        return 1;
    }
    if (e->type == PADUP) return 1;
    if (e->type == AXIS) {
        int axis = e->gaxis.axis, v = e->gaxis.value;
        const int AX_X = SDL_GAMEPAD_AXIS_LEFTX;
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

/* Button filter (main thread, before the game reads the controller):
 *  - START just pressed in MODE SELECT: it is hidden from the game and opening
 *    the dialog is requested for the next vblank (the pause is there).
 *  - On closing the dialog: whatever is still pressed (START, X...) is hidden
 *    until released, so that it does not reach the game. */
/* SELECT + START. Returns what is hidden from the game on this read (the
 * controller is read more than once per frame: everything goes by clock). */
static uint32_t chord_filter(uint32_t p, uint32_t pressed, uint32_t newly, uint32_t* out)
{
    const uint32_t both = PAD_START | PAD_SELECT, held = pressed & both;
    const Uint64 now = (Uint64)SDL_GetTicks();
    uint32_t hide = 0;
    if (s_menu_button != MENU_SELECT_START || sfex_dlg_is_open() || other_menu_open()) {
        s_chord[p].wait = s_chord[p].tap = 0;
        return 0;
    }
    if (pressed & ~both) {
        s_chord[p].wait = 0;                        /* with another button: everything passes */
    } else if (held == both && (newly & both)) {
        s_chord[p].wait = s_chord[p].tap = 0;
        s_latch_mask[p] |= both;                    /* hidden until released */
        s_menu_request = 1;
        hide = both;
    } else {
        if (newly & both) { s_chord[p].wait = newly & both; s_chord[p].t0 = now; }
        if (s_chord[p].wait) {
            if (!(s_chord[p].wait & pressed)) {     /* short tap */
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
        if (now < s_chord[p].tap_until) *out &= ~s_chord[p].tap;
        else s_chord[p].tap = 0;
    }
    *out |= hide;
    return hide;
}

void sfex_pad_filter(int player, uint16_t held, uint16_t* word)
{
    const uint32_t p = (uint32_t)player & 1u, pressed = ~(uint32_t)held & PAD_ALL;
    uint32_t out = *word;
    uint32_t newly = pressed & ~s_prev_pressed[p];
    s_prev_pressed[p] = pressed;

    if (s_latch_pending[p]) {
        s_latch_mask[p] = pressed;
        s_latch_pending[p] = 0;
    }
    /* No reads for a while: the game was stopped (menu). The START or SELECT
     * it was closed with does not reach it. */
    static Uint64 s_last_read[2];
    const Uint64 read_at = (Uint64)SDL_GetTicks();
    if (s_last_read[p] && read_at - s_last_read[p] > 150) {
        s_latch_mask[p] |= pressed & (PAD_START | PAD_SELECT);
        s_chord[p].wait = s_chord[p].tap = 0;
    }
    s_last_read[p] = read_at;
    s_latch_mask[p] &= pressed;          /* freed on release */
    /* Enter can be START for both players (keyboard shared in
     * P2's configuration): the guard counts for both. */
    if (!s_alt_enter_hold && alt_enter_live()) {
        s_alt_enter_hold = 1;            /* arrived before the event */
        s_alt_enter_until = (Uint64)SDL_GetTicks() + ALT_ENTER_GUARD_MS;
    }
    if (s_alt_enter_hold) {
        s_latch_mask[0] |= PAD_START & (p == 0 ? pressed : 0);
        s_latch_mask[1] |= PAD_START & (p == 1 ? pressed : 0);
        if ((Uint64)SDL_GetTicks() >= s_alt_enter_until && !enter_key_down())
            s_alt_enter_hold = 0;        /* the latch drops when START is released */
    }
    newly &= ~s_latch_mask[p];
    const uint32_t hidden = chord_filter(p, pressed & ~s_latch_mask[p], newly, &out);
    const uint32_t tap = s_chord[p].tap;            /* short tap delivered late */
    /* Practice: while recording the dummy, P1's controller drives P2
     * (sfex_training.c) and P1 stays still; START still pauses. */
    if (sfex_training_transform((int)p, ~out & PAD_ALL, pressed)) {
        const uint32_t keep = (pressed & PAD_START & ~(hidden | s_latch_mask[p])) | (tap & PAD_START);
        sfex_wide_feed(p, keep);
        *word = (uint16_t)(~keep & PAD_ALL);
        return;
    }
    /* history: what the game sees (without the held-back START) */
    sfex_wide_feed(p, (pressed & ~(s_latch_mask[p] & PAD_START) & ~hidden) | tap);

    if (s_menu_button == MENU_HOLD_SELECT && s_sel_player < 0 && (newly & PAD_SELECT) && !(pressed & ~PAD_SELECT) &&
        !sfex_dlg_is_open() && !other_menu_open()) {
        s_sel_player = (int)p;
        s_sel_t0 = (Uint64)SDL_GetTicks();
        s_sel_cancel = 0;
    }
    if (s_sel_player == (int)p && (!(pressed & PAD_SELECT) || (pressed & ~PAD_SELECT)))
        s_sel_cancel = 1;
    out |= s_latch_mask[p];
    if (sfex_dlg_is_open() || s_open_request) out = PAD_ALL;    /* nothing pressed in the meantime */
    *word = (uint16_t)out;
}

static int s_hooks_bound;
/* Shared by exit-dialog and wide-overlay. Called when turned on (to draw
 * "Loading..." from the first frame) and at each vblank. The keys are always taken
 * again: the F1 menu is set up after turning on and puts its own (recomp_overlay_setup
 * in main.cpp); sink passes it what does not belong to the port. */
void sfex_hooks_ensure(void)
{
    psx_host_set_input_sink(sink, NULL);
    if (s_hooks_bound) return;
    psx_host_set_hud_draw_cb(sfex_hud_draw, NULL);
    s_hooks_bound = 1;
}

/* The new session starts without registrations (the runtime clears them on restarting). */
void sfex_hooks_session_start(void) { s_hooks_bound = 0; }

/* The F1 menu (src/menu), the replay list it shows and the requests to open it,
 * which can come from another thread. */
static const PsxReplayMenu*   s_replays;
static atomic_int s_open_wanted;
void psx_menu_set_replay_menu(const PsxReplayMenu* m) { s_replays = m; }
const PsxReplayMenu* psx_menu_replay_menu(void) { return s_replays; }
void psx_menu_request_open(void) { atomic_store(&s_open_wanted, 1); }
int  psx_menu_take_open_request(void) { return atomic_exchange(&s_open_wanted, 0); }

static void open_f10_menu(void)
{
    const PsxMenuProvider* m = menu_provider();
    if (m && m->set_open && m->is_open) {
        if (!m->is_open(m->ctx)) m->set_open(m->ctx, 1);
        return;
    }
    host_osd_push("The menu needs OpenGL (see README)", 3000);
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

/* Practice: recording and playing back the dummy (sfex_training.c). It needs
 * P1's transform (L3 / R3 are seen there and P1 is kept still while recording) and the
 * keyboard capture (F4 / F2), like exit-dialog and wide-overlay. */
static void training_activate(void)
{
    sfex_training_activate();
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
        if (!sfex_dlg_is_open()) s_latch_pending[0] = 1; /* not possible: release anyway */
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
    s_exit_enabled = 1;
    sfex_logf("sfex: exit-dialog active (Esc)\n");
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
 *  Notifications (messages at the top left, host_osd_set_level)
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
    sfex_logf("sfex: notifications: %s\n", level == HOST_OSD_ALL ? "all"
                                         : level == HOST_OSD_IMPORTANT ? "important only" : "none");
    /* "Loading..." on opening. At start, turning on runs more than once
     * (each time after its reset, which turns it off): it is requested again on
     * each one; sfex_wide does not show it again once it is over. */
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
    if (option_id && strcmp(option_id, "loading") == 0) return 1;   /* counts on opening */
    if (!option_id || strcmp(option_id, "show") != 0) return 0;
    notifications_activate();
    return 1;
}

/* ========================================================================== *
 *  Everything unlocked (docs/RAM_MAP.md, checked with a complete card)
 *
 *  0x801F4ED0..0x801F4EFF  combo sets completed, 2 bytes x 24 characters
 *                          (FFFF = complete): enables Hayate and MANIAC MODE
 *  0x801F4F08..0x801F4F0B  unlock bits: FF FF E3 43
 *  0x801EEB20..0x801EEB23  extra modes: 01 01 01 01 (MANIAC MODE at
 *                          0x801EEB20, SAMPLE DATA at 0x801EEB23)
 *  0x801F53D0              01 with MANIAC MODE complete
 *  0x801F53D2 + 2*i        MANIAC MODE completed per character (24): bit 0
 *                          of the first byte of each entry (the rest of the value
 *                          is not touched)
 *
 *  The game initializes and loads this data again (start, LOAD from the
 *  memory card), so it is checked at each vblank and written again only if
 *  it changed. It is deterministic: online both sides end up the same.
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

/* Palettes of the menu text: table of 16 CLUTs at 0x801F5400 (palette i =
 * 0x78D0 + i, VRAM x = 256 + 16*i, y = 483), built by the game at start.
 * The text function (0x801464D8) gets the palette index in a3.
 * With MANIAC complete the game replaces entry 0 (normal text) with
 * 0x78D1, the same as entry 1, which BUTTON CONFIG uses for the chosen
 * row (0x801B8B3C: a3 = cursor == row): the selection is no longer visible.
 * With golden menus entry 1 becomes the blue palette 0x78D4, the same blue as
 * the selection in the other menus; without golden the yellow is put back. */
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

/* Online it is always on, and the secret challengers never: both games do the same whatever each one chooses. */
static void unlock_vblank(void)
{
    static int fast = -1;                /* test: SFEX_NET_FAST=1, on both: P1 always wins, within a few seconds */
    if (fast < 0) fast = getenv("SFEX_NET_FAST") != NULL;
    if (fast && psx_netplay_active() && psx_mod_read_byte(0x801E667Cu) > 1 && psx_mod_read_byte(0x801E667Cu) < 0x97 && psx_mod_read_byte(0x801EAFE4u + 0x14u) == 200) {
        psx_mod_write_byte(0x801EAFE4u + 0x14u, 100);
        psx_mod_write_byte(0x801E667Cu, 1);
    }
    if (!psx_netplay_active() && !psx_mod_feature_active("sfex.port", "unlock-all")) return;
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
    if (psx_mod_feature_active("sfex.port", "unlock-all")) sfex_logf("sfex: everything unlocked\n");
}

/* ========================================================================== *
 *  Vertical position of the picture
 *
 *  The game draws its picture on rows 12..227 of a field shown
 *  from row 0 (measured in the savestates' VRAM): a black band of
 *  12 rows is left at the top and nothing at the bottom. Top / center / bottom move the
 *  picture 12 / 6 / 0 rows up, same scale, without cutting content
 *  (the black band ends up at the bottom, split, or at the top).
 * ========================================================================== */
#define IMAGE_BAND_ROWS 12   /* black rows the game leaves at the top */

/* Without Full picture the band is still there: at the bottom if there is an info line, or
 * split if not. It is decided at the first vblank, once wide-overlay has been
 * turned on. */
static int s_pos_applied;
static int s_shift_rows;     /* rows applied (black band at the bottom) */

int sfex_image_shift_rows(void) { return s_shift_rows; }

/* Full picture, without the black band (like the arcade): the game builds the
 * frame from line 0 but cuts it to 216 lines from the 12th (0x80143360,
 * buffers at 0 and 240, 228 visible). The GPU also draws those 12, which are
 * free in VRAM. Not the bottom 12 (228..239 and 468..479): the palettes
 * of stages and characters are there. It does not touch the RAM: replays do not change. */
static int s_full_image;
int sfex_image_full(void) { return s_full_image; }

/* Arcade proportions: the 228 lines the console shows filled a 4:3
 * meant for 240, and everything ended up 5% taller. */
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

/* Option changed from the menu: applied at once. */
static int image_position_option_changed(const char* option_id, const char* value)
{
    if (!option_id || (strcmp(option_id, "full") != 0 &&
                       strcmp(option_id, "arcade-shape") != 0)) return 0;
    (void)value;
    image_position_activate();           /* reads the option again (it already has the new value) */
    return 1;
}

static void image_position_vblank(void)
{
    if (s_pos_applied) return;
    s_pos_applied = 1;
    /* The frame of the VS screen (VSMOVE.OVL 0x8011A684) is one line taller than
     * its texture and left a black line at the join. */
    psx_mod_set_whole_page_rects(1);
    psx_mod_set_reveal_top_rows(IMAGE_BAND_ROWS, 240 + IMAGE_BAND_ROWS, 228 - IMAGE_BAND_ROWS,
                                s_full_image ? IMAGE_BAND_ROWS : 0);
    if (s_full_image) {
        psx_mod_set_present_shift_y(0);
        s_shift_rows = 0;
        sfex_logf("sfex: full picture (without the black band)\n");
        return;
    }
    const int rows = sfex_wide_band_mode() != SFEX_BAND_EMPTY ? IMAGE_BAND_ROWS : IMAGE_BAND_ROWS / 2;
    psx_mod_set_present_shift_y(rows);
    s_shift_rows = rows;
    sfex_logf("sfex: picture %s (%d rows)\n", rows == IMAGE_BAND_ROWS ? "at the top" : "centered", rows);
}

/* ========================================================================== *
 *  Arcade's secret challengers (docs/RAM_MAP.md, savestates A1-A7, B, K)
 *
 *  On winning each fight the game (0x80108F40) checks, for the human side, some
 *  flags per player (gs+0x24 / +0x26 = 0x801E6694 / 96) and two counters
 *  (0x801EEB0C+side, 0x801EEB0E+side; thresholds 2T-1 / 2T / 3T, T by
 *  difficulty, maximum 3):
 *    - after the 2nd or 3rd win: Shadowgeist (0x13) with 0x40|0x80|0x100 and the
 *      +0x5E counter; Kairi (0x12) with 0x40|0x200|0x400 and the +0x5C counter
 *    - after the 7th (Bison): Bison II (0x1B) if a challenger was already beaten
 *      (0x08 / 0x10) and it has 0x40|0x80|0x800
 *  The game removes bits on losing a round, on continuing, etc. With the option
 *  on they are kept set and the counters at the maximum during arcade
 *  fights: the game itself decides and sets up the fights as if the conditions
 *  had been met. Losing to a challenger cancels it just as in
 *  the original (the pending / beaten challenger bits are not touched).
 * ========================================================================== */
#define GS_BASE          0x801E6670u
#define GS_FLAGS         (GS_BASE + 0x2Cu)   /* bit 2: human side */
#define GS_CHALLENGE     (GS_BASE + 0x24u)   /* u16 per player */
#define CHALLENGE_BITS   0x0FC0u
#define ARCADE_COUNTERS  0x801EEAB0u         /* +0x5C / +0x5E + side */
#define COUNTER_MAX      9u                  /* 3T with T = 3 */
#define RAM_GAME_MODE    0x801EEAB0u
#define RAM_FIGHT_CHAR1  0x801E589Cu
#define RAM_FIGHT_CHAR2  0x801E589Eu
#define CHAR_BISON_BOSS  0x1Au               /* Bison as the boss (0x15 playable) */

static void challengers_activate(void)
{
    sfex_logf("sfex: secret challengers always (Shadowgeist, Kairi, Bison II)\n");
}

static void challengers_vblank(void)
{
    if (psx_netplay_active()) return;
    if (psx_mod_read_byte(RAM_GAME_MODE) != 0) return;          /* arcade only */
    if (psx_mod_read_byte(RAM_FIGHT_CHAR1) >= 0x1F ||
        psx_mod_read_byte(RAM_FIGHT_CHAR2) >= 0x1F) return;      /* in a fight */
    uint32_t side = (psx_mod_read_word(GS_FLAGS) >> 2) & 1u;
    uint32_t fa = GS_CHALLENGE + 2u * side;
    uint16_t f = read_u16(fa);
    if ((f & CHALLENGE_BITS) != CHALLENGE_BITS) write_u16(fa, (uint16_t)(f | CHALLENGE_BITS));
    /* Bison II: on winning a round against boss Bison (0x1A) without a Super finish
     * (0x801F4399 & 2) the game removes 0x800 on the same frame in which it decides,
     * so keeping the bit is not enough. If the decision failed (beat Bison:
     * wins >= 7, bit 0x2000 = ending, without 4 or 0x20) it is corrected: Bison II
     * pending instead of the ending, before the next screen reads it. */
    uint8_t cpu = psx_mod_read_byte(side ? RAM_FIGHT_CHAR1 : RAM_FIGHT_CHAR2);
    f = read_u16(fa);
    if (cpu == CHAR_BISON_BOSS && psx_mod_read_byte(GS_BASE + 0x16u + side) >= 7 &&
        (f & 0x2000u) && !(f & 0x0024u)) {
        write_u16(fa, (uint16_t)((f | 0x0004u) & ~0x2000u));
        sfex_logf("sfex: Bison II turned on (flags %04x)\n", f);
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
 *  Registration (static constructor: the package chooses what is turned on)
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
    psx_mod_register_host_vblank_plugin("sfex.exit-dialog", exit_vblank);
    psx_mod_register_activation_plugin("sfex.menu-button", menu_button_activate);
    psx_mod_register_host_vblank_plugin("sfex.menu-button", menu_button_vblank);
    psx_mod_register_option_changed_plugin("sfex.menu-button", menu_button_changed);
    psx_mod_register_activation_plugin("sfex.notifications", notifications_activate);
    psx_mod_register_session_reset_plugin("sfex.notifications", notifications_reset);
    psx_mod_register_option_changed_plugin("sfex.notifications", notifications_option_changed);
    psx_mod_register_host_vblank_plugin("sfex.notifications", sfex_wide_note_vblank);
    psx_mod_register_activation_plugin("sfex.unlock-all", unlock_activate);
    psx_mod_register_vblank_plugin("sfex.unlock-all", unlock_vblank);
    psx_mod_register_activation_plugin("sfex.secret-challengers", challengers_activate);
    psx_mod_register_vblank_plugin("sfex.secret-challengers", challengers_vblank);
    psx_mod_register_activation_plugin("sfex.image-position", image_position_activate);
    psx_mod_register_host_vblank_plugin("sfex.image-position", image_position_vblank);
    psx_mod_register_activation_plugin("sfex.dummy-record", training_activate);
    psx_mod_register_host_vblank_plugin("sfex.dummy-record", training_vblank);
    psx_mod_register_session_reset_plugin("sfex.dummy-record", sfex_training_reset);
    psx_mod_register_option_changed_plugin("sfex.dummy-record", sfex_training_option_changed);
    psx_mod_register_activation_plugin("sfex.fight-replays", sfex_replay_init);
    psx_mod_register_session_reset_plugin("sfex.fight-replays", sfex_replay_reset);
    psx_mod_register_option_changed_plugin("sfex.fight-replays", sfex_replay_option_changed);
    psx_mod_register_activation_plugin("sfex.wide-overlay", sfex_wide_activate);
    psx_mod_register_host_vblank_plugin("sfex.wide-overlay", sfex_wide_vblank);
    psx_mod_register_session_reset_plugin("sfex.wide-overlay", sfex_wide_reset);
    psx_mod_register_savestate_plugin("sfex.wide-overlay", sfex_wide_state_loaded);
    /* Options the F1 menu changes live. */
    psx_mod_register_option_changed_plugin("sfex.image-position", image_position_option_changed);
    psx_mod_register_option_changed_plugin("sfex.wide-overlay", sfex_wide_option_changed);
    sfex_blood_register();               /* blood as in JP (sfex_blood.c) */
    sfex_jp_voice_register();            /* Sagat's voice as in JP (sfex_jp_voice.c) */
    sfex_jp_stage_register();            /* the stage missing in US (sfex_jp_stage.c) */
    sfex_practice_stage_register();      /* Practice stage (sfex_practice_stage.c) */
    sfex_clones_register();              /* Shadowgeist's clones (sfex_clones.c) */
    sfex_director_register();            /* 7 Director saves (sfex_director.c) */
    sfex_autosave_register();            /* automatic save (sfex_autosave.c) */
    sfex_loads_register();               /* no loading screens (sfex_loads.c) */
    /* The F1 menu (src/menu), with the names of the keys and the attack of each button. */
    recomp_ui_psx_menu_set_hotkey_label(hotkey_label);
    recomp_ui_psx_menu_set_attack_buttons(attack_button);
}
