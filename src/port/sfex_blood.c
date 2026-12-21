/* sfex2p-port: sangre como en la version japonesa.
 *
 * Comparando SLUS-01105 con SLPS-02508 (docs/US_VS_JP.md): la version
 * americana dejo vacias las dos funciones que crean el efecto de sangre
 * (objeto de tipo 7 del juego; su manejador sigue en US, pero pinta verde) y, en la
 * funcion que reacciona a un golpe, cambio "golpe de tipo 3 = sangre" por la
 * chispa normal:
 *
 *   JP 0x8019E658: if (hit[7] == 3) sangre(jugador, x, y, z, h)
 *                  else if (!(hit[0xC] & 8)) chispa(jugador)
 *   US 0x8019DE80: if (hit[7] == 3 || !(hit[0xC] & 8)) chispa(jugador)
 *
 * Con la opcion encendida el port devuelve el comportamiento japones:
 *  - reemplaza la chispa (0x801789D8) cuando la llama esa funcion de golpe
 *    ($ra = 0x8019DEAC) con un golpe de tipo 3, y crea la sangre como la
 *    funcion japonesa 0x80167108;
 *  - reemplaza el cuerpo vacio de 0x801669A4 (en JP 0x801670A8), que siguen
 *    llamando los overlays de Blanka y Vulcano Rosso.
 *  - devuelve el rojo: el manejador (US 0x801669BC, JP 0x8016719C) es igual
 *    en las dos salvo que US guarda el 0xA0 del color en el verde y no en el
 *    rojo, en tres lugares. Se corrige justo despues de escribirlo, con
 *    ganchos de instruccion ([recompiler] mod_instruction_sites).
 * Los dos primeros puntos estan en game.toml [recompiler] mod_function_entry_funcs.
 * El objeto se pide al asignador del juego (0x801442C0, en JP 0x8014428C).
 * Hayate sangra con sus golpes de tipo 3; las llamadas propias que US quito
 * de su overlay quedan pendientes. */
#include <stdint.h>
#include <string.h>

#include "cpu_state.h"
#include "mod_plugins.h"
#include "sfex_log.h"

#define US_SPARK        0x801789D8u   /* chispa del golpe */
#define US_HIT_RET      0x8019DEACu   /* retorno de esa llamada en la funcion de golpe */
#define US_BLOOD_SMALL  0x801669A4u   /* JP 0x801670A8, vacia en US */
#define US_ALLOC        0x801442C0u   /* objeto del juego por tipo */
#define OBJ_KIND_BLOOD  7u

#define REG_A0 4
#define REG_A1 5
#define REG_A2 6
#define REG_S1 17
#define REG_RA 31

static int s_on;
static int s_replay_off;   /* repeticion grabada sin sangre: no crearla */

/* La sangre gasta numeros al azar del juego (0x801C0D58), asi que una
 * repeticion solo sigue igual con la misma opcion con que se grabo.
 * sfex_replay.c la anota en el nombre y avisa aqui al reproducir. */
int sfex_blood_active(void) { return s_on; }
void sfex_blood_replay(int without_blood) { s_replay_off = without_blood; }
static uint32_t s_spawned;

static uint32_t phys(uint32_t a) { return a & 0x1FFFFFFFu; }

/* Pide un objeto de tipo 7; devuelve su direccion y la de su area de trabajo
 * (obj+0xB8), o 0 si no hay lugar (el juego hace lo mismo: no aparece). */
static uint32_t alloc_blood(struct CPUState* cpu, uint32_t* work)
{
    uint32_t obj = psx_mod_call_guest(cpu, US_ALLOC, cpu->gpr[REG_RA],
                                      OBJ_KIND_BLOOD, 0, 0, 0);
    if (!obj) return 0;
    *work = psx_mod_read_word(obj + 0xB8u);
    return obj;
}

