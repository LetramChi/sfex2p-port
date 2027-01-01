/* sfex_boxes.h - what can hit and what can be hit, as the game itself tests it (sfex_boxes.c). */
#ifndef SFEX_BOXES_H
#define SFEX_BOXES_H

#define SFEX_BOXES_MOST 96

enum { SFEX_BOX_BODY = 0, SFEX_BOX_ATTACK, SFEX_BOX_PROJECTILE };

/* A sphere seen by the camera: an ellipse in the game's picture (512 x 240, from its top left corner). */
typedef struct SfexBox { float x, y, rx, ry; int kind; } SfexBox;

/* The ones of this frame. It only reads the game's memory. */
int sfex_boxes_read(SfexBox* out, int cap);

#endif
