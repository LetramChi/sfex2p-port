/* sfex2p-port: Shadowgeist's clones in his Meteor Combo, as in the arcade.
 *
 * In the arcade (ZN-2) the super's routine creates two objects with a full
 * copy of the character; on each frame it changes their turn, computes the pose and
 * draws them, and two more bolts come out of each one (docs/US_VS_JP.md, "Shadowgeist's
 * Meteor Combo"). The PlayStation routine (0x80031FA8 of PL07 / PL13)
 * is the same, with the same phases and counts, without anything of the clones.
 *
 * No state of our own is kept here: everything comes from the player's RAM.
 *  - Turn: in phase 2 they open for 50 frames speeding up (step k: k * 0x1143C /
 *    0x10000, adding up to 1351 = 119 degrees); then they stay at that distance from the
 *    original. They disappear at frame 0x163 of the super.
 *  - Drawing: on entering 0x80133E80 (draw a character) with the original, its
 *    structure is copied, the turn changed, and the pose function
 *    (0x80133548) and 0x80133E80 itself are called with the copy. The PS1 model has
 *    its polygons already built (two sets), so each clone needs its
 *    own: a copy with a single set (the runtime goes through the whole drawing list
 *    before going on). Without using up game time.
 *  - Bolts: on entering the function that creates one for the original, another one
 *    like it is created for each clone.
 *
 * Memory: a block of the game's effects allocator (sfex_heap.h), requested
 * when the clones open and given back when they disappear. If there is no room, the
 * super comes out without clones, as on PlayStation.
 *
 * The bolts use up random numbers and objects of the game: a replay must be
 * watched with the same it was recorded with. That goes in a mark in RAM (an area the
 * game does not use) written when neither recording nor playing back; the replay's
 * starting state brings it. */
#include <stdint.h>

#include "sfex_cpu.h"
#include "sfex_game.h"
#include "sfex_heap.h"
#include "sfex_log.h"
#include "sfex_replay.h"

#define PLAYER_1      0x801E7FD0u
#define PLAYER_SIZE   0x187Cu
#define PLAYER_2      (PLAYER_1 + PLAYER_SIZE)

/* From the player's structure */
#define P_CHAR        0x0002u
#define P_STEP        0x0005u        /* step of the super */
#define P_PHASE       0x0007u        /* phase inside step 2 */
#define P_YAW         0x004Au
#define P_YAW2        0x0052u
#define P_SIDE        0x0070u
#define P_NODES       0x0204u        /* 23 parts of 0xD8 bytes */
#define P_NODE_MESH   0x00C0u
#define P_TIME        0x1654u        /* frames of the super */
#define P_COUNT       0x16F4u        /* countdown of the phase */
#define P_ACTION      0x17AAu
#define P_MOVE        0x17AFu
#define P_SHADOW      0x17D0u
#define P_FACE        0x17D4u
#define NODES         23u
#define NODE_SIZE     0xD8u

#define CHAR_SHADOW   0x07u
#define CHAR_SHADOW_R 0x13u          /* the challenger: same code */
#define ACTION_SUPER  0x19u
#define MOVE_METEOR   6u
#define OPEN_COUNT    75             /* phase 2 counts from 75 to 0 */
#define OPEN_FRAMES   50             /* they turn until 0x1A are left */
#define VANISH_TIME   0x163u

#define FN_POSE       0x80133548u
#define FN_DRAW       0x80133E80u
#define FN_ALLOC      0x801442C0u
#define RAM_BUFFER    0x801EB0ECu    /* the frame's polygon set (0 / 1) */
#define OBJ_KIND_RAY  0x60u
#define RAY_P1        0x80031F38u    /* overlay: create bolt (player, rival, duration) */
#define P2_OVERLAY    0x00040000u
#define METEOR_P1     0x80031FA8u

#define MARK          SFEX_CELL_CLONES
#define MARK_ON       0x4E4F4C43u    /* "CLON" */

#define COPY_STEP     0x1880u        /* the two copies go at the beginning of the block */

