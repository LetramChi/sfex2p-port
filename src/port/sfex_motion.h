/* sfex_motion.h - the slowest step of the motion of supers and Meteor.
 *
 * It measures the double quarter circles (236236 and 214214, relative to where the
 * character faces) that end with a button. Each step of the motion (from entering a
 * direction to entering the next one, and the last one up to the button) has
 * to last 10 frames or fewer: measured in Practice with Ryu (docs/RAM_MAP.md),
 * with the slowest step at 10 or fewer the super almost always comes out, with 11 or more
 * never. The total does not matter (it comes out with 29 frames if no step goes over 10).
 * Specials, charge and spins are not measured (other rules).
 *
 * Without RAM or SDL: per frame it receives the relative direction and the buttons. */
#ifndef SFEX_MOTION_H
#define SFEX_MOTION_H

#include <stdint.h>

#define SFEX_MOTION_HIST 96   /* frames looked at going back */
#define SFEX_MOTION_GOOD 9    /* up to here: green */
#define SFEX_MOTION_EDGE 10   /* up to here: yellow (almost always comes out); then red */

typedef struct SfexMotion {
    uint8_t dir[SFEX_MOTION_HIST];   /* ring: relative direction 1..9 */
    int pos, count;
    uint16_t prev_buttons;
    int button_age;                  /* frames since the last button (-1 = not searching) */
    int frames;                      /* last measurement: slowest step (0 = none) */
    uint32_t version;                /* changes with each new measurement */
} SfexMotion;

void sfex_motion_reset(SfexMotion* m);
/* Numeric direction on screen (1..9) to relative: facing left,
 * forward and back are swapped. */
uint8_t sfex_motion_relative(uint8_t screen_dir, int facing_right);
/* One frame. buttons: any mask of attack buttons (the rising edge
 * is looked at). Returns 1 if there was a new measurement (m->frames). */
int sfex_motion_step(SfexMotion* m, uint8_t rel_dir, uint16_t buttons);

#endif
