/* sfex2p-port: blood as in the Japanese version.
 *
 * Comparing SLUS-01105 with SLPS-02508 (docs/US_VS_JP.md): the American
 * version left empty the two functions that create the blood effect
 * (object of type 7 of the game; its handler is still in US, but paints green) and, in the
 * function that reacts to a hit, changed "hit of type 3 = blood" to the
 * normal spark:
 *
 *   JP 0x8019E658: if (hit[7] == 3) blood(player, x, y, z, h)
 *                  else if (!(hit[0xC] & 8)) spark(player)
 *   US 0x8019DE80: if (hit[7] == 3 || !(hit[0xC] & 8)) spark(player)
 *
 * With the option on, the port brings back the Japanese behavior:
 *  - it replaces the spark (0x801789D8) when that hit function calls it
 *    ($ra = 0x8019DEAC) with a hit of type 3, and creates the blood like the
 *    Japanese function 0x80167108;
 *  - it replaces the empty body of 0x801669A4 (in JP 0x801670A8), still
 *    called by the overlays of Blanka and Vulcano Rosso.
 *  - it brings back the red: the handler (US 0x801669BC, JP 0x8016719C) is the same
 *    in both except that US stores the color's 0xA0 in the green and not in the
 *    red, in three places. It is corrected right after it is written, with
 *    instruction hooks ([recompiler] mod_instruction_sites).
 * The first two points are in game.toml [recompiler] mod_function_entry_funcs.
 * The object is requested from the game's allocator (0x801442C0, in JP 0x8014428C).
 * The own attacks of Hayate and Shadowgeist go separately, below. */
#include <stdint.h>
#include <string.h>

#include "sfex_cpu.h"
#include "sfex_game.h"
#include "sfex_log.h"

#define US_SPARK        0x801789D8u   /* hit spark */
#define US_HIT_RET      0x8019DEACu   /* return address of that call in the hit function */
#define US_BLOOD_SMALL  0x801669A4u   /* JP 0x801670A8, empty in US */
#define US_ALLOC        0x801442C0u   /* the game's object by type */
#define OBJ_KIND_BLOOD  7u

#define REG_A0 4
#define REG_A1 5
#define REG_A2 6
#define REG_S1 17
#define REG_S2 18
#define REG_RA 31

static int s_on;
static int s_replay_off;   /* replay recorded without blood: do not create it */

/* The blood uses up random numbers from the game (0x801C0D58), so a
 * replay only stays the same with the same option it was recorded with.
 * sfex_replay.c writes it in the name and tells us here when playing back. */
int sfex_blood_active(void) { return s_on; }
void sfex_blood_replay(int without_blood) { s_replay_off = without_blood; }
static uint32_t s_spawned;

static uint32_t phys(uint32_t a) { return a & 0x1FFFFFFFu; }

/* Asks for a game object of that type; returns its address and that of its work area
 * (obj+0xB8), or 0 if there is no room (the game does the same: it does not appear). */
static uint32_t alloc_object(struct CPUState* cpu, uint32_t kind, uint32_t* work)
{
    uint32_t obj = psx_mod_call_guest(cpu, US_ALLOC, cpu->gpr[REG_RA],
                                      kind, 0, 0, 0);
    if (!obj) return 0;
    *work = psx_mod_read_word(obj + 0xB8u);
    return obj;
}

/* JP 0x80167108(player, x, y, z, h). */
static void blood_at(struct CPUState* cpu, uint32_t player, uint32_t x, uint32_t y, uint32_t z)
{
    const uint16_t h = psx_mod_read_half(player + 0x4Au);
    uint32_t work = 0;
    const uint32_t obj = alloc_object(cpu, OBJ_KIND_BLOOD, &work);
    if (!obj || !work) return;
    psx_mod_write_byte(obj + 3u, 1);
    psx_mod_write_half(obj + 8u, 1);
    psx_mod_write_half(obj + 0xAu, 1);
    psx_mod_write_word(work + 0x000u, player);
    psx_mod_write_word(work + 0x20Cu, x);
    psx_mod_write_word(work + 0x210u, y);
    psx_mod_write_word(work + 0x214u, z);
    psx_mod_write_half(work + 0x220u, 0);
    psx_mod_write_half(work + 0x21Cu, 0);
    psx_mod_write_half(work + 0x21Eu, h);
}

