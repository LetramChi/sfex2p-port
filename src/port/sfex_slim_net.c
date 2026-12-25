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
int psx_mod_netplay_aspect(void) { return 0; }
int psx_mod_netplay_content_feature(const char *package_id, const char *feature_id) { return 0; }
int psx_mod_netplay_content_identity(const char *execution_content, char out[65])
{
    const char *s = execution_content ? execution_content : "";
    const size_t n = strlen(s);
    if (!out || (n != 0 && n != 64)) return 0;
    for (size_t i = 0; i <= n; i++) out[i] = (char)(s[i] >= 'A' && s[i] <= 'F' ? s[i] + 32 : s[i]);
    return 1;
}
int psx_mod_netplay_is_active(void) { return 0; }
int psx_mod_netplay_loading_feature(const char *package_id, const char *feature_id) { return 0; }
const PSXModNetplayProfile *psx_mod_netplay_profile(void) { return NULL; }
void psx_mod_netplay_set_active(int active) {}
void psx_mod_netplay_set_loading(int enabled) {}
int psx_mod_netplay_set_options_identity(const char *identity) { return 1; }

/* Mensajes. */

/* Equipo del anfitrion. */

/* Las salas. */
const PsxLobbyMatchCaps *psx_lobby_match_caps(void) { static PsxLobbyMatchCaps none; return &none; }

/* La sesion. */
int psx_netplay_active(void) { return 0; }
int psx_netplay_is_resimulating(void) { return 0; }
int psx_netplay_local_view(uint32_t display_w, uint32_t display_h, uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h) { return 0; }

/* El rollback. */

/* La prueba de rollback de psxrecomp (PSX_RB_SELFCHECK). */
void psx_selfcheck_init(struct CPUState *cpu, uint32_t bios_checksum, uint32_t entry_pc) {}
int psx_selfcheck_replay_input(void) { return 0; }
/* Solo la llama el informe de cuelgues de Windows (starvation_ring.c). */
