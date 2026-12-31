/* sfex_replay.h - fight replays (phase 1).
 *
 * Each fight (Arcade, Versus or Practice, the one someone plays) is recorded by itself
 * with psxrecomp's recorder (replay_session.h, patch 0005): the state at the
 * start of the fight, P1's and P2's buttons on each frame and fingerprints to
 * check on playback that everything is the same. They go to <saves>/replays as
 * sfex-YYYYMMDD-HHMMSS-MODE-P1-P2.psxrpl; the 50 most recent are kept.
 *
 * The F1 menu (Replays tab, psx_menu_set_replay_menu) lists them and
 * plays them back. Before playing, the current game is saved in memory and
 * at the end (or on stopping it) it goes back to that point, with the menu open on
 * the list to choose another one. */
#ifndef SFEX_REPLAY_H
#define SFEX_REPLAY_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SfexReplayFrame {
    int fight;           /* in a fight (valid characters, fight scene) */
    int mode;            /* 0 arcade, 1 versus, 5 practice */
    int played;          /* someone touched the controller in this fight (it is not the demo) */
    const char* p1;      /* names of the characters (NULL = unknown) */
    const char* p2;
} SfexReplayFrame;

/* Package sfex.port, feature fight-replays: turning on and session reset. */
void sfex_replay_init(void);
void sfex_replay_reset(void);
int  sfex_replay_option_changed(const char* option_id, const char* value);
/* Once per live frame (not in re-simulation). */
void sfex_replay_vblank(const SfexReplayFrame* f);
/* 1 while a replay is being watched (includes saving / going back). */
int sfex_replay_playing(void);
/* 1 if nothing is being recorded or played back. */
int sfex_replay_idle(void);
/* Result of the fight being recorded (winning side 0/1 and rounds of
 * each side); it goes in the file's name and in the menu's list. Outside a
 * recording it does nothing. */
void sfex_replay_note_result(int winner, int rounds_p1, int rounds_p2);
/* Viewer (phase 2): while a replay is being watched the controller and the keyboard do not
 * reach the game, so they drive the viewer. sfex_port.c translates the events
 * to these actions. */
enum {
    SFEX_RV_PAUSE,       /* START / Space: pauses and goes on */
    SFEX_RV_STEP,        /* right: one frame (pauses if it was running) */
    SFEX_RV_FASTER,      /* up: 1/4x 1/2x 1x 2x 4x */
    SFEX_RV_SLOWER,      /* down */
    SFEX_RV_NEXT_ROUND,  /* R1 / N: goes fast to the next round */
    SFEX_RV_STOP,        /* triangle / Backspace: back to the list */
    SFEX_RV_TAKE_P1,     /* L1 / 1: TAKE OVER, your controller becomes P1 */
    SFEX_RV_TAKE_P2      /* L2 / 2: TAKE OVER as P2 */
};
/* After TAKE OVER the other side follows the recording; the viewer stops taking
 * the buttons (they belong to the game) and when the fight ends, or with Stop replay in
 * F1, it goes back to the list as at the end of a replay. */
int sfex_replay_viewer_active(void);   /* the replay is running */
int sfex_replay_viewer_paused(void);   /* paused by the viewer */
void sfex_replay_viewer_action(int action);
/* Left, when pressed and when released: one frame back, or rewind if held. */
void sfex_replay_viewer_back(int down);
void sfex_replay_pause_tick(void);     /* while the game is paused */
int  sfex_replay_try_again(void);      /* L3 or F8 after TAKE OVER: back to the frame at which control was taken */
/* Stops the replay and goes back to the game. */
void sfex_replay_stop(void);

#ifdef __cplusplus
}
#endif

#endif
