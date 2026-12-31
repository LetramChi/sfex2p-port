/* sfex2p-port: automatic save and load, as in a PC game.
 *
 * The Japanese version saves the system data by itself (records, options,
 * unlocks) on going back to the menu or the title; in the US one they removed the option
 * and those two calls, and also the load at start (the code is still at
 * 0x801B9544, but state 4 skips it). Saving and loading by hand
 * and the format remain (docs/US_VS_JP.md).
 *
 * The port does not repeat the game's screen: it builds the same block by reading the RAM
 * and writes it straight to the card (file BASLUS-01105SYSTEM), when the
 * data changed and has been quiet for a moment.
 *
 * At start it does the same the other way round: when the game has already set its new-game
 * values and asks for PL2/BAS.PAC (0x801B94E8, once per start), it copies the
 * file to the RAM just like the game's load does (CARD.OVL 0x80125558), without a
 * screen or questions. One step later the game applies mono / stereo.
 *
 * "Card" is the one sfex_saves.cpp builds in memory: on disk the progress
 * is saves/progress.mcs. After a good load it is copied to progress.mcs.bak (just one:
 * as it was at the start of the session); if it turns up damaged later, it is recovered from
 * there. On closing the game it saves whatever is missing.
 *
 * So as not to overwrite good progress, it only saves if what is in RAM comes from
 * that card: until RAM and file match once (the load at
 * start, or loading / saving by hand) nothing is touched. Loading a state
 * brings records from another moment, so the same is required again there.
 *
 * The automatic one is always slot 1. Slot 2 is only by hand, from the game: if
 * the player loads slot 2's progress, the automatic save stops (otherwise
 * it would write it on top of slot 1's) until they load or save in slot 1, or
 * open the game again. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sfex_cpu.h"
#include "sfex_osd.h"
#include "sfex_game.h"
#include "sfex_log.h"
#include "sfex_replay.h"
#include "sfex_restart.h"
#include "sfex_saves.h"

#define RAM_DIRTY      0x801EEB10u   /* the game sets it to 1 with each change */
#define RAM_CARD_BUSY  0x801EEC98u   /* card screen open */

/* File: 0x200 header (title, icon), name, data and check. */
#define FILE_SIZE      0x2000u
#define HEAD_SIZE      0x0200u
#define NAME_AT        0x0200u
#define NAME_SIZE      0x001Au
#define DATA_AT        0x021Au
#define DATA_END       0x085Cu
#define SUM_AT         0x085Eu        /* XOR of 0x200..0x85D */
#define SAVED_BYTES    0x0880u        /* up to the sector of the check */
#define SECTOR         128u
#define BLOCK_SECTORS  64
#define AUTO_CARD      0             /* slot 1 */
#define OTHER_CARD     1
static const char k_name[] = "BASLUS-01105SYSTEM";

#define FN_LOAD_FILE   0x80145A7Cu   /* a0 = path, a1 = destination */
#define RAM_COMBOS     0x801F4ED0u   /* FIELD_INVERTED, here not negated */
static const char k_boot_file[] = "PL2/BAS.PAC";

#define SETTLE         30             /* quiet frames before writing */

/* CARD.OVL 0x801251D4: what it copies and where to. */
static const struct { uint16_t at, bytes; uint32_t ram; } k_fields[] = {
    { 0x21A,   2, 0x801EEBC0u }, { 0x21C,   4, 0x801F51E0u }, { 0x220,  62, 0x801EEC30u },
    { 0x25E,   2, 0x801E5FC4u }, { 0x260,   4, 0x801F5490u }, { 0x264,   2, 0x801EB0C8u },
    { 0x266,   2, 0x801F54B4u }, { 0x268,   2, 0x801F300Cu }, { 0x26C,   4, 0x801E66ACu },
    { 0x270,   1, 0x801E5DBCu }, { 0x271,   1, 0x801E5FA0u }, { 0x272,  48, 0x801E7A08u },
    { 0x2A2,  48, 0x801F53D0u }, { 0x2D4,  96, 0x801E6010u }, { 0x334,   4, 0x801E5DB8u },
    { 0x338,  20, 0x801F54A0u }, { 0x34C, 300, 0x801F5298u }, { 0x478,  96, 0x801EEBC8u },
    { 0x4D8, 256, 0x801E6568u }, { 0x5D8,  48, 0x801E5D18u }, { 0x608,  48, 0x801F51E8u },
    { 0x638,  48, 0x801E5D80u }, { 0x668,  48, 0x801E5D50u }, { 0x698, 432, 0x801E7A50u },
    { 0x848,   4, 0x801EEB20u }, { 0x84C,   4, 0x801F4F0Cu }, { 0x850,   4, 0x801F4F08u },
    { 0x854,   4, 0x801F4F10u }, { 0x858,   4, 0x801F4F14u },
};
#define FIELD_INVERTED 0x272u         /* stored negated */
#define FIELD_CURSOR   0x25Eu         /* changes by itself when choosing a character: does not count */

