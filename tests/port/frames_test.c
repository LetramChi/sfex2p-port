/* frames_test.c - medidor de cuadros con secuencias del registro real */
#include "sfex_frames.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static SfexFmIn in2[2];
static void step(SfexFrameMeter* m, int a0, int c0, int f0, int a1)
{
    in2[0].action = (uint8_t)a0; in2[0].counter = (uint8_t)c0; in2[0].flags = (uint8_t)f0; in2[0].phase = 1;
    in2[1].action = (uint8_t)a1; in2[1].counter = 0; in2[1].flags = 4; in2[1].phase = 0;
    sfex_fm_step(m, in2);
}

int main(void)
{
    SfexFrameMeter m;
    char t[128];
    int sg;
    sfex_fm_reset(&m);
    /* L.PUNCH al aire: 13 cuadros, activo en el contador 2..5 */
    for (int i = 0; i < 40; i++) step(&m, 0, 0x0d, 4, 0);
    for (int c = 0; c <= 12; c++) step(&m, 0x12, c, (c >= 2 && c <= 5) ? 0x0c : 4, 0);
    step(&m, 0, 0x0d, 4, 0);
    sfex_fm_text(&m, 0, t, sizeof t);
    assert(!strcmp(t, "STARTUP 3   ACTIVE 4   RECOVERY 7   TOTAL 13"));
    sfex_fm_adv_text(&m, 0, t, sizeof t, &sg);
    assert(t[0] == 0);
    assert(m.cells[0][0] == SFEX_FM_STARTUP && m.cells[0][2] == SFEX_FM_ACTIVE &&
           m.cells[0][6] == SFEX_FM_RECOVERY);

    /* L.PUNCH que pega: pausa de 8 cuadros en el contador 2, el rival en 0x1C;
     * el atacante libre 2 cuadros antes -> ON HIT +2; la pausa no se dibuja */
    for (int i = 0; i < 40; i++) step(&m, 0, 0x0d, 4, 0);
    step(&m, 0x12, 0, 4, 0);
    step(&m, 0x12, 1, 4, 0);
    for (int i = 0; i < 9; i++) step(&m, 0x12, 2, 0x0c, 0x1c);          /* impacto + pausa */
    step(&m, 0x12, 3, 0x0c, 0x1c);
    step(&m, 0x12, 4, 0x0c, 0x1c);
    for (int c = 5; c <= 11; c++) step(&m, 0x12, c, 4, 0x1c);
    step(&m, 0, 0x0c, 4, 0x1c);
    step(&m, 0, 0x0c, 4, 0x1c);
    step(&m, 0, 0x0c, 4, 0);
    sfex_fm_text(&m, 0, t, sizeof t);
    assert(!strcmp(t, "STARTUP 3   ACTIVE 3   RECOVERY 7   TOTAL 12   HIT"));
    sfex_fm_adv_text(&m, 0, t, sizeof t, &sg);
    assert(!strcmp(t, "+2") && sg == 1);
    assert(m.cells[0][4] == SFEX_FM_ACTIVE && m.cells[0][5] == SFEX_FM_RECOVERY);   /* sin la pausa */
    assert(m.cells[1][1] == SFEX_FM_IDLE && m.cells[1][2] == SFEX_FM_HIT);
    sfex_fm_text(&m, 1, t, sizeof t);
    assert(t[0] == 0);

    /* especial con parte activa en la fase 1 que sigue al salir el
     * proyectil (Hadoken): la fase 1 es arranque */
    {
        SfexFmIn q[2];
        memset(q, 0, sizeof q);
        for (int i = 0; i < 40; i++) { q[0].action = 0; sfex_fm_step(&m, q); }
        for (int c = 1; c <= 20; c++) {
            q[0].action = 0x13; q[0].counter = (uint8_t)c;
            q[0].flags = (c >= 2 && c <= 12) ? 0x0c : 4;
            q[0].phase = c < 7 ? 1 : 2;
            sfex_fm_step(&m, q);
        }
        q[0].action = 0; q[0].flags = 4; q[0].phase = 0;
        sfex_fm_step(&m, q);
        sfex_fm_text(&m, 0, t, sizeof t);
        assert(!strcmp(t, "STARTUP 7   ACTIVE 6   RECOVERY 8   TOTAL 20"));
        assert(m.cells[0][1] == SFEX_FM_STARTUP && m.cells[0][6] == SFEX_FM_ACTIVE);

        /* embestida: activa en la fase 1 y se apaga antes de la fase 2 */
        for (int i = 0; i < 40; i++) sfex_fm_step(&m, q);
        for (int c = 0; c <= 30; c++) {
            q[0].action = 0x13; q[0].counter = (uint8_t)c;
            q[0].flags = (c >= 12 && c <= 20) ? 0x0c : 4;
            q[0].phase = c < 23 ? 1 : 2;
            sfex_fm_step(&m, q);
        }
        q[0].action = 0; q[0].flags = 4; q[0].phase = 0;
        sfex_fm_step(&m, q);
        sfex_fm_text(&m, 0, t, sizeof t);
        assert(!strcmp(t, "STARTUP 13   ACTIVE 9   RECOVERY 10   TOTAL 31"));

        /* tres partes activas en un golpe: 2(3)2(3)1; y uno cortado por otro */
        for (int i = 0; i < 40; i++) sfex_fm_step(&m, q);
        for (int c = 0; c <= 17; c++) {
            q[0].action = 0x12; q[0].counter = (uint8_t)c;
            q[0].flags = c == 4 || c == 5 || c == 9 || c == 10 || c == 14 ? 0x0c : 4;
            q[0].phase = 1;
            sfex_fm_step(&m, q);
        }
        q[0].action = 0; q[0].flags = 4;
        sfex_fm_step(&m, q);
        sfex_fm_text(&m, 0, t, sizeof t);
        assert(!strcmp(t, "STARTUP 5   ACTIVE 2(3)2(3)1   RECOVERY 3   TOTAL 18"));
        for (int c = 0; c <= 6; c++) { q[0].action = 0x12; q[0].counter = (uint8_t)c; q[0].flags = c == 3 ? 0x0c : 4; sfex_fm_step(&m, q); }
        q[0].action = 0x13; q[0].counter = 0; q[0].flags = 4;
        sfex_fm_step(&m, q);
        sfex_fm_text(&m, 0, t, sizeof t);
        assert(!strcmp(t, "STARTUP 4   ACTIVE 1   CANCELLED"));
        q[0].action = 0;
        sfex_fm_step(&m, q);

        /* un golpe al aire con el rival aun aturdido por el anterior no pego;
         * uno que suma al contador de golpes, si */
        for (int again = 0; again < 2; again++) {
            for (int i = 0; i < 40; i++) sfex_fm_step(&m, q);
            q[1].action = 0x1c; q[1].count = 1;
            sfex_fm_step(&m, q);
            for (int c = 0; c <= 6; c++) {
                q[0].action = 0x12; q[0].counter = (uint8_t)c; q[0].flags = c == 3 ? 0x0c : 4;
                if (c == 3) q[1].count = (uint8_t)(1 + again);
                sfex_fm_step(&m, q);
            }
            q[0].action = 0; q[1].action = 0; q[1].count = 0;
            sfex_fm_step(&m, q);
            sfex_fm_text(&m, 0, t, sizeof t);
            assert(!strcmp(t, again ? "STARTUP 4   ACTIVE 1   RECOVERY 3   TOTAL 7   HIT"
                                    : "STARTUP 4   ACTIVE 1   RECOVERY 3   TOTAL 7"));
            sfex_fm_adv_text(&m, 0, t, sizeof t, &sg);
            assert(!strcmp(t, again ? "0" : ""));
        }

        /* al terminar todo, quedan los golpes sin la cola de cuadros libres */
        for (int i = 0; i < 40; i++) sfex_fm_step(&m, q);
        assert(m.len > 0 && m.cells[0][m.len - 1] != SFEX_FM_IDLE);

        /* intercambio: los dos golpes se activan en el mismo cuadro */
        for (int i = 0; i < 40; i++) sfex_fm_step(&m, q);
        for (int c = 0; c <= 4; c++) {
            q[0].action = q[1].action = 0x12;
            q[0].counter = q[1].counter = (uint8_t)c;
            q[0].flags = 4; q[1].flags = c == 4 ? 0x0c : 4;
            q[0].phase = q[1].phase = 1;
            sfex_fm_step(&m, q);
        }
        q[0].action = q[1].action = 0x1c;
        q[0].flags = 0x0c; q[1].flags = 0x0c;
        for (int i = 0; i < 20; i++) { sfex_fm_step(&m, q); q[0].flags = q[1].flags = 4; }
        q[0].action = q[1].action = 0;
        sfex_fm_step(&m, q);
        sfex_fm_text(&m, 0, t, sizeof t);
        assert(!strcmp(t, "STARTUP 6   ACTIVE 1   RECOVERY 0   TOTAL 6   HIT"));
        sfex_fm_adv_text(&m, 0, t, sizeof t, &sg);
        assert(!strcmp(t, ""));
        sfex_fm_adv_text(&m, 1, t, sizeof t, &sg);
        assert(!strcmp(t, ""));
    }
    puts("frames_test OK");
    return 0;
}
