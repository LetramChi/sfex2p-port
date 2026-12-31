/* sfex_wide.c - ventana 16:9 con overlay (paquete sfex.port, feature
 * wide-overlay).
 *
 *  - La ventana nace 16:9 (misma altura que la 4:3); el juego sigue centrado
 *    en 4:3 (el runtime hace pillarbox).
 *  - Arte propio en los margenes (psx_mod_set_bezel_artwork).
 *  - Paneles P1 / P2 con el historial de botones, dibujados en la capa HUD.
 *
 * El historial de la fase 3a se alimenta del transform de pad (botones
 * fisicos). La fase 3b lo leera de la RAM del juego (botones del juego ya
 * traducidos, valido tambien en red).
 */
#include "sfex_log.h"
#include "sfex_wide.h"

void sfex_pads_vblank(void);   /* sfex_pads.h trae SDL3 a su manera */
#include "sfex_exit_dialog.h"
#include "sfex_hud_gl.h"
#include "sfex_panel.h"
#include "sfex_motion.h"
#include "sfex_replay.h"
#include "sfex_restart.h"
#include "sfex_rollback.h"
#include "sfex_console.h"
#include "sfex_combo.h"
#include "sfex_frames.h"
#include "sfex_statelog.h"
#include "sfex_prof.h"
#include "sfex_record.h"

#include "sfex_game.h"
#include "sfex_sdl.h"
#include "../net/sfex_net.h"

/* stb_image ya esta compilado dentro del runtime (sfex_icon.cpp, PNG y
 * JPEG); aca solo se declara lo que se usa. */
#ifdef __cplusplus
extern "C" {
#endif
unsigned char* stbi_load_from_memory(const unsigned char* buffer, int len, int* x,
                                     int* y, int* comp, int req_comp);
void stbi_image_free(void* retval_from_stbi_load);
/* El bezel desde pixeles (sin archivo). */
int psx_mod_set_bezel_pixels(const void* rgba, int w, int h);
#ifdef __cplusplus
}
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MIN_MARGIN 64   /* px: con menos no hay paneles */

static int s_enabled;           /* feature activa (16:9 o 4:3) */
static int s_classic;           /* 4:3 clasica: sin ventana ancha ni paneles
                                 * laterales; medidor y franja siguen */
static int s_history_on = 1;
static int s_style = SFEX_STYLE_ARCADE;
static int s_band = SFEX_BAND_INFO;
static int s_meter_on;      /* medidor de cuadros (recuadro sobre la imagen) */
static int s_resized;           /* ya se ensancho la ventana esta sesion */
/* Se ensancha recien cuando el juego presenta cuadros seguido: si se hace en
 * el arranque (pantalla apagada, sin presents) Windows pinta de blanco la
 * parte nueva de la ventana hasta el siguiente cuadro. */
#define STEADY_PRESENTS 30
static unsigned s_last_presents;
static int s_steady;
static uint32_t s_pressed[2];   /* ultimo estado visto por el transform */
static SfexHistory s_hist[2];
static SfexMotion s_motion[2];   /* duracion de los super (junto a INPUTS) */

/* imagen de cada panel (tamano del margen) */
static uint8_t* s_img[2];
static size_t s_img_cap[2];
static int s_img_w, s_img_h;
static uint32_t s_img_ver[2], s_drawn_hist_ver[2];
static uint32_t s_ver_counter;

int sfex_wide_band_mode(void) { return s_enabled ? s_band : SFEX_BAND_EMPTY; }

void sfex_wide_feed(uint32_t player, uint32_t pressed)
{
    if (player < 2 && !psx_netplay_active()) s_pressed[player] = pressed;   /* en red: sfex_net_next_hands */
}

/* --- arte lateral ------------------------------------------------------------
 * De fabrica el arte lo genera el port (sfex_panel_builtin_art: degradado,
 * rejilla diagonal y lineas de acento), sin archivo de imagen. El jugador
 * puede elegir su propia imagen en el launcher (recurso "artwork" de la
 * feature): esa va al bezel del runtime y a los paneles (que la dibujan
 * opaca, tambien en las cargas). Igual que en el port de KOF XI PS2. */
static unsigned char* s_art_px;
static char s_art_path[1024];

static void free_art(void)
{
    sfex_panel_set_art(NULL, 0, 0);
    if (s_art_px) { stbi_image_free(s_art_px); s_art_px = NULL; }
}

static void load_art(const char* path)
{
    size_t len = 0;
    void* file = SDL_LoadFile(path, &len);
    if (!file) {
        sfex_logf("sfex: no se pudo abrir el arte lateral %s\n", path);
        return;
    }
    int w = 0, h = 0, comp = 0;
    s_art_px = stbi_load_from_memory((const unsigned char*)file, (int)len, &w, &h, &comp, 4);
    SDL_free(file);
    if (!s_art_px) {
        sfex_logf("sfex: el arte lateral %s no es PNG/JPEG valido\n", path);
        return;
    }
    sfex_panel_set_art(s_art_px, w, h);
    sfex_logf("sfex: arte lateral %s (%dx%d)\n", path, w, h);
}

/* El arte de fabrica va al bezel del runtime como pixeles: listo desde el
 * primer cuadro, antes de que exista la carpeta saves (la activacion corre
 * antes de abrir la ventana y antes de configurar saves). */
static int builtin_art_bezel(void)
{
    const int w = 1920, h = 1080;
    uint8_t* px = (uint8_t*)malloc((size_t)w * h * 4);
    if (!px) return 0;
    sfex_panel_builtin_art(px, w, h);
    const int ok = psx_mod_set_bezel_pixels(px, w, h);
    free(px);
    return ok;
}

static void choose_art(void)
{
    free_art();
    char chosen[1024] = "";
    if (psx_mod_current_resource_path("artwork", chosen, sizeof(chosen)) && chosen[0]) {
        snprintf(s_art_path, sizeof(s_art_path), "%s", chosen);
        psx_mod_set_bezel_artwork(s_art_path);
        load_art(s_art_path);
        return;
    }
    sfex_panel_set_art(NULL, 0, 0);               /* paneles: arte generado */
    s_art_path[0] = 0;
    if (builtin_art_bezel())
        sfex_logf("sfex: arte lateral de fabrica (generado por el port)\n");
    else
        sfex_logf("sfex: no se pudo preparar el arte lateral de fabrica\n");
}

/* --- ventana ---------------------------------------------------------------- */
static void widen_window(void)
{
    SDL_Window* win = (SDL_Window*)sfex_hud_window();
    if (!win) return;
    s_resized = 1;                      /* un solo intento por sesion */
    Uint64 flags = (Uint64)SDL_GetWindowFlags(win);
    if (flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED)) return;
    int w = 0, h = 0;
    SDL_GetWindowSize(win, &w, &h);
    if (w <= 0 || h <= 0) return;
    /* solo si sigue en 4:3 (el jugador no la cambio a mano) */
    if (w * 3 < h * 4 - 8 || w * 3 > h * 4 + 8) return;

    int nh = h, nw = (h * 16 + 8) / 9;
    SDL_Rect r;
    int have = 0;
    /* psx_sdl.h unifica la firma: devuelve 0 si funciono (estilo SDL2). */
    have = SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(win), &r) == 0;
    if (have && nw > r.w * 95 / 100) {
        nw = r.w * 95 / 100;
        nh = nw * 9 / 16;
    }
    SDL_SetWindowSize(win, nw, nh);
    SDL_SetWindowPosition(win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    sfex_logf("sfex: ventana 16:9 %dx%d -> %dx%d\n", w, h, nw, nh);
}

/* --- paneles ---------------------------------------------------------------- */
static void hide_panels(void)
{
    sfex_hud_layer_publish(SFEX_HUD_LAYER_LEFT, 0, NULL, 0, 0, 0, 0, 0, 0, 0);
    sfex_hud_layer_publish(SFEX_HUD_LAYER_RIGHT, 0, NULL, 0, 0, 0, 0, 0, 0, 0);
}