/* "Everything unlocked" (sfex_port.c) forces these in RAM: they are not progress
 * that was earned, so they are not compared and what the file already had is saved. */
#define FIELD_MANIAC   0x2A2u         /* 24 x 2 bytes: only bit 0 of each one */
#define FIELD_MODES    0x848u         /* MANIAC MODE, SAMPLE DATA... */
#define FIELD_UNLOCKS  0x850u
static const uint8_t k_new_modes[4]   = { 0x00, 0x00, 0x00, 0x00 };   /* new game */
static const uint8_t k_new_unlocks[4] = { 0x7E, 0xF7, 0xE3, 0x03 };

static int s_on;
static int s_forced;                  /* the option was on in this session */
static int s_was_net;                 /* there was an online match: the progress in memory is the host's */
static int s_linked;                  /* RAM and card matched */
static int s_booted;                  /* the load at start is already over */
static int s_settled, s_told;
static uint8_t s_now[SAVED_BYTES];    /* the last thing read */
static uint8_t s_kept[SAVED_BYTES];   /* the last thing read while linked */
static int s_have_kept;
static int s_in_screen;               /* the card screen was open */
static int s_other;                   /* slot 2's progress is in RAM */

/* Copy of the RAM in the file's format (0x21A..0x85B). */
static void gather(uint8_t* out)
{
    memset(out + DATA_AT, 0, DATA_END - DATA_AT);
    for (unsigned f = 0; f < sizeof k_fields / sizeof k_fields[0]; f++) {
        const uint8_t flip = k_fields[f].at == FIELD_INVERTED ? 0xFFu : 0u;
        for (uint32_t i = 0; i < k_fields[f].bytes; i++)
            out[k_fields[f].at + i] = psx_mod_read_byte(k_fields[f].ram + i) ^ flip;
    }
}

static int counts(uint16_t at)
{
    if (at == FIELD_CURSOR) return 0;
    return !(s_forced && (at == FIELD_MODES || at == FIELD_UNLOCKS ||
                          at == FIELD_MANIAC));
}

/* Copy without the MANIAC MODE bits the option forces. */
static void maniac_bits(uint8_t* to, const uint8_t* from)
{
    for (uint32_t i = 0; i < 48u; i += 2u)
        to[FIELD_MANIAC + i] = (uint8_t)((to[FIELD_MANIAC + i] & 0xFEu) |
                                         (from ? from[FIELD_MANIAC + i] & 1u : 0u));
}
static int same_maniac(const uint8_t* a, const uint8_t* b)
{
    for (uint32_t i = 0; i < 48u; i++)
        if ((a[FIELD_MANIAC + i] ^ b[FIELD_MANIAC + i]) & (i & 1u ? 0xFFu : 0xFEu)) return 0;
    return 1;
}

/* Compares only the fields (the gaps in the file mean nothing). */
static int same(const uint8_t* a, const uint8_t* b)
{
    for (unsigned f = 0; f < sizeof k_fields / sizeof k_fields[0]; f++)
        if (counts(k_fields[f].at) &&
            memcmp(a + k_fields[f].at, b + k_fields[f].at, k_fields[f].bytes) != 0)
            return 0;
    return !s_forced || same_maniac(a, b);
}

