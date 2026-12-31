/* sfex_motion.c - length of a super's motion (see sfex_motion.h). */
#include "sfex_motion.h"

#include <string.h>

/* Search windows going back: the last direction may have been released
 * a bit before the button; between one direction and the previous one more is tolerated
 * (neutral, diagonals in passing). They are only to find the motion; the
 * game decides whether it comes out, the counter only measures. */
#define LAST_STEP_WINDOW 10
#define STEP_WINDOW      40
#define FRAMES_CAP       99
/* The button can arrive a bit before the last direction (the three
 * kicks on the 3 and the 6 on the next frame: the game accepts it). After the
 * button the motion is still looked for during these frames. */
#define BUTTON_EARLY     6

void sfex_motion_reset(SfexMotion* m)
{
    uint32_t v = m->version;
    memset(m, 0, sizeof(*m));
    m->button_age = -1;
    m->version = v + 1;
}

uint8_t sfex_motion_relative(uint8_t d, int facing_right)
{
    if (facing_right || d < 1 || d > 9) return d;
    static const uint8_t k_mirror[10] = { 0, 3, 2, 1, 6, 5, 4, 9, 8, 7 };
    return k_mirror[d];
}

/* direction 'age' frames ago (0 = this frame) */
static uint8_t dir_at(const SfexMotion* m, int age)
{
    int i = m->pos - 1 - age;
    while (i < 0) i += SFEX_MOTION_HIST;
    return m->dir[i % SFEX_MOTION_HIST];
}

/* Looks for steps (from the oldest to the newest) going back from this frame.
 * Returns the slowest step: the most frames between entering a
 * direction and entering the next one (or the button), or -1. */
static int match(const SfexMotion* m, const uint8_t* steps, int n, int button_age)
{
    int age = 0, newer_start = button_age, slowest = 0;
    for (int k = 0; k < n; k++) {
        uint8_t s = steps[n - 1 - k];
        int lim = age + (k == 0 ? LAST_STEP_WINDOW : STEP_WINDOW);
        while (age <= lim && age < m->count && dir_at(m, age) != s) age++;
        if (age > lim || age >= m->count) return -1;
        while (age + 1 < m->count && dir_at(m, age + 1) == s) age++;
        int step = age - newer_start;                  /* enters here .. enters the next one */
        if (step > slowest) slowest = step;            /* (the last one, up to the button) */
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
    if (rise) m->button_age = 0;                       /* new button: search */
    else if (m->button_age >= 0 && ++m->button_age > BUTTON_EARLY) m->button_age = -1;
    if (m->button_age < 0) return 0;

    static const uint8_t k_qcf2[6] = { 2, 3, 6, 2, 3, 6 };
    static const uint8_t k_qcb2[6] = { 2, 1, 4, 2, 1, 4 };
    /* after the button it only counts if the last direction arrives now */
    if (m->button_age > 0 && rel_dir != 6 && rel_dir != 4) return 0;
    int a = match(m, k_qcf2, 6, m->button_age);
    int b = match(m, k_qcb2, 6, m->button_age);
    int d = a < 0 ? b : (b < 0 ? a : (a < b ? a : b));
    if (d < 0) return 0;
    m->button_age = -1;                                /* one measurement per button */
    m->frames = d > FRAMES_CAP ? FRAMES_CAP : (d < 1 ? 1 : d);
    m->version++;
    return 1;
}
