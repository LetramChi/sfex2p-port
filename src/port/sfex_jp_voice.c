/* sfex2p-port: Sagat's Tiger Genocide (voice and name) as in the Japanese
 * version.
 *
 * In his super (OVL/PL16_1.OVL and copies, file +0x3D8C) JP asks for the character's
 * sound 7 ("Tiger Genocide!") and US for 4 ("Tiger"). It is the only
 * different instruction of the overlay: `addiu $a2, $zero, 7` against `4`. The
 * recording (PLSND/P16S.PAC) and the sound table are the same on both
 * discs, so nothing from the Japanese one is needed.
 *
 * The overlay is loaded and rewritten in each fight; instead of touching it, the
 * argument is changed on entering the executable's sound function
 * (0x801B6488: a0 character, a1 side, a2 sound) when the call comes from
 * that point. game.toml: mod_function_entry_funcs.
 *
 * Name: US writes "Tiger Cyclone" where JP says "Tiger Genocide" (move
 * list and trials). It is changed in RAM when the file is loaded,
 * comparing the whole text first. */
#include <stdint.h>
#include <string.h>

#include "sfex_cpu.h"
#include "sfex_game.h"
#include "sfex_log.h"
#include "sfex_replay.h"

#define US_VOICE      0x801B6488u
#define RET_P1        0x0002FDA4u     /* return address in P1's overlay (physical) */
#define RET_P2        0x0006FDA4u     /* idem P2 */
#define WORD_VOICE_4  0x24060004u     /* addiu $a2, $zero, 4, at ra - 0x18 */
#define WORD_BEFORE   0x860301E0u     /* lh $v1, 0x1E0($s0), at ra - 0x28 */
#define VOICE_TIGER           4u
#define VOICE_TIGER_GENOCIDE  7u

static int s_logged;

static void voice_entry(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    const uint32_t ra = cpu->gpr[31] & 0x1FFFFFFFu;
    if ((ra != RET_P1 && ra != RET_P2) || (cpu->gpr[6] & 0xFFu) != VOICE_TIGER)
        return;
    /* At that address there is other code with other characters. */
    const uint32_t at = ra | 0x80000000u;
    if (psx_mod_read_word(at - 0x18u) != WORD_VOICE_4 ||
        psx_mod_read_word(at - 0x28u) != WORD_BEFORE)
        return;
    cpu->gpr[6] = VOICE_TIGER_GENOCIDE;
    if (!s_logged) {
        s_logged = 1;
        sfex_logf("sfex: Sagat's voice: Tiger Genocide (P%d)\n", ra == RET_P1 ? 1 : 2);
    }
}

/* Same length: the new name has one more letter and uses a space. */
static const struct { uint32_t address; const char* us; const char* jp; } k_names[] = {
    { 0x80112DC4u, "Tiger Cyclone ", "Tiger Genocide" },              /* ARCADE.OVL */
    { 0x80128550u, "Tiger Cyclone ", "Tiger Genocide" },              /* QUES_DAT.PAC */
    { 0x8005FD24u, "Tiger Cyclone ", "Tiger Genocide" },              /* QUESDAT1.PAC */
    { 0x8005FAFAu, " Tiger Raid > Tiger Cyclone", "Tiger Raid > Tiger Genocide" },
    { 0x8009FD24u, "Tiger Cyclone ", "Tiger Genocide" },              /* QUESDAT2.PAC */
    { 0x8009FAFAu, " Tiger Raid > Tiger Cyclone", "Tiger Raid > Tiger Genocide" },
};

static void names_vblank(void)
{
    /* A replay compares the RAM: it is not touched while recording or watching. */
    if (!sfex_replay_idle()) return;
    for (unsigned i = 0; i < sizeof k_names / sizeof k_names[0]; i++) {
        const size_t n = strlen(k_names[i].us);
        size_t k = 0;
        while (k < n && psx_mod_read_byte(k_names[i].address + (uint32_t)k) == (uint8_t)k_names[i].us[k]) k++;
        if (k == n)
            psx_mod_host_write_ram(k_names[i].address, (const uint8_t*)k_names[i].jp, (uint32_t)n);
    }
}

static void voice_activate(void)
{
    s_logged = 0;
}

void sfex_jp_voice_register(void)
{
    psx_mod_register_activation_plugin("sfex.jp-voice", voice_activate);
    psx_mod_register_vblank_plugin("sfex.jp-voice", names_vblank);
    if (!psx_mod_register_function_entry_plugin("sfex.jp-voice", US_VOICE, voice_entry))
        sfex_logf("sfex: Sagat's voice: could not be hooked\n");
}
