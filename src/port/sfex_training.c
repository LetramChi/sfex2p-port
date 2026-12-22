/* sfex_training.c - ver sfex_training.h
 *
 * Reloj: la fuente de control de P2 se muestrea una vez por cuadro del juego,
 * despues del transform de P1 (el runtime resuelve los puertos en orden). Al
 * grabar, el transform de P1 guarda lo que aprieta el jugador y deja a P1
 * neutro; la fuente se lo entrega a P2 y lo anota. Al reproducir, la fuente
 * entrega lo anotado.
 *
 * Direcciones: se guardan como adelante / atras segun hacia donde mira P2 en
 * ese cuadro (mira a la izquierda si esta a la derecha de P1: x en estructura
 * + 0x12, docs/RAM_MAP.md), y se vuelven a izquierda / derecha al reproducir:
 * la grabacion sirve aunque el dummy cambie de lado.
 * Botones: se traducen de la BUTTON CONFIG de P1 a la de P2 (0x801F54A0 /
 * 0x801F54AA, valor = boton PS1 >> 8), asi un "LP" grabado sigue siendo LP.
 */
#include "sfex_training.h"
#include "sfex_log.h"
#include "sfex_wide.h"

#include "mod_plugins.h"
#include "host_osd.h"
#include "psx_sdl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RAM_MODE      0x801EEAB0u
#define RAM_SCENE_ID  0x801DDEBDu
#define RAM_P1_X      (0x801E7FD0u + 0x12u)
#define RAM_P2_X      (0x801E984Cu + 0x12u)
#define RAM_BTN_CFG   0x801F54A0u
#define RAM_LIFE_P1   (0x801E9768u + 0x14u)   /* bloque de estado + 0x14 */
#define RAM_LIFE_P2   (0x801EAFE4u + 0x14u)
#define MODE_PRACTICE 5
/* escenas que no son pelea (0x801DDEBD); la pelea de Practice no es la 10
 * que decia una nota vieja: el log de Practice muestra 4, 9, 5, 1 */
#define SCENE_CONT    2
#define SCENE_MENUS   4
#define SCENE_TITLE   16
#define LIFE_MAX      200

/* botones PS1, activos en alto */
#define B_SELECT 0x0001u
#define B_L3     0x0002u
#define B_R3     0x0004u
#define B_START  0x0008u
#define B_UP     0x0010u
#define B_RIGHT  0x0020u
#define B_DOWN   0x0040u
#define B_LEFT   0x0080u
#define B_DIRS   (B_UP | B_RIGHT | B_DOWN | B_LEFT)
#define B_ATTACK 0xFF00u              /* L2 R2 L1 R1 triangulo circulo X cuadrado */
/* en la grabacion: adelante / atras en lugar de derecha / izquierda */
#define R_FWD    B_RIGHT
#define R_BACK   B_LEFT

#define MAX_FRAMES (60 * 60)          /* opcion "length": 15 / 30 / 60 s */

enum { T_IDLE = 0, T_REC, T_PLAY };

static int s_enabled;                 /* opcion "mode" distinta de Off */
static int s_loop;
static int s_max = 60 * 30;          /* cuadros: opcion "length" */
static int s_mode = T_IDLE;
static uint16_t s_rec[MAX_FRAMES];
static int s_len;                     /* cuadros grabados */
static int s_pos;                     /* cuadro en curso (grabar o reproducir) */
static uint32_t s_p1_live;            /* lo que aprieta P1 en este cuadro */
static uint32_t s_p1_prev;            /* para L3 / R3 recien presionados */
static int s_source_on;
static int s_want_rec, s_want_play;   /* pedidos (teclado / control) */
static int s_hint_shown;
static int s_was_fight;               /* para registrar la entrada a la pelea */
static int s_logged_outside;          /* L3/R3 fuera de Practice, registrado */

/* Pelea de Practice: el mismo criterio que sfex_wide.c (escena que no es
 * menu, continue ni titulo) mas las dos vidas validas (0xFF fuera de pelea). */
static int in_practice_fight(void)
{
    if (psx_mod_read_byte(RAM_MODE) != MODE_PRACTICE) return 0;
    const uint8_t sc = psx_mod_read_byte(RAM_SCENE_ID);
    if (sc == SCENE_MENUS || sc == SCENE_CONT || sc == SCENE_TITLE) return 0;
    return psx_mod_read_byte(RAM_LIFE_P1) <= LIFE_MAX &&
           psx_mod_read_byte(RAM_LIFE_P2) <= LIFE_MAX;
}

/* P2 mira a la izquierda si esta a la derecha de P1. */
static int p2_faces_left(void)
{
    const int16_t x1 = (int16_t)psx_mod_read_half(RAM_P1_X);
    const int16_t x2 = (int16_t)psx_mod_read_half(RAM_P2_X);
    return x2 > x1;
}

