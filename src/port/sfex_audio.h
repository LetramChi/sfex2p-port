/* sfex2p-port: el parlante (sfex_audio.c). Lo que suena lo hace sfex_sound.c. */
#ifndef SFEX_AUDIO_H
#define SFEX_AUDIO_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define SFEX_AUDIO_RATE 44100
int  sfex_audio_open(int target_ms);    /* target_ms: cuanto sonido se guarda por adelantado */
void sfex_audio_close(void);
void sfex_audio_pause(int on);
void sfex_audio_frame(int mute);        /* una vez por cuadro; mute: camara lenta o rapida */
void sfex_audio_pump(void);             /* a mitad de cuadro, cuando el juego espera */
void sfex_audio_restart(void);          /* se cargo un estado: lo que iba a sonar ya no va */
#ifdef __cplusplus
}
#endif
#endif
