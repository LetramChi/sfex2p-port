/* sfex_heap.h - the game's effects memory (0x800AC000-0x800D0000).
 *
 * Fights use all of it: each effect asks the game's allocator for its area
 * (0x801449C0; frees 0x801449F0). It is a double list of blocks with a 16-byte
 * header: previous, next, used, bytes. Before each fight, round,
 * etc. the game empties it (0x801446EC). It is the same area where it loads files,
 * so in a savestate it looks unused: it is not. Whatever the port puts there
 * has to be a block of the list. */
#ifndef SFEX_HEAP_H
#define SFEX_HEAP_H
#include <stdint.h>

#include "sfex_game.h"

#define SFEX_HEAP_INIT   0x801446ECu     /* empty it (game.toml mod_function_entry_funcs) */
#define SFEX_HEAP_ALLOC  0x801449C0u     /* a0 bytes -> address or 0 */
#define SFEX_HEAP_FREE   0x801449F0u     /* a0 address */
#define SFEX_HEAP_ROOT   0x801E4D38u
#define SFEX_HEAP_LOW    0x800AC000u
#define SFEX_HEAP_HIGH   0x800D0000u

/* The port's cells: 0x8002B400-0x8002C000 lies between the stage's data and
 * P1's overlay and is zero in all the savestates. */
#define SFEX_CELL_CLONES     0x8002BFF0u   /* mark: this fight has clones */
#define SFEX_CELL_BLOCK      0x8002BFE0u   /* the clones' block */
#define SFEX_CELL_OWNER      0x8002BFE4u
#define SFEX_CELL_RAYS       0x8002BFECu   /* 1 = the clones also throw their bolt */
#define SFEX_CELL_STAGE      0x8002BFE8u   /* the Practice stage's code is in place */

/* Free bytes in total. */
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

/* Reserves exactly [data, data + bytes) if it falls inside a free block
 * (leaves free what is before and after). data and bytes multiples of 16. */
static inline int sfex_heap_reserve_at(uint32_t data, uint32_t bytes)
{
    uint32_t node = psx_mod_read_word(SFEX_HEAP_ROOT);
    for (int i = 0; i < 256; i++) {
        if (node < SFEX_HEAP_LOW || node >= SFEX_HEAP_HIGH || (node & 3u)) return 0;
        const uint32_t next = psx_mod_read_word(node + 4u);
        const uint32_t start = node + 0x10u, size = psx_mod_read_word(node + 12u);
        if (data >= start + 0x20u && data + bytes + 0x20u <= start + size) {
            if (psx_mod_read_word(node + 8u)) return 0;         /* taken */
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
