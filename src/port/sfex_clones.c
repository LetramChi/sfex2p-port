/* sfex2p-port: los clones de Shadowgeist en su Meteor Combo, como en el arcade.
 *
 * En el arcade (ZN-2) la rutina del super crea dos objetos con una copia
 * completa del personaje; cada cuadro les cambia el giro, calcula la pose y
 * los dibuja, y de cada uno salen dos rayos mas (docs/US_VS_JP.md, "Meteor
 * Combo de Shadowgeist"). La rutina de PlayStation (0x80031FA8 de PL07 / PL13)
 * es la misma, con las mismas fases y cuentas, sin nada de los clones.
 *
 * Aqui no se guarda estado propio: todo sale de la RAM del jugador.
 *  - Giro: en la fase 2 se abren 50 cuadros acelerando (paso k: k * 0x1143C /
 *    0x10000, suma 1351 = 119 grados); despues quedan a esa distancia del
 *    original. Desaparecen en el cuadro 0x163 del super.
 *  - Dibujo: al entrar a 0x80133E80 (dibujar un personaje) con el original se
 *    copia su estructura, se cambia el giro y se llaman la funcion de pose
 *    (0x80133548) y la misma 0x80133E80 con la copia. El modelo de PS1 lleva
 *    sus poligonos ya armados (dos juegos), asi que cada clon necesita los
 *    suyos: una copia con un solo juego (el runtime recorre la lista de dibujo
 *    completa antes de seguir). Sin gastar tiempo del juego.
 *  - Rayos: al entrar a la funcion que crea uno para el original se crea otro
 *    igual para cada clon.
 *
 * Memoria: buffers de carga que las peleas no tocan (los mismos de
 * sfex_practice_stage.c, que usa 0x800B8000-0x800C0000).
 *
 * Los rayos gastan numeros al azar y objetos del juego: una repeticion debe
 * verse con lo mismo con que se grabo. Eso va en una marca en RAM (zona que el
 * juego no usa) que se escribe cuando no se graba ni se reproduce; el estado
 * inicial de la repeticion la trae. */
#include <stdint.h>

#include "cpu_state.h"
#include "mod_plugins.h"
#include "sfex_log.h"
#include "sfex_replay.h"

#define PLAYER_1      0x801E7FD0u
#define PLAYER_SIZE   0x187Cu
#define PLAYER_2      (PLAYER_1 + PLAYER_SIZE)

/* Desde la estructura del jugador */
#define P_CHAR        0x0002u
#define P_STEP        0x0005u        /* paso del super */
#define P_PHASE       0x0007u        /* fase dentro del paso 2 */
#define P_YAW         0x004Au
#define P_YAW2        0x0052u
#define P_SIDE        0x0070u
#define P_NODES       0x0204u        /* 23 partes de 0xD8 bytes */
#define P_NODE_MESH   0x00C0u
#define P_TIME        0x1654u        /* cuadros del super */
#define P_COUNT       0x16F4u        /* cuenta atras de la fase */
#define P_ACTION      0x17AAu
#define P_MOVE        0x17AFu
#define P_SHADOW      0x17D0u
#define P_FACE        0x17D4u
#define NODES         23u
#define NODE_SIZE     0xD8u

#define CHAR_SHADOW   0x07u
#define CHAR_SHADOW_R 0x13u          /* el retador: mismo codigo */
#define ACTION_SUPER  0x19u
#define MOVE_METEOR   6u
#define OPEN_COUNT    75             /* la fase 2 cuenta de 75 a 0 */
#define OPEN_FRAMES   50             /* giran hasta que quedan 0x1A */
#define VANISH_TIME   0x163u

#define FN_POSE       0x80133548u
#define FN_DRAW       0x80133E80u
#define FN_ALLOC      0x801442C0u
#define RAM_BUFFER    0x801EB0ECu    /* juego de poligonos del cuadro (0 / 1) */
#define OBJ_KIND_RAY  0x60u
#define RAY_P1        0x80031F38u    /* overlay: crear rayo (jugador, rival, duracion) */
#define P2_OVERLAY    0x00040000u
#define METEOR_P1     0x80031FA8u

#define MARK          0x8002BFF0u
#define MARK_ON       0x4E4F4C43u    /* "CLON" */

/* Copias: las dos estructuras y despues los poligonos, en dos tramos. */
#define COPY_1        0x800C0000u
#define COPY_STEP     0x1880u
static const uint32_t k_span[2][2] = {
    { COPY_1 + 2u * COPY_STEP, 0x800CC800u },
    { 0x800B2000u, 0x800B8000u },
};

#define REG_A0 4
#define REG_A1 5
#define REG_A2 6
#define REG_RA 31