static void update_panels(void)
{
    int W = 0, H = 0;
    sfex_hud_drawable(&W, &H);
    if (W <= 0 || H <= 0) return;
    int gw = sfex_game_width(H);
    int margin = (W - gw) / 2;
    if (margin < MIN_MARGIN) { hide_panels(); return; }
    /* En pantallas mas anchas que 16:9 el panel cubre todo el costado y
     * sfex_panel_render deja el contenido pegado al juego. */
    int pw = margin;

    int resized = pw != s_img_w || H != s_img_h;
    for (int side = 0; side < 2; side++) {
        size_t need = (size_t)pw * H * 4;
        if (s_img_cap[side] < need) {
            uint8_t* n = (uint8_t*)realloc(s_img[side], need);
            if (!n) { hide_panels(); return; }
            s_img[side] = n;
            s_img_cap[side] = need;
        }
        if (resized || (s_history_on && s_drawn_hist_ver[side] != s_hist[side].version)) {
            if (!sfex_panel_render(s_img[side], pw, H, side, s_style,
                                   s_history_on ? &s_hist[side] : NULL)) {
                hide_panels();
                return;
            }
            s_drawn_hist_ver[side] = s_hist[side].version;
            s_img_ver[side] = ++s_ver_counter;
        }
        int x = side ? W - margin : 0;
        sfex_hud_layer_publish(side ? SFEX_HUD_LAYER_RIGHT : SFEX_HUD_LAYER_LEFT, 1,
                               s_img[side], pw, H, s_img_ver[side], x, 0, pw, H);
    }
    s_img_w = pw;
    s_img_h = H;
}

/* --- personajes ---------------------------------------------------------------
 * ID de personaje de cada jugador durante la pelea (medido en savestates:
 * Ken 0x0d / Ryu 0x0c / Shadow 0x07 / Blanka 0x10 / V.Rosso 0x18). Fuera de la
 * pelea queda basura (0x3f, 0xff): se oculta. El orden sigue la tabla de
 * nombres del propio juego (2 entradas por personaje). Hasta 8 letras: los
 * largos van abreviados (D.DARK, SKULLO, C.JACK, V.ROSSO) para que el panel
 * los muestre a todos del mismo tamano. */
#define RAM_CHAR_P1 0x801E589Cu
#define RAM_CHAR_P2 0x801E589Eu
static const char* const k_char_names[] = {
    "KAIRI", "HOKUTO", "NANASE", "D.DARK", "PULLUM", "SHARON",
    "SKULLO", "SHADOW", "C.JACK", "GUILE", "DHALSIM", "GARUDA",
    "RYU", "KEN", "CHUN-LI", "ZANGIEF", "BLANKA", "VEGA",
    "KAIRI", "SHADOW", "GARUDA",           /* 0x12 / 0x13 retadores, 0x14 jefe */
    "M.BISON", "SAGAT", "DARUN", "V.ROSSO", "AREA",
    "M.BISON", "BISON II", "SAGAT", NULL,  /* jefes: 0x1A Bison, 0x1B Bison II,
                                              0x1C Sagat; 0x1D satelite */
    "HAYATE",
};
static uint8_t s_char[2] = { 0xFF, 0xFF };
static int s_end_pending, s_arcade_over;   /* fin del arcade: sin nombres ni victorias */
static int s_demo_over;                    /* demostracion terminada (ranking): sin nombres */
/* El juego ya paso por el titulo desde que arranco: antes la RAM tiene restos
 * del arranque (los ids de personaje parecen KAIRI) y no se muestran nombres. */
static int s_booted;

static const char* char_name(uint8_t id)
{
    if (id >= sizeof(k_char_names) / sizeof(k_char_names[0])) return NULL;
    return k_char_names[id];
}

/* Configuracion de botones de cada jugador (RAM 0x801F54A0 / +10, ver
 * docs/RAM_MAP.md): el historial arcade traduce los atajos con ella. */
#define RAM_BTN_CFG 0x801F54A0u
/* u16 por jugador: bit n = la accion n tiene boton (bits 0-5 LP..HK, 6 PUNCHx3,
 * 7 KICKx3, 8 EXCEL, 9 GUARD BREAK). Un atajo en "--" guarda el codigo de otro
 * boton, asi que la tabla sola no basta. */
#define RAM_BTN_ASSIGNED 0x801E5DB8u
static void update_config(void)
{
    for (int p = 0; p < 2; p++) {
        uint8_t cfg[10];
        int valid = 1;
        for (int i = 0; i < 10; i++) {
            cfg[i] = psx_mod_read_byte(RAM_BTN_CFG + (uint32_t)(p * 10 + i));
            if (i < 6 && !cfg[i]) valid = 0;               /* tabla aun sin cargar */
        }
        uint16_t assigned = (uint16_t)(psx_mod_read_byte(RAM_BTN_ASSIGNED + (uint32_t)(p * 2)) |
                                       psx_mod_read_byte(RAM_BTN_ASSIGNED + (uint32_t)(p * 2 + 1)) << 8);
        if (assigned >= 0x400u) assigned = 0;                  /* sin cargar */
        sfex_panel_set_config(p, valid ? cfg : NULL, assigned);
        /* cada cambio queda en el log: con eso se verifica como guarda el
         * juego los atajos sin asignar ("--") */
        static uint8_t s_logged[2][10];
        static uint16_t s_logged_mask[2];
        if (valid && (memcmp(cfg, s_logged[p], 10) || assigned != s_logged_mask[p])) {
            memcpy(s_logged[p], cfg, 10);
            s_logged_mask[p] = assigned;
            sfex_logf("sfex: botones P%d LP %02X MP %02X HP %02X LK %02X MK %02X HK %02X"
                      " | P3 %02X K3 %02X EX %02X GB %02X | asignados %03X\n", p + 1, cfg[0],
                      cfg[1], cfg[2], cfg[3], cfg[4], cfg[5], cfg[6], cfg[7], cfg[8], cfg[9],
                      assigned);
        }
    }
}

/* Lee los personajes; si cambia alguno (pelea nueva) limpia el historial.
 * Fuente principal 0x801E589C/E; copia en el struct de cada jugador (+2) y
 * otras (0x801EEB1D...) iguales en todas las savestates de pelea. Tras el
 * bonus del arcade la principal dejo de dar un nombre conocido para la CPU
 * (sin savestate de eso): se usa la copia del struct y se registra el valor
 * para identificarlo. Garbage fuera de pelea: 0x2b, 0x3f, 0x4a, 0xff. */
#define RAM_PLAYER_P1 0x801E7FD0u
#define RAM_PLAYER_P2 0x801E984Cu
#define PLAYER_CHAR   0x02u
#define CHAR_IDS      ((uint8_t)(sizeof(k_char_names) / sizeof(k_char_names[0])))
static int s_char_ok[2];          /* hay personaje (aunque no sepamos el nombre) */
static uint8_t s_char_raw[2] = { 0xFF, 0xFF }, s_char_alt[2] = { 0xFF, 0xFF };

/* Rival de los bonus (satelite ORK-99 y Cycloid del bonus Excel): no es una pelea. */
#define CHAR_BONUS 0x1Du

static int chars_valid(void) { return s_char_ok[0] && s_char_ok[1]; }

static void update_characters(void)
{
    uint8_t raw[2], alt[2];
    for (int p = 0; p < 2; p++) {
        raw[p] = psx_mod_read_byte(p ? RAM_CHAR_P2 : RAM_CHAR_P1);
        alt[p] = psx_mod_read_byte((p ? RAM_PLAYER_P2 : RAM_PLAYER_P1) + PLAYER_CHAR);
    }
    for (int p = 0; p < 2; p++) {
        /* id usable: la principal si esta en rango (la copia del struct solo
         * para poner nombre; en la pantalla del ganador la principal ya es
         * basura y la copia no, y eso no es una pelea) */
        uint8_t id = raw[p] < CHAR_IDS ? raw[p] : 0xFF;
        if (id < CHAR_IDS && !char_name(id) && char_name(alt[p])) id = alt[p];
        int ok = id < CHAR_IDS && id != CHAR_BONUS;
        if (raw[p] != s_char_raw[p] || alt[p] != s_char_alt[p]) {
            if (ok && (!char_name(raw[p]) || raw[p] != alt[p]))
                sfex_logf("sfex: personaje P%d id 0x%02x struct 0x%02x eeb1d 0x%02x -> %s\n",
                        p + 1, raw[p], alt[p], psx_mod_read_byte(0x801EEB1Du),
                        char_name(id) ? char_name(id) : "?");
            s_char_raw[p] = raw[p];
            s_char_alt[p] = alt[p];
        }
        s_char_ok[p] = ok;
        if (s_arcade_over || s_demo_over || !s_booted)
            id = 0xFF;   /* GAME OVER, ranking, creditos, fin de la demo, arranque */
        if (id == s_char[p]) continue;
        const char* old = char_name(s_char[p]);
        const char* now = char_name(id);
        s_char[p] = id;
        sfex_panel_set_name(p, now);
        if (now && now != old) {                              /* pelea nueva */
            sfex_hist_clear(&s_hist[p]);
            sfex_motion_reset(&s_motion[p]);
            sfex_panel_set_motion(p, 0);
        }
        s_hist[p].version++;                                  /* redibujar */
    }
}

