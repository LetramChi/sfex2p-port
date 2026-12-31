/* sfex2p-port: no loading screens.
 *
 * The files and the music are delivered by sfex_cd.c, without a reader. Here: locating a
 * file on the disc without going through it, and keeping the game's loading messages, which
 * would be seen for a couple of frames, from being seen.
 *
 * All this also works online and in replays. The exception is those
 * recorded before sfex_cd.c, which need the reader's timing. */
#include <stdint.h>
#include <string.h>

#include "sfex_cpu.h"
#include "sfex_overlay.h"
#include "sfex_game.h"
#include "sfex_cd.h"
#include "sfex_loads.h"
#include "sfex_log.h"

#define FN_SEARCH_FILE 0x801CAB38u   /* CdSearchFile(CdlFILE*, "\\PL\\P00X.PAC;1") */

#define TEXT_LOADING   0x801D0464u   /* "NOW LOADING" */
#define TEXT_WAIT      0x801D0470u   /* "PLEASE WAIT" */
#define TEXT_BOOT      0x801CF3D4u   /* "PLEASE WAIT ..." at start */

/* The three blocks that move (letter "b"): four drawings per turn. */
static const struct { uint32_t address; const char* text; } k_blocks[4] = {
    { 0x801CE0C4u, "bbb" }, { 0x801CE0C0u, ".bb" }, { 0x801CE0BCu, "..b" }, { 0x801CE0B8u, "..." },
};
/* Box behind the message: subtracts 8 from the background for 30 frames (one per
 * buffer; the color goes in the three bytes from +4). With 0 it is not noticeable. */
#define BOX            0x801E4C70u
#define BOX_SIZE       0x10u

/* Message on screen (0 = no): the game stops drawing, copies what is seen from
 * one buffer to the other and alternates both. That copy is not always the same as the
 * picture (it shows in the frame of the VS screen): meanwhile the last good
 * picture is left in the window. */
#define NOTICE         0x801F4F18u
#define HOLD_TAIL      3             /* extra frames, until there is a new picture */
#define HOLD_MAX       180u          /* limit: a slow load does not freeze the window */

static uint32_t s_held;              /* frames in a row with the message */

/* At start the game looks for 116 files on the disc, folder by folder
 * (0x801455D8): that is the PLEASE WAIT ... screen. Here the port answers. */
static uint8_t to_bcd(uint32_t v) { return (uint8_t)(v / 10u << 4 | v % 10u); }

static int search_replacement(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    char path[64];
    const uint32_t out = cpu->gpr[4], name = cpu->gpr[5];
    unsigned n = 0, base = 0;
    uint32_t lba = 0, size = 0;
    if (psx_mod_read_byte(name) != '\\') return 0;
    for (;;) {
        const uint8_t c = psx_mod_read_byte(name + 1u + n);
        if (!c || c == ';') break;
        if (n + 1 >= sizeof path) return 0;
        path[n++] = c == '\\' ? '/' : (char)c;
        if (c == '\\') base = n;
    }
    path[n] = 0;
    /* If it is not there, let the game answer (and try again, as always). */
    if (n == base || n - base > 13u || !psx_mod_disc_file_extent(path, &lba, &size)) return 0;
    lba += 150u;
    uint8_t file[24] = { to_bcd(lba / 4500u), to_bcd(lba / 75u % 60u), to_bcd(lba % 75u), 0,
                         (uint8_t)size, (uint8_t)(size >> 8), (uint8_t)(size >> 16), (uint8_t)(size >> 24) };
    memcpy(file + 8, path + base, n - base);
    memcpy(file + 8 + (n - base), ";1", 2);
    if (!psx_mod_host_write_ram(out, file, sizeof file)) return 0;
    if (out == SFEX_CD_FILE) sfex_cd_mark();         /* the name is its place */
    cpu->gpr[2] = out;
    return 1;
}

/* The message would be seen for a few frames: the last picture stays, clean. */
static void blank(uint32_t address, const char* text)
{
    for (uint32_t i = 0; text[i]; i++)
        if (psx_mod_read_byte(address + i) != (uint8_t)text[i]) return;
    psx_mod_write_byte(address, 0);
}

/* From the CD routine, once per frame of the game: that way it works online. */
void sfex_loads_clean(void)
{
    blank(TEXT_LOADING, "NOW LOADING");
    blank(TEXT_WAIT, "PLEASE WAIT");
    blank(TEXT_BOOT, "PLEASE WAIT ...");
    for (unsigned i = 0; i < 4; i++) blank(k_blocks[i].address, k_blocks[i].text);
    for (uint32_t box = BOX; box < BOX + 2u * BOX_SIZE; box += BOX_SIZE)
        if (psx_mod_read_word(box + 4u) == 0x62080808u) psx_mod_write_word(box + 4u, 0x62000000u);
}

static void vblank(void)
{
    if (psx_netplay_active()) return;
    if (!psx_mod_read_byte(NOTICE)) s_held = 0;
    else if (s_held < HOLD_MAX) {
        s_held++;
        psx_host_hold_image(HOLD_TAIL);
    }
}

static void state_loaded(void) { psx_host_hold_image(0); }

static void activate(void)
{
    sfex_cd_activate();
    if (!psx_mod_set_function_replacement(FN_SEARCH_FILE, search_replacement))
        sfex_logf("sfex: load: the file search could not be replaced\n");
}

void sfex_loads_register(void)
{
    static const char* const id = "sfex.no-loading";
    psx_mod_register_activation_plugin(id, activate);
    psx_mod_register_savestate_plugin(id, state_loaded);
    psx_mod_register_host_vblank_plugin(id, vblank);
}