/* Blood of the type 3 hit, at the point of impact. */
static void blood_from_hit(struct CPUState* cpu, uint32_t player)
{
    blood_at(cpu, player, (uint32_t)(int32_t)(int16_t)psx_mod_read_half(player + 0x162Cu),
             (uint32_t)(int32_t)(int16_t)psx_mod_read_half(player + 0x162Eu),
             (uint32_t)(int32_t)(int16_t)psx_mod_read_half(player + 0x1630u));
    if (s_spawned++ == 0)
        sfex_logf("sfex: blood: first effect (hit of type 3)\n");
}

static int spark_replacement(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    if (!s_on || s_replay_off || phys(cpu->gpr[REG_RA]) != phys(US_HIT_RET))
        return 0;
    const uint32_t hit = cpu->gpr[REG_S1];
    if (psx_mod_read_byte(hit + 7u) != 3)
        return 0;                       /* normal hit: the usual spark */
    blood_from_hit(cpu, cpu->gpr[REG_A0]);
    return 1;                           /* in JP the type 3 hit has no spark */
}

/* JP 0x801670A8(owner, variant, duration). */
static int blood_small_replacement(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    if (!s_on || s_replay_off)
        return 0;                       /* the American body: does nothing */
    const uint32_t owner = cpu->gpr[REG_A0];
    const uint8_t variant = (uint8_t)cpu->gpr[REG_A1];
    const uint16_t frames = (uint16_t)cpu->gpr[REG_A2];
    uint32_t work = 0;
    const uint32_t obj = alloc_object(cpu, OBJ_KIND_BLOOD, &work);
    if (obj && work) {
        psx_mod_write_byte(obj + 3u, variant);
        psx_mod_write_half(obj + 8u, frames);
        psx_mod_write_half(obj + 0xAu, 0);
        psx_mod_write_word(work, owner);
        if (s_spawned++ == 0)
            sfex_logf("sfex: blood: first effect (variant %u)\n", variant);
    }
    return 1;
}

/* --- own attacks of Hayate and Shadowgeist --------------------------------------
 * US added in their overlays a function that puts a spark where JP put
 * blood (docs/US_VS_JP.md). That function is replaced. At that address there is
 * other code with other characters: its words are compared first. P1 at
 * 0x8002C000, P2 at 0x8006C000. */
#define HAYATE_SPARK   0x80031CA0u
#define SHADOW_SPARK   0x800338E8u
#define P2_OVERLAY     0x00040000u
#define OBJ_KIND_SHADOW_BLOOD 0x6Eu

static int is_code(uint32_t address, const uint32_t* words, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        if (psx_mod_read_word(address + i * 4u) != words[i]) return 0;
    return 1;
}

/* US (a0 = who is hit, a1 = body part): JP creates the blood twice
 * at the position of that part. */
static int hayate_replacement(struct CPUState* cpu, uint32_t address)
{
    static const uint32_t k_us[] = { 0x27BDFFE0u, 0xAFB10014u, 0x00808821u, 0xAFB00010u,
                                     0x00A08021u, 0xAFBF0018u, 0x0C0510B0u, 0x2404001Bu };
    static int logged;
    if (!s_on || s_replay_off || !is_code(phys(address) | 0x80000000u, k_us, 8)) return 0;
    const uint32_t player = cpu->gpr[REG_A0];
    const uint32_t part = player + 0x260u + 0xD8u * (cpu->gpr[REG_A1] & 0xFFu);
    const uint32_t x = psx_mod_read_word(part), y = psx_mod_read_word(part + 4u),
                   z = psx_mod_read_word(part + 8u);
    blood_at(cpu, player, x, y, z);
    blood_at(cpu, player, x, y, z);
    if (!logged) { logged = 1; sfex_logf("sfex: blood: Hayate's own attack\n"); }
    return 1;
}