static void update_players(void)
{
    static char shown[2][32];
    static int first_to;
    if (first_to != sfex_net_first_to()) {
        first_to = sfex_net_first_to();
        sfex_panel_set_first_to(first_to);
        s_hist[0].version++;
        s_hist[1].version++;
    }
    for (int p = 0; p < 2; p++) {
        const char* name = sfex_net_player(p);
        if (!name) name = "";
        if (!strcmp(shown[p], name)) continue;
        snprintf(shown[p], sizeof shown[p], "%s", name);
        sfex_panel_set_player(p, name);
        s_hist[p].version++;                                  /* redibujar */
    }
}

/* --- peleas ganadas -------------------------------------------------------------
 * Modo y escena del juego (docs/RAM_MAP.md, savestates F1-F6):
 *   modo   0x801EEAB0: 0 arcade (tambien la demostracion), 1 versus,
 *                      5 practice, 7 opciones
 *   escena 0x801DDEBD: 4 menus y pantalla del ganador, 2 continue/ranking,
 *                      16 titulo; en pelea 5 o 10 en las savestates, pero no
 *                      siempre: la pelea se reconoce por personajes validos
 *                      fuera de esas tres escenas
 * Una pelea termina cuando cambia la escena (no cambia entre rounds) con KO
 * (vida 0xFF) o tiempo 0: la gana quien tiene mas rounds (0x801E667E/F).
 * Respaldo: los rounds vuelven a 0-0 sin haberla contado.
 * - Versus y VS Bison II: el contador del juego (RAM_VS_WINS); no se muestra en
 *   MODE SELECT.
 * - Arcade: suman humano y CPU. Si gana la CPU su victoria se ve en el
 *   continue y al salir de el (continuar o game over) se reinicia todo, igual
 *   que en el titulo. Lado humano = el que toca el control.
 * - Practice y peleas que nadie juega (demostracion): no suman ni se muestran. */
#define RAM_STATE_P1 0x801E9768u   /* bloque de estado de cada jugador */
#define RAM_STATE_P2 0x801EAFE4u
#define STATE_LIFE   0x14u
#define RAM_ROUNDS_P1 0x801E667Eu
#define RAM_ROUNDS_P2 0x801E667Fu
#define RAM_TIMER     0x801E667Cu
#define RAM_MODE      0x801EEAB0u
#define RAM_SCENE_ID  0x801DDEBDu
#define RAM_ROUND    0x801E6679u
#define MODE_ARCADE   0
#define MODE_VERSUS   1
#define MODE_PRACTICE 5
#define MODE_OPTIONS  7
#define MODE_PERFORM  10
#define MODE_DIRECTOR 11
#define RAM_ARC_STEP  0x801E6671u     /* paso del modulo (0x801E6670) */
#define STEP_FIGHT    4               /* desde aca se juega */
#define STEP_DIRECTOR_END 15
#define MODE_BONUS    9     /* VS Bison II corre en el modo 1 y vuelve al 9 entre peleas */
#define RAM_MENU_SUB  0x800D0553u   /* escena 4: 0 grilla de MODE SELECT, 2 menu de Bonus */
#define BAND_ROWS     12              /* linea de dano sobre la imagen, abajo */
#define GRID_FRAMES   30
/* "00 WIN 04" de la seleccion: lo lleva el juego (ARCADE.OVL 0x801099F8), uno
 * solo para VS Battle y VS Bison II, y no lo borra nunca. Team Battle es el
 * modo 2 y no suma ahi (ni en el panel). */
#define RAM_VS_WINS   0x801EB0F0u   /* u16 por lado, hasta 999 */
#define SCENE_MENUS   4
#define SCENE_CONT    2
#define SCENE_TITLE   16
static int s_wins[2];
static int s_match_played;  /* algun jugador toco el control en esta pelea */
static int s_session;       /* hay una sesion (versus o arcade jugado) */
static uint8_t s_prev_scene = 0xFF, s_prev_mode = 0xFF;
static int s_prev_fight;

/* En pelea: personajes validos y la escena no es menus/ganador, continue/
 * ranking ni titulo (el valor de la escena de pelea no es siempre el mismo:
 * 5 y 10 en las savestates, otro en otras peleas de arcade). */
static int in_fight_now(uint8_t sc)
{
    return chars_valid() &&
           sc != SCENE_MENUS && sc != SCENE_CONT && sc != SCENE_TITLE;
}

/* Director: grabada la pelea siguen "WATCH THE REPLAY?", "SAVE?" y la lista de
 * guardado, con los personajes aun cargados; el paso del modulo pasa de 4 a 15. */
static int fight_on_screen(void)
{
    uint8_t mode = psx_mod_read_byte(RAM_MODE);
    if ((mode == MODE_PERFORM || mode == MODE_DIRECTOR) &&
        psx_mod_read_byte(RAM_ARC_STEP) == STEP_DIRECTOR_END) return 0;
    return in_fight_now(psx_mod_read_byte(RAM_SCENE_ID));
}
int sfex_fight_on_screen(void) { return s_booted && fight_on_screen(); }

static void publish_wins(void)
{
    int shown = s_session ? 1 : 0;
    for (int p = 0; p < 2; p++) {
        sfex_panel_set_wins(p, shown ? s_wins[p] : -1);
        s_hist[p].version++;            /* redibujar el panel */
    }
}

static int s_bonus_vs;              /* serie de VS Bison II (Bonus) en curso */
static void clear_wins(const char* why)
{
    s_bonus_vs = 0;
    if (s_wins[0] || s_wins[1] || s_session)
        sfex_logf("sfex: victorias a 0 (%s)\n", why);
    s_wins[0] = s_wins[1] = 0;
    s_session = 0;
    publish_wins();
}

static int s_touch[2];        /* cada lado toco el control en esta pelea */
static int s_counted;         /* esta pelea ya se conto */
static int s_cpu_won;         /* arcade: la CPU gano la ultima; se reinicia luego */
static uint8_t s_last_rounds[2];

/* Fin del arcade: tras vencer a Bison sin Bison II pendiente, a Bison II, o
 * perder contra Bison II no hay continue: vienen el final y los creditos (con
 * un minijuego). Las victorias se borran al salir de la pantalla del ganador
 * y no vuelven hasta el titulo. Personajes de jefe: docs/RAM_MAP.md. */
#define CHAR_BISON_BOSS 0x1Au
#define CHAR_BISON_II   0x1Bu
#define RAM_CHALLENGE   0x801E6694u      /* banderas de retadores, u16 por lado */
static uint8_t s_cur_scene = 0xFF;
static uint8_t s_end_scene;

static void count_match(int w, const char* how)
{
    if (psx_mod_read_byte(RAM_MODE) != MODE_VERSUS) s_wins[w]++;   /* ahi la cuenta es del juego */
    s_session = 1;
    s_counted = 1;
    /* arcade: si gano el lado que nadie jugaba (CPU), la racha termina */
    s_cpu_won = s_touch[w ^ 1] && !s_touch[w];
    if (psx_mod_read_byte(RAM_MODE) == MODE_ARCADE) {
        uint8_t cw = psx_mod_read_byte(w ? RAM_CHAR_P2 : RAM_CHAR_P1);
        uint8_t cl = psx_mod_read_byte(w ? RAM_CHAR_P1 : RAM_CHAR_P2);
        int end = 0;
        if (s_cpu_won) end = cw == CHAR_BISON_II;
        else if (s_touch[w] && !s_touch[w ^ 1]) {
            uint8_t f = psx_mod_read_byte(RAM_CHALLENGE + 2u * (uint32_t)w);
            end = cl == CHAR_BISON_II || (cl == CHAR_BISON_BOSS && !(f & 0x04u));
        }
        if (end) { s_end_pending = 1; s_end_scene = s_cur_scene; }
    }
    publish_wins();
    sfex_replay_note_result(w, psx_mod_read_byte(RAM_ROUNDS_P1), psx_mod_read_byte(RAM_ROUNDS_P2));
    sfex_logf("sfex: pelea para P%d%s (%d-%d) [%s]\n", w + 1,
            s_cpu_won ? " (CPU)" : "", s_wins[0], s_wins[1], how);
}

