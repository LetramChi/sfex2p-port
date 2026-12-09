/* sfex_training.c - ver sfex_training.h
 *
 * Punto de reinicio (docs/RAM_MAP.md, "Practice: reinicio de posicion"):
 * cuando cambia el round (0x801E6679) los dos jugadores aparecen en
 * x = -352 / +352 (s16 en estructura + 0x12) y nadie se mueve hasta ~104
 * cuadros despues, aunque se mantenga una direccion (medido en 16 rounds de
 * los registros cuadro a cuadro). En el cuadro 100 del round, si los dos
 * siguen en su posicion de inicio, se pide un anchor al runtime
 * (savestate_request_anchor: guarda en memoria en el proximo borde seguro y
 * recarga en silencio). Reiniciar = savestate_request_load_blob_quiet con esa
 * copia: quedan 4 cuadros de la intro y vuelve el control.
 */
#include "sfex_training.h"
#include "sfex_log.h"

#include "mod_plugins.h"
#include "savestate.h"
#include "host_osd.h"
#include "memcard.h"

#include <stdint.h>
#include <stdlib.h>

#define RAM_MODE      0x801EEAB0u
#define RAM_SCENE_ID  0x801DDEBDu
#define RAM_ROUND     0x801E6679u
#define RAM_P1_X      (0x801E7FD0u + 0x12u)   /* s16, estructura de P1 + 0x12 */
#define RAM_P2_X      (0x801E984Cu + 0x12u)
#define MODE_PRACTICE 5
#define SCENE_FIGHT   10
#define START_X       352
#define ANCHOR_AT     100   /* cuadro del round en que se guarda (control ~104) */
#define ANCHOR_UNTIL  103   /* despues de esto ya puede haber movimiento */

static int s_enabled;
static int s_round = -1;        /* round visto; -1 fuera de Practice */
static int s_count;             /* vblanks desde que empezo el round */
static int s_tried;             /* ya se intento guardar en este round */
static int s_anchor_wait;       /* esperando savestate_take_anchor */
static uint8_t* s_blob;         /* punto de reinicio de la pelea actual */
static size_t s_blob_len;
static int s_request;           /* reinicio pedido (jugador + 1) */
static int s_logged_move;       /* ya se registro un round sin punto */
static uint8_t s_cards[2u * MEMCARD_SIZE];   /* savestate_take_anchor copia las dos cards */

static int in_practice_fight(void)
{
    return psx_mod_read_byte(RAM_MODE) == MODE_PRACTICE &&
           psx_mod_read_byte(RAM_SCENE_ID) == SCENE_FIGHT;
}

static void drop_point(void)
{
    free(s_blob);
    s_blob = NULL;
    s_blob_len = 0;
}

void sfex_training_request_reset(int player)
{
    if (s_enabled) s_request = player + 1;
}

int sfex_training_key_armed(void)
{
    return s_enabled && in_practice_fight();
}

static void take_anchor(void)
{
    uint8_t* data = NULL;
    size_t len = 0;
    uint32_t mask = 0;
    const int r = savestate_take_anchor(&data, &len, s_cards, &mask);
    if (r == 0) return;
    s_anchor_wait = 0;
    if (r > 0 && data && len) {
        drop_point();
        s_blob = data;
        s_blob_len = len;
        sfex_logf("sfex: practice: punto de reinicio guardado (round %d, cuadro %d, %u KB)\n",
                  s_round, s_count, (unsigned)(len / 1024));
    } else {
        free(data);
        sfex_logf("sfex: practice: no se pudo guardar el punto de reinicio\n");
    }
}

static void do_reset(int player)
{
    if (!s_blob) {
        host_osd_push("Reset point not ready yet", 1500);
        sfex_logf("sfex: practice: reinicio pedido por P%d sin punto guardado\n", player);
        return;
    }
    if (savestate_pending() || s_anchor_wait) return;   /* otro guardado/carga en curso */
    if (savestate_request_load_blob_quiet(s_blob, s_blob_len)) {
        host_osd_push("Position reset", 900);
        sfex_logf("sfex: practice: posicion reiniciada (P%d)\n", player);
    } else {
        host_osd_push("Reset unavailable right now", 1500);
        sfex_logf("sfex: practice: el runtime no acepto el reinicio\n");
    }
}

void sfex_training_vblank(void)
{
    if (!s_enabled) return;
    if (s_anchor_wait) take_anchor();

    const int req = s_request;
    s_request = 0;

    if (!in_practice_fight()) {
        if (s_round >= 0) {
            s_round = -1;
            drop_point();
        }
        return;
    }

    const int round = psx_mod_read_byte(RAM_ROUND);
    if (round != s_round) {
        s_round = round;
        s_count = 0;
        s_tried = 0;
        s_logged_move = 0;
    }
    s_count++;

    if (!s_tried && !s_anchor_wait && s_count >= ANCHOR_AT && s_count <= ANCHOR_UNTIL) {
        const int16_t x1 = (int16_t)psx_mod_read_half(RAM_P1_X);
        const int16_t x2 = (int16_t)psx_mod_read_half(RAM_P2_X);
        if (x1 == -START_X && x2 == START_X) {
            if (!savestate_pending() && savestate_request_anchor()) {
                s_anchor_wait = 1;
                s_tried = 1;
            }
        } else if (!s_logged_move) {
            /* la intro de Practice no dura lo medido: se registra para ajustar */
            s_logged_move = 1;
            s_tried = 1;
            sfex_logf("sfex: practice: en el cuadro %d ya no estan en el inicio "
                      "(P1 x %d, P2 x %d); sin punto de reinicio este round\n",
                      s_count, x1, x2);
        }
    }

    if (req) do_reset(req);
}

void sfex_training_activate(void)
{
    s_enabled = 1;
    s_round = -1;
    s_request = 0;
    sfex_logf("sfex: practice: tocar SELECT (o Backspace) reinicia la posicion\n");
}

void sfex_training_reset(void)
{
    s_enabled = 0;
    s_round = -1;
    s_anchor_wait = 0;
    s_request = 0;
    drop_point();
}
