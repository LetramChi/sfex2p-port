/* sfex_prof.h - sampling profile of the game's thread (SFEX_PROFILE=1). */
#ifndef SFEX_PROF_H
#define SFEX_PROF_H

/* Call once per frame from the game's thread; in_fight = count,
 * resim = re-simulated frame (goes to a separate profile). The first call
 * starts the sampler if SFEX_PROFILE=1. */
void sfex_prof_frame(int in_fight, int resim);

#endif
