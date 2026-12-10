/* sfex_frames.h - medidor de cuadros (recuadro sobre la imagen, estilo KOF XI).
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
 *            cuadros se dibujan oscuros y no cuentan (Shinkuu Hadouken
 *            arranque 5 en vez de 39, Meteor 8 en vez de 52)
 *   golpe activo: estructura + 0x73, bit 0x08
 *   fase:    estructura + 0x05; en los especiales 1 arranque, 2 sale el golpe
 *            o el proyectil, 3 recuperacion (en los normales 1 todo el golpe)
 * Resultados (iguales a la planilla de la comunidad): Ryu L.PUNCH 3 / 4 / 7
 * (+2 al pegar), H.PUNCH 9 / 5 / 18 (+6 al pegar, +4 bloqueado), patada fuerte
 * en salto arranque 7. Especiales: el bit de golpe activo se enciende desde el
 * cuadro 1 (Hadoken: 1-12), asi que se usa la fase (Hadoken arranque 7). */
#ifndef SFEX_FRAMES_H
#define SFEX_FRAMES_H

#include <stdint.h>

#define SFEX_FM_CELLS 80
#define SFEX_FM_FROZEN 0x80   /* celda en pausa del impacto (se dibuja oscura) */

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

typedef struct SfexFmIn { uint8_t action, counter, flags, phase; } SfexFmIn;

enum { SFEX_FM_RES_NONE = 0, SFEX_FM_RES_HIT, SFEX_FM_RES_BLOCK, SFEX_FM_RES_KD };

/* Ultimo golpe terminado de un lado (lo que se muestra). */
typedef struct SfexFmSummary {
    int valid;
    int startup, active, recovery;   /* startup 0 = sin golpe activo */
    int result;                      /* SFEX_FM_RES_* */
    int has_adv, adv;
} SfexFmSummary;

typedef struct SfexFmPlayer {
    int attacking, seen_active, start, startup, active, after_air;
    int stunned;          /* aturdido, derribado o levantandose (cuenta como aturdido) */
    int prev_action, prev_counter;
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
/* "STARTUP 9  ACTIVE 5  RECOVERY 18" / "NO HITBOX"; "" sin golpe */
void sfex_fm_text(const SfexFrameMeter* m, int side, char* out, int cap);
/* "ON HIT +6" / "ON BLOCK -3" / "KNOCKDOWN +40" / "ON HIT --"; "" al aire. *sign: -1/0/+1 */
void sfex_fm_adv_text(const SfexFrameMeter* m, int side, char* out, int cap, int* sign);

#endif
