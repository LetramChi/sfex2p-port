/* sfex2p-port: choosing the Practice stage.
 *
 * The game (US and JP) always sets the black background (stage 0x18) if the mode
 * is 5: ARCADE.OVL 0x80102640. Also, in Practice:
 *  - it loads QUES.OVL at 0x80118000, where in fights the stage's code
 *    goes (OVL3/STxx.OVL: what moves; 9 stages have it);
 *  - when drawing (0x8010AC40) it skips the scenery (0x801377D0) and that code
 *    (0x80140CF8), and only draws the floor (0x80135E1C).
 *
 * With the option:
 *  1. When preparing the fight the stage is changed before anyone uses it
 *     (entry to 0x80147EF4, the first function that reads it).
 *  2. On the first frame the stage's code is put at 0x800C8000,
 *     relocated, in a block of the game's effects memory (sfex_heap.h).
 *     The offset is exactly 0x50000, so only the upper half
 *     of the addresses changes. When the game empties that memory it is put again.
 *  3. When drawing the Practice floor, the scenery and that code are drawn
 *     first, in the same order as in a fight.
 *
 * Step 3 is decided only with the RAM (mode, stage and code present):
 * a Practice replay is seen with the stage it was recorded with, whatever
 * the option is. Details and tests in docs/US_VS_JP.md.
 * game.toml: mod_function_entry_funcs. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sfex_cpu.h"
#include "sfex_game.h"
#include "sfex_record.h"
#include "sfex_heap.h"
#include "sfex_log.h"
#include "sfex_rollback.h"

#define RAM_MODE        0x801EEAB0u
#define MODE_PRACTICE   5u
#define RAM_STAGE       0x801E6678u
#define STAGE_PRACTICE  0x18u
#define STAGE_JP        0x0Au
#define RAM_DRAW_FLAGS  0x801E6070u
#define DRAW_NO_CODE    0x800u        /* as in 0x80140CF8 */

#define FN_LIGHTS       0x80147EF4u   /* the stage's lights */
#define RET_LIGHTS      0x001027B8u   /* from ARCADE.OVL, when preparing the fight */
#define FN_FLOOR        0x80135E1Cu
#define RET_FLOOR       0x0010AC70u   /* from ARCADE.OVL's frame */
#define FN_BACKDROP     0x801377D0u

#define CODE_GAME       0x00118000u   /* physical: where the game expects it */
#define CODE_PORT       0x000C8000u   /* physical: where the port puts it */
#define CODE_SPAN       0x00005000u   /* the most one takes: code and variables */
#define CODE_MODEL      0x000CC800u   /* NEZUMI.NMD (the game: 0x8011F000); that stage uses 0x4020 */
#define ORI_MODEL_GAME  0x34A5F000u   /* ori $a1, $a1, 0xF000 */
#define ORI_MODEL_PORT  0x34A5C800u
#define STAGE_READY     0x53544700u   /* "STG" + stage */
#define CODE_SHIFT      (CODE_GAME - CODE_PORT)

#define REG_RA 31
#define KSEG0(a) ((a) | 0x80000000u)

/* Number in Director's carousel (1..19) -> stage. */
static const uint8_t k_stage[19] = {
    0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A,
    0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x16,
};

enum { PICK_ORIGINAL = 0, PICK_RANDOM = -1 };
static int s_pick;                    /* 0, -1 o 1..19 */
static uint32_t s_rand;
int sfex_test_stage;                  /* --rollback-stage: 1..19, in any fight */

extern int sfex_jp_stage_active(void);    /* sfex_jp_stage.c */

/* File with the stage's code (the game's table at 0x801D9468). */
static const char* code_file(uint8_t stage)
{
    switch (stage) {
    case 0x01: return "OVL3/ST0A.OVL";
    case 0x03: return "OVL3/ST02.OVL";
    case 0x07: return "OVL3/ST04.OVL";
    case 0x08: return "OVL3/ST0D.OVL";
    case 0x09: return "OVL3/ST08.OVL";
    case 0x0C: return "OVL3/ST07.OVL";
    case 0x0F: return "OVL3/ST01.OVL";
    case 0x10: return "OVL3/ST06.OVL";
    case 0x12: return "OVL3/ST12.OVL";
    default:   return NULL;           /* with nothing animated */
    }
}

