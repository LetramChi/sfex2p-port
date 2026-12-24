/* sfex2p-port: los guardados de Director, 7 por ranura, sin el limite de la tarjeta.
 *
 * Cada uno ocupa 5 bloques y una tarjeta tiene 15: con el progreso (1) solo
 * caben 2, y el juego dice "not enough MEMORY CARD blocks". Aca viven fuera de
 * la tarjeta: el juego los abre por nombre ("bu00:BASLUS-01105DATA3") con las
 * funciones de archivo de la BIOS, y el port responde por ella con
 * saves/director1..7.mcs (ranura 2, "bu10:": director8..14.mcs). En la tarjeta queda solo el progreso, asi que la
 * cuenta de espacio del juego (0x80121B70, menos de 11 bloques usados) siempre
 * da; y no se espera la velocidad de la tarjeta.
 *
 * Las llamadas del juego son inmediatas: preguntar si existe (firstfile con el
 * nombre exacto; con "*" cuenta los bloques usados y eso queda en la BIOS),
 * abrir, posicionar, leer 0x9E00 bytes o escribir 0xA000, y cerrar. Los saltos a la BIOS
 * estan en cada overlay que las usa (misma tanda, distinta base); write esta
 * en el ejecutable. En red y viendo una repeticion responde el nucleo (sfex_kernel.c). */
#include <stdint.h>
#include <string.h>

#include "cpu_state.h"
#include "mod_plugins.h"
#include "psx_netplay.h"
#include "sfex_log.h"
#include "sfex_replay.h"
#include "sfex_saves.h"
#include "sfex_wide.h"

#define FN_WRITE   0x801C18A8u
#define JR_T2      0x01400008u
#define VECTOR_B0  0x240A00B0u           /* li $t2, 0xB0 */
#define LI_T1      0x24090000u           /* li $t1, numero */

/* open de cada overlay; lseek +0x10, read +0x20, close +0x30, firstfile +0x60
 * (la de la biblioteca, que antes de llamar a la BIOS le cambia una funcion). */
static const uint32_t k_open[] = {
    0x8012597Cu,   /* CARD.OVL    base 0x80120000 */
    0x80116280u,   /* RECORD.OVL  base 0x80100000 (Director) */
    0x800B4230u,   /* BONUSLD.OVL base 0x800AC800 */
    0x80041F5Cu,   /* PL1F_1.OVL  base 0x8002C000 */
    0x80081F5Cu,   /* PL1F_2.OVL  base 0x8006C000 */
};
enum { OP_OPEN = 0x32, OP_LSEEK, OP_READ, OP_CLOSE = 0x36 };

#define PREFIX       5u                  /* "bu00:" */
#define NAME_MAX_LEN 20
#define O_CREATE     0x200u
#define FD_FIRST     0x70u               /* la BIOS usa 0..15 */
#define FDS          4u
static struct { int used, slot; char id[NAME_MAX_LEN + 1]; uint32_t pos; } s_fd[FDS];
static int s_on;

static int usable(void)
{
    return s_on && !psx_netplay_active() && !sfex_replay_playing() && sfex_saves_bound();
}
/* La direccion es de un overlay: lo que hay cargado tiene que ser el salto. */
static int is_jump(uint32_t address, uint32_t op)
{
    return psx_mod_read_word(address) == VECTOR_B0 && psx_mod_read_word(address + 4u) == JR_T2 &&
           psx_mod_read_word(address + 8u) == (LI_T1 | op);
}
static void answer(struct CPUState* cpu, int32_t value)
{
    cpu->gpr[2] = (uint32_t)value;
    psx_mod_finish_function(cpu);
}
static int fd_of(uint32_t fd)
{
    return fd >= FD_FIRST && fd < FD_FIRST + FDS && s_fd[fd - FD_FIRST].used ? (int)(fd - FD_FIRST) : -1;
}

/* "bu00:BASLUS-01105DATA3" -> id, si es uno de los de aca. */
static int direct_path(uint32_t path, int* slot, char id[NAME_MAX_LEN + 1])
{
    const uint8_t digit = psx_mod_read_byte(path + 2u);
    if (psx_mod_read_byte(path) != 'b' || psx_mod_read_byte(path + 1u) != 'u' ||
        (digit != '0' && digit != '1') || psx_mod_read_byte(path + 3u) != '0' ||
        psx_mod_read_byte(path + 4u) != ':') return 0;
    *slot = digit == '1';
    for (uint32_t i = 0; i <= NAME_MAX_LEN; i++) {
        id[i] = (char)psx_mod_read_byte(path + PREFIX + i);
        if (!id[i]) return sfex_saves_is_direct(*slot, id);   /* el progreso sigue en la tarjeta */
    }
    return 0;
}

/* struct DIRENTRY* firstfile(char* nombre, struct DIRENTRY* salida) */
static void first_entry(struct CPUState* cpu, uint32_t address)
{
    char id[NAME_MAX_LEN + 1];
    int slot;
    const uint32_t out = cpu->gpr[5];
    if (!usable() || psx_mod_read_word(address) != 0x27BDFFD8u ||
        psx_mod_read_word(address + 4u) != 0xAFB20018u ||
        psx_mod_read_word(address + 8u) != 0x00809021u) return;
    if (!direct_path(cpu->gpr[4], &slot, id)) return;
    sfex_wide_clear_combo();                           /* ya no es la pelea */
    const uint32_t size = sfex_saves_size(slot, id);
    if (!size) { answer(cpu, 0); return; }
    for (uint32_t i = 0; i < 0x28u; i++) psx_mod_write_byte(out + i, 0);
    for (uint32_t i = 0; id[i]; i++) psx_mod_write_byte(out + i, (uint8_t)id[i]);
    psx_mod_write_word(out + 0x14u, 0x50u);            /* en uso */
    psx_mod_write_word(out + 0x18u, size);
    answer(cpu, (int32_t)out);
}