/* US (a0 = Shadowgeist): JP creates its own blood jet (type 0x6E, which
 * is still in US). $s2 is the hit data: +0xD duration, +0xA part. */
static int shadow_replacement(struct CPUState* cpu, uint32_t address)
{
    static const uint32_t k_us[] = { 0x27BDFFE8u, 0xAFB00010u, 0x00808021u, 0xAFBF0014u,
                                     0x0C0510B0u, 0x2404001Bu, 0x00403021u, 0x10C00030u };
    static int logged;
    if (!s_on || s_replay_off || !is_code(phys(address) | 0x80000000u, k_us, 8)) return 0;
    const uint8_t side = (uint8_t)(psx_mod_read_half(cpu->gpr[REG_A0] + 0x70u) & 1u);
    const uint16_t frames = psx_mod_read_byte(cpu->gpr[REG_S2] + 0xDu);
    const uint16_t part = psx_mod_read_half(cpu->gpr[REG_S2] + 0xAu);
    uint32_t work = 0;
    const uint32_t obj = alloc_object(cpu, OBJ_KIND_SHADOW_BLOOD, &work);
    if (obj) {
        psx_mod_write_byte(obj + 3u, side);
        psx_mod_write_half(obj + 8u, frames);
        psx_mod_write_half(obj + 0xAu, part);
    }
    if (!logged) { logged = 1; sfex_logf("sfex: blood: Shadowgeist's own attack\n"); }
    return 1;
}

/* Color of a polygon: +4 red, +5 green, +6 blue (blue is already 0). */
static void paint_red(uint32_t prim)
{
    psx_mod_write_byte(prim + 4u, 0xA0);
    psx_mod_write_byte(prim + 5u, 0);
}

/* 0x80166BC4 sb zero,6(v1): starting color, $v1 = polygon. */
static void color_init_hook(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    if (s_on) paint_red(cpu->gpr[3]);
}

/* 0x801670E4 sb zero,6(v0): color when putting back a drop, $v0 = $s2 + 0x16C;
 * the other polygon of the pair (double buffer) is $s2 + 0xCC. */
static void color_drop_hook(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    if (!s_on) return;
    paint_red(cpu->gpr[2]);
    paint_red(cpu->gpr[2] - 0x16Cu + 0xCCu);
}

static void blood_activate(void)
{
    s_on = 1;
    s_spawned = 0;
    const int a = psx_mod_set_function_replacement(US_SPARK, spark_replacement);
    const int b = psx_mod_set_function_replacement(US_BLOOD_SMALL, blood_small_replacement);
    int c = 1;
    for (uint32_t p = 0; p <= P2_OVERLAY; p += P2_OVERLAY) {
        c &= psx_mod_set_function_replacement(HAYATE_SPARK + p, hayate_replacement);
        c &= psx_mod_set_function_replacement(SHADOW_SPARK + p, shadow_replacement);
    }
    sfex_logf("sfex: blood (Japanese version)%s\n", a && b && c ? "" : " -- could not be hooked");
}

static void blood_reset(void)
{
    s_on = 0;
}

void sfex_blood_register(void)
{
    psx_mod_register_activation_plugin("sfex.blood", blood_activate);
    psx_mod_register_session_reset_plugin("sfex.blood", blood_reset);
    if (!psx_mod_register_instruction_plugin("sfex.blood", 0x80166BC4u, 0xA0600006u, color_init_hook) ||
        !psx_mod_register_instruction_plugin("sfex.blood", 0x801670E4u, 0xA0400006u, color_drop_hook))
        sfex_logf("sfex: blood: the red color could not be registered\n");
}