/* Estado del arcade (docs/RAM_MAP.md, registro del 8 dic): 0x801E6670 modulo
 * (1 pelea, 3 continue, 6 ranking/iniciales) y 0x801E6671 su paso; en el
 * continue el paso 3 es la cuenta (0x801E667A el digito, 0x801E667B los
 * cuadros) y el 4 llega cuando la cuenta se acaba: GAME OVER. */
#define RAM_ARC_MODULE 0x801E6670u
#define RAM_ARC_STEP   0x801E6671u
#define RAM_HUD_LIFE   0x801F43A0u   /* barra de vida de P1 en el marcador */
#define RAM_CONT_DIGIT 0x801E667Au
static int arcade_game_over(void)
{
    uint8_t m = psx_mod_read_byte(RAM_ARC_MODULE);
    uint8_t st = psx_mod_read_byte(RAM_ARC_STEP);
    if (m == 3) return st >= 4 && psx_mod_read_byte(RAM_CONT_DIGIT) == 0;
    return m == 6;
}

static void update_wins(void)
{
    uint8_t mode = psx_mod_read_byte(RAM_MODE);
    uint8_t scene = psx_mod_read_byte(RAM_SCENE_ID);
    /* arranque terminado: titulo, o una pelea de verdad (round 1-3), p. ej. al
     * cargar una savestate apenas abierto el juego */
    if (scene == SCENE_TITLE ||
        (in_fight_now(scene) && psx_mod_read_byte(RAM_ROUND) >= 1 &&
         psx_mod_read_byte(RAM_ROUND) <= 3))
        s_booted = 1;
    uint8_t ra = psx_mod_read_byte(RAM_ROUNDS_P1), rb = psx_mod_read_byte(RAM_ROUNDS_P2);
    int fight = in_fight_now(scene);
    if (scene != s_prev_scene || mode != s_prev_mode)
        sfex_logf("sfex: modo %u escena %u rounds %u-%u%s cuadro %u\n", mode, scene, ra, rb,
                fight ? " (pelea)" : "", (unsigned)sfex_statelog_current());

    if (fight && !s_prev_fight) {                   /* pelea nueva */
        s_match_played = 0;
        /* escenario = gs+8 (0x801E6678); para mapear escenarios US/JP
         * (docs/US_VS_JP.md) */
        sfex_logf("sfex: pelea: P1 0x%02X vs P2 0x%02X, escenario 0x%02X\n",
                  psx_mod_read_byte(RAM_CHAR_P1), psx_mod_read_byte(RAM_CHAR_P2),
                  psx_mod_read_byte(0x801E6678u));
        /* Los toques son de cada pelea. Solo se borraban al contar o al
         * volver los rounds a 0-0, asi que tras una pelea dejada a medias la
         * siguiente (p. ej. la demostracion) partia como jugada: se grababa
         * y podia sumar al marcador. */
        s_touch[0] = s_touch[1] = 0;
        if (s_cpu_won && mode == MODE_ARCADE) clear_wins("la CPU gano la anterior");
        s_cpu_won = 0;
    }
    /* en pelea y sin contar START/SELECT (START sale de la demostracion) */
    if (fight) {
        for (int p = 0; p < 2; p++)
            if (s_pressed[p] & ~(uint32_t)(0x0008u | 0x0001u)) s_touch[p] = 1;
        if (s_touch[0] || s_touch[1]) s_match_played = 1;
    }

    /* Demostracion (attract mode): al terminar su pelea viene el ranking sin
     * que cambie la escena, con el paso de la pelea en 4 y los personajes aun
     * validos en RAM, asi que los nombres se quedaban. Registro de estado de
     * dos demos: el modulo 0x801E6670 vale 0 (en el arcade jugado es 1); al
     * terminar la pelea la vida de ambos pasa a 0 y luego, ya en el ranking,
     * vuelve a 200 con la barra del marcador 0x801F43A0 en 0 (200 en la pelea).
     * Pelea de demo "viva" = barra del marcador != 0 y alguna vida != 0; si lo
     * estuvo y deja de estarlo, la demo termino. Se reinicia en el titulo, en
     * cada pelea nueva y fuera del modo 0. */
    {
        static int s_demo_alive;
        uint8_t mod = psx_mod_read_byte(RAM_ARC_MODULE);
        if (scene == SCENE_TITLE || (fight && !s_prev_fight) || mode != MODE_ARCADE) {
            s_demo_alive = 0;
            s_demo_over = 0;
        }
        if (mode == MODE_ARCADE && mod == 0 && fight && !s_touch[0] && !s_touch[1]) {
            int alive = psx_mod_read_byte(RAM_HUD_LIFE) != 0 &&
                        (psx_mod_read_byte(RAM_STATE_P1 + STATE_LIFE) != 0 ||
                         psx_mod_read_byte(RAM_STATE_P2 + STATE_LIFE) != 0);
            if (alive) s_demo_alive = 1;
            else if (s_demo_alive && !s_demo_over) {
                s_demo_over = 1;
                sfex_logf("sfex: fin de la demostracion: sin nombres\n");
            }
        }
    }

    s_cur_scene = scene;
    const int bonus_vs = s_bonus_vs || (s_prev_mode == MODE_BONUS && mode == MODE_VERSUS);
    /* De vuelta en MODE SELECT el modo sigue en 9 hasta elegir otro. Se pide
     * que dure: al terminar la pelea el menu tarda en cargarse. Lo mismo con
     * versus (modo 1). */
    static int s_grid;
    s_grid = ((s_bonus_vs && mode == MODE_BONUS) || mode == MODE_VERSUS) && scene == SCENE_MENUS &&
             psx_mod_read_byte(RAM_MENU_SUB) == 0 ? s_grid + 1 : 0;
    const int in_grid = s_grid >= GRID_FRAMES;
    const int left_bonus = in_grid && mode == MODE_BONUS;
    /* reinicios */
    if ((scene == SCENE_TITLE || mode != MODE_ARCADE) && s_arcade_over) s_arcade_over = 0;
    if (scene == SCENE_TITLE && s_prev_scene != SCENE_TITLE) {
        clear_wins("titulo");
        s_end_pending = 0;
    } else if (mode == MODE_ARCADE && !s_arcade_over && arcade_game_over()) {
        clear_wins("GAME OVER");
        s_end_pending = 0;
        s_cpu_won = 0;
        s_arcade_over = 1;
    } else if (s_end_pending && scene != s_end_scene) {
        clear_wins("fin del arcade (final y creditos)");
        s_end_pending = 0;
        s_cpu_won = 0;
        s_arcade_over = 1;
    } else if (mode == MODE_ARCADE && s_cpu_won && s_prev_scene == SCENE_CONT && scene != SCENE_CONT) {
        clear_wins("fin del continue tras perder con la CPU");   /* continua o game over */
        s_cpu_won = 0;
    } else if (s_prev_mode == MODE_VERSUS && mode != MODE_VERSUS && mode != MODE_OPTIONS &&
               !(bonus_vs && mode == MODE_BONUS)) {
        clear_wins("fin de versus");
    } else if (in_grid && mode == MODE_VERSUS) {
        if (s_session) clear_wins("versus: de vuelta en MODE SELECT");
    } else if (bonus_vs && ((mode != MODE_BONUS && mode != MODE_VERSUS) || left_bonus)) {
        clear_wins("fin de VS Bison II");   /* entre peleas vuelve al menu de Bonus (modo 9) */
    }
    if (bonus_vs && !left_bonus && (mode == MODE_BONUS || mode == MODE_VERSUS) && scene != SCENE_TITLE)
        s_bonus_vs = 1;

    /* sesion: versus siempre; arcade cuando alguien juega */
    int session = s_session;
    if (mode == MODE_VERSUS) session = s_session ? !in_grid : !s_grid;
    if (mode == MODE_ARCADE && fight && s_match_played) session = 1;
    if (mode == MODE_PRACTICE || s_arcade_over) session = 0;
    if (session != s_session) { s_session = session; publish_wins(); }

    int counting = s_match_played && !s_arcade_over &&
                   (mode == MODE_ARCADE || mode == MODE_VERSUS);
    /* fin de pelea: la escena del juego no cambia durante la pelea (entre
     * rounds tampoco) y cambia al terminar (pose de victoria, continue...);
     * su valor varia segun la pelea (log del modo EXTRA: 10->5, 8->4, 7->2).
     * Se cuenta en ese cambio si hay rounds ganados y el perdedor quedo KO
     * (vida 0xFF) o se acabo el tiempo: la gana quien tiene mas rounds. */
    if (scene != s_prev_scene && s_prev_scene != 0xFF && counting && !s_counted &&
        ra <= 9 && rb <= 9) {
        int w = ra > rb ? 0 : rb > ra ? 1 : -1;
        if (w >= 0) {
            uint8_t loser_hp = psx_mod_read_byte(w ? RAM_STATE_P1 + STATE_LIFE
                                                   : RAM_STATE_P2 + STATE_LIFE);
            if (loser_hp > SFEX_LIFE_MAX || psx_mod_read_byte(RAM_TIMER) == 0)
                count_match(w, "fin de pelea");
        }
    }
    /* respaldo: los rounds vuelven a 0-0 (pelea nueva) sin haber contado la
     * anterior (otros caminos entre peleas, como el modo EXTRA) */
    if (ra <= 9 && rb <= 9) {
        if (ra == 0 && rb == 0 && (s_last_rounds[0] || s_last_rounds[1])) {
            int w = s_last_rounds[0] > s_last_rounds[1] ? 0
                  : s_last_rounds[1] > s_last_rounds[0] ? 1 : -1;
            if (w >= 0 && !s_counted && counting) count_match(w, "rounds a 0");
            s_counted = 0;
            s_touch[0] = s_touch[1] = 0;
        }
        s_last_rounds[0] = ra;
        s_last_rounds[1] = rb;
    }
    /* Versus y VS Bison II: el numero del juego, para que coincidan. */
    if (s_session && (mode == MODE_VERSUS || bonus_vs)) {
        int now[2];
        for (int p = 0; p < 2; p++)
            now[p] = psx_mod_read_byte(RAM_VS_WINS + 2u * (uint32_t)p) |
                     psx_mod_read_byte(RAM_VS_WINS + 2u * (uint32_t)p + 1u) << 8;
        if (now[0] <= 999 && now[1] <= 999 && (now[0] != s_wins[0] || now[1] != s_wins[1])) {
            s_wins[0] = now[0];
            s_wins[1] = now[1];
            publish_wins();
        }
    }
    s_prev_scene = scene;
    s_prev_mode = mode;
    s_prev_fight = fight;
}

