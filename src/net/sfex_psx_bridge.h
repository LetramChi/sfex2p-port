/* sfex_psx_bridge.h - lo que el adaptador GekkoNet necesita del runtime psxrecomp.
 *
 * GekkoNet trabaja por cuadros: en cada borde de cuadro entrega eventos
 * Save / Load / Advance. psxrecomp corre el juego como codigo nativo y solo
 * puede guardar o restaurar el estado en un borde seguro (inicio de bloque,
 * fuera de excepcion), y restaurar implica volver al scheduler (longjmp).
 *
 * Este archivo define ese contrato. Las implementaciones viven en
 * sfex_psx_bridge.c y se conectan a:
 *   - boot_state (serializador completo de la maquina: CPU/RAM/VRAM/SPU/CD...)
 *   - el punto de vblank del runtime (borde de cuadro)
 *   - la inyeccion de botones al SIO (control digital)
 * Ver docs/NETPLAY_GEKKONET.md.
 */
#ifndef SFEX_PSX_BRIDGE_H
#define SFEX_PSX_BRIDGE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Tamano maximo de un estado serializado (bytes). Se usa como state_size de
 * GekkoNet. RAM 2 MB + VRAM 1 MB + SPU RAM 512 KB + registros => ~3.6 MB. */
size_t sfex_psx_state_max_size(void);

/* Serializa la maquina completa en buf. Devuelve los bytes escritos (0 = error).
 * Solo se llama en el borde de cuadro. */
size_t sfex_psx_state_save(uint8_t* buf, size_t cap);

/* Pide restaurar el estado. Se aplica en el siguiente borde seguro y el
 * runtime vuelve a despachar desde el PC restaurado. 1 = aceptado. */
int sfex_psx_state_load(const uint8_t* buf, size_t len);

/* Fija los botones digitales que el juego leera en el proximo cuadro.
 * player: 0 = P1, 1 = P2. buttons: mascara PS1 activa en bajo (0xFFFF = nada presionado), igual que PsxNetPad. */
void sfex_psx_set_pad(int player, uint16_t buttons);

/* Lee el control local (SDL) con la misma mascara PS1 activa en bajo. */
uint16_t sfex_psx_read_local_pad(void);

/* Silencia audio y presentacion mientras se re-simulan cuadros (rollback). */
void sfex_psx_set_resimulating(int on);

#ifdef __cplusplus
}
#endif

#endif /* SFEX_PSX_BRIDGE_H */
