/* sfex2p-port: posiciones y profundidades exactas (la opcion PGXP; sfex_exact.c). */
#ifndef SFEX_EXACT_H
#define SFEX_EXACT_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Las dos opciones del menu; con alguna encendida se siguen los vertices. */
extern int sfex_exact_geometry, sfex_exact_perspective, sfex_exact_on;
void sfex_exact_set(int geometry, int perspective);
void sfex_exact_forget(void);                   /* cargo un estado */

/* sfex_gte.c: un vertice proyectado. `word` es lo que ve el juego: Y y X, de 16 bits. */
typedef struct SfexExactIn {
    int64_t mac[3], x16, y16;                   /* antes de dividir; y despues, con la tabla del chip */
    int32_t shift, ir1, ir2, off_x, off_y;
    uint32_t z, h, word;
} SfexExactIn;
void sfex_exact_vertex(const SfexExactIn *in);
void sfex_exact_written(int reg, uint32_t value);   /* el juego escribio SXY0..SXYP */
void sfex_exact_erase(uint32_t addr);               /* memoria que escribio otro */

/* sfex_gpu.c: lo que se sabe de la punta que esta en `addr`. Sin nada, x e y son las del juego. */
enum { SFEX_EXACT_NONE, SFEX_EXACT_SEEN, SFEX_EXACT_TRACKED };
int   sfex_exact_find(uint32_t addr, uint32_t word, int32_t *x16, int32_t *y16, float *z);
float sfex_exact_depth(uint32_t addr, uint32_t word);   /* 0 = no se sabe */

#ifdef __cplusplus
}
#endif
#endif
