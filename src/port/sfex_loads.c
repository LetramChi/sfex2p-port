/* sfex2p-port: sin pantallas de carga.
 *
 * El juego lee todos sus archivos con una sola funcion, LoadFile(ruta, destino)
 * en 0x80145A7C: corta la musica del CD, pide el archivo y duerme un cuadro
 * tras otro hasta que la tarea del CD (0x80144F98, una vez por cuadro) pasa por
 * todos los estados del lector y vuelve a 0.
 *
 * Con esta opcion la tarea encuentra el pedido (estado 1), el port copia el
 * archivo entero a la RAM y deja el estado en 0: cada archivo cuesta un cuadro
 * y el resto del juego (memoria, sonido, texturas, hilos) sigue siendo suyo.
 * El juego ya espera a la GPU y a la SPU antes de reusar el buffer.
 *
 * No se usa en red ni mientras se graba o se ve una repeticion: cambia cuantos
 * cuadros dura una carga, y ahi tiene que durar lo mismo siempre. En esos casos
 * (o si algo no calza) lee el lector, como antes. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cpu_state.h"
#include "host_overlay.h"
#include "mod_plugins.h"
#include "psx_netplay.h"
#include "sfex_log.h"
#include "sfex_replay.h"

#define FN_LOAD_FILE   0x80145A7Cu   /* a0 = ruta ("PL/P00X.PAC"), a1 = destino */
#define FN_CD_TASK     0x80144F98u
#define FN_SEARCH_FILE 0x801CAB38u   /* CdSearchFile(CdlFILE*, "\\PL\\P00X.PAC;1") */
#define CD_STATE       0x801D0E2Cu   /* 0 libre, 1 archivo pedido, 2..6 leyendo, 9.. musica */
#define CD_FILE        0x801E4D50u   /* CdlFILE: min, seg, sector (BCD), pista; tamano */
#define CD_DEST        0x801E4D68u
#define CD_VOLUME      0x801E4D70u   /* volumen de la musica: 0..0x80 */

#define STATE_REQUEST  1u
#define STATE_FADE     0x0Bu         /* baja 6 por cuadro hasta 0 y pausa el CD */
#define FADE_EXTRA     18u           /* con los 6 del juego: 6 cuadros en vez de 22 */

#define TEXT_LOADING   0x801D0464u   /* "NOW LOADING" */
#define TEXT_WAIT      0x801D0470u   /* "PLEASE WAIT" */
#define TEXT_BOOT      0x801CF3D4u   /* "PLEASE WAIT ..." al arrancar */

/* Los tres bloques que se mueven (letra "b"): cuatro dibujos por turno. */
static const struct { uint32_t address; const char* text; } k_blocks[4] = {
    { 0x801CE0C4u, "bbb" }, { 0x801CE0C0u, ".bb" }, { 0x801CE0BCu, "..b" }, { 0x801CE0B8u, "..." },
};
/* Recuadro detras del aviso: resta 8 al fondo durante 30 cuadros (uno por
 * buffer; el color va en los tres bytes desde +4). Con 0 no se nota. */
#define BOX            0x801E4C70u
#define BOX_SIZE       0x10u

/* Aviso en pantalla (0 = no): el juego deja de dibujar, copia lo que se ve de
 * un buffer al otro y alterna los dos. Esa copia no siempre queda igual a la
 * imagen (se nota en el marco de la pantalla VS): mientras tanto se deja en la
 * ventana la ultima imagen buena. */
#define NOTICE         0x801F4F18u
#define HOLD_TAIL      3             /* cuadros de mas, hasta que haya imagen nueva */
#define HOLD_MAX       180u          /* tope: una carga lenta no congela la ventana */

#define SECTOR         2048u
#define MAX_FILE       0x100000u

static char     s_path[64];
static uint32_t s_dest;
static int      s_waiting;           /* LoadFile en curso */
static uint32_t s_files, s_frames, s_quiet;   /* para el registro */
static int      s_slow_told;
static uint32_t s_held;              /* cuadros seguidos con el aviso */

static int allowed(void) { return !psx_netplay_active() && sfex_replay_idle(); }

static void load_file_entry(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    uint32_t a = cpu->gpr[4];
    unsigned n = 0;
    s_waiting = 0;
    if (!allowed()) return;
    while (n + 1 < sizeof s_path) {
        const uint8_t c = psx_mod_read_byte(a + n);
        if (!c) break;
        s_path[n++] = (char)c;
    }
    s_path[n] = 0;
    s_dest = cpu->gpr[5];
    s_waiting = n > 0;
}

static uint32_t bcd(uint8_t v) { return (v >> 4) * 10u + (v & 15u); }

/* El archivo pedido, si es el mismo que el juego ya ubico en el disco. */
static int deliver(void)
{
    uint32_t lba = 0, size = 0;
    if (!psx_mod_disc_file_extent(s_path, &lba, &size)) return 0;
    const uint32_t want = (bcd(psx_mod_read_byte(CD_FILE)) * 60u + bcd(psx_mod_read_byte(CD_FILE + 1u))) * 75u +
                          bcd(psx_mod_read_byte(CD_FILE + 2u)) - 150u;
    if (!size || size > MAX_FILE || lba != want || size != psx_mod_read_word(CD_FILE + 4u) ||
        s_dest != psx_mod_read_word(CD_DEST) || (s_dest & 3u))
        return 0;
    /* El lector entrega sectores enteros; el resto del ultimo va en cero. */
    const uint32_t whole = (size + SECTOR - 1u) / SECTOR * SECTOR;
    uint8_t* data = (uint8_t*)calloc(1, whole);
    if (!data) return 0;
    const int ok = psx_mod_read_disc_file(s_path, data, whole, &size) &&
                   psx_mod_dma_write_ram(s_dest, data, whole, (int)lba);
    free(data);
    return ok;
}

