/* sfex2p-port: el juego en red de psxrecomp (rollback, salas, conexion directa y
 * sus bibliotecas recomp-net, rbengine y libjuice) no esta en este port. El que
 * viene es con GekkoNet (docs/NETPLAY_GEKKONET.md). Aqui, lo que el resto de
 * psxrecomp le pregunta: "no hay partida en red". Se va con la base. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cpu_state.h"
#include "mod_netplay.h"
#include "netplay_exit_reason.h"
#include "netplay_host_catalog.h"
#include "netplay_host_profile.h"
#include "psx_lobby_client.h"
#include "psx_netplay.h"
#include "psx_netplay_rb.h"
#include "psx_selfcheck.h"

#pragma GCC diagnostic ignored "-Wunused-parameter"

/* Traza de interrupts.c: -1 = apagada. */
int g_sc_trace_slot = -1;

/* Lo que los mods declaran para la red. */

/* Mensajes. */

/* Equipo del anfitrion. */

/* Las salas. */

/* La sesion. */
int psx_netplay_active(void) { return 0; }
int psx_netplay_is_resimulating(void) { return 0; }
int psx_netplay_local_view(uint32_t display_w, uint32_t display_h, uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h) { return 0; }

/* El rollback. */

/* La prueba de rollback de psxrecomp (PSX_RB_SELFCHECK). */
void psx_selfcheck_init(struct CPUState *cpu, uint32_t bios_checksum, uint32_t entry_pc) {}
int psx_selfcheck_replay_input(void) { return 0; }
/* Solo la llama el informe de cuelgues de Windows (starvation_ring.c). */