#define REG_A0 4
#define REG_A1 5
#define REG_A2 6
#define REG_RA 31

static int s_on;            /* option on */
static int s_logged;
static int s_no_room;

static uint32_t rd(uint32_t a) { return psx_mod_read_word(a); }
static uint8_t rb(uint32_t a) { return psx_mod_read_byte(a); }

/* The super's code in RAM: that side's overlay is Shadowgeist's. */
static int meteor_code(uint32_t player)
{
    const uint32_t at = METEOR_P1 + (player == PLAYER_2 ? P2_OVERLAY : 0u);
    return rd(at) == 0x27BDFFD0u && rd(at + 4u) == 0xAFB00010u &&
           rd(at + 8u) == 0x00808021u && rd(at + 12u) == 0x3C02801Fu;
}

/* The clones' turn relative to the original (0x1000 = one full turn); 0 = none. */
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

/* --- model -------------------------------------------------------------------
 * Mesh: +0 list of polygons (shared), +4 bytes of one set, and then
 * the two sets of polygons already built. With +4 at 0 the game always uses the
 * first one. */
static uint32_t mesh_slot(uint32_t n)
{
    return n < NODES ? P_NODES + n * NODE_SIZE + P_NODE_MESH : P_FACE;
}

static uint32_t mesh_bytes(uint32_t mesh)
{
    const uint32_t bytes = rd(mesh + 4u);
    return bytes && bytes <= 0x4000u && !(bytes & 3u) ? bytes : 0u;
}

/* Room for part n. The hands (parts 7 and 11) change mesh during the
 * super (0x80140B34: open, closed...): the largest of their three
 * variants is reserved, which are at +0x2D8 + 0xD8 * (5..7 and 10..12). */
#define HAND_A       7u
#define HAND_B       11u
#define P_HANDS      0x02D8u
static uint32_t mesh_room(uint32_t player, uint32_t n)
{
    const uint32_t mesh = rd(player + mesh_slot(n));
    uint32_t most = mesh ? mesh_bytes(mesh) : 0u;
    if (n != HAND_A && n != HAND_B) return most;
    const uint32_t first = n == HAND_A ? 5u : 10u;
    for (uint32_t i = first; i < first + 3u; i++) {
        const uint32_t other = rd(player + P_HANDS + i * NODE_SIZE);
        if (other < 0x80010000u || other >= 0x80200000u || (other & 3u)) continue;
        if (mesh_bytes(other) > most) most = mesh_bytes(other);
    }
    return most;
}

/* Block: the two structures, a table {copied mesh, room, address} per
 * part of each clone, and the meshes. */
#define TABLE_AT     (2u * COPY_STEP)
#define TABLE_ENTRY  12u
#define TABLE_BYTES  (2u * (NODES + 1u) * TABLE_ENTRY)

/* What the super asks for after the clones open, not counting theirs:
 * two bolts and the blast (measured: 0x4E50). The clones and their bolts only use what
 * is left over: if it is not enough they are the ones lost, never an effect of the game.
 * Each bolt is two 0x60 objects: it is decided once for the clones' four. */
#define GAME_NEEDS   0x5000u
#define RAY_BYTES    0x1F10u         /* a 0x60 object with its header */
#define CLONE_RAYS   4u