static void reset_wins(void)
{
    s_match_played = 0;
    s_touch[0] = s_touch[1] = 0;
    s_counted = s_cpu_won = 0;
    s_end_pending = s_arcade_over = 0;
    s_demo_over = 0;
    s_last_rounds[0] = s_last_rounds[1] = 0;
    s_prev_scene = s_prev_mode = 0xFF;
    s_prev_fight = 0;
    s_wins[0] = s_wins[1] = 0;
    s_session = 0;
    publish_wins();
}

/* Una repeticion corre la pelea grabada: el conteo de victorias la sigue
 * (franja y medidor como en vivo), pero al volver a la partida queda como
 * estaba antes de verla, sin la pelea repetida en el marcador. */
typedef struct {
    int wins[2], match_played, session, prev_fight, touch[2], counted, cpu_won;
    int end_pending, arcade_over, demo_over, bonus_vs;
    uint8_t prev_scene, prev_mode, last_rounds[2], cur_scene, end_scene;
} WinsSnap;
static WinsSnap s_wsnap;
static int s_wsnap_on;

static void wins_snapshot(WinsSnap* w, int save)
{
#define WS(field, var) do { if (save) w->field = var; else var = w->field; } while (0)
    WS(wins[0], s_wins[0]); WS(wins[1], s_wins[1]);
    WS(match_played, s_match_played); WS(session, s_session); WS(prev_fight, s_prev_fight);
    WS(touch[0], s_touch[0]); WS(touch[1], s_touch[1]);
    WS(counted, s_counted); WS(cpu_won, s_cpu_won);
    WS(end_pending, s_end_pending); WS(arcade_over, s_arcade_over); WS(demo_over, s_demo_over);
    WS(bonus_vs, s_bonus_vs);
    WS(prev_scene, s_prev_scene); WS(prev_mode, s_prev_mode);
    WS(last_rounds[0], s_last_rounds[0]); WS(last_rounds[1], s_last_rounds[1]);
    WS(cur_scene, s_cur_scene); WS(end_scene, s_end_scene);
#undef WS
    if (!save) publish_wins();
}

/* --- franja inferior: linea de informacion -----------------------------------
 * Golpes y dano del ultimo combo de cada jugador (P1 a la izquierda, P2 a la
 * derecha); los avisos del runtime van al centro.
 * Contador de golpes del juego y vida por jugador: docs/RAM_MAP.md (bloque de
 * estado, base + 0x1798). Se limpia al empezar cada round. */
#define STATE_COUNT  0x20u   /* golpes recibidos en el combo en curso */
#define STATE_ACTION 0x12u   /* accion (0x16 bloqueando) */
#define FIELD_ROWS   240

/* Lo que cuentan la linea de golpes y el medidor. Va aparte porque en red se guarda y se
 * vuelve atras con el juego (sfex_wide_moment). */
static struct {
    SfexCombo combo[2];     /* [0] = combo de P1 (golpes a P2) */
    SfexFrameMeter meter;
    uint8_t round, meter_round;
    int meter_ko;           /* hubo KO en este round */
    int meter_live;         /* en este round ya hubo vida valida */
} s_count = { .round = 0xFF, .meter_round = 0xFF };
#define s_combo s_count.combo
#define s_meter s_count.meter
static uint8_t* s_band_img;
static size_t s_band_cap;
static int s_band_w, s_band_h;
static uint32_t s_band_drawn[2], s_band_ver;
static int s_band_shown;

static void note_hands(int p);
static void hide_band(void)
{
    if (!s_band_shown) return;
    sfex_hud_layer_publish(SFEX_HUD_LAYER_BAND, 0, NULL, 0, 0, 0, 0, 0, 0, 0);
    s_band_shown = 0;
}

static void reset_combos(void)
{
    sfex_combo_reset(&s_combo[0]);
    sfex_combo_reset(&s_combo[1]);
    s_band_drawn[0] = s_band_drawn[1] = 0xFFFFFFFFu;
}

/* Medidor de cuadros (opcion Frame meter): accion, cuadro del golpe y golpe
 * activo de cada jugador, docs/RAM_MAP.md y sfex_frames.h. */
#define PLAYER_ACTION  0x17AAu
#define PLAYER_COUNTER 0x17B9u
#define PLAYER_FLAGS   0x0073u
#define PLAYER_PHASE   0x0005u
#define PLAYER_COUNT   (0x1798u + STATE_COUNT)
static SfexFrameMeter s_meter_drawn;     /* lo que muestra el recuadro */

static uint8_t* s_meter_img;
static size_t s_meter_cap;
static int s_meter_w, s_meter_h, s_meter_shown;
static uint32_t s_meter_ver;

static void hide_meter(void)
{
    if (!s_meter_shown) return;
    sfex_hud_layer_publish(SFEX_HUD_LAYER_METER, 0, NULL, 0, 0, 0, 0, 0, 0, 0);
    s_meter_shown = 0;
}

/* franja y medidor: en arcade y versus solo si alguien toca el control (la
 * demostracion del titulo corre en el modo arcade); en los demas modos
 * tambien sin mandos (demostracion de los combos Maniac, modo 10) */
static int hud_visible(void)
{
    if (s_arcade_over) return 0;                    /* final y creditos */
    if (s_match_played) return 1;
    uint8_t mode = psx_mod_read_byte(RAM_MODE);
    return mode != MODE_ARCADE && mode != MODE_VERSUS;
}

