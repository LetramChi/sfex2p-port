/* sfex_frames.h - medidor de cuadros (franja inferior, opcion Frame meter).
 *
 * Por cuadro y por jugador (docs/RAM_MAP.md, registro sfex_state_log.bin en
 * Practice, Ryu vs Ken):
 *   accion   estructura + 0x17AA (bloque de estado + 0x12): 0x12 golpe normal
 *            (de pie, agachado o en el aire), 0x13 especial, 0x16 bloqueando,
 *            0x1C recibiendo golpe, 0x0C cayendo de un salto, 0 de pie...
 *   contador estructura + 0x17B9: cuadro dentro del golpe (0, 1, 2...); no
 *            avanza durante la pausa del impacto (hitstop); bit 0x80 aparte
 *   golpe activo: estructura + 0x73, bit 0x08
 * Resultados del registro (coinciden en todas las repeticiones):
 *   Ryu L.PUNCH 3 / 4 / 7 (+2 al pegar), H.PUNCH 9 / 5 / 18 (+6 al pegar,
 *   +4 bloqueado), patada fuerte en salto +3. Los especiales (Hadoken) son
 *   aproximados: el proyectil vive en otra estructura que no se registra. */
#ifndef SFEX_FRAMES_H
#define SFEX_FRAMES_H

#include <stdint.h>

#define SFEX_FM_CELLS 80

enum {
    SFEX_FM_EMPTY = 0,
    SFEX_FM_IDLE,       /* libre (de pie, caminando, saltando) */
    SFEX_FM_STARTUP,    /* arranque del golpe */
    SFEX_FM_ACTIVE,     /* golpe activo */
    SFEX_FM_RECOVERY,   /* recuperacion (incluye la caida tras un golpe en el aire) */
    SFEX_FM_STUN        /* recibiendo golpe o bloqueando */
};

typedef struct SfexFmIn { uint8_t action, counter, flags; } SfexFmIn;

typedef struct SfexFmPlayer {
    int attacking, seen_active, start, startup, active, after_air;
    int prev_action, prev_counter;
} SfexFmPlayer;

typedef struct SfexFrameMeter {
    uint8_t cells[2][SFEX_FM_CELLS];
    int len, idle_run, idx;
    SfexFmPlayer p[2];
    /* ultimo golpe */
    int attacker;                 /* -1 ninguno */
    int startup, active, recovery, total, done;
    int connected, t_att, t_def, adv, has_adv;
    /* lo que se muestra: el ultimo golpe terminado (no se borra al empezar
     * el siguiente, solo se reemplaza cuando ese termina) */
    int shown, show_startup, show_active, show_recovery, show_adv, show_has_adv, show_attacker;
    uint32_t version;
} SfexFrameMeter;

void sfex_fm_reset(SfexFrameMeter* m);
void sfex_fm_step(SfexFrameMeter* m, const SfexFmIn in[2]);
/* "STARTUP 3  ACTIVE 4  RECOVERY 7  +2" (vacio sin golpe) */
void sfex_fm_text(const SfexFrameMeter* m, char* out, int cap);

#endif
