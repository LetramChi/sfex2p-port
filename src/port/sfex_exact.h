/* sfex2p-port: exact positions and depths (the PGXP option; sfex_exact.c). */
#ifndef SFEX_EXACT_H
#define SFEX_EXACT_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* The menu's two options; with either on, the vertices are followed. */
extern int sfex_exact_geometry, sfex_exact_perspective, sfex_exact_on;
void sfex_exact_set(int geometry, int perspective);
void sfex_exact_forget(void);                   /* a state was loaded */

/* sfex_gte.c: a projected vertex. `word` is what the game sees: Y and X, 16 bits each. */
typedef struct SfexExactIn {
    int64_t mac[3], x16, y16;                   /* before dividing; and after, with the chip's table */
    int32_t shift, ir1, ir2, off_x, off_y;
    uint32_t z, h, word;
} SfexExactIn;
void sfex_exact_vertex(const SfexExactIn *in);
void sfex_exact_written(int reg, uint32_t value);   /* the game wrote SXY0..SXYP */
void sfex_exact_erase(uint32_t addr);               /* memory written by someone else */

/* sfex_gpu.c: what is known about the corner at `addr`. With nothing, x and y are the game's. */
enum { SFEX_EXACT_NONE, SFEX_EXACT_SEEN, SFEX_EXACT_TRACKED };
int   sfex_exact_find(uint32_t addr, uint32_t word, int32_t *x16, int32_t *y16, float *z);
float sfex_exact_depth(uint32_t addr, uint32_t word);   /* 0 = not known */

#ifdef __cplusplus
}
#endif
#endif