static uint8_t sum_of(const uint8_t* file)
{
    uint8_t x = 0;
    for (uint32_t i = NAME_AT; i < SUM_AT; i++) x ^= file[i];
    return x;
}

/* Block (1..15) of the file, 0 = not there, -1 = there is no card. */
static int find_file(int card, int* free_block)
{
    uint8_t dir[SECTOR];
    if (free_block) *free_block = 0;
    if (memcard_read_sector(card, 0, dir) != 0 || dir[0] != 'M' || dir[1] != 'C') return -1;
    for (int b = 1; b <= 15; b++) {
        if (memcard_read_sector(card, b, dir) != 0) return -1;
        if (dir[0] == 0x51u && strncmp((const char*)dir + 10, k_name, 20) == 0) return b;
        if (free_block && !*free_block && (dir[0] & 0xF0u) == 0xA0u) *free_block = b;
    }
    return 0;
}

static int read_file(int card, int block, uint8_t* file)
{
    for (uint32_t s = 0; s < SAVED_BYTES / SECTOR; s++)
        if (memcard_read_sector(card, block * BLOCK_SECTORS + (int)s, file + s * SECTOR) != 0) return 0;
    return file[0] == 'S' && file[1] == 'C' && sum_of(file) == file[SUM_AT];
}

/* Header of a new file, as the game builds it (CARD.OVL 0x801206FC). */
static int new_header(uint8_t* file)
{
    uint32_t size = 0;
    uint8_t* ovl = NULL;
    memset(file, 0, HEAD_SIZE);
    if (psx_mod_read_disc_file("OVL3/CARD.OVL", NULL, 0, &size) && size > 0x800u &&
        (ovl = (uint8_t*)malloc(size)) != NULL &&
        psx_mod_read_disc_file("OVL3/CARD.OVL", ovl, size, &size)) {
        file[0] = 'S'; file[1] = 'C'; file[2] = 0x11; file[3] = 1;
        for (unsigned i = 0; i < 0x40u && ovl[0x6B8 + i]; i++)
            file[4 + i] = ovl[0x6B8 + i];              /* title (Shift-JIS) */
        memcpy(file + 0x60, ovl + 0x088, 0x20);        /* palette */
        memcpy(file + 0x80, ovl + 0x0C8, 0x80);        /* icon */
        free(ovl);
        return 1;
    }
    free(ovl);
    return 0;
}

static int write_file(int card, int block, int is_new, const uint8_t* file)
{
    const uint32_t bytes = is_new ? FILE_SIZE : SAVED_BYTES;
    uint8_t zero[SECTOR];
    memset(zero, 0, sizeof zero);
    for (uint32_t s = 0; s < bytes / SECTOR; s++)
        if (memcard_write_sector(card, block * BLOCK_SECTORS + (int)s,
                                 s < SAVED_BYTES / SECTOR ? file + s * SECTOR : zero) != 0) return 0;
    if (is_new) {
        uint8_t dir[SECTOR];
        memset(dir, 0, sizeof dir);
        dir[0] = 0x51u;                                /* first and only block */
        dir[5] = (uint8_t)(FILE_SIZE >> 8);
        dir[8] = dir[9] = 0xFFu;
        memcpy(dir + 10, k_name, sizeof k_name);
        for (unsigned i = 0; i < SECTOR - 1u; i++) dir[SECTOR - 1u] ^= dir[i];
        if (memcard_write_sector(card, block, dir) != 0) return 0;
    }
    memcard_flush(card);
    return memcard_last_flush_result(card) == 0;
}

static void tell_once(const char* text)
{
    if (s_told) return;
    s_told = 1;
    host_osd_push(text, 3600);
    sfex_logf("sfex: auto save: %s\n", text);
}

/* The progress from the backup (sfex_saves.cpp), if it is whole. */
static int read_backup(uint8_t* file)
{
    return sfex_saves_read_backup(file, SAVED_BYTES) &&
           file[0] == 'S' && file[1] == 'C' && sum_of(file) == file[SUM_AT];
}

static void save_if_needed(void);

/* On leaving the card screen: if the RAM changed and it is not what is in
 * slot 1, the player loaded slot 2. */
