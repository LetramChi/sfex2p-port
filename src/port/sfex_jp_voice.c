/* sfex2p-port: Tiger Genocide de Sagat (voz y nombre) como en la version
 * japonesa.
 *
 * En su super (OVL/PL16_1.OVL y copias, archivo +0x3D8C) JP pide el sonido 7
 * del personaje ("Tiger Genocide!") y US el 4 ("Tiger"). Es la unica
 * instruccion distinta del overlay: `addiu $a2, $zero, 7` contra `4`. La
 * grabacion (PLSND/P16S.PAC) y la tabla de sonidos son iguales en los dos
 * discos, asi que no hace falta nada del japones.
 *
 * El overlay se carga y se reescribe en cada pelea; en vez de tocarlo, se
 * cambia el argumento al entrar a la funcion de sonido del ejecutable
 * (0x801B6488: a0 personaje, a1 lado, a2 sonido) cuando la llamada viene de
 * ese punto. game.toml: mod_function_entry_funcs.
 *
 * Nombre: US escribe "Tiger Cyclone" donde JP dice "Tiger Genocide" (lista de
 * movimientos y pruebas). Se cambia en RAM cuando el archivo esta cargado,
 * comparando antes el texto completo. */
#include <stdint.h>
#include <string.h>

#include "cpu_state.h"
#include "mod_plugins.h"
#include "sfex_log.h"
#include "sfex_replay.h"

#define US_VOICE      0x801B6488u
#define RET_P1        0x0002FDA4u     /* retorno en el overlay de P1 (fisica) */
#define RET_P2        0x0006FDA4u     /* idem P2 */
#define WORD_VOICE_4  0x24060004u     /* addiu $a2, $zero, 4, en ra - 0x18 */
#define WORD_BEFORE   0x860301E0u     /* lh $v1, 0x1E0($s0), en ra - 0x28 */
#define VOICE_TIGER           4u
#define VOICE_TIGER_GENOCIDE  7u

static int s_logged;

static void voice_entry(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    const uint32_t ra = cpu->gpr[31] & 0x1FFFFFFFu;
    if ((ra != RET_P1 && ra != RET_P2) || (cpu->gpr[6] & 0xFFu) != VOICE_TIGER)
        return;
    /* En esa direccion hay otro codigo con otros personajes. */
    const uint32_t at = ra | 0x80000000u;
    if (psx_mod_read_word(at - 0x18u) != WORD_VOICE_4 ||
        psx_mod_read_word(at - 0x28u) != WORD_BEFORE)
        return;
    cpu->gpr[6] = VOICE_TIGER_GENOCIDE;
    if (!s_logged) {
        s_logged = 1;
        sfex_logf("sfex: voz de Sagat: Tiger Genocide (P%d)\n", ra == RET_P1 ? 1 : 2);
    }
}

/* Mismo largo: el nombre nuevo tiene una letra mas y usa un espacio. */
static const struct { uint32_t address; const char* us; const char* jp; } k_names[] = {
    { 0x80112DC4u, "Tiger Cyclone ", "Tiger Genocide" },              /* ARCADE.OVL */
    { 0x80128550u, "Tiger Cyclone ", "Tiger Genocide" },              /* QUES_DAT.PAC */
    { 0x8005FD24u, "Tiger Cyclone ", "Tiger Genocide" },              /* QUESDAT1.PAC */
    { 0x8005FAFAu, " Tiger Raid > Tiger Cyclone", "Tiger Raid > Tiger Genocide" },
    { 0x8009FD24u, "Tiger Cyclone ", "Tiger Genocide" },              /* QUESDAT2.PAC */
    { 0x8009FAFAu, " Tiger Raid > Tiger Cyclone", "Tiger Raid > Tiger Genocide" },
};

static void names_vblank(void)
{
    /* Una repeticion compara la RAM: no se toca mientras se graba o se ve. */
    if (!sfex_replay_idle()) return;
    for (unsigned i = 0; i < sizeof k_names / sizeof k_names[0]; i++) {
        const size_t n = strlen(k_names[i].us);
        size_t k = 0;
        while (k < n && psx_mod_read_byte(k_names[i].address + (uint32_t)k) == (uint8_t)k_names[i].us[k]) k++;
        if (k == n)
            psx_mod_host_write_ram(k_names[i].address, (const uint8_t*)k_names[i].jp, (uint32_t)n);
    }
}

static void voice_activate(void)
{
    s_logged = 0;
}

void sfex_jp_voice_register(void)
{
    psx_mod_register_activation_plugin("sfex.jp-voice", voice_activate);
    psx_mod_register_vblank_plugin("sfex.jp-voice", names_vblank);
    if (!psx_mod_register_function_entry_plugin("sfex.jp-voice", US_VOICE, voice_entry))
        sfex_logf("sfex: voz de Sagat: no se pudo enganchar\n");
}