static void cd_task_entry(struct CPUState* cpu, uint32_t address)
{
    (void)cpu; (void)address;
    if (!s_waiting) return;
    if (!allowed()) { s_waiting = 0; return; }
    const uint32_t state = psx_mod_read_word(CD_STATE);
    if (state == STATE_FADE) {
        const uint32_t v = psx_mod_read_word(CD_VOLUME);
        if (v && v <= 0x80u) psx_mod_write_word(CD_VOLUME, v > FADE_EXTRA ? v - FADE_EXTRA : 1u);
        return;
    }
    if (state != STATE_REQUEST) return;
    s_waiting = 0;
    if (deliver()) {
        psx_mod_write_word(CD_STATE, 0);
        s_files++;
        s_quiet = 0;
    } else if (!s_slow_told) {
        s_slow_told = 1;
        sfex_logf("sfex: carga: %s se lee del lector\n", s_path);
    }
}

/* Al arrancar el juego busca 116 archivos en el disco, carpeta por carpeta
 * (0x801455D8): eso es la pantalla PLEASE WAIT ... Aqui responde el port. */
static uint8_t to_bcd(uint32_t v) { return (uint8_t)(v / 10u << 4 | v % 10u); }

static int search_replacement(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    char path[64];
    const uint32_t out = cpu->gpr[4], name = cpu->gpr[5];
    unsigned n = 0, base = 0;
    uint32_t lba = 0, size = 0;
    if (!allowed() || psx_mod_read_byte(name) != '\\') return 0;
    for (;;) {
        const uint8_t c = psx_mod_read_byte(name + 1u + n);
        if (!c || c == ';') break;
        if (n + 1 >= sizeof path) return 0;
        path[n++] = c == '\\' ? '/' : (char)c;
        if (c == '\\') base = n;
    }
    path[n] = 0;
    /* Si no esta, que conteste el juego (y reintente, como siempre). */
    if (n == base || n - base > 13u || !psx_mod_disc_file_extent(path, &lba, &size)) return 0;
    lba += 150u;
    uint8_t file[24] = { to_bcd(lba / 4500u), to_bcd(lba / 75u % 60u), to_bcd(lba % 75u), 0,
                         (uint8_t)size, (uint8_t)(size >> 8), (uint8_t)(size >> 16), (uint8_t)(size >> 24) };
    memcpy(file + 8, path + base, n - base);
    memcpy(file + 8 + (n - base), ";1", 2);
    if (!psx_mod_host_write_ram(out, file, sizeof file)) return 0;
    cpu->gpr[2] = out;
    return 1;
}

/* El aviso alcanzaria a verse unos cuadros: queda la ultima imagen, limpia. */
static void blank(uint32_t address, const char* text)
{
    for (uint32_t i = 0; text[i]; i++)
        if (psx_mod_read_byte(address + i) != (uint8_t)text[i]) return;
    psx_mod_write_byte(address, 0);
}

static void vblank(void)
{
    if (!allowed()) return;
    if (!psx_mod_read_byte(NOTICE)) s_held = 0;
    else if (s_held < HOLD_MAX) {
        s_held++;
        psx_host_hold_image(HOLD_TAIL);
    }
    blank(TEXT_LOADING, "NOW LOADING");
    blank(TEXT_WAIT, "PLEASE WAIT");
    blank(TEXT_BOOT, "PLEASE WAIT ...");
    for (unsigned i = 0; i < 4; i++) blank(k_blocks[i].address, k_blocks[i].text);
    for (uint32_t box = BOX; box < BOX + 2u * BOX_SIZE; box += BOX_SIZE)
        if (psx_mod_read_word(box + 4u) == 0x62080808u) psx_mod_write_word(box + 4u, 0x62000000u);
    if (!s_files) return;
    s_frames++;
    if (++s_quiet >= 30u) {
        sfex_logf("sfex: carga: %u archivos en %u cuadros\n", s_files, s_frames - s_quiet + 1u);
        s_files = s_frames = s_quiet = 0;
    }
}

/* Un estado puede traer una carga a medias: la termina el lector. */
static void state_loaded(void) { s_waiting = 0; psx_host_hold_image(0); }

static void activate(void)
{
    s_waiting = s_slow_told = 0;
    s_files = s_frames = s_quiet = 0;
    if (!psx_mod_set_function_replacement(FN_SEARCH_FILE, search_replacement))
        sfex_logf("sfex: carga: no se pudo reemplazar la busqueda de archivos\n");
}

void sfex_loads_register(void)
{
    static const char* const id = "sfex.no-loading";
    psx_mod_register_activation_plugin(id, activate);
    psx_mod_register_savestate_plugin(id, state_loaded);
    psx_mod_register_vblank_plugin(id, vblank);
    if (!psx_mod_register_function_entry_plugin(id, FN_LOAD_FILE, load_file_entry) ||
        !psx_mod_register_function_entry_plugin(id, FN_CD_TASK, cd_task_entry))
        sfex_logf("sfex: carga: no se pudo enganchar\n");
}