/* Asks for the block; 0 = there is no room. */
static uint32_t take_block(struct CPUState* cpu, uint32_t player)
{
    uint32_t bytes = TABLE_AT + TABLE_BYTES;
    for (uint32_t n = 0; n <= NODES; n++)
        if (mesh_room(player, n)) bytes += 2u * (8u + mesh_room(player, n));
    if (sfex_heap_free_bytes() < bytes + 0x10u + GAME_NEEDS) return 0;
    const uint32_t block = psx_mod_call_guest(cpu, SFEX_HEAP_ALLOC, cpu->gpr[REG_RA], bytes, 0, 0, 0);
    if (!block) return 0;
    uint32_t entry = block + TABLE_AT, to = entry + TABLE_BYTES;
    for (uint32_t c = 0; c < 2; c++)
        for (uint32_t n = 0; n <= NODES; n++, entry += TABLE_ENTRY) {
            const uint32_t room = mesh_room(player, n);
            psx_mod_write_word(entry, 0u);
            psx_mod_write_word(entry + 4u, room);
            psx_mod_write_word(entry + 8u, room ? to : 0u);
            if (room) to += 8u + room;
        }
    psx_mod_write_word(SFEX_CELL_BLOCK, block);
    psx_mod_write_word(SFEX_CELL_OWNER, player);
    psx_mod_write_word(SFEX_CELL_RAYS,
                       sfex_heap_free_bytes() >= CLONE_RAYS * RAY_BYTES + GAME_NEEDS);
    return block;
}

/* The clone's mesh for the one the original has now; 0 = none. */
static uint32_t clone_mesh(uint32_t entry, uint32_t mesh)
{
    if (!mesh) return 0;
    const uint32_t have = rd(entry), to = rd(entry + 8u);
    if (have == mesh) return to;
    const uint32_t bytes = mesh_bytes(mesh);
    if (!to || !bytes || bytes > rd(entry + 4u)) return have ? to : 0u;
    psx_mod_write_word(to, rd(mesh));
    psx_mod_write_word(to + 4u, 0u);
    for (uint32_t i = 8u; i < 8u + bytes; i += 4u)
        psx_mod_write_word(to + i, rd(mesh + i));
    psx_mod_write_word(entry, mesh);
    return to;
}

/* Copy of the player with its own meshes and another turn. */
static void make_clone(uint32_t player, uint32_t block, uint32_t c, uint32_t yaw)
{
    const uint32_t copy = block + c * COPY_STEP;
    uint32_t entry = block + TABLE_AT + c * (NODES + 1u) * TABLE_ENTRY;
    for (uint32_t i = 0; i < PLAYER_SIZE; i += 4u) {
        uint32_t w = rd(player + i);
        if (w >= player && w < player + PLAYER_SIZE) w += copy - player;   /* tree of parts */
        psx_mod_write_word(copy + i, w);
    }
    for (uint32_t n = 0; n <= NODES; n++, entry += TABLE_ENTRY)
        psx_mod_write_word(copy + mesh_slot(n), clone_mesh(entry, rd(player + mesh_slot(n))));
    psx_mod_write_word(copy + P_SHADOW, 0u);           /* no shadow on the floor */
    psx_mod_write_half(copy + P_YAW, (uint16_t)(yaw & 0xFFFu));
    psx_mod_write_half(copy + P_YAW2, (uint16_t)(yaw & 0xFFFu));
}

/* 1 = a clone's bolt is left: it reads its copy of the player, so the block
 * cannot be freed even if the super was cut. */
static int rays_alive(uint32_t block)
{
    uint32_t node = rd(SFEX_HEAP_ROOT);
    for (int i = 0; i < 256; i++) {
        if (node < SFEX_HEAP_LOW || node >= SFEX_HEAP_HIGH || (node & 3u)) break;
        if (rd(node + 8u) && node + 0x10u != block) {
            const uint32_t owner = rd(node + 0x10u);
            if (owner == block || owner == block + COPY_STEP) return 1;
        }
        node = rd(node + 4u);
    }
    return 0;
}

