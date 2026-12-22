/* sfex_heap.h - memoria de efectos del juego (0x800AC000-0x800D0000).
 *
 * Las peleas la usan entera: cada efecto pide su area al asignador del juego
 * (0x801449C0; libera 0x801449F0). Es una lista doble de bloques con cabecera
 * de 16 bytes: anterior, siguiente, usado, bytes. Antes de cada pelea, round,
 * etc. el juego la vacia (0x801446EC). Es la misma zona donde carga archivos,
 * asi que en un savestate parece sin uso: no lo esta. Lo que el port ponga ahi
 * tiene que ser un bloque de la lista. */
#ifndef SFEX_HEAP_H
#define SFEX_HEAP_H
#include <stdint.h>

#include "mod_plugins.h"

#define SFEX_HEAP_INIT   0x801446ECu     /* vaciar (game.toml mod_function_entry_funcs) */
#define SFEX_HEAP_ALLOC  0x801449C0u     /* a0 bytes -> direccion o 0 */
#define SFEX_HEAP_FREE   0x801449F0u     /* a0 direccion */
#define SFEX_HEAP_ROOT   0x801E4D38u
#define SFEX_HEAP_LOW    0x800AC000u
#define SFEX_HEAP_HIGH   0x800D0000u

/* Celdas del port: 0x8002B400-0x8002C000 queda entre los datos del escenario y
 * el overlay de P1 y esta en cero en todos los savestates. */
#define SFEX_CELL_CLONES     0x8002BFF0u   /* marca: esta pelea va con clones */
#define SFEX_CELL_BLOCK      0x8002BFE0u   /* bloque de los clones */
#define SFEX_CELL_OWNER      0x8002BFE4u
#define SFEX_CELL_RAYS       0x8002BFECu   /* 1 = los clones tambien lanzan su rayo */
#define SFEX_CELL_STAGE      0x8002BFE8u   /* codigo del escenario de Practice puesto */

/* Bytes libres en total. */
static inline uint32_t sfex_heap_free_bytes(void)
{
    uint32_t node = psx_mod_read_word(SFEX_HEAP_ROOT), sum = 0;
    for (int i = 0; i < 256; i++) {
        if (node < SFEX_HEAP_LOW || node >= SFEX_HEAP_HIGH || (node & 3u)) break;
        if (!psx_mod_read_word(node + 8u)) sum += psx_mod_read_word(node + 12u);
        node = psx_mod_read_word(node + 4u);
    }
    return sum;
}

/* Reserva exactamente [data, data + bytes) si cae dentro de un bloque libre
 * (deja libre lo de antes y lo de despues). data y bytes multiplos de 16. */
static inline int sfex_heap_reserve_at(uint32_t data, uint32_t bytes)
{
    uint32_t node = psx_mod_read_word(SFEX_HEAP_ROOT);
    for (int i = 0; i < 256; i++) {
        if (node < SFEX_HEAP_LOW || node >= SFEX_HEAP_HIGH || (node & 3u)) return 0;
        const uint32_t next = psx_mod_read_word(node + 4u);
        const uint32_t start = node + 0x10u, size = psx_mod_read_word(node + 12u);
        if (data >= start + 0x20u && data + bytes + 0x20u <= start + size) {
            if (psx_mod_read_word(node + 8u)) return 0;         /* ocupado */
            const uint32_t mine = data - 0x10u, rest = data + bytes;
            psx_mod_write_word(rest, mine);
            psx_mod_write_word(rest + 4u, next);
            psx_mod_write_word(rest + 8u, 0u);
            psx_mod_write_word(rest + 12u, start + size - (rest + 0x10u));
            psx_mod_write_word(mine, node);
            psx_mod_write_word(mine + 4u, rest);
            psx_mod_write_word(mine + 8u, 1u);
            psx_mod_write_word(mine + 12u, bytes);
            if (next) psx_mod_write_word(next, rest);
            psx_mod_write_word(node + 4u, mine);
            psx_mod_write_word(node + 12u, mine - start);
            return 1;
        }
        node = next;
    }
    return 0;
}
#endif
