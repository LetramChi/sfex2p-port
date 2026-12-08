/* sfex_prof.h - perfil por muestreo del hilo del juego (SFEX_PROFILE=1). */
#ifndef SFEX_PROF_H
#define SFEX_PROF_H

/* Llamar una vez por cuadro desde el hilo del juego; in_fight = contar,
 * resim = cuadro re-simulado (va a un perfil aparte). La primera llamada
 * arranca el muestreador si SFEX_PROFILE=1. */
void sfex_prof_frame(int in_fight, int resim);

#endif
