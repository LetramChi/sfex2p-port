/* sfex_psx_bridge.c - puente GekkoNet <-> runtime psxrecomp.
 *
 * ESTADO: esqueleto. Solo compila con -DSFEX_GEKKONET=ON y todavia no esta
 * conectado al loop del runtime. El adaptador (sfex_gekko.c) ya esta probado
 * contra un juego falso (tests/net); falta implementar estas funciones sobre
 * el runtime real. Puntos de enganche identificados en psxrecomp (1a7366d):
 *
 *  - Borde de cuadro + muestreo del control local:
 *      runtime/src/main.cpp, loop de admision por vblank (alrededor de la
 *      linea 7890): capture_local_human_pad() -> psx_netplay_stage_local()
 *      -> psx_netplay_poll_admit(). Con GekkoNet, poll_admit pasa a ser
 *      sfex_net_frame().
 *  - Botones que lee el juego: psx_netplay_sim_pad(seat, out)
 *      (runtime/src/psx_netplay.c). Debe devolver los pads fijados por
 *      sfex_psx_set_pad().
 *  - Guardar/cargar estado: netplay_snap_ring_save/_load
 *      (runtime/include/netplay_snap_ring.h) sobre boot_state; la carga se
 *      aplica en psx_netplay_rb_poll() y vuelve al scheduler con
 *      psx_netplay_rb_flush_resume().
 *  - Re-simulacion sin audio ni presentacion: psx_netplay_is_resimulating().
 *
 * Plan: implementar una variante GekkoNet de la fachada psx_netplay_* en
 * lugar de tocar main.cpp, para que el parche al framework sea minimo.
 */
#include "sfex_psx_bridge.h"

#include <string.h>

static uint16_t s_pads[2] = { 0xFFFF, 0xFFFF };
static int s_resim;

size_t sfex_psx_state_max_size(void)
{
    /* RAM 2 MB + VRAM 1 MB + SPU RAM 512 KB + registros y FIFOs. */
    return (size_t)4u * 1024u * 1024u;
}

size_t sfex_psx_state_save(uint8_t* buf, size_t cap)
{
    (void)buf; (void)cap;
    /* TODO: serializar con boot_state en memoria (ver netplay_snap_ring). */
    return 0;
}

int sfex_psx_state_load(const uint8_t* buf, size_t len)
{
    (void)buf; (void)len;
    /* TODO: preparar la carga para el proximo psx_netplay_rb_poll(). */
    return 0;
}

void sfex_psx_set_pad(int player, uint16_t buttons)
{
    if (player == 0 || player == 1) s_pads[player] = buttons;
}

uint16_t sfex_psx_read_local_pad(void)
{
    /* TODO: capture_local_human_pad() del runtime. */
    return 0xFFFF;
}

void sfex_psx_set_resimulating(int on) { s_resim = on; }
