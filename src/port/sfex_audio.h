/* sfex2p-port: the speaker (sfex_audio.c). What is heard is made by sfex_sound.c. */
#ifndef SFEX_AUDIO_H
#define SFEX_AUDIO_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define SFEX_AUDIO_RATE 44100
int  sfex_audio_open(int target_ms);    /* target_ms: how much sound is kept in advance */
void sfex_audio_close(void);
void sfex_audio_pause(int on);
void sfex_audio_frame(int mute);        /* once per frame; mute: slow or fast motion */
void sfex_audio_pump(void);             /* in the middle of a frame, when the game waits */
void sfex_audio_restart(void);          /* a state was loaded: what was about to be heard no longer applies */
#ifdef __cplusplus
}
#endif
#endif