static void open_entry(struct CPUState* cpu, uint32_t address)
{
    char id[NAME_MAX_LEN + 1];
    int slot;
    const uint32_t flags = cpu->gpr[5];
    if (!usable() || !is_jump(address, OP_OPEN) || !direct_path(cpu->gpr[4], &slot, id)) return;
    if (flags & O_CREATE) {                          /* bloques en la mitad alta */
        if (!sfex_saves_create(slot, id, flags >> 16)) {
            sfex_logf("sfex: director: no se pudo crear %s (ranura %d)\n", id, slot + 1);
            answer(cpu, -1);
            return;
        }
    } else if (!sfex_saves_size(slot, id)) {
        answer(cpu, -1);
        return;
    }
    for (uint32_t f = 0; f < FDS; f++) {
        if (s_fd[f].used) continue;
        s_fd[f].used = 1;
        s_fd[f].slot = slot;
        s_fd[f].pos = 0;
        memcpy(s_fd[f].id, id, sizeof id);
        answer(cpu, (int32_t)(FD_FIRST + f));
        return;
    }
    sfex_logf("sfex: director: sin manejadores libres\n");
    answer(cpu, -1);
}

static void lseek_entry(struct CPUState* cpu, uint32_t address)
{
    const int f = fd_of(cpu->gpr[4]);
    if (f < 0 || !is_jump(address, OP_LSEEK)) return;
    const uint32_t to = cpu->gpr[5] + (cpu->gpr[6] == 1u ? s_fd[f].pos : 0u);
    if (cpu->gpr[6] > 1u || to > sfex_saves_size(s_fd[f].slot, s_fd[f].id)) { answer(cpu, -1); return; }
    s_fd[f].pos = to;
    answer(cpu, (int32_t)to);
}

static void read_entry(struct CPUState* cpu, uint32_t address)
{
    const int f = fd_of(cpu->gpr[4]);
    if (f < 0 || !is_jump(address, OP_READ)) return;
    const uint8_t* data = sfex_saves_data(s_fd[f].slot, s_fd[f].id);
    const uint32_t size = sfex_saves_size(s_fd[f].slot, s_fd[f].id), to = cpu->gpr[5], bytes = cpu->gpr[6];
    if (!data || bytes > size || s_fd[f].pos > size - bytes) { answer(cpu, -1); return; }
    for (uint32_t i = 0; i < bytes; i++) psx_mod_write_byte(to + i, data[s_fd[f].pos + i]);
    s_fd[f].pos += bytes;
    answer(cpu, (int32_t)bytes);
}

/* Al disco aca mismo: si falla, el juego muestra su propio error. */
static void write_entry(struct CPUState* cpu, uint32_t address)
{
    static uint8_t buffer[15u * 8192u];
    const int f = fd_of(cpu->gpr[4]);
    (void)address;
    if (f < 0) return;
    const uint32_t from = cpu->gpr[5], bytes = cpu->gpr[6];
    if (bytes > sizeof buffer) { answer(cpu, -1); return; }
    for (uint32_t i = 0; i < bytes; i++) buffer[i] = psx_mod_read_byte(from + i);
    if (!sfex_saves_write(s_fd[f].slot, s_fd[f].id, s_fd[f].pos, buffer, bytes)) {
        sfex_logf("sfex: director: no se pudo guardar %s (ranura %d)\n", s_fd[f].id, s_fd[f].slot + 1);
        answer(cpu, -1);
        return;
    }
    s_fd[f].pos += bytes;
    sfex_logf("sfex: director: %s guardado, ranura %d (%u bytes)\n", s_fd[f].id, s_fd[f].slot + 1, (unsigned)bytes);
    answer(cpu, (int32_t)bytes);
}

static void close_entry(struct CPUState* cpu, uint32_t address)
{
    const int f = fd_of(cpu->gpr[4]);
    if (f < 0 || !is_jump(address, OP_CLOSE)) return;
    s_fd[f].used = 0;
    answer(cpu, (int32_t)cpu->gpr[4]);
}

static void activate(void)
{
    s_on = 1;
    memset(s_fd, 0, sizeof s_fd);
}
static void reset(void) { s_on = 0; memset(s_fd, 0, sizeof s_fd); }
static void state_loaded(void) { memset(s_fd, 0, sizeof s_fd); }

void sfex_director_register(void)
{
    static const char* const id = "sfex.director-saves";
    psx_mod_register_activation_plugin(id, activate);
    psx_mod_register_session_reset_plugin(id, reset);
    psx_mod_register_savestate_plugin(id, state_loaded);
    int ok = psx_mod_register_function_entry_plugin(id, FN_WRITE, write_entry);
    for (unsigned i = 0; i < sizeof k_open / sizeof k_open[0]; i++)
        ok = ok && psx_mod_register_function_entry_plugin(id, k_open[i], open_entry) &&
             psx_mod_register_function_entry_plugin(id, k_open[i] + 0x10u, lseek_entry) &&
             psx_mod_register_function_entry_plugin(id, k_open[i] + 0x20u, read_entry) &&
             psx_mod_register_function_entry_plugin(id, k_open[i] + 0x30u, close_entry) &&
             psx_mod_register_function_entry_plugin(id, k_open[i] + 0x60u, first_entry);
    if (ok) sfex_saves_direct(1);
    else sfex_logf("sfex: director: no se pudo enganchar; siguen en la tarjeta (caben 2)\n");
}
