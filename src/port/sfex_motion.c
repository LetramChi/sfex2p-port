/* sfex_motion.c - duracion del movimiento de los super (ver sfex_motion.h). */
#include "sfex_motion.h"

#include <string.h>

/* Ventanas de busqueda hacia atras: la ultima direccion puede haberse soltado
 * un poco antes del boton; entre una direccion y la anterior se tolera mas
 * (neutro, diagonales de paso). Son solo para encontrar el movimiento; el
 * juego decide si sale, el contador solo mide. */
#define LAST_STEP_WINDOW 10
#define STEP_WINDOW      40
#define FRAMES_CAP       99

void sfex_motion_reset(SfexMotion* m)
{
    uint32_t v = m->version;
    memset(m, 0, sizeof(*m));
    m->version = v + 1;
}

uint8_t sfex_motion_relative(uint8_t d, int facing_right)
{
    if (facing_right || d < 1 || d > 9) return d;
    static const uint8_t k_mirror[10] = { 0, 3, 2, 1, 6, 5, 4, 9, 8, 7 };
    return k_mirror[d];
}

/* direccion de hace 'age' cuadros (0 = este cuadro) */
static uint8_t dir_at(const SfexMotion* m, int age)
{
    int i = m->pos - 1 - age;
    while (i < 0) i += SFEX_MOTION_HIST;
    return m->dir[i % SFEX_MOTION_HIST];
}

/* Busca steps (del mas viejo al mas nuevo) hacia atras desde este cuadro.
 * Devuelve el paso mas lento: los cuadros mas largos entre entrar a una
 * direccion y entrar a la siguiente (o al boton), o -1. */
static int match(const SfexMotion* m, const uint8_t* steps, int n)
{
    int age = 0, newer_start = 0, slowest = 0;
    for (int k = 0; k < n; k++) {
        uint8_t s = steps[n - 1 - k];
        int lim = age + (k == 0 ? LAST_STEP_WINDOW : STEP_WINDOW);
        while (age <= lim && age < m->count && dir_at(m, age) != s) age++;
        if (age > lim || age >= m->count) return -1;
        while (age + 1 < m->count && dir_at(m, age + 1) == s) age++;
        int step = age - newer_start;                  /* entra aqui .. entra al siguiente */
        if (step > slowest) slowest = step;
        newer_start = age;
        age++;
    }
    return slowest;
}

int sfex_motion_step(SfexMotion* m, uint8_t rel_dir, uint16_t buttons)
{
    m->dir[m->pos] = rel_dir;
    m->pos = (m->pos + 1) % SFEX_MOTION_HIST;
    if (m->count < SFEX_MOTION_HIST) m->count++;
    uint16_t rise = (uint16_t)(buttons & ~m->prev_buttons);
    m->prev_buttons = buttons;
    if (!rise) return 0;

    static const uint8_t k_qcf2[6] = { 2, 3, 6, 2, 3, 6 };
    static const uint8_t k_qcb2[6] = { 2, 1, 4, 2, 1, 4 };
    int a = match(m, k_qcf2, 6);
    int b = match(m, k_qcb2, 6);
    int d = a < 0 ? b : (b < 0 ? a : (a < b ? a : b));
    if (d < 0) return 0;
    m->frames = d > FRAMES_CAP ? FRAMES_CAP : (d < 1 ? 1 : d);
    m->version++;
    return 1;
}