static void screen_closed(const uint8_t* before, const uint8_t* now)
{
    static uint8_t file[SAVED_BYTES];
    int block;
    if (same(before, now)) return;                    /* it loaded nothing (or it saved) */
    block = find_file(AUTO_CARD, NULL);
    if (block > 0 && read_file(AUTO_CARD, block, file) && same(now, file)) return;
    block = find_file(OTHER_CARD, NULL);
    if (block <= 0 || !read_file(OTHER_CARD, block, file)) return;
    s_linked = 0;
    s_other = s_told = 1;
    host_osd_push("Slot 2 loaded: auto save is off", 3600);
    sfex_logf("sfex: auto save: loaded by hand from slot 2, on hold\n");
}

static void vblank(void)
{
    static uint8_t before[SAVED_BYTES];
    if (psx_mod_feature_active("sfex.port", "unlock-all") || psx_netplay_active()) s_forced = 1;
    if (psx_netplay_active()) s_was_net = 1;
    if (!s_on || !sfex_replay_idle() || psx_netplay_active() || !psx_mod_game_started()) return;
    if (psx_mod_read_half(RAM_CARD_BUSY)) { s_settled = 0; s_in_screen = 1; return; }

    memcpy(before, s_now, sizeof before);
    gather(s_now);
    if (s_in_screen) { s_in_screen = 0; screen_closed(before, s_now); }
    if (!same(before, s_now)) { s_settled = 0; return; }
    if (s_settled < SETTLE) { s_settled++; return; }
    if (s_linked && s_have_kept && same(s_now, s_kept)) return;      /* nothing new */
    s_settled = 0;                                    /* no more than one check every half second */
    save_if_needed();
}

/* On closing (or restarting) the game: what changed and is not saved yet. It also
 * works while a fight is being recorded; while watching a replay the data is not
 * the player's. */
static void closing(void)
{
    if (!s_on || !s_linked || sfex_replay_playing() || psx_netplay_active() ||
        !psx_mod_game_started() || psx_mod_read_half(RAM_CARD_BUSY)) return;
    gather(s_now);
    if (!s_have_kept || !same(s_now, s_kept)) save_if_needed();
}

/* s_now -> card, if it differs from what is there. */
static void save_if_needed(void)
{
    static uint8_t file[SAVED_BYTES];
    const int card = AUTO_CARD;
    int room = 0, block = find_file(card, &room);
    const int dirty = psx_mod_read_byte(RAM_DIRTY) != 0;
    int is_new = 0;
    if (block > 0) {
        const int good = read_file(card, block, file);
        if (good && same(s_now, file)) {              /* already saved */
            s_linked = 1;
            s_other = 0;
        } else if (!s_linked && s_have_kept && same(s_now, s_kept)) {
            s_linked = 1;                             /* came back from a state with the same */
        }
        if (good && same(s_now, file)) {
            memcpy(s_kept, s_now, sizeof s_kept);
            s_have_kept = 1;
            return;
        }
        if (!s_linked || !good) {
            if (dirty) tell_once("Auto save could not start: the save file is not loaded");
            return;
        }
    } else {
        if (s_other || s_was_net || !dirty) return;                /* just started: nothing to save */
        if (block < 0 || !room) { tell_once("Auto save: no room, could not save"); return; }
        block = room;
        is_new = 1;
        if (!new_header(file)) { tell_once("Auto save: could not create the file"); return; }
    }

    uint8_t modes[4], unlocks[4];
    static uint8_t old[SAVED_BYTES];
    memcpy(old, file, sizeof old);
    memcpy(modes, is_new ? k_new_modes : file + FIELD_MODES, 4);
    memcpy(unlocks, is_new ? k_new_unlocks : file + FIELD_UNLOCKS, 4);
    memset(file + NAME_AT, ' ', NAME_SIZE);
    memcpy(file + NAME_AT, k_name, sizeof k_name - 1u);
    memcpy(file + DATA_AT, s_now + DATA_AT, DATA_END - DATA_AT);
    if (s_forced) {
        memcpy(file + FIELD_MODES, modes, 4);
        memcpy(file + FIELD_UNLOCKS, unlocks, 4);
        maniac_bits(file, is_new ? NULL : old);
    }
    memset(file + DATA_END, 0, SAVED_BYTES - DATA_END);
    file[SUM_AT] = sum_of(file);
    if (!write_file(card, block, is_new, file)) {
        tell_once("Auto save: could not save");
        return;
    }
    s_linked = 1;
    s_told = 0;
    memcpy(s_kept, s_now, sizeof s_kept);
    s_have_kept = 1;
    host_osd_push("Progress saved", 1400);
    sfex_logf("sfex: auto save: card %d, block %d%s\n", card + 1, block,
              is_new ? " (new file)" : "");
}