/* What it takes with its variables (measured over 3000 frames of each one). The
 * effects memory is tight: no more than needed is requested. */
static uint32_t code_span(uint8_t stage)
{
    switch (stage) {
    case 0x01: return 0x2000u;
    case 0x07: return 0x1D00u;
    case 0x09: return 0x0800u;
    case 0x0C: return 0x4000u;
    case 0x0F: return 0x2A00u;
    case 0x12: return 0x1A00u;
    default:   return CODE_SPAN;      /* 0x4E6C, 0x4E3A and the one with a model */
    }
}

static int from(const struct CPUState* cpu, uint32_t ret)
{
    return (cpu->gpr[REG_RA] & 0x1FFFFFFFu) == ret;
}

static int practice(void) { return psx_mod_read_byte(RAM_MODE) == MODE_PRACTICE; }

/* 1. Choose. */
static void lights_entry(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    if (sfex_test_stage && psx_mod_read_byte(RAM_STAGE)) {      /* 0: the introduction */
        psx_mod_write_byte(RAM_STAGE, k_stage[sfex_test_stage - 1]);
        sfex_logf("rollback: stage %d (0x%02X)\n", sfex_test_stage, k_stage[sfex_test_stage - 1]);
        sfex_rollback_fight();
        return;
    }
    if (s_pick == PICK_ORIGINAL || !from(cpu, RET_LIGHTS) || !practice()) return;
    if (psx_mod_read_byte(RAM_STAGE) != STAGE_PRACTICE) return;
    if (replay_session_state() == REPLAY_PLAYING || psx_netplay_active()) return;     /* online, the original: the same on both */
    int n = s_pick;
    if (n == PICK_RANDOM) {
        static int last;
        do {
            s_rand = s_rand * 1103515245u + 12345u;
            n = (int)((s_rand >> 16) % 19u) + 1;
        } while (n == last || (k_stage[n - 1] == STAGE_JP && !sfex_jp_stage_active()));
        last = n;
    }
    uint8_t stage = k_stage[n - 1];
    /* Without the Japanese option the game changes 0x0A to 1 on loading. */
    if (stage == STAGE_JP && !sfex_jp_stage_active()) stage = 0x01;
    psx_mod_write_byte(RAM_STAGE, stage);
    sfex_logf("sfex: Practice: stage %d (0x%02X)\n", n, stage);
}

/* 2. The stage's code, relocated word by word: absolute
 * addresses, jumps and the upper half of the `lui`. */
static uint32_t relocate(uint32_t w)
{
    const uint32_t op = w >> 26;
    if (w >= KSEG0(CODE_GAME) && w < KSEG0(CODE_GAME + 0x8000u)) return w - CODE_SHIFT;
    if (op == 2u || op == 3u) {                          /* j, jal */
        const uint32_t to = (w & 0x03FFFFFFu) << 2;
        if (to >= CODE_GAME && to < CODE_GAME + 0x8000u) return w - (CODE_SHIFT >> 2);
    } else if ((w >> 21) == 0x1E0u) {                    /* lui */
        const uint32_t hi = w & 0xFFFFu;
        if (hi == 0x8011u || hi == 0x8012u) return w - (CODE_SHIFT >> 16);
    } else if (w == ORI_MODEL_GAME) {
        return ORI_MODEL_PORT;
    }
    return w;
}

static uint8_t* read_disc(const char* path, uint32_t max, uint32_t* size)
{
    *size = 0;
    if (!psx_mod_read_disc_file(path, NULL, 0, size) || !*size || *size > max) return NULL;
    uint8_t* data = (uint8_t*)calloc(1, *size + 4u);
    if (data && !psx_mod_read_disc_file(path, data, *size, size)) {
        free(data);
        data = NULL;
    }
    return data;
}

/* Files of the current stage (put again on each round). */
static uint8_t *s_code, *s_model;
static uint32_t s_code_size, s_model_size;
static int s_code_stage = -1;

