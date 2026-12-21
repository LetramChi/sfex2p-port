/* sfex2p-port: elegir el escenario de Practice.
 *
 * El juego (US y JP) pone siempre el fondo negro (escenario 0x18) si el modo
 * es 5: ARCADE.OVL 0x80102640. Ademas, en Practice:
 *  - carga QUES.OVL en 0x80118000, donde en las peleas va el codigo del
 *    escenario (OVL3/STxx.OVL: lo que se mueve; 9 escenarios lo tienen);
 *  - al dibujar (0x8010AC40) se salta el decorado (0x801377D0) y ese codigo
 *    (0x80140CF8), y solo dibuja el piso (0x80135E1C).
 *
 * Con la opcion:
 *  1. Al preparar la pelea se cambia el escenario antes de que alguien lo use
 *     (entrada a 0x80147EF4, primera funcion que lo lee).
 *  2. Al final de la carga (entrada a 0x80135B04) se pone el codigo del
 *     escenario en 0x800B8000, reubicado. Es el buffer donde el juego carga
 *     archivos antes de repartirlos; en las peleas no lo toca nadie (medido en
 *     34 savestates: sigue ahi lo ultimo que se cargo). El desplazamiento es
 *     de 0x60000 justos, asi que solo cambia la mitad alta de las direcciones.
 *  3. Al dibujar el piso de Practice se dibujan antes el decorado y ese
 *     codigo, en el mismo orden que en una pelea.
 *
 * El paso 3 se decide solo con la RAM (modo, escenario y codigo presentes):
 * una repeticion de Practice se ve con el escenario con que se grabo, sea cual
 * sea la opcion. Detalle y pruebas en docs/US_VS_JP.md.
 * game.toml: mod_function_entry_funcs. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cpu_state.h"
#include "mod_plugins.h"
#include "replay_session.h"
#include "sfex_log.h"

#define RAM_MODE        0x801EEAB0u
#define MODE_PRACTICE   5u
#define RAM_STAGE       0x801E6678u
#define STAGE_PRACTICE  0x18u
#define STAGE_JP        0x0Au
#define RAM_DRAW_FLAGS  0x801E6070u
#define DRAW_NO_CODE    0x800u        /* como en 0x80140CF8 */

#define FN_LIGHTS       0x80147EF4u   /* luces del escenario */
#define RET_LIGHTS      0x001027B8u   /* desde ARCADE.OVL, al preparar la pelea */
#define FN_LOADED       0x80135B04u   /* lo ultimo de la carga (0x801B9FC0) */
#define RET_LOADED      0x001BA274u
#define FN_FLOOR        0x80135E1Cu
#define RET_FLOOR       0x0010AC70u   /* desde el cuadro de ARCADE.OVL */
#define FN_BACKDROP     0x801377D0u

#define CODE_GAME       0x00118000u   /* fisica: donde lo espera el juego */
#define CODE_PORT       0x000B8000u   /* fisica: donde lo pone el port */
#define CODE_SPAN       0x00007000u   /* codigo y variables (usan hasta 0x4E6C) */
#define CODE_MODEL      0x000BF000u   /* NEZUMI.NMD (el juego: 0x8011F000) */
#define CODE_SHIFT      (CODE_GAME - CODE_PORT)

#define REG_RA 31
#define KSEG0(a) ((a) | 0x80000000u)

/* Numero del carrusel de Director (1..19) -> escenario. */
static const uint8_t k_stage[19] = {
    0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A,
    0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x16,
};

enum { PICK_ORIGINAL = 0, PICK_RANDOM = -1 };
static int s_pick;                    /* 0, -1 o 1..19 */
static uint32_t s_rand;

extern int sfex_jp_stage_active(void);    /* sfex_jp_stage.c */

/* Archivo con el codigo del escenario (tabla del juego en 0x801D9468). */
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
    default:   return NULL;           /* sin nada animado */
    }
}