/* Botones de ataque de P1 -> los mismos ataques en la configuracion de P2. */
static uint32_t translate_attacks(uint32_t pressed)
{
    uint8_t c1[10], c2[10];
    int same = 1;
    for (int i = 0; i < 10; i++) {
        c1[i] = psx_mod_read_byte(RAM_BTN_CFG + (uint32_t)i);
        c2[i] = psx_mod_read_byte(RAM_BTN_CFG + 10u + (uint32_t)i);
        same &= c1[i] == c2[i];
    }
    if (same) return pressed & B_ATTACK;
    uint32_t out = 0;
    for (int i = 0; i < 10; i++) {
        const uint32_t m1 = (uint32_t)c1[i] << 8, m2 = (uint32_t)c2[i] << 8;
        if (m1 && (pressed & m1)) out |= m2;
    }
    return out & B_ATTACK;
}

/* izquierda / derecha <-> atras / adelante (P2 mirando a la izquierda: su
 * adelante es la izquierda) */
static uint32_t to_relative(uint32_t b, int faces_left)
{
    uint32_t r = b & (B_UP | B_DOWN);
    const uint32_t fwd = faces_left ? B_LEFT : B_RIGHT, back = faces_left ? B_RIGHT : B_LEFT;
    if (b & fwd) r |= R_FWD;
    if (b & back) r |= R_BACK;
    return r;
}
static uint32_t from_relative(uint32_t r, int faces_left)
{
    uint32_t b = r & (B_UP | B_DOWN);
    if (r & R_FWD) b |= faces_left ? B_LEFT : B_RIGHT;
    if (r & R_BACK) b |= faces_left ? B_RIGHT : B_LEFT;
    return b;
}

static void osd(const char* msg, int ms)
{
    host_osd_push(msg, ms);
}

static void stop(const char* why)
{
    if (s_mode == T_REC) {
        /* sin los cuadros vacios del comienzo (el tiempo hasta que el
         * jugador empezo): al reproducir, el dummy actua de inmediato */
        int lead = 0;
        while (lead < s_pos && s_rec[lead] == 0) lead++;
        s_len = s_pos - lead;
        if (lead && s_len) memmove(s_rec, s_rec + lead, (size_t)s_len * sizeof s_rec[0]);
        char m[64];
        snprintf(m, sizeof m, "Recording saved (%.1f s)", s_len / 60.0);
        osd(s_len ? m : "Recording empty", 1500);
        sfex_logf("sfex: dummy: grabacion de %d cuadros (%s)\n", s_len, why);
    } else if (s_mode == T_PLAY) {
        osd("Playback stopped", 900);
    }
    s_mode = T_IDLE;
    s_pos = 0;
}

static void start_rec(void)
{
    if (s_mode != T_IDLE) stop("nueva grabacion");
    s_mode = T_REC;
    s_pos = 0;
    s_len = 0;
    osd(s_hint_shown ? "Recording dummy" :
                       "Recording dummy (PARTNER ACTION must be HUMAN)", 2000);
    s_hint_shown = 1;
    sfex_logf("sfex: dummy: grabando\n");
}

static void start_play(void)
{
    if (s_mode == T_REC) stop("reproducir");
    if (!s_len) { osd("No recording yet (L3 / F4 records)", 1500); return; }
    s_mode = T_PLAY;
    s_pos = 0;
    osd(s_loop ? "Playing recording (loop)" : "Playing recording", 900);
}

/* Fuente de control de P2: una vez por cuadro. Devuelve los botones activos en
 * bajo, combinados (AND) por el runtime con un control fisico de P2. */
static int p2_source(PSXModControllerState* st)
{
    uint32_t pressed = 0;
    if (s_mode == T_REC) {
        if (s_pos >= s_max) {
            stop("limite de tiempo");
        } else {
            const int left = p2_faces_left();
            const uint32_t dirs = s_p1_live & B_DIRS;
            const uint32_t att = translate_attacks(s_p1_live);
            s_rec[s_pos++] = (uint16_t)(to_relative(dirs, left) | att);
            pressed = dirs | att;
        }
    } else if (s_mode == T_PLAY) {
        if (s_pos >= s_len) {
            if (s_loop && s_len) s_pos = 0;
            else { s_mode = T_IDLE; s_pos = 0; }
        }
        if (s_mode == T_PLAY) {
            const uint32_t r = s_rec[s_pos++];
            pressed = from_relative(r & B_DIRS, p2_faces_left()) | (r & B_ATTACK);
        }
    }
    if (s_mode != T_IDLE) sfex_wide_feed(1, pressed);   /* historial de P2 */
    st->buttons = ~pressed & 0xFFFFu;
    st->lx = st->ly = st->rx = st->ry = 0x80;
    st->analog = 0;                         /* digital */
    return 1;
}