static void count_meter(void)
{
    /* fuera de la pelea (continue, ganador, menus) se borra: la pelea
     * siguiente parte de cero aunque el round no cambie */
    if (!s_meter_on || !fight_on_screen()) {
        sfex_fm_reset(&s_meter);
        s_count.meter_round = 0xFF;
        return;
    }
    uint8_t round = psx_mod_read_byte(RAM_ROUND);
    if (round != s_count.meter_round) {
        s_count.meter_round = round;
        s_count.meter_ko = 0;
        s_count.meter_live = 0;
        sfex_fm_reset(&s_meter);
    }
    /* La presentacion y el READY (modulo 1, pasos 1 a 3): las poses usan las mismas
     * acciones que los golpes. */
    if (psx_mod_read_byte(RAM_ARC_STEP - 1u) == 1 && psx_mod_read_byte(RAM_ARC_STEP) < STEP_FIGHT) return;
    /* KO: el medidor se queda con el golpe final; la repeticion del KO
     * (sin mandos) no lo sobrescribe hasta el round siguiente. Vida > 200
     * tambien es "aun sin iniciar" (al llegar a una pelea nueva el round
     * cambia antes de que se cargue la vida): solo cuenta como KO si en este
     * round ya hubo vida valida. */
    {
        int dead = psx_mod_read_byte(RAM_STATE_P1 + STATE_LIFE) > SFEX_LIFE_MAX ||
                   psx_mod_read_byte(RAM_STATE_P2 + STATE_LIFE) > SFEX_LIFE_MAX;
        if (!dead) s_count.meter_live = 1;
        else if (s_count.meter_live) s_count.meter_ko = 1;
    }
    SfexFmIn in[2];
    for (int p = 0; p < 2; p++) {
        uint32_t base = p ? RAM_PLAYER_P2 : RAM_PLAYER_P1;
        in[p].action = psx_mod_read_byte(base + PLAYER_ACTION);
        in[p].counter = psx_mod_read_byte(base + PLAYER_COUNTER);
        in[p].flags = psx_mod_read_byte(base + PLAYER_FLAGS);
        in[p].phase = psx_mod_read_byte(base + PLAYER_PHASE);
        in[p].count = psx_mod_read_byte(base + PLAYER_COUNT);
    }
    if (!s_count.meter_ko) sfex_fm_step(&s_meter, in);
}

static void update_meter(void)
{
    count_meter();
    if (!s_meter_on || !fight_on_screen() || !hud_visible() ||
        !(s_meter.len || s_meter.sum[0].valid || s_meter.sum[1].valid)) { hide_meter(); return; }
    int W = 0, H = 0, bw = 0, bh = 0;
    sfex_hud_drawable(&W, &H);
    if (W <= 0 || H <= 0) { hide_meter(); return; }
    sfex_meter_size(H, SFEX_FM_CELLS, &bw, &bh);
    int band = H * sfex_image_shift_rows() / FIELD_ROWS;     /* franja negra de abajo */
    int x = (W - bw) / 2;
    /* Apoyado sobre la fila del COMMAND DISPLAY de Practice (sus flechas ocupan
     * las ultimas ~32 filas de la imagen); en los demas modos, sobre la linea
     * de dano. */
    int under = psx_mod_read_byte(RAM_MODE) == MODE_PRACTICE ? 32
              : sfex_image_full() && s_band == SFEX_BAND_INFO ? BAND_ROWS : 4;
    int y = H - band - H * under / FIELD_ROWS - bh;
    if (x < 0 || y < 0) { hide_meter(); return; }
    if (bw != s_meter_w || bh != s_meter_h || s_meter_drawn.len != s_meter.len ||
        memcmp(s_meter_drawn.cells, s_meter.cells, sizeof s_meter.cells) ||
        memcmp(s_meter_drawn.sum, s_meter.sum, sizeof s_meter.sum)) {
        size_t need = (size_t)bw * bh * 4;
        if (s_meter_cap < need) {
            uint8_t* n = (uint8_t*)realloc(s_meter_img, need);
            if (!n) { hide_meter(); return; }
            s_meter_img = n;
            s_meter_cap = need;
        }
        sfex_meter_render(s_meter_img, H, &s_meter);
        s_meter_w = bw;
        s_meter_h = bh;
        s_meter_drawn = s_meter;
        s_meter_ver++;
    }
    sfex_hud_layer_publish(SFEX_HUD_LAYER_METER, 1, s_meter_img, bw, bh, s_meter_ver,
                           x, y, bw, bh);
    s_meter_shown = 1;
}

/* Pantalla de guardados de Director: puede seguir en la escena de la pelea. */
void sfex_wide_clear_combo(void) { reset_combos(); }

static void count_combos(void)
{
    if (s_band != SFEX_BAND_INFO) return;
    /* En los menus, el continue y la pantalla del ganador los personajes siguen
     * validos en RAM: sin mirar la escena quedaba el ultimo combo. */
    int in_fight = fight_on_screen();
    if (!in_fight) { reset_combos(); s_count.round = 0xFF; return; }

    uint8_t round = psx_mod_read_byte(RAM_ROUND);
    if (round != s_count.round) {             /* round nuevo: sin el combo anterior */
        s_count.round = round;
        reset_combos();
    }
    /* combo de P1 = golpes que recibe P2, y al reves */
    sfex_combo_step(&s_combo[0], psx_mod_read_byte(RAM_STATE_P2 + STATE_LIFE),
                    psx_mod_read_byte(RAM_STATE_P2 + STATE_COUNT),
                    psx_mod_read_byte(RAM_STATE_P2 + STATE_ACTION));
    sfex_combo_step(&s_combo[1], psx_mod_read_byte(RAM_STATE_P1 + STATE_LIFE),
                    psx_mod_read_byte(RAM_STATE_P1 + STATE_COUNT),
                    psx_mod_read_byte(RAM_STATE_P1 + STATE_ACTION));
}

static void update_band(void)
{
    count_combos();
    if (s_band != SFEX_BAND_INFO || !fight_on_screen()) { hide_band(); return; }
    if (!hud_visible()) { hide_band(); return; }
    const int full = sfex_image_full();
    int rows = full ? BAND_ROWS : sfex_image_shift_rows();
    int W = 0, H = 0;
    sfex_hud_drawable(&W, &H);
    if (rows <= 0 || W <= 0 || H <= 0) { hide_band(); return; }
    int gw = sfex_game_width(H);
    if (gw > W) gw = W;
    int bh = H * rows / FIELD_ROWS;
    if (bh < 6) { hide_band(); return; }

    int resized = gw != s_band_w || bh != s_band_h;
    if (resized || s_band_drawn[0] != s_combo[0].version || s_band_drawn[1] != s_combo[1].version) {
        size_t need = (size_t)gw * bh * 4;
        if (s_band_cap < need) {
            uint8_t* n = (uint8_t*)realloc(s_band_img, need);
            if (!n) { hide_band(); return; }
            s_band_img = n;
            s_band_cap = need;
        }
        char l[32], r[32];
        char lp[8], rp[8];
        sfex_combo_text(&s_combo[0], l, sizeof(l));
        sfex_combo_text(&s_combo[1], r, sizeof(r));
        sfex_combo_pct(&s_combo[0], lp, sizeof(lp));
        sfex_combo_pct(&s_combo[1], rp, sizeof(rp));
        if (!sfex_band_render(s_band_img, gw, bh, l, lp, r, rp)) { hide_band(); return; }
        s_band_w = gw;
        s_band_h = bh;
        s_band_drawn[0] = s_combo[0].version;
        s_band_drawn[1] = s_combo[1].version;
        s_band_ver++;
    }
    /* Siempre abajo del todo: el COMMAND DISPLAY de Practice termina justo
     * encima, y el medidor se apoya arriba de los dos. */
    int y = H - bh;
    sfex_hud_layer_publish(SFEX_HUD_LAYER_BAND, 1, s_band_img, gw, bh, s_band_ver,
                           (W - gw) / 2, y, gw, bh);
    s_band_shown = 1;
}

/* --- juego en red y estados guardados -----------------------------------------
 * En red el juego vuelve unos cuadros atras y los juega de nuevo con los botones
 * que llegaron: el medidor y los golpes vuelven con el y los cuentan otra vez. Si
 * no, quedaba contado lo que nunca paso. Lo demas (paneles, wins, log) es del
 * cuadro en vivo. Al cargar un estado (F7, abrir una repeticion o volver de ella)
 * se parte de cero: lo contado era de otro momento de la pelea. TAKE OVER no carga
 * nada, la pelea sigue y el medidor tambien. */
