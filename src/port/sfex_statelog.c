/* sfex_statelog.c - frame by frame log of both players' state,
 * to investigate the frame meter (docs/RAM_MAP.md). It is only turned on with
 * the environment variable SFEX_STATE_LOG=1 (a file forgotten next to the exe left it
 * writing in every fight, and from a USB drive that slows it down); it writes sfex_state_log.bin next
 * to the exe and only during fights.
 *
 * Format (little endian):
 *   header:  "SFXL", u32 version (1), u32 n_regions, and per region
 *            u32 address, u32 length
 *   frame:   u32 frame, u16 pad P1, u16 pad P2, u16 n_changes,
 *            n_changes x (u16 offset, u8 value)
 *   The offset runs over the concatenated regions; the first frame has everything. */
#include "sfex_log.h"
#include "sfex_statelog.h"

#include "sfex_game.h"
#include "sfex_sdl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Region { uint32_t addr, len; } Region;
static const Region k_regions[] = {
    { 0x801E7FD0u, 0x30F8u },   /* structures of P1 and P2 (0x187C each) */
    { 0x801E6660u, 0x40u },     /* round, time, rounds won */
    { 0x801F43A0u, 0x20u },     /* health bars of the scoreboard */
    /* added to look for the end of the demo (ranking): global
     * variables around scene, mode, module and scoreboard */
    { 0x801DDE00u, 0x200u },    /* scene 0x801DDEBD */
    { 0x801E6000u, 0x660u },    /* before round/time; module 0x801E6670 is in the one above */
    { 0x801EEA00u, 0x200u },    /* mode 0x801EEAB0 */
    { 0x801F0000u, 0x43A0u },   /* globals up to the scoreboard */
    { 0x801F43C0u, 0xE40u },    /* rest of the scoreboard and ranking 0x801F5298 */
    /* added to look for the button table BUTTON CONFIG edits from
     * the pause (0x801F54A0 does not change): menu cursor 0x801EB0CC and what
     * follows the starting table */
    { 0x801EB0C8u, 0x400u },
    { 0x801F5200u, 0x800u },
};
#define N_REGIONS (sizeof(k_regions) / sizeof(k_regions[0]))
#define TOTAL_LEN (0x30F8u + 0x40u + 0x20u + 0x200u + 0x660u + 0x200u + 0x43A0u + 0xE40u + \
                   0x400u + 0x800u)

static int s_checked, s_on;
static FILE* s_f;
static uint8_t s_prev[TOTAL_LEN], s_cur[TOTAL_LEN];
static int s_have_prev;
static uint32_t s_frame;
static uint8_t s_buf[6 + TOTAL_LEN * 3 + 16];

static void put16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t* p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }

static int open_log(void)
{
    const char* base = SDL_GetBasePath();
    char path[1024];
    snprintf(path, sizeof(path), "%ssfex_state_log.bin", base ? base : "");
    s_f = fopen(path, "wb");
    if (!s_f) {
        sfex_logf("sfex: could not create %s\n", path);
        return 0;
    }
    uint8_t h[12 + N_REGIONS * 8];
    memcpy(h, "SFXL", 4);
    put32(h + 4, 1);
    put32(h + 8, (uint32_t)N_REGIONS);
    for (unsigned i = 0; i < N_REGIONS; i++) {
        put32(h + 12 + i * 8, k_regions[i].addr);
        put32(h + 16 + i * 8, k_regions[i].len);
    }
    fwrite(h, 1, sizeof(h), s_f);
    sfex_logf("sfex: logging state to %s\n", path);
    return 1;
}

void sfex_statelog_frame(int in_fight, uint16_t pad1, uint16_t pad2)
{
    if (!s_checked) {
        s_checked = 1;
        const char* e = getenv("SFEX_STATE_LOG");
        s_on = e && e[0] && strcmp(e, "0") != 0;
        if (s_on) s_on = open_log();
    }
    if (!s_on) return;
    s_frame++;
    if (!in_fight) { s_have_prev = 0; return; }

    uint32_t o = 0;
    for (unsigned r = 0; r < N_REGIONS; r++)
        for (uint32_t i = 0; i < k_regions[r].len; i += 4) {
            uint32_t w = psx_mod_read_word(k_regions[r].addr + i);
            memcpy(s_cur + o, &w, 4);          /* host little endian */
            o += 4;
        }

    uint8_t* p = s_buf + 10;
    uint16_t n = 0;
    for (uint32_t i = 0; i < TOTAL_LEN; i++) {
        if (s_have_prev && s_cur[i] == s_prev[i]) continue;
        put16(p, (uint16_t)i);
        p[2] = s_cur[i];
        p += 3;
        n++;
    }
    put32(s_buf, s_frame);
    put16(s_buf + 4, pad1);
    put16(s_buf + 6, pad2);
    put16(s_buf + 8, n);
    fwrite(s_buf, 1, (size_t)(p - s_buf), s_f);
    memcpy(s_prev, s_cur, TOTAL_LEN);
    s_have_prev = 1;
    if ((s_frame % 60u) == 0) fflush(s_f);
}

uint32_t sfex_statelog_current(void) { return s_on ? s_frame : 0u; }

