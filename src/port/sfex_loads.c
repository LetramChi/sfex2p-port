/* sfex2p-port: sin pantallas de carga.
 *
 * Los archivos y la musica los entrega sfex_cd.c, sin lector. Aqui: ubicar un
 * archivo en el disco sin recorrerlo, y que los avisos de carga del juego, que
 * alcanzarian a verse un par de cuadros, no se vean.
 *
 * Todo esto vale tambien en red y en las repeticiones. La excepcion son las
 * grabadas antes de sfex_cd.c, que necesitan los tiempos del lector. */
#include <stdint.h>
#include <string.h>

#include "cpu_state.h"
#include "host_overlay.h"
#include "mod_plugins.h"
#include "psx_netplay.h"
#include "sfex_cd.h"
#include "sfex_loads.h"
#include "sfex_log.h"

#define FN_SEARCH_FILE 0x801CAB38u   /* CdSearchFile(CdlFILE*, "\\PL\\P00X.PAC;1") */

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

static uint32_t s_held;              /* cuadros seguidos con el aviso */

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
    if (!sfex_cd_native() || psx_mod_read_byte(name) != '\\') return 0;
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
    if (out == SFEX_CD_FILE) sfex_cd_mark();         /* el nombre es su lugar */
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

/* Desde la rutina del CD, una vez por cuadro del juego: asi vale en red. */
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
    if (psx_netplay_active() || !sfex_cd_native()) return;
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
        sfex_logf("sfex: carga: no se pudo reemplazar la busqueda de archivos\n");
}

void sfex_loads_register(void)
{
    static const char* const id = "sfex.no-loading";
    psx_mod_register_activation_plugin(id, activate);
    psx_mod_register_savestate_plugin(id, state_loaded);
    psx_mod_register_vblank_plugin(id, vblank);
}