static unsigned char s_moments[SFEX_WIDE_MOMENTS][sizeof s_count];
void sfex_wide_moment(int slot, int save)
{
    if (slot < 0 || slot >= SFEX_WIDE_MOMENTS) return;
    if (save) { memcpy(s_moments[slot], &s_count, sizeof s_count); return; }
    memcpy(&s_count, s_moments[slot], sizeof s_count);
    s_band_drawn[0] = s_band_drawn[1] = 0xFFFFFFFFu;
}
int sfex_wide_moment_differs(int slot) { return memcmp(s_moments[slot], &s_count, sizeof s_count) != 0; }
void sfex_wide_count_again(void)
{
    if (!s_enabled) return;
    if (sfex_rewind_busy()) {             /* una repeticion: tambien los paneles */
        for (int p = 0; p < 2; p++) {
            s_pressed[p] = (uint16_t)~sio_get_pad_buttons_slot(p);
            note_hands(p);
        }
        update_wins();
    }
    count_combos();
    count_meter();
}
/* Lo que se ve alrededor del juego, para rebobinar una repeticion. */
typedef struct { unsigned char count[sizeof s_count]; SfexHistory hist[2]; SfexMotion motion[2]; WinsSnap wins; } Look;
void* sfex_wide_look_save(void)
{
    Look* const l = malloc(sizeof *l);
    if (!l) return NULL;
    memcpy(l->count, &s_count, sizeof s_count);
    memcpy(l->hist, s_hist, sizeof s_hist);
    memcpy(l->motion, s_motion, sizeof s_motion);
    wins_snapshot(&l->wins, 1);
    return l;
}
void sfex_wide_look_load(const void* look)
{
    Look l = *(const Look*)look;
    memcpy(&s_count, l.count, sizeof s_count);
    memcpy(s_hist, l.hist, sizeof s_hist);
    memcpy(s_motion, l.motion, sizeof s_motion);
    wins_snapshot(&l.wins, 0);
    s_band_drawn[0] = s_band_drawn[1] = 0xFFFFFFFFu;
    for (int p = 0; p < 2; p++) {
        sfex_panel_set_motion(p, s_motion[p].frames);
        s_drawn_hist_ver[p] = ~s_hist[p].version;
    }
}
void sfex_wide_state_loaded(void)
{
    reset_combos();
    sfex_fm_reset(&s_meter);
    s_count.round = s_count.meter_round = 0xFF;
}

/* --- plugin ----------------------------------------------------------------- */

/* Duracion de los super (sfex_motion.h): las direcciones se pasan a relativas
 * (mirando a la derecha si esta a la izquierda del rival; x en estructura +
 * 0x12, docs/RAM_MAP.md). Solo en pelea. */
#define PLAYER_X 0x12u
static int16_t player_x(uint32_t base)
{
    return (int16_t)(psx_mod_read_byte(base + PLAYER_X) |
                     psx_mod_read_byte(base + PLAYER_X + 1) << 8);
}
static void update_motion(int p)
{
    if (!chars_valid()) return;
    int16_t x1 = player_x(RAM_PLAYER_P1), x2 = player_x(RAM_PLAYER_P2);
    int right = p ? x2 < x1 : x1 < x2;
    uint8_t rel = sfex_motion_relative(sfex_pad_dir(s_pressed[p]), right);
    uint16_t atk = (uint16_t)(sfex_pad_buttons(s_pressed[p]) &
                              ~(SFEX_BTN_START | SFEX_BTN_SELECT));
    if (sfex_motion_step(&s_motion[p], rel, atk)) {
        sfex_panel_set_motion(p, s_motion[p].frames);
        s_hist[p].version++;                              /* redibujar el panel */
    }
}

static void note_hands(int p)
{
    if (s_booted) sfex_hist_push(&s_hist[p], sfex_pad_dir(s_pressed[p]), sfex_pad_buttons(s_pressed[p]));
    update_motion(p);
}

/* Pausa larga entre dos cuadros, para saber si el juego se congelo. */
static void note_stall(void)
{
    static uint64_t last;
    uint64_t now = (uint64_t)SDL_GetTicks();
    if (last && now - last >= 300)
        sfex_logf("sfex: el juego estuvo detenido %u ms\n", (unsigned)(now - last));
    last = now;
}

void sfex_wide_vblank(void)
{
    note_stall();
    sfex_pads_vblank();
    sfex_select_hold_vblank();   /* SELECT mantenido: menu F1 (sfex_port.c) */
    sfex_wide_note_vblank();
    sfex_restart_vblank();
    sfex_prof_frame(in_fight_now(psx_mod_read_byte(RAM_SCENE_ID)), 0);
    if (!s_enabled) return;
    sfex_hooks_ensure();
    if (!s_classic && !s_resized) {
        unsigned n = sfex_hud_present_count();
        s_steady = (n != s_last_presents) ? s_steady + 1 : 0;
        s_last_presents = n;
        if (s_steady >= STEADY_PRESENTS) widen_window();
    }
    update_characters();
    update_players();
    update_config();
    const int replaying = sfex_replay_playing();
    if (replaying != s_wsnap_on) {      /* empieza o termina una repeticion */
        wins_snapshot(&s_wsnap, replaying);
        s_wsnap_on = replaying;
    }
    if (replaying || replay_session_state() == REPLAY_PLAYING)      /* repeticion: lo que el juego recibe de ella */
        for (int p = 0; p < 2; p++) s_pressed[p] = (uint16_t)~sio_get_pad_buttons_slot(p);
    /* El historial parte en el titulo: durante el arranque no hay nada que
     * mirar y el contador de cuadros en neutro solo confunde. */
    for (int p = 0; p < 2; p++) {
        uint16_t hands;
        if (!psx_netplay_active()) note_hands(p);
        else while (sfex_net_next_hands(p, &hands)) { s_pressed[p] = hands; note_hands(p); }  /* en red: lo que uso la partida */
    }
    update_wins();
    {
        SfexReplayFrame rf;
        /* el ranking de la demostracion sigue en la escena de la pelea */
        rf.fight = s_booted && in_fight_now(psx_mod_read_byte(RAM_SCENE_ID)) && !s_demo_over;
        rf.mode = psx_mod_read_byte(RAM_MODE);
        rf.played = s_match_played;
        rf.p1 = char_name(s_char[0]);
        rf.p2 = char_name(s_char[1]);
        sfex_replay_vblank(&rf);
    }
    if (!s_classic) update_panels();
    update_band();
    update_meter();
    sfex_statelog_frame(chars_valid(),
                        (uint16_t)s_pressed[0], (uint16_t)s_pressed[1]);
}

/* Cambio de opcion en vivo (menu F1): botones, historial y franja se
 * aplican al momento, y la ventana 16:9 / 4:3 tambien. */
int sfex_wide_option_changed(const char* option_id, const char* value)
{
    if (!option_id || !value) return 0;
    if (!strcmp(option_id, "input-history")) s_history_on = strcmp(value, "off") != 0;
    else if (!strcmp(option_id, "buttons"))
        s_style = !strcmp(value, "console") ? SFEX_STYLE_CONSOLE : SFEX_STYLE_ARCADE;
    else if (!strcmp(option_id, "frame-meter")) {
        s_meter_on = strcmp(value, "on") == 0;
        s_meter_w = s_meter_h = 0;
    } else if (!strcmp(option_id, "bottom-band")) {
        /* "meter" era la franja con el medidor: ahora franja de info + medidor */
        if (!strcmp(value, "meter")) s_meter_on = 1;
        s_band = !strcmp(value, "empty") ? SFEX_BAND_EMPTY : SFEX_BAND_INFO;
        sfex_image_position_refresh();   /* la posicion Auto depende de la franja */
    } else if (!strcmp(option_id, "layout")) {
        const int classic = !strcmp(value, "4:3");
        if (classic == s_classic) return 1;
        s_classic = classic;
        s_resized = 1;                   /* esta forma la eligio el jugador */
        hide_panels();
        if (classic) free_art();
        else choose_art();
        psx_mod_set_osd_in_game(!classic);
        if (!classic) sfex_window_shape_now(16, 9, 1);
        else if (sfex_arcade_shape()) sfex_window_shape_now(SFEX_ARCADE_NUM, SFEX_ARCADE_DEN, 0);
        else sfex_window_shape_now(4, 3, 0);
    } else return 0;
    s_img_w = s_img_h = 0;               /* redibujar paneles y franja */
    s_band_w = s_band_h = 0;
    s_hist[0].version++;
    s_hist[1].version++;
    sfex_logf("sfex: opcion %s = %s (en vivo)\n", option_id, value);
    return 1;
}