static int files_ready(uint8_t stage)
{
    if (s_code_stage == stage) return s_code != NULL;
    free(s_code);
    free(s_model);
    s_model = NULL;
    s_code_stage = stage;
    s_code = read_disc(code_file(stage), CODE_SPAN / 2u, &s_code_size);
    if (s_code && stage == 0x08) {
        s_model = read_disc("PLNMD/NEZUMI.NMD", 0x800u, &s_model_size);
        if (!s_model) { free(s_code); s_code = NULL; }
    }
    if (!s_code)
        sfex_logf("sfex: Practice: could not read %s; the stage goes without animation\n", code_file(stage));
    return s_code != NULL;
}

/* 1 = the stage's code is in its block. */
static int code_ready(uint8_t stage)
{
    const uint32_t want = STAGE_READY | stage;
    if (psx_mod_read_word(SFEX_CELL_STAGE) == want) return 1;
    const uint32_t span = code_span(stage);
    if (!files_ready(stage) || s_code_size > span ||
        !sfex_heap_reserve_at(KSEG0(CODE_PORT), span)) return 0;
    for (uint32_t i = 0; i < span; i += 4u) {
        uint32_t w = 0;
        if (i < s_code_size) {
            memcpy(&w, s_code + i, 4);
            psx_mod_write_code_word(KSEG0(CODE_PORT + i), relocate(w));
        } else {
            psx_mod_write_word(KSEG0(CODE_PORT + i), 0);    /* its variables */
        }
    }
    if (s_model) psx_mod_host_write_ram(KSEG0(CODE_MODEL), s_model, s_model_size);
    psx_mod_write_word(SFEX_CELL_STAGE, want);
    return 1;
}

/* The game empties the effects memory: the block no longer exists. */
static void heap_init_entry(struct CPUState* cpu, uint32_t address)
{
    (void)cpu; (void)address;
    if (psx_mod_read_word(SFEX_CELL_STAGE)) psx_mod_write_word(SFEX_CELL_STAGE, 0u);
}

/* 3. Draw. */
static void floor_entry(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    if (!from(cpu, RET_FLOOR) || !practice()) return;
    const uint8_t stage = psx_mod_read_byte(RAM_STAGE);
    if (stage == STAGE_PRACTICE) return;
    const uint32_t ra = cpu->gpr[REG_RA];
    psx_mod_call_guest(cpu, FN_BACKDROP, ra, 0, 0, 0, 0);
    if (!code_file(stage) || (psx_mod_read_word(RAM_DRAW_FLAGS) & DRAW_NO_CODE)) return;
    if (!code_ready(stage)) return;
    const uint32_t draw = psx_mod_read_word(KSEG0(CODE_PORT + 4u));
    psx_mod_call_guest(cpu, draw, ra, 0, 0, 0, 0);
}

static void read_option(void)
{
    char v[16];
    s_pick = PICK_ORIGINAL;
    if (!psx_mod_current_option_value("stage", v, sizeof v)) return;
    if (strcmp(v, "random") == 0) {
        s_pick = PICK_RANDOM;
    } else {
        const int n = atoi(v);                /* "original" = 0 */
        if (n >= 1 && n <= 19) s_pick = n;
    }
}

/* From the F1 menu: counts the next time Practice is entered. */
static int option_changed(const char* option_id, const char* value)
{
    (void)value;
    if (!option_id || strcmp(option_id, "stage") != 0) return 0;
    read_option();
    return 1;
}

static void activate(void)
{
    s_rand ^= (uint32_t)time(NULL);
    read_option();
}

void sfex_practice_stage_register(void)
{
    static const char* const id = "sfex.practice-stage";
    psx_mod_register_activation_plugin(id, activate);
    psx_mod_register_option_changed_plugin(id, option_changed);
    if (!psx_mod_register_function_entry_plugin(id, FN_LIGHTS, lights_entry) ||
        !psx_mod_register_function_entry_plugin(id, SFEX_HEAP_INIT, heap_init_entry) ||
        !psx_mod_register_function_entry_plugin(id, FN_FLOOR, floor_entry))
        sfex_logf("sfex: Practice stage: could not be hooked\n");
}
