/* sfex2p-port: guardado y carga automaticos, como en un juego de PC.
 *
 * La version japonesa guarda sola los datos del sistema (records, opciones,
 * lo desbloqueado) al volver al menu o al titulo; en la US quitaron la opcion
 * y esas dos llamadas, y tambien la carga al arrancar (el codigo sigue en
 * 0x801B9544, pero el estado 4 lo salta). Quedan el guardado y la carga a mano
 * y el formato (docs/US_VS_JP.md).
 *
 * El port no repite la pantalla del juego: arma el mismo bloque leyendo la RAM
 * y lo escribe directo en la tarjeta (archivo BASLUS-01105SYSTEM), cuando los
 * datos cambiaron y llevan un momento quietos.
 *
 * Al arrancar hace lo mismo al reves: cuando el juego ya puso sus valores de
 * partida nueva y pide PL2/BAS.PAC (0x801B94E8, una vez por arranque), copia el
 * archivo a la RAM igual que la carga del juego (CARD.OVL 0x80125558), sin
 * pantalla ni preguntas. Un paso despues el juego aplica mono / estereo.
 *
 * "Tarjeta" es la que arma sfex_saves.cpp en memoria: en el disco el progreso
 * es saves/progress.mcs. Al cargar bien se copia a progress.mcs.bak (uno solo:
 * como estaba al empezar la sesion); si despues aparece danado, se recupera de
 * ahi. Al cerrar el juego guarda lo que falte.
 *
 * Para no pisar un progreso bueno, solo guarda si lo que hay en RAM viene de
 * esa tarjeta: hasta que RAM y archivo no coinciden una vez (la carga del
 * arranque, o cargar / guardar a mano) no se toca. Cargar un estado
 * trae records de otro momento, asi que ahi se vuelve a pedir lo mismo.
 *
 * Lo automatico es siempre la ranura 1. La 2 es solo a mano, desde el juego: si
 * el jugador carga el progreso de la 2, el guardado automatico se detiene (si
 * no, lo escribiria encima del de la 1) hasta que cargue o guarde en la 1, o
 * vuelva a abrir el juego. */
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

#define RAM_DIRTY      0x801EEB10u   /* el juego lo pone en 1 con cada cambio */
#define RAM_CARD_BUSY  0x801EEC98u   /* pantalla de la tarjeta abierta */

/* Archivo: cabecera de 0x200 (titulo, icono), nombre, datos y verificacion. */
#define FILE_SIZE      0x2000u
#define HEAD_SIZE      0x0200u
#define NAME_AT        0x0200u
#define NAME_SIZE      0x001Au
#define DATA_AT        0x021Au
#define DATA_END       0x085Cu
#define SUM_AT         0x085Eu        /* XOR de 0x200..0x85D */
#define SAVED_BYTES    0x0880u        /* hasta el sector de la verificacion */
#define SECTOR         128u
#define BLOCK_SECTORS  64
#define AUTO_CARD      0             /* ranura 1 */
#define OTHER_CARD     1
static const char k_name[] = "BASLUS-01105SYSTEM";

#define FN_LOAD_FILE   0x80145A7Cu   /* a0 = ruta, a1 = destino */
#define RAM_COMBOS     0x801F4ED0u   /* FIELD_INVERTED, aca sin negar */
static const char k_boot_file[] = "PL2/BAS.PAC";

#define SETTLE         30             /* cuadros quietos antes de escribir */

/* CARD.OVL 0x801251D4: que copia y adonde. */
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
#define FIELD_INVERTED 0x272u         /* se guarda negado */
#define FIELD_CURSOR   0x25Eu         /* cambia solo al elegir personaje: no cuenta */

/* "Everything unlocked" (sfex_port.c) fuerza estos en RAM: no son progreso
 * ganado, asi que no se comparan y se guarda lo que ya tenia el archivo. */
#define FIELD_MANIAC   0x2A2u         /* 24 x 2 bytes: solo el bit 0 de cada uno */
#define FIELD_MODES    0x848u         /* MANIAC MODE, SAMPLE DATA... */
#define FIELD_UNLOCKS  0x850u
static const uint8_t k_new_modes[4]   = { 0x00, 0x00, 0x00, 0x00 };   /* juego nuevo */
static const uint8_t k_new_unlocks[4] = { 0x7E, 0xF7, 0xE3, 0x03 };

static int s_on;
static int s_forced;                  /* la opcion estuvo puesta en esta sesion */
static int s_was_net;                 /* hubo una partida en red: el progreso en memoria es del anfitrion */
static int s_linked;                  /* RAM y tarjeta coincidieron */
static int s_booted;                  /* ya paso la carga del arranque */
static int s_settled, s_told;
static uint8_t s_now[SAVED_BYTES];    /* lo ultimo leido */
static uint8_t s_kept[SAVED_BYTES];   /* lo ultimo leido estando enlazado */
static int s_have_kept;
static int s_in_screen;               /* la pantalla de la tarjeta estaba abierta */
static int s_other;                   /* en RAM esta el progreso de la ranura 2 */

/* Copia de la RAM en el formato del archivo (0x21A..0x85B). */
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

/* Copia sin los bits de MANIAC MODE que fuerza la opcion. */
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

