/* sfex2p-port: the stage US removed (0x0A, Shadowgeist's).
 *
 * The data (STG2/S0AD.PAC, STTEX/ST0A.PD, OVL3/ST0A.OVL) and the thumbnail
 * are still on the American disc. US only added two things (docs/US_VS_JP.md):
 *
 *  1. On loading each fight (0x801BA03C): `if (stage == 0x0A)
 *     stage = 1`. A hook on the instruction that stores that 1 leaves it
 *     at 0x0A (game.toml mod_instruction_sites). It works for all modes.
 *  2. In Director, Camera Edit (OVL3/RECORD.OVL, at 0x80100000) the carousel has 18
 *     stages instead of 19 and skips the thumbnail and the number. The
 *     Japanese limits and tables are put back in RAM when the overlay
 *     is loaded, comparing all the words first. */
#include <stdint.h>

#include "sfex_cpu.h"
#include "sfex_game.h"
#include "sfex_log.h"
#include "sfex_replay.h"

#define STAGE_JP       0x0Au
#define US_STAGE_STORE 0x801BA050u    /* sb $v0, 8($s1) with $v0 = 1 */

/* Code: carousel limits and palette jump of the thumbnail. */
static const struct { uint32_t address, us, jp; } k_code[] = {
    { 0x8010E168u, 0x24020011u, 0x24020012u },   /* starting slot on the left */
    { 0x8010E730u, 0x28420013u, 0x28420014u },   /* forward: limit */
    { 0x8010E798u, 0x24020012u, 0x24020013u },   /* back: last */
    { 0x8010E848u, 0x2C420012u, 0x2C420013u },   /* slots, going forward */
    { 0x8010E940u, 0x24060011u, 0x24060012u },   /* slots, going back */
    { 0x8010EDECu, 0x28A20009u, 0x28A2007Fu },   /* palette: without skipping the 9th */
    { 0x8010F08Cu, 0x28A20009u, 0x28A2007Fu },
};

/* Tables (little endian). Thumbnails: page, u, v from the 10th on. */
#define UV_TABLE 0x8010045Cu
static const uint32_t k_uv_us[11] = {
    0x0040C0ACu, 0x0080C0ACu, 0x000000AEu, 0x004000AEu, 0x008000AEu, 0x000040AEu,
    0x004040AEu, 0x008040AEu, 0x000080AEu, 0x004080AEu, 0x008080AEu,
};
static const uint32_t k_uv_jp[11] = {
    0x0000C0ACu, 0x0040C0ACu, 0x0080C0ACu, 0x000000AEu, 0x004000AEu, 0x008000AEu,
    0x000040AEu, 0x004040AEu, 0x008040AEu, 0x000080AEu, 0x004080AEu,
};
/* Carousel number -> stage, from the 8th (JP: same, and the 19th is 0x16). */
#define MAP_TABLE 0x80100490u
static const uint32_t k_map_us[3] = { 0x0C0B0908u, 0x100F0E0Du, 0x14161211u };
static const uint32_t k_map_jp[3] = { 0x0B0A0908u, 0x0F0E0D0Cu, 0x16121110u };

static void stage_store_hook(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    cpu->gpr[2] = STAGE_JP;
    sfex_logf("sfex: stage 0x0A (Japanese version)\n");
}

static void stage_vblank(void)
{
    /* A replay compares the RAM: it is not touched while recording or watching. */
    if (!sfex_replay_idle()) return;
    for (unsigned i = 0; i < sizeof k_code / sizeof k_code[0]; i++)
        if (psx_mod_read_word(k_code[i].address) != k_code[i].us) return;
    for (unsigned i = 0; i < 11; i++)
        if (psx_mod_read_word(UV_TABLE + i * 4u) != k_uv_us[i]) return;
    for (unsigned i = 0; i < 3; i++)
        if (psx_mod_read_word(MAP_TABLE + i * 4u) != k_map_us[i]) return;
    for (unsigned i = 0; i < 11; i++) psx_mod_write_word(UV_TABLE + i * 4u, k_uv_jp[i]);
    for (unsigned i = 0; i < 3; i++) psx_mod_write_word(MAP_TABLE + i * 4u, k_map_jp[i]);
    for (unsigned i = 0; i < sizeof k_code / sizeof k_code[0]; i++)
        psx_mod_write_code_word(k_code[i].address, k_code[i].jp);
    sfex_logf("sfex: Director: 19 stages, as in the Japanese version\n");
}

static int s_active;
int sfex_jp_stage_active(void) { return s_active; }     /* sfex_practice_stage.c */
static void stage_activate(void) { s_active = 1; }
static void stage_reset(void) { s_active = 0; }

void sfex_jp_stage_register(void)
{
    psx_mod_register_activation_plugin("sfex.jp-stage", stage_activate);
    psx_mod_register_session_reset_plugin("sfex.jp-stage", stage_reset);
    psx_mod_register_vblank_plugin("sfex.jp-stage", stage_vblank);
    if (!psx_mod_register_instruction_plugin("sfex.jp-stage", US_STAGE_STORE, 0xA2220008u, stage_store_hook))
        sfex_logf("sfex: Japanese stage: could not be hooked\n");
}