static void draw_entry(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    const uint32_t player = cpu->gpr[REG_A0];
    if (player != PLAYER_1 && player != PLAYER_2) return;      /* it also goes through a clone */
    uint32_t block = rd(SFEX_CELL_BLOCK);
    if (block && rd(SFEX_CELL_OWNER) != player) return;
    const uint32_t turn = clone_turn(player);
    const uint32_t ra = cpu->gpr[REG_RA];
    if (!turn) {
        if (block && !rays_alive(block)) {
            psx_mod_call_guest(cpu, SFEX_HEAP_FREE, ra, block, 0, 0, 0);
            psx_mod_write_word(SFEX_CELL_BLOCK, 0u);
        }
        return;
    }
    if (!block) block = take_block(cpu, player);
    if (!block) {
        if (!s_no_room) {
            s_no_room = 1;
            sfex_logf("sfex: Shadowgeist's clones: no memory to draw them\n");
        }
        return;
    }
    const uint32_t yaw = psx_mod_read_half(player + P_YAW);
    for (uint32_t c = 0; c < 2; c++) {
        const uint32_t copy = block + c * COPY_STEP;
        make_clone(player, block, c, c ? yaw + turn : yaw - turn);
        psx_mod_call_guest(cpu, FN_POSE, ra, copy, copy + 0x88u, copy + P_NODES, copy + P_NODES + 8u);
        /* Second argument = the frame's set: with light (the game computes it
         * one frame for each player). */
        psx_mod_call_guest(cpu, FN_DRAW, ra, copy, rd(RAM_BUFFER), 0, 0);
    }
    if (!s_logged) {
        s_logged = 1;
        sfex_logf("sfex: Shadowgeist's clones\n");
    }
}

/* The original's bolt (a0 player, a1 rival, a2 duration): one per clone. */
static void ray_entry(struct CPUState* cpu, uint32_t address)
{
    const uint32_t player = cpu->gpr[REG_A0], block = rd(SFEX_CELL_BLOCK);
    if (player != ((address & P2_OVERLAY) ? PLAYER_2 : PLAYER_1)) return;
    if (!block || rd(SFEX_CELL_OWNER) != player || !clone_turn(player)) return;
    if (!rd(SFEX_CELL_RAYS)) return;
    const uint32_t rival = cpu->gpr[REG_A1];
    const uint16_t frames = (uint16_t)cpu->gpr[REG_A2];
    const uint8_t side = (uint8_t)(rb(player + P_SIDE) & 1u);
    for (uint32_t c = 0; c < 2; c++) {
        const uint32_t obj = psx_mod_call_guest(cpu, FN_ALLOC, cpu->gpr[REG_RA], OBJ_KIND_RAY, 0, 0, 0);
        const uint32_t work = obj ? rd(obj + 0xB8u) : 0u;
        if (!work) return;
        psx_mod_write_half(obj + 8u, frames);
        psx_mod_write_byte(obj + 3u, side);
        psx_mod_write_word(work, block + c * COPY_STEP);
        psx_mod_write_word(work + 4u, rival);
    }
}

/* The game empties the effects memory: the block no longer exists. */
static void heap_init_entry(struct CPUState* cpu, uint32_t address)
{
    (void)cpu; (void)address;
    if (rd(SFEX_CELL_BLOCK)) psx_mod_write_word(SFEX_CELL_BLOCK, 0u);
}

/* The hooks go with the option and also with replays: one recorded
 * with clones is seen with clones even if the option is off. */
static void draw_entry_replay(struct CPUState* cpu, uint32_t address) { if (!s_on) draw_entry(cpu, address); }
static void ray_entry_replay(struct CPUState* cpu, uint32_t address) { if (!s_on) ray_entry(cpu, address); }
static void heap_init_replay(struct CPUState* cpu, uint32_t address) { if (!s_on) heap_init_entry(cpu, address); }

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
             psx_mod_register_function_entry_plugin(replays, FN_DRAW, draw_entry_replay) &&
             psx_mod_register_function_entry_plugin(id, SFEX_HEAP_INIT, heap_init_entry) &&
             psx_mod_register_function_entry_plugin(replays, SFEX_HEAP_INIT, heap_init_replay);
    for (uint32_t p = 0; p <= P2_OVERLAY; p += P2_OVERLAY)
        ok = ok && psx_mod_register_function_entry_plugin(id, RAY_P1 + p, ray_entry) &&
             psx_mod_register_function_entry_plugin(replays, RAY_P1 + p, ray_entry_replay);
    if (!ok) sfex_logf("sfex: Shadowgeist's clones: could not be hooked\n");
}