/* Compara solo los campos (los huecos del archivo no dicen nada). */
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

/* Bloque (1..15) del archivo, 0 = no esta, -1 = no hay tarjeta. */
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

/* Cabecera de un archivo nuevo, como la arma el juego (CARD.OVL 0x801206FC). */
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
            file[4 + i] = ovl[0x6B8 + i];              /* titulo (Shift-JIS) */
        memcpy(file + 0x60, ovl + 0x088, 0x20);        /* paleta */
        memcpy(file + 0x80, ovl + 0x0C8, 0x80);        /* icono */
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
        dir[0] = 0x51u;                                /* primer y unico bloque */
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
    sfex_logf("sfex: guardado automatico: %s\n", text);
}

/* El progreso del respaldo (sfex_saves.cpp), si esta entero. */
static int read_backup(uint8_t* file)
{
    return sfex_saves_read_backup(file, SAVED_BYTES) &&
           file[0] == 'S' && file[1] == 'C' && sum_of(file) == file[SUM_AT];
}

static void save_if_needed(void);

/* Al salir de la pantalla de la tarjeta: si la RAM cambio y no es lo de la
 * ranura 1, el jugador cargo la 2. */
static void screen_closed(const uint8_t* before, const uint8_t* now)
{
    static uint8_t file[SAVED_BYTES];
    int block;
    if (same(before, now)) return;                    /* no cargo nada (o guardo) */
    block = find_file(AUTO_CARD, NULL);
    if (block > 0 && read_file(AUTO_CARD, block, file) && same(now, file)) return;
    block = find_file(OTHER_CARD, NULL);
    if (block <= 0 || !read_file(OTHER_CARD, block, file)) return;
    s_linked = 0;
    s_other = s_told = 1;
    host_osd_push("Slot 2 loaded: auto save is off", 3600);
    sfex_logf("sfex: guardado automatico: cargado a mano de la ranura 2, en pausa\n");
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
    if (s_linked && s_have_kept && same(s_now, s_kept)) return;      /* nada nuevo */
    s_settled = 0;                                    /* no mas de una revision cada medio segundo */
    save_if_needed();
}

/* Al cerrar (o reiniciar) el juego: lo que cambio y todavia no se guardo. Vale
 * tambien mientras se graba una pelea; viendo una repeticion los datos no son
 * del jugador. */
static void closing(void)
{
    if (!s_on || !s_linked || sfex_replay_playing() || psx_netplay_active() ||
        !psx_mod_game_started() || psx_mod_read_half(RAM_CARD_BUSY)) return;
    gather(s_now);
    if (!s_have_kept || !same(s_now, s_kept)) save_if_needed();
}

/* s_now -> tarjeta, si es distinto a lo que hay. */
static void save_if_needed(void)
{
    static uint8_t file[SAVED_BYTES];
    const int card = AUTO_CARD;
    int room = 0, block = find_file(card, &room);
    const int dirty = psx_mod_read_byte(RAM_DIRTY) != 0;
    int is_new = 0;
    if (block > 0) {
        const int good = read_file(card, block, file);
        if (good && same(s_now, file)) {              /* ya esta guardado */
            s_linked = 1;
            s_other = 0;
        } else if (!s_linked && s_have_kept && same(s_now, s_kept)) {
            s_linked = 1;                             /* volvio de un estado con lo mismo */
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
        if (s_other || s_was_net || !dirty) return;                /* recien arrancado: nada que guardar */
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
    sfex_logf("sfex: guardado automatico: tarjeta %d, bloque %d%s\n", card + 1, block,
              is_new ? " (archivo nuevo)" : "");
}

/* Archivo -> RAM, lo mismo que CARD.OVL 0x80125558 y la marca de cambios en 0. */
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

/* En red los dos lados tienen que partir iguales: ahi no se carga nada. */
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
        if (!sfex_saves_backup()) sfex_logf("sfex: respaldo: no se pudo escribir\n");
        host_osd_push(sfex_saves_note()[0] ? sfex_saves_note() : "Progress loaded",
                      sfex_saves_note()[0] ? 3600 : 1400);
        sfex_logf("sfex: carga automatica: tarjeta %d, bloque %d\n", card + 1, block);
        return;
    }
    if (block <= 0) {
        if (sfex_saves_note()[0]) host_osd_push(sfex_saves_note(), 3600);
        sfex_logf("sfex: carga automatica: no hay archivo guardado\n");
    } else if (read_backup(file) && write_file(card, block, 1, file)) {
        use_file(file);
        host_osd_push("Save data was damaged: backup restored", 3600);
        sfex_logf("sfex: carga automatica: recuperado del respaldo\n");
    } else {
        host_osd_push("Save data is damaged, it was not loaded", 3600);
    }
}

/* Estado cargado: sus records pueden ser de otro momento. */
static void state_loaded(void)
{
    s_linked = s_settled = s_other = s_in_screen = 0;
    if (sfex_restart_state_loaded()) s_booted = s_have_kept = s_told = s_was_net = 0;    /* Restart game: vuelve a cargar solo */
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
        sfex_logf("sfex: carga automatica: no se pudo registrar\n");
}