void sfex_wide_activate(void)
{
    char v[16];
    s_enabled = 1;
    s_classic = psx_mod_current_option_value("layout", v, sizeof(v)) && strcmp(v, "4:3") == 0;
    s_history_on = 1;
    if (psx_mod_current_option_value("input-history", v, sizeof(v)) && strcmp(v, "off") == 0)
        s_history_on = 0;
    s_style = SFEX_STYLE_ARCADE;
    if (psx_mod_current_option_value("buttons", v, sizeof(v)) && strcmp(v, "console") == 0)
        s_style = SFEX_STYLE_CONSOLE;
    s_band = SFEX_BAND_INFO;
    s_meter_on = 0;
    if (psx_mod_current_option_value("bottom-band", v, sizeof(v))) {
        if (strcmp(v, "meter") == 0) s_meter_on = 1;   /* valor antiguo */
        if (strcmp(v, "empty") == 0) s_band = SFEX_BAND_EMPTY;
    }
    if (psx_mod_current_option_value("frame-meter", v, sizeof(v)) && strcmp(v, "on") == 0)
        s_meter_on = 1;
    sfex_image_shape_refresh();         /* antes de elegir la ventana */
    s_resized = 0;
    s_steady = 0;
    s_last_presents = 0;
    sfex_hooks_session_start();
    sfex_wide_loading_note(1);          /* tambien lo pide notifications */
    memset(s_pressed, 0, sizeof(s_pressed));
    sfex_hist_clear(&s_hist[0]);
    sfex_hist_clear(&s_hist[1]);
    for (int p = 0; p < 2; p++) {
        sfex_motion_reset(&s_motion[p]);
        sfex_panel_set_motion(p, 0);
    }
    s_char[0] = s_char[1] = 0xFF;
    s_char_ok[0] = s_char_ok[1] = 0;
    s_char_raw[0] = s_char_raw[1] = s_char_alt[0] = s_char_alt[1] = 0xFF;
    sfex_panel_set_name(0, NULL);
    sfex_panel_set_name(1, NULL);
    s_img_w = s_img_h = 0;
    reset_combos();
    reset_wins();
    s_band_w = s_band_h = 0;
    if (s_classic) {
        /* sin ventana 16:9, arte ni paneles; el medidor y la franja van
         * sobre la imagen del juego igual que en 16:9 */
        psx_mod_set_osd_in_band(1);
        if (sfex_arcade_shape()) psx_mod_set_window_aspect(SFEX_ARCADE_NUM, SFEX_ARCADE_DEN);
        sfex_logf("sfex: ventana 4:3 clasica (medidor %s, franja %s)\n",
                  s_meter_on ? "si" : "no", s_band == SFEX_BAND_INFO ? "info" : "vacia");
        return;
    }
    choose_art();
    /* La capa HUD desde el primer cuadro (el aviso Loading... y el arte),
     * no recien en el primer vblank. */
    sfex_hooks_ensure();
    /* La ventana nace 16:9; widen_window() queda de
     * respaldo si el runtime la abriera igual en 4:3. */
    psx_mod_set_window_aspect(16, 9);
    /* Los avisos del runtime (FPS, savestates...) van en la esquina del juego,
     * no encima del panel P1. */
    psx_mod_set_osd_in_game(1);
    /* Avisos de una linea dentro de la franja inferior, si la hay
     *. */
    psx_mod_set_osd_in_band(1);
    sfex_logf("sfex: ventana 16:9 con overlay (historial %s, botones %s, franja %s)\n",
            s_history_on ? "si" : "no", s_style == SFEX_STYLE_ARCADE ? "arcade" : "consola",
            s_band == SFEX_BAND_INFO ? "info" : "vacia");
}

void sfex_wide_restarted(void)
{
    s_booted = 0;
    memset(s_pressed, 0, sizeof(s_pressed));
    for (int p = 0; p < 2; p++) {
        sfex_hist_clear(&s_hist[p]);
        sfex_motion_reset(&s_motion[p]);
        sfex_panel_set_motion(p, 0);
        s_char[p] = s_char_raw[p] = s_char_alt[p] = 0xFF;
        s_char_ok[p] = 0;
        sfex_panel_set_name(p, NULL);
    }
    s_bonus_vs = 0;
    s_wsnap_on = 0;
    reset_combos();
    reset_wins();
}

/* --- aviso "Loading..." al abrir ------------------------------------------------
 * Como en el port de KOF XI PS2: desde que se abre la ventana (el runtime
 * presenta el bezel antes del primer cuadro hasta
 * que el juego muestra su primera imagen (PLEASE WAIT); tope 30 s. Solo para
 * que la ventana no quede en negro mientras arranca. Lo enciende la opcion Notifications > Loading
 * note (sfex_port.c). */
static int s_note_on, s_note_frames, s_note_done, s_note_off;  /* s_note_frames: SDL_GetTicks al mostrarlo */

static void note_publish(int visible)
{
    static uint8_t px[32 * 8 * 16 * 4];      /* hasta 31 letras de 8x9 */
    const char* text = "Loading...";
    int w = 0, h = 0;
    sfex_note_size(text, &w, &h);
    if ((size_t)w * h * 4 > sizeof px) return;
    if (visible) sfex_note_render(px, w, h, text);
    sfex_hud_layer_publish(SFEX_HUD_LAYER_NOTE, visible, px, w, h, 1u, -2, 0, 0, 0);
}

void sfex_wide_loading_note(int on)
{
    if (on && !s_note_on && !s_note_done && !s_note_off && !s_booted) {
        s_note_on = 1;
        s_note_frames = (int)SDL_GetTicks();   /* inicio */
        note_publish(1);
        sfex_hooks_ensure();   /* la capa HUD se dibuja desde el primer cuadro */
        sfex_logf("sfex: aviso Loading... visible\n");
    } else if (!on && s_note_on) {
        s_note_on = 0;
        note_publish(0);
    }
}

/* Opcion Notifications > Loading note (sfex_port.c). Apagada: no se muestra
 * ni lo pide la activacion de la ventana 16:9. */
void sfex_wide_loading_note_option(int enabled)
{
    s_note_off = !enabled;
    sfex_wide_loading_note(enabled);
}

/* Lo llaman los vblank de notifications y de la ventana 16:9 (el que este
 * activo, o los dos): el tope va en tiempo real, no en cuadros. */
void sfex_wide_note_vblank(void)
{
    if (!s_note_on) return;
    /* El tope cuenta desde el primer cuadro del juego: el aviso se pide al
     * activar, que puede ser antes de pasar por el launcher. */
    static int s_counting;
    if (!s_counting) { s_counting = 1; s_note_frames = (int)SDL_GetTicks(); }
    const uint32_t ms = SDL_GetTicks() - (uint32_t)s_note_frames;
    /* El juego muestra algo: pantalla encendida y dibujo de verdad desde que
     * se abrio (poligonos o sprites, no solo rellenos), aunque sea una sola
     * vez y aunque haya sido antes de encender: una pantalla fija como PLEASE
     * WAIT se dibuja y queda quieta. Como KOF XI
     * PS2, que mira las primitivas dibujadas: el juego enciende la pantalla
     * en negro. */
    static uint64_t s_last_draw;
    static int s_was_on;
    uint64_t nop, fill, draw, env, copy;
    gpu_get_gp0_stats(&nop, &fill, &draw, &env, &copy);
    GpuDisplayInfo di;
    gpu_get_display_info(&di);
    const uint64_t drawn = s_last_draw ? draw - s_last_draw : 0;
    s_last_draw = draw;
    if (!di.disabled && !s_was_on)
        sfex_logf("sfex: pantalla encendida a los %u ms\n", ms);
    s_was_on = !di.disabled;
    static uint64_t s_drawn_total;      /* dibujo desde que se mostro el aviso */
    s_drawn_total += drawn;
    const int shown = !di.disabled && s_drawn_total >= 3;
    if (shown || s_booted || ms > 30000u) {
        s_note_done = 1;                /* solo al abrir, no en cada reinicio */
        sfex_logf("sfex: aviso Loading... oculto a los %u ms (%s)\n", ms,
                  shown ? "el juego muestra imagen" : s_booted ? "titulo" : "tope");
        sfex_wide_loading_note(0);
    }
}

void sfex_wide_reset(void)
{
    hide_panels();
    s_band_shown = 1;
    hide_band();
    reset_combos();
    reset_wins();
    s_booted = 0;                       /* reinicio del juego: de nuevo hasta el titulo */
    for (int p = 0; p < 2; p++) {       /* el historial vuelve a partir en el titulo */
        sfex_hist_clear(&s_hist[p]);
        s_hist[p].version++;
    }
}
