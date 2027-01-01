/* sfex_boxes.c - the spheres of the hit test, read where the game reads them.
 *
 * The test is the function at 0x80142D1C, once per frame. Each player's spheres hang from the bones of the
 * skeleton; the addresses are from that code (docs/RAM_MAP.md, "Hit test"):
 *   0x80141348  a sphere of a list to its place in the world: bone, radius, x y z (8 bytes)
 *   0x8014144C  the body: seven groups, each one off in some frames of a move, and up to four more of the move's own
 *   0x80141684  the attack: up to six, in the frames its list says. The game also tests the places between the previous
 *               frame and this one; only the ones of this frame are drawn
 *   0x8014252C  the projectiles: one sphere, or two
 * Throws are another test, by distance, and have no spheres.
 *
 * That the two EX games keep this in the same way, and that there is a camera with the height at 0.625, was known from MARE
 * (github.com/tmcleroy/mare), for the arcade; nothing of its code is here. */
#include "sfex_boxes.h"
#include "sfex_game.h"

#define P1           0x801E7FD0u
#define P_SIZE       0x187Cu
#define P_MOVE       0x58u          /* the move: [3..8] its attack spheres, [9..12] its own body ones */
#define P_ATTACK     0x5Cu          /* lists of 3 bytes: first frame, how many more, which ones (a bit each); FF ends */
#define P_EXTRA      0x60u
#define P_OFF        0x64u
#define P_FLAGS      0x70u          /* bit 0: which of the two sets of lists */
#define P_FRAME      0x1E0u
#define P_BONES      0x24Cu         /* nine s16 (4096 = 1) and the place, three s32 at +20 */
#define BONE_SIZE    216u
#define BONES        26u
#define P_ACTION     0x17AAu
#define P_UNTOUCHED  0x17B2u        /* it cannot be hit */
#define P_SPENT      0x17B7u        /* the attack has already hit */
#define GROUPS       0x801D096Cu    /* how many spheres in each of the seven */
#define BODY_LISTS   0x801E4D20u    /* two pointers in each of the three */
#define ATTACK_LISTS 0x801E4D28u
#define EXTRA_LISTS  0x801E4D30u
#define CAMERA       0x801E5F24u    /* like a bone */
#define SHOTS        0x801EECA8u    /* four projectiles */
#define SHOT_SIZE    0x10D8u
#define NO_ARMS      0xFC73FFFFu    /* the actions in which groups 3 and 4 do not count, a bit each */

/* The camera's: distance to the screen and its middle, as the game sets them (0x80143278: half of 512, and half of 240 plus 8) */
#define FAR_AWAY 800.0f
#define MIDDLE_X 256.0f
#define MIDDLE_Y 128.0f
#define FLAT     0.625f             /* the 512 points across are narrower than the 240 down are high */

static uint32_t u8(uint32_t a)  { return psx_mod_read_byte(a); }
static uint32_t u32(uint32_t a) { return psx_mod_read_word(a); }
static float s16(uint32_t a)    { return (float)(int16_t)psx_mod_read_half(a); }
static int in_ram(uint32_t a)   { return a >= 0x80010000u && a < 0x80200000u; }

static void place(uint32_t m, const float v[3], float to[3])
{
    for (uint32_t r = 0; r < 3; r++) {
        to[r] = (float)(int32_t)u32(m + 20u + 4u * r);
        for (uint32_t i = 0; i < 3; i++) to[r] += s16(m + 6u * r + 2u * i) * v[i] / 4096.0f;
    }
}

typedef struct Out { SfexBox* to; int n, cap; } Out;

static void seen(Out* o, const float at[3], uint32_t radius, int kind)
{
    float c[3];
    SfexBox* b;
    if (radius <= 1 || o->n >= o->cap) return;      /* 1: the game leaves it out */
    place(CAMERA, at, c);
    if (c[2] < 100.0f) return;
    b = &o->to[o->n++];
    b->x = MIDDLE_X + c[0] * FAR_AWAY / c[2];
    b->y = MIDDLE_Y + c[1] * FAR_AWAY / c[2];
    b->rx = (float)radius * FAR_AWAY / c[2];
    b->ry = b->rx * FLAT;
    b->kind = kind;
}

static void sphere(Out* o, uint32_t player, uint32_t list, uint32_t i, int kind)
{
    const uint32_t s = list + 8u * i, bone = u8(s);
    const float v[3] = { s16(s + 2), s16(s + 4), s16(s + 6) };
    float at[3];
    if (bone >= BONES) return;
    place(player + P_BONES + BONE_SIZE * bone, v, at);
    seen(o, at, u8(s + 1), kind);
}

/* Which ones are on in this frame, by a list (0x801412E0) */
static uint32_t bits_now(uint32_t player, uint32_t which)
{
    uint32_t list = u32(player + which), bits = 0;
    const int frame = (int16_t)psx_mod_read_half(player + P_FRAME);
    if (!in_ram(list)) return 0;
    for (int i = 0; i < 32 && u8(list) != 0xFF && frame >= (int)u8(list); i++, list += 3)
        if (frame <= (int)(u8(list) + u8(list + 1))) bits |= u8(list + 2);
    return bits;
}

static void fighter(Out* o, uint32_t p)
{
    const uint32_t set = 4u * (u32(p + P_FLAGS) & 1u), move = u32(p + P_MOVE), action = u8(p + P_ACTION);
    const uint32_t body = u32(BODY_LISTS + set), attack = u32(ATTACK_LISTS + set), extra = u32(EXTRA_LISTS + set);

    if (!u8(p + P_UNTOUCHED) && in_ram(body)) {
        uint32_t off = bits_now(p, P_OFF), first = 0;
        if (action < 32 && NO_ARMS >> action & 1u) off |= 0x18u;
        for (uint32_t g = 0; g < 7; g++) {
            const uint32_t n = u8(GROUPS + g);
            for (uint32_t i = 0; i < n && !(off >> g & 1u); i++) sphere(o, p, body, first + i, SFEX_BOX_BODY);
            first += n;
        }
        if (in_ram(move) && in_ram(extra)) {
            const uint32_t on = bits_now(p, P_EXTRA);
            for (uint32_t i = 0; i < 4; i++)
                if (on >> i & 1u) sphere(o, p, extra, u8(move + 9 + i), SFEX_BOX_BODY);
        }
    }
    if (!u8(p + P_SPENT) && in_ram(move) && in_ram(attack)) {
        const uint32_t on = bits_now(p, P_ATTACK);
        for (uint32_t i = 0; i < 6; i++)
            if (on >> i & 1u) sphere(o, p, attack, u8(move + 3 + i), SFEX_BOX_ATTACK);
    }
}

int sfex_boxes_read(SfexBox* out, int cap)
{
    Out o = { out, 0, cap };
    fighter(&o, P1);
    fighter(&o, P1 + P_SIZE);
    for (uint32_t i = 0; i < 4; i++) {
        const uint32_t s = SHOTS + SHOT_SIZE * i;
        if (!u8(s) || !(psx_mod_read_half(s + 0xC4) & 2)) continue;     /* 2: it can hit */
        const float a[3] = { s16(s + 0x12), s16(s + 0x16), s16(s + 0x1A) };
        const float b[3] = { s16(s + 0xC6), s16(s + 0xC8), s16(s + 0xCA) };
        seen(&o, a, psx_mod_read_half(s + 0xC2), SFEX_BOX_PROJECTILE);
        seen(&o, b, psx_mod_read_half(s + 0xCC), SFEX_BOX_PROJECTILE);
    }
    return o.n;
}