/* File -> RAM, the same as CARD.OVL 0x80125558 and the change mark at 0. */
static void scatter(const uint8_t* file)
{
    for (unsigned f = 0; f < sizeof k_fields / sizeof k_fields[0]; f++) {
        const int combos = k_fields[f].at == FIELD_INVERTED;
        for (uint32_t i = 0; i < k_fields[f].bytes; i++) {
            const uint8_t v = file[k_fields[f].at + i];
            psx_mod_write_byte(k_fields[f].ram + i, combos ? (uint8_t)~v : v);
            if (combos) psx_mod_write_byte(RAM_COMBOS + i, v);
        }
    }
    psx_mod_write_byte(RAM_DIRTY, 0);
}

static void use_file(const uint8_t* file)
{
    scatter(file);
    gather(s_kept);
    s_have_kept = s_linked = 1;
}

/* Online both sides have to start the same: nothing is loaded there. */
static void boot_load_entry(struct CPUState* cpu, uint32_t address)
{
    static uint8_t file[SAVED_BYTES];
    (void)address;
    if (!s_on || s_booted) return;
    for (uint32_t i = 0; i < sizeof k_boot_file; i++)
        if (psx_mod_read_byte(cpu->gpr[4] + i) != (uint8_t)k_boot_file[i]) return;
    s_booted = 1;
    if (!sfex_replay_idle() || psx_netplay_active()) return;
    const int card = AUTO_CARD, block = find_file(card, NULL);
    if (block > 0 && read_file(card, block, file)) {
        use_file(file);
        if (!sfex_saves_backup()) sfex_logf("sfex: backup: could not be written\n");
        host_osd_push(sfex_saves_note()[0] ? sfex_saves_note() : "Progress loaded",
                      sfex_saves_note()[0] ? 3600 : 1400);
        sfex_logf("sfex: auto load: card %d, block %d\n", card + 1, block);
        return;
    }
    if (block <= 0) {
        if (sfex_saves_note()[0]) host_osd_push(sfex_saves_note(), 3600);
        sfex_logf("sfex: auto load: there is no saved file\n");
    } else if (read_backup(file) && write_file(card, block, 1, file)) {
        use_file(file);
        host_osd_push("Save data was damaged: backup restored", 3600);
        sfex_logf("sfex: auto load: recovered from the backup\n");
    } else {
        host_osd_push("Save data is damaged, it was not loaded", 3600);
    }
}

/* State loaded: its records may be from another moment. */
static void state_loaded(void)
{
    s_linked = s_settled = s_other = s_in_screen = 0;
    if (sfex_restart_state_loaded()) s_booted = s_have_kept = s_told = s_was_net = 0;    /* Restart game: it loads by itself again */
}

static void activate(void)
{
    s_on = 1;
    s_linked = s_settled = s_told = s_have_kept = s_forced = s_booted = s_other = s_in_screen = 0;
    psx_mod_set_closing_callback(closing);
}
static void reset(void) { s_on = 0; }

void sfex_autosave_register(void)
{
    static const char* const id = "sfex.auto-save";
    psx_mod_register_activation_plugin(id, activate);
    psx_mod_register_session_reset_plugin(id, reset);
    psx_mod_register_savestate_plugin(id, state_loaded);
    psx_mod_register_host_vblank_plugin(id, vblank);
    if (!psx_mod_register_function_entry_plugin(id, FN_LOAD_FILE, boot_load_entry))
        sfex_logf("sfex: auto load: could not be registered\n");
}