static int from(const struct CPUState* cpu, uint32_t ret)
{
    return (cpu->gpr[REG_RA] & 0x1FFFFFFFu) == ret;
}

static int practice(void) { return psx_mod_read_byte(RAM_MODE) == MODE_PRACTICE; }

/* 1. Elegir. */
static void lights_entry(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    if (s_pick == PICK_ORIGINAL || !from(cpu, RET_LIGHTS) || !practice()) return;
    if (psx_mod_read_byte(RAM_STAGE) != STAGE_PRACTICE) return;
    if (replay_session_state() == REPLAY_PLAYING) return;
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
    /* Sin la opcion japonesa el juego cambia el 0x0A por el 1 al cargar. */
    if (stage == STAGE_JP && !sfex_jp_stage_active()) stage = 0x01;
    psx_mod_write_byte(RAM_STAGE, stage);
    sfex_logf("sfex: Practice: escenario %d (0x%02X)\n", n, stage);
}

/* 2. Codigo del escenario, reubicado palabra por palabra: direcciones
 * absolutas, saltos y la mitad alta de los `lui`. */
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

static void loaded_entry(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    if (!from(cpu, RET_LOADED) || !practice()) return;
    const uint8_t stage = psx_mod_read_byte(RAM_STAGE);
    if (stage == STAGE_PRACTICE) return;
    /* Sin rastros del anterior: el paso 3 mira si hay codigo. */
    psx_mod_write_word(KSEG0(CODE_PORT), 0);
    psx_mod_write_word(KSEG0(CODE_PORT + 4u), 0);
    const char* path = code_file(stage);
    if (!path) return;
    uint32_t size = 0, model_size = 0;
    uint8_t* code = read_disc(path, CODE_SPAN / 2u, &size);
    uint8_t* model = NULL;
    if (code && stage == 0x08)
        model = read_disc("PLNMD/NEZUMI.NMD", 0x1000u, &model_size);
    if (!code || (stage == 0x08 && !model)) {
        sfex_logf("sfex: Practice: no se pudo leer %s; el escenario va sin animar\n", path);
        free(code);
        return;
    }
    for (uint32_t i = 0; i < CODE_SPAN; i += 4u) {
        uint32_t w = 0;
        if (i < size) {
            memcpy(&w, code + i, 4);
            w = relocate(w);
            psx_mod_write_code_word(KSEG0(CODE_PORT + i), w);
        } else {
            psx_mod_write_word(KSEG0(CODE_PORT + i), 0);    /* sus variables */
        }
    }
    if (model) psx_mod_host_write_ram(KSEG0(CODE_MODEL), model, model_size);
    free(code);
    free(model);
}

/* 3. Dibujar. */
static void floor_entry(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    if (!from(cpu, RET_FLOOR) || !practice()) return;
    const uint8_t stage = psx_mod_read_byte(RAM_STAGE);
    if (stage == STAGE_PRACTICE) return;
    const uint32_t ra = cpu->gpr[REG_RA];
    psx_mod_call_guest(cpu, FN_BACKDROP, ra, 0, 0, 0, 0);
    if (!code_file(stage) || (psx_mod_read_word(RAM_DRAW_FLAGS) & DRAW_NO_CODE)) return;
    const uint32_t vars = psx_mod_read_word(KSEG0(CODE_PORT));
    const uint32_t draw = psx_mod_read_word(KSEG0(CODE_PORT + 4u));
    if (vars < KSEG0(CODE_PORT) || vars >= KSEG0(CODE_PORT + CODE_SPAN) ||
        draw < KSEG0(CODE_PORT) || draw >= KSEG0(CODE_PORT + CODE_SPAN) || (draw & 3u))
        return;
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

/* Desde el menu F10: vale la proxima vez que se entra a Practice. */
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
        !psx_mod_register_function_entry_plugin(id, FN_LOADED, loaded_entry) ||
        !psx_mod_register_function_entry_plugin(id, FN_FLOOR, floor_entry))
        sfex_logf("sfex: escenario de Practice: no se pudo enganchar\n");
}