/* JP 0x80167108(jugador, x, y, z, h): sangre del golpe de tipo 3. */
static void blood_from_hit(struct CPUState* cpu, uint32_t player)
{
    const int32_t x = (int16_t)psx_mod_read_half(player + 0x162Cu);
    const int32_t y = (int16_t)psx_mod_read_half(player + 0x162Eu);
    const int32_t z = (int16_t)psx_mod_read_half(player + 0x1630u);
    const uint16_t h = psx_mod_read_half(player + 0x4Au);
    uint32_t work = 0;
    const uint32_t obj = alloc_blood(cpu, &work);
    if (!obj || !work) return;
    psx_mod_write_byte(obj + 3u, 1);
    psx_mod_write_half(obj + 8u, 1);
    psx_mod_write_half(obj + 0xAu, 1);
    psx_mod_write_word(work + 0x000u, player);
    psx_mod_write_word(work + 0x20Cu, (uint32_t)x);
    psx_mod_write_word(work + 0x210u, (uint32_t)y);
    psx_mod_write_word(work + 0x214u, (uint32_t)z);
    psx_mod_write_half(work + 0x220u, 0);
    psx_mod_write_half(work + 0x21Cu, 0);
    psx_mod_write_half(work + 0x21Eu, h);
    if (s_spawned++ == 0)
        sfex_logf("sfex: sangre: primer efecto (golpe de tipo 3)\n");
}

static int spark_replacement(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    if (!s_on || s_replay_off || phys(cpu->gpr[REG_RA]) != phys(US_HIT_RET))
        return 0;
    const uint32_t hit = cpu->gpr[REG_S1];
    if (psx_mod_read_byte(hit + 7u) != 3)
        return 0;                       /* golpe normal: la chispa de siempre */
    blood_from_hit(cpu, cpu->gpr[REG_A0]);
    return 1;                           /* en JP el golpe de tipo 3 no lleva chispa */
}

/* JP 0x801670A8(dueno, variante, duracion). */
static int blood_small_replacement(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    if (!s_on || s_replay_off)
        return 0;                       /* el cuerpo americano: no hace nada */
    const uint32_t owner = cpu->gpr[REG_A0];
    const uint8_t variant = (uint8_t)cpu->gpr[REG_A1];
    const uint16_t frames = (uint16_t)cpu->gpr[REG_A2];
    uint32_t work = 0;
    const uint32_t obj = alloc_blood(cpu, &work);
    if (obj && work) {
        psx_mod_write_byte(obj + 3u, variant);
        psx_mod_write_half(obj + 8u, frames);
        psx_mod_write_half(obj + 0xAu, 0);
        psx_mod_write_word(work, owner);
        if (s_spawned++ == 0)
            sfex_logf("sfex: sangre: primer efecto (variante %u)\n", variant);
    }
    return 1;
}

/* Color de un poligono: +4 rojo, +5 verde, +6 azul (el azul ya va en 0). */
static void paint_red(uint32_t prim)
{
    psx_mod_write_byte(prim + 4u, 0xA0);
    psx_mod_write_byte(prim + 5u, 0);
}

/* 0x80166BC4 sb zero,6(v1): color inicial, $v1 = poligono. */
static void color_init_hook(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    if (s_on) paint_red(cpu->gpr[3]);
}

/* 0x801670E4 sb zero,6(v0): color al reponer una gota, $v0 = $s2 + 0x16C;
 * el otro poligono del par (doble buffer) es $s2 + 0xCC. */
static void color_drop_hook(struct CPUState* cpu, uint32_t address)
{
    (void)address;
    if (!s_on) return;
    paint_red(cpu->gpr[2]);
    paint_red(cpu->gpr[2] - 0x16Cu + 0xCCu);
}

static void blood_activate(void)
{
    s_on = 1;
    s_spawned = 0;
    const int a = psx_mod_set_function_replacement(US_SPARK, spark_replacement);
    const int b = psx_mod_set_function_replacement(US_BLOOD_SMALL, blood_small_replacement);
    sfex_logf("sfex: sangre (version japonesa)%s\n", a && b ? "" : " -- no se pudo enganchar");
}

static void blood_reset(void)
{
    s_on = 0;
}

void sfex_blood_register(void)
{
    psx_mod_register_activation_plugin("sfex.blood", blood_activate);
    psx_mod_register_session_reset_plugin("sfex.blood", blood_reset);
    if (!psx_mod_register_instruction_plugin("sfex.blood", 0x80166BC4u, 0xA0600006u, color_init_hook) ||
        !psx_mod_register_instruction_plugin("sfex.blood", 0x801670E4u, 0xA0400006u, color_drop_hook))
        sfex_logf("sfex: sangre: no se pudo registrar el color rojo\n");
}
