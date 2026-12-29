/* sfex_frames.h - medidor de cuadros (recuadro sobre la imagen, igual al de KOF XI United).
 *
 * Por cuadro y por jugador (docs/RAM_MAP.md, registro sfex_state_log.bin en
 * Practice, Ryu vs Ken):
 *   accion   estructura + 0x17AA (bloque de estado + 0x12): 0x12 golpe normal
 *            (de pie, agachado o en el aire), 0x13 especial, 0x16 bloqueando,
 *            0x1C recibiendo golpe, 0x1A / 0x1B derribado (aire / suelo),
 *            0x11 levantandose, 0x07 antes del salto, 0x0A en el aire,
 *            0x0C cayendo, 0x21-0x23 activacion del Excel (37 cuadros con el
 *            juego detenido), 0 de pie, 0x02/0x04/0x05 caminando
 *   En cadenas, cancelaciones y Excel la accion sigue en 0x12 / 0x13 y el
 *   contador vuelve a 0 o 1: eso marca un golpe nuevo.
 *   contador estructura + 0x17B9: cuadro dentro del golpe; no avanza durante
 *            la pausa del impacto (hitstop) ni durante el destello de un super
 *            (~35 cuadros con el rival congelado); bit 0x80 aparte. Esos
 *            cuadros no se dibujan ni cuentan (Shinkuu Hadouken
 *            arranque 5 en vez de 39, Meteor 8 en vez de 52)
 *   golpe activo: estructura + 0x73, bit 0x08
 *   count    estructura + 0x17B8: golpes que lleva recibidos en el combo
 *   fase:    estructura + 0x05; en los especiales 1 arranque, 2 sale el golpe
 *            o el proyectil, 3 recuperacion (en los normales 1 todo el golpe)
 * Resultados (iguales a la planilla de la comunidad): Ryu L.PUNCH 3 / 4 / 7
 * (+2 al pegar), H.PUNCH 9 / 5 / 18 (+6 al pegar, +4 bloqueado), patada fuerte
 * en salto arranque 7. Especiales: el bit de golpe activo se enciende desde el
 * cuadro 1 (Hadoken: 1-12), asi que se usa la fase (Hadoken arranque 7). */
#ifndef SFEX_FRAMES_H
#define SFEX_FRAMES_H

#include <stdint.h>

#define SFEX_FM_CELLS 76
#define SFEX_FM_HITS 32       /* tramos activos de un golpe */
#define SFEX_FM_WRITTEN 4     /* con mas, se escriben los dos primeros y cuantos son */

enum {
    SFEX_FM_EMPTY = 0,
    SFEX_FM_IDLE,       /* libre (de pie, caminando) */
    SFEX_FM_MOVE,       /* salto */
    SFEX_FM_STARTUP,    /* arranque del golpe */
    SFEX_FM_ACTIVE,     /* golpe activo */
    SFEX_FM_RECOVERY,   /* recuperacion (incluye la caida tras un golpe en el aire) */
    SFEX_FM_HIT,        /* recibiendo golpe */
    SFEX_FM_BLOCK       /* bloqueando */
};

typedef struct SfexFmIn { uint8_t action, counter, flags, phase, count; } SfexFmIn;

enum { SFEX_FM_RES_NONE = 0, SFEX_FM_RES_HIT, SFEX_FM_RES_BLOCK, SFEX_FM_RES_KD };

/* Ultimo golpe terminado de un lado (lo que se muestra). */
typedef struct SfexFmSummary {
    int valid;
    int startup, recovery, total;    /* startup 0 = sin golpe activo */
    int hits;                        /* tramos activos, y lo que dura cada uno */
    int active[SFEX_FM_HITS], gap[SFEX_FM_HITS];   /* gap[i]: hasta el tramo siguiente */
    int cancelled;                   /* paso a otro golpe antes de terminar */
    int result;                      /* SFEX_FM_RES_* */
    int has_adv, adv;
} SfexFmSummary;

typedef struct SfexFmPlayer {
    int attacking, start, startup, after_air;
    int hits, from[SFEX_FM_HITS], to[SFEX_FM_HITS];   /* tramos activos: [from, to) */
    int stunned;          /* aturdido, derribado o levantandose (cuenta como aturdido) */
    int prev_action, prev_counter, prev_count;
    /* golpe en curso / ultimo golpe de este lado */
    int result, t_att, t_def, pending;
    /* especial con parte activa en la fase 1: puede ser un golpe de cuerpo
     * (embestida) o la carga de un proyectil (Hadoken: la marca sigue hasta
     * que sale). Se decide al terminar la fase 1; tent = cuadros en duda */
    int tent;
} SfexFmPlayer;

typedef struct SfexFrameMeter {
    uint8_t cells[2][SFEX_FM_CELLS];
    int len, idle_run, idx;
    SfexFmPlayer p[2];
    SfexFmSummary sum[2];
    uint32_t version;
} SfexFrameMeter;

void sfex_fm_reset(SfexFrameMeter* m);
void sfex_fm_step(SfexFrameMeter* m, const SfexFmIn in[2]);
/* "STARTUP 9   ACTIVE 3(4)2   RECOVERY 18   TOTAL 35   HIT"; con mas de cuatro
 * partes, "ACTIVE 1(1)3.. X9"; TOTAL cuenta una
 * sola vez el primer cuadro que pega (esta en STARTUP y en ACTIVE). Sin golpe
 * activo, "STARTUP -   ACTIVE -   RECOVERY 20"; "" sin golpe */
void sfex_fm_text(const SfexFrameMeter* m, int side, char* out, int cap);
/* Ventaja: "+6" / "-3" / "0"; "" si no se sabe. *sign: -1/0/+1 */
void sfex_fm_adv_text(const SfexFrameMeter* m, int side, char* out, int cap, int* sign);

#endif