static int s_on;            /* opcion encendida */
static int s_logged;
static int s_no_room;

static uint32_t rd(uint32_t a) { return psx_mod_read_word(a); }
static uint8_t rb(uint32_t a) { return psx_mod_read_byte(a); }

/* Codigo del super en RAM: el overlay de ese lado es el de Shadowgeist. */
static int meteor_code(uint32_t player)
{
    const uint32_t at = METEOR_P1 + (player == PLAYER_2 ? P2_OVERLAY : 0u);
    return rd(at) == 0x27BDFFD0u && rd(at + 4u) == 0xAFB00010u &&
           rd(at + 8u) == 0x00808021u && rd(at + 12u) == 0x3C02801Fu;
}

/* Giro de los clones respecto del original (0x1000 = una vuelta); 0 = no hay. */
static uint32_t clone_turn(uint32_t player)
{
    if (rd(MARK) != MARK_ON) return 0;
    const uint8_t who = rb(player + P_CHAR);
    if (who != CHAR_SHADOW && who != CHAR_SHADOW_R) return 0;
    if (rb(player + P_ACTION) != ACTION_SUPER || rb(player + P_MOVE) != MOVE_METEOR) return 0;
    const uint8_t step = rb(player + P_STEP), phase = rb(player + P_PHASE);
    int frames = OPEN_FRAMES;
    if (step < 2 || step > 4 || (step == 2 && phase < 2)) return 0;
    if (step == 4 && rd(player + P_TIME) >= VANISH_TIME) return 0;
    if (step == 2 && phase == 2) {
        frames = OPEN_COUNT - (int)rd(player + P_COUNT);
        if (frames <= 0) return 0;
        if (frames > OPEN_FRAMES) frames = OPEN_FRAMES;
    }
    if (!meteor_code(player)) return 0;
    uint32_t turn = 0;
    for (int k = 1; k <= frames; k++) turn += (uint32_t)k * 0x1143Cu >> 16;
    return turn;
}

/* --- modelo ------------------------------------------------------------------
 * Malla: +0 lista de poligonos (compartida), +4 bytes de un juego, y despues
 * los dos juegos de poligonos ya armados. Con +4 en 0 el juego usa siempre el
 * primero. */
typedef struct { uint32_t at[2]; int span; } Room;

static uint32_t take(Room* room, uint32_t bytes)
{
    for (int i = 0; i < 2; i++)
        if (room->at[i] + bytes <= k_span[i][1]) {
            const uint32_t a = room->at[i];
            room->at[i] += bytes;
            return a;
        }
    return 0;
}

/* Malla del clon para `mesh`; la copia si hace falta. 0 = no cabe. */
static uint32_t clone_mesh(uint32_t mesh, Room* room, int fresh)
{
    const uint32_t bytes = rd(mesh + 4u);
    if (!bytes || bytes > 0x4000u || (bytes & 3u)) return 0;
    const uint32_t to = take(room, 8u + bytes);
    if (!to) return 0;
    /* +0x14: textura y paleta del primer poligono (otro color de traje). */
    if (fresh || rd(to) != rd(mesh) || rd(to + 4u) != 0u || rd(to + 0x14u) != rd(mesh + 0x14u)) {
        psx_mod_write_word(to, rd(mesh));
        psx_mod_write_word(to + 4u, 0u);
        for (uint32_t i = 8u; i < 8u + bytes; i += 4u)
            psx_mod_write_word(to + i, rd(mesh + i));
    }
    return to;
}

/* Copia del jugador con sus propias mallas y otro giro. */
static int make_clone(uint32_t player, uint32_t copy, uint32_t yaw, Room* room, int fresh)
{
    for (uint32_t i = 0; i < PLAYER_SIZE; i += 4u) {
        uint32_t w = rd(player + i);
        if (w >= player && w < player + PLAYER_SIZE) w += copy - player;   /* arbol de partes */
        psx_mod_write_word(copy + i, w);
    }
    for (uint32_t n = 0; n <= NODES; n++) {
        const uint32_t slot = n < NODES ? P_NODES + n * NODE_SIZE + P_NODE_MESH : P_FACE;
        const uint32_t mesh = rd(player + slot);
        if (!mesh) continue;
        const uint32_t own = clone_mesh(mesh, room, fresh);
        if (!own) return 0;
        psx_mod_write_word(copy + slot, own);
    }
    psx_mod_write_word(copy + P_SHADOW, 0u);           /* sin sombra en el piso */
    psx_mod_write_half(copy + P_YAW, (uint16_t)(yaw & 0xFFFu));
    psx_mod_write_half(copy + P_YAW2, (uint16_t)(yaw & 0xFFFu));
    return 1;
}

