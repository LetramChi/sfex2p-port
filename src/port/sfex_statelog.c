/* sfex_statelog.c - registro cuadro a cuadro del estado de ambos jugadores,
 * para investigar el medidor de cuadros (docs/RAM_MAP.md). Solo se activa con
 * la variable de entorno SFEX_STATE_LOG=1; escribe sfex_state_log.bin junto
 * al exe y solo durante las peleas.
 *
 * Formato (little endian):
 *   cabecera: "SFXL", u32 version (1), u32 n_regiones, y por region
 *             u32 direccion, u32 largo
 *   cuadro:   u32 cuadro, u16 pad P1, u16 pad P2, u16 n_cambios,
 *             n_cambios x (u16 offset, u8 valor)
 *   El offset recorre las regiones concatenadas; el primer cuadro trae todo. */
#include "sfex_log.h"
#include "sfex_statelog.h"

#include "mod_plugins.h"
#include "psx_sdl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Region { uint32_t addr, len; } Region;
static const Region k_regions[] = {
    { 0x801E7FD0u, 0x30F8u },   /* estructuras de P1 y P2 (0x187C cada una) */
    { 0x801E6660u, 0x40u },     /* round, tiempo, rounds ganados */
    { 0x801F43A0u, 0x20u },     /* barras de vida del marcador */
    /* agregadas para buscar el fin de la demostracion (ranking): variables
     * globales alrededor de escena, modo, modulo y marcador */
    { 0x801DDE00u, 0x200u },    /* escena 0x801DDEBD */
    { 0x801E6000u, 0x660u },    /* antes de round/tiempo; modulo 0x801E6670 queda en la de arriba */
    { 0x801EEA00u, 0x200u },    /* modo 0x801EEAB0 */
    { 0x801F0000u, 0x43A0u },   /* globales hasta el marcador */
    { 0x801F43C0u, 0xE40u },    /* resto del marcador y ranking 0x801F5298 */
    /* agregadas para buscar la tabla de botones que edita BUTTON CONFIG desde
     * la pausa (0x801F54A0 no cambia): cursor del menu 0x801EB0CC y lo que
     * sigue a la tabla de arranque */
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

/* Archivo vacio "sfex_state_log.on" junto al ejecutable: activa el registro
 * sin variable de entorno (que no llega si el juego se abre con doble clic). */
static int marker_present(void)
{
    const char* base = SDL_GetBasePath();
    char path[1024];
    snprintf(path, sizeof(path), "%ssfex_state_log.on", base ? base : "");
#if !defined(PSX_SDL3)
    if (base) SDL_free((void*)base);
#endif
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static int open_log(void)
{
    const char* base = SDL_GetBasePath();
    char path[1024];
    snprintf(path, sizeof(path), "%ssfex_state_log.bin", base ? base : "");
#if !defined(PSX_SDL3)
    if (base) SDL_free((void*)base);
#endif
    s_f = fopen(path, "wb");
    if (!s_f) {
        sfex_logf("sfex: no se pudo crear %s\n", path);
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
    sfex_logf("sfex: registrando estado en %s\n", path);
    return 1;
}

void sfex_statelog_frame(int in_fight, uint16_t pad1, uint16_t pad2)
{
    if (!s_checked) {
        s_checked = 1;
        const char* e = getenv("SFEX_STATE_LOG");
        s_on = e && e[0] && strcmp(e, "0") != 0;
        if (!s_on) s_on = marker_present();   /* sfex_state_log.on junto al exe */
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

void sfex_statelog_close(void)
{
    if (s_f) { fclose(s_f); s_f = NULL; }
    s_on = 0;
}