static void source_attach(int on)
{
    if (on == s_source_on) return;
    if (psx_mod_set_controller_source(1, on ? p2_source : NULL)) s_source_on = on;
    else if (on) sfex_logf("sfex: dummy: no se pudo tomar el puerto de P2\n");
}

int sfex_training_transform(int player, uint32_t stock, uint32_t host)
{
    if (!s_enabled || player != 0) return 0;
    const uint32_t sticks = (stock | host) & (B_L3 | B_R3);
    const uint32_t newly = sticks & ~s_p1_prev;
    s_p1_prev = sticks;
    if (newly & B_L3) s_want_rec = 1;
    if (newly & B_R3) s_want_play = 1;
    s_p1_live = stock;
    /* grabando: el control de P1 es del dummy; START queda para pausar */
    return s_mode == T_REC && s_source_on ? 1 : 0;
}

int sfex_training_key(int keycode, int down, int repeat)
{
    if (!s_enabled || (keycode != SDLK_F4 && keycode != SDLK_F2)) return 0;
    if (!in_practice_fight()) return 0;
    if (down && !repeat) {
        if (keycode == SDLK_F4) s_want_rec = 1;
        else s_want_play = 1;
    }
    return 1;
}

void sfex_training_vblank(void)
{
    if (!s_enabled) return;
    const int want_rec = s_want_rec, want_play = s_want_play;
    s_want_rec = s_want_play = 0;

    if (!in_practice_fight()) {
        if (s_mode != T_IDLE) stop("fuera de la pelea");
        source_attach(0);
        if (s_was_fight) sfex_logf("sfex: dummy: fuera de la pelea de Practice\n");
        s_was_fight = 0;
        if ((want_rec || want_play) && !s_logged_outside) {
            s_logged_outside = 1;
            sfex_logf("sfex: dummy: %s fuera de una pelea de Practice (modo %u escena %u, vidas %u/%u)\n",
                      want_rec ? "L3/F4" : "R3/F2",
                      (unsigned)psx_mod_read_byte(RAM_MODE), (unsigned)psx_mod_read_byte(RAM_SCENE_ID),
                      (unsigned)psx_mod_read_byte(RAM_LIFE_P1), (unsigned)psx_mod_read_byte(RAM_LIFE_P2));
        }
        return;
    }
    source_attach(1);
    if (!s_was_fight) {
        s_was_fight = 1;
        sfex_logf("sfex: dummy: en la pelea de Practice (escena %u); puerto de P2 %s\n",
                  (unsigned)psx_mod_read_byte(RAM_SCENE_ID), s_source_on ? "tomado" : "NO tomado");
    }
    if (!s_source_on) return;

    if (want_rec) {
        if (s_mode == T_REC) stop("L3 / F4");
        else start_rec();
    } else if (want_play) {
        if (s_mode == T_PLAY) stop("R3 / F2");
        else start_play();
    }
}

static void set_length(const char* v)
{
    int sec = v ? atoi(v) : 30;
    if (sec != 15 && sec != 30 && sec != 60) sec = 30;
    s_max = 60 * sec;
}

/* Off / una vez / en bucle; se puede cambiar en medio de una pelea. */
static void set_mode(const char* v)
{
    const int on = v && (strcmp(v, "once") == 0 || strcmp(v, "loop") == 0);
    s_loop = on && strcmp(v, "loop") == 0;
    if (on == s_enabled) return;
    if (!on) {
        if (s_mode != T_IDLE) stop("apagado en el menu");
        source_attach(0);
    }
    s_want_rec = s_want_play = 0;
    s_p1_prev = B_L3 | B_R3;               /* no contar lo que ya venia apretado */
    s_was_fight = 0;
    s_enabled = on;
}

static void read_options(void)
{
    char v[32];
    set_mode(psx_mod_current_option_value("mode", v, sizeof v) ? v : "off");
    set_length(psx_mod_current_option_value("length", v, sizeof v) ? v : NULL);
}

int sfex_training_option_changed(const char* option_id, const char* value)
{
    if (!option_id) return 0;
    if (!strcmp(option_id, "mode")) { set_mode(value); return 1; }
    if (!strcmp(option_id, "length")) { set_length(value); return 1; }
    return 0;
}

void sfex_training_activate(void)
{
    s_enabled = 0;                         /* lo decide la opcion (read_options) */
    s_mode = T_IDLE;
    s_pos = 0;
    s_p1_prev = 0;
    s_source_on = 0;
    s_was_fight = 0;
    s_logged_outside = 0;
    read_options();
    if (s_enabled) sfex_logf("sfex: dummy: L3/F4 graba, R3/F2 reproduce (Practice, PARTNER ACTION HUMAN), "
              "hasta %d s%s\n", s_max / 60, s_loop ? ", en bucle" : "");
}

void sfex_training_reset(void)
{
    if (s_source_on) psx_mod_set_controller_source(1, NULL);
    s_source_on = 0;
    s_enabled = 0;
    s_mode = T_IDLE;
    s_pos = 0;
}