static void draw_entry(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    const uint32_t player = cpu->gpr[REG_A0];
    if (player != PLAYER_1 && player != PLAYER_2) return;      /* tambien pasa por un clon */
    const uint32_t turn = clone_turn(player);
    if (!turn) return;
    const uint32_t ra = cpu->gpr[REG_RA];
    const uint32_t yaw = psx_mod_read_half(player + P_YAW);
    const int fresh = turn == 1u;                      /* primer cuadro: modelo de esta pelea */
    Room room = { { k_span[0][0], k_span[1][0] }, 0 };
    for (int c = 0; c < 2; c++) {
        const uint32_t copy = COPY_1 + (uint32_t)c * COPY_STEP;
        if (!make_clone(player, copy, c ? yaw + turn : yaw - turn, &room, fresh)) {
            if (!s_no_room) {
                s_no_room = 1;
                sfex_logf("sfex: clones de Shadowgeist: el modelo no cabe\n");
            }
            return;
        }
        psx_mod_call_guest_uncharged(cpu, FN_POSE, ra, copy, copy + 0x88u, copy + P_NODES,
                                     copy + P_NODES + 8u, 0, NULL);
        /* Segundo argumento = juego del cuadro: con luz (el juego la calcula
         * un cuadro para cada jugador). */
        psx_mod_call_guest_uncharged(cpu, FN_DRAW, ra, copy, rd(RAM_BUFFER), 0, 0, 0, NULL);
    }
    if (!s_logged) {
        s_logged = 1;
        sfex_logf("sfex: clones de Shadowgeist\n");
    }
}

/* Rayo del original (a0 jugador, a1 rival, a2 duracion): uno por clon. */
static void ray_entry(struct CPUState* cpu, uint32_t address)
{
    const uint32_t player = cpu->gpr[REG_A0];
    if (player != ((address & P2_OVERLAY) ? PLAYER_2 : PLAYER_1) || !clone_turn(player)) return;
    const uint32_t rival = cpu->gpr[REG_A1];
    const uint16_t frames = (uint16_t)cpu->gpr[REG_A2];
    const uint8_t side = (uint8_t)(rb(player + P_SIDE) & 1u);
    for (int c = 0; c < 2; c++) {
        const uint32_t copy = COPY_1 + (uint32_t)c * COPY_STEP;
        if (rb(copy + P_CHAR) != rb(player + P_CHAR)) return;      /* todavia sin dibujar */
        const uint32_t obj = psx_mod_call_guest(cpu, FN_ALLOC, cpu->gpr[REG_RA], OBJ_KIND_RAY, 0, 0, 0);
        const uint32_t work = obj ? rd(obj + 0xB8u) : 0u;
        if (!work) return;
        psx_mod_write_half(obj + 8u, frames);
        psx_mod_write_byte(obj + 3u, side);
        psx_mod_write_word(work, copy);
        psx_mod_write_word(work + 4u, rival);
    }
}

/* Los ganchos van con la opcion y tambien con las repeticiones: una grabada
 * con clones se ve con clones aunque la opcion este apagada. */
static void draw_entry_replay(struct CPUState* cpu, uint32_t address) { if (!s_on) draw_entry(cpu, address); }
static void ray_entry_replay(struct CPUState* cpu, uint32_t address) { if (!s_on) ray_entry(cpu, address); }

static void set_mark(uint32_t value)
{
    if (sfex_replay_idle() && rd(MARK) != value) psx_mod_write_word(MARK, value);
}
static void clones_vblank(void) { set_mark(MARK_ON); }
static void replay_vblank(void) { if (!s_on) set_mark(0u); }

static void clones_activate(void) { s_on = 1; s_logged = s_no_room = 0; }
static void clones_reset(void) { s_on = 0; }

void sfex_clones_register(void)
{
    static const char* const id = "sfex.shadow-clones";
    static const char* const replays = "sfex.fight-replays";
    psx_mod_register_activation_plugin(id, clones_activate);
    psx_mod_register_session_reset_plugin(id, clones_reset);
    psx_mod_register_vblank_plugin(id, clones_vblank);
    psx_mod_register_vblank_plugin(replays, replay_vblank);
    int ok = psx_mod_register_function_entry_plugin(id, FN_DRAW, draw_entry) &&
             psx_mod_register_function_entry_plugin(replays, FN_DRAW, draw_entry_replay);
    for (uint32_t p = 0; p <= P2_OVERLAY; p += P2_OVERLAY)
        ok = ok && psx_mod_register_function_entry_plugin(id, RAY_P1 + p, ray_entry) &&
             psx_mod_register_function_entry_plugin(replays, RAY_P1 + p, ray_entry_replay);
    if (!ok) sfex_logf("sfex: clones de Shadowgeist: no se pudo enganchar\n");
}
