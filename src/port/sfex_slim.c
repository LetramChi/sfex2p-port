/* sfex2p-port: lo poco que otros esperan de partes de la consola que este juego no usa.
 *
 * El codigo traducido incluye las funciones cortas de psxrecomp (cpu_state.h), que nombran
 * las variables de su depurador; en Windows hacen falta aunque nadie las llame. */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "cpu_state.h"
#include "psx_rewind.h"

/* --- para informes y para el codigo traducido --------------------------------- */
uint64_t          s_frame_count;                 /* lo avanza el bucle principal */
CPUState*         debug_cpu_ptr;                 /* sfex_crash.c */
volatile uint32_t g_psx_last_fn_entry;
volatile int      g_ds_recording;
uint32_t          g_debug_last_store_pc;
int               g_ram_read_watch_active, g_psx_track_last_store, g_psx_gcs_batch;
uint32_t          g_guest_last_store_addr = 0xFFFFFFFFu, g_guest_last_store_val;
uint64_t          g_guest_store_count;
void debug_server_trace_write_check(uint32_t p, uint32_t o, uint32_t n, uint8_t w) { (void)p; (void)o; (void)n; (void)w; }

/* --- red ----------------------------------------------------------------------- */
/* El juego en red viene con GekkoNet (docs/NETPLAY_GEKKONET.md). */
int psx_netplay_active(void) { return 0; }
const PsxNetbenchHooks* g_psx_netbench;          /* sfex_netbench.c, solo con SFEX_NET_BENCH=1 */

/* --- video de la consola (MDEC) --------------------------------------------- */
/* El chip en reposo. Su seccion en savestates, repeticiones y comprobaciones de
 * red se conserva igual, byte por byte: los archivos anteriores siguen sirviendo
 * y los nuevos abren en una version anterior. */
enum {
    MD_BYTES = 4 + 14 * 4 + 8 + 64 + 64 + 128 + 4 + 4 + 8,
    MD_STATUS = 4 + 2 * 4,              /* last_status */
    MD_FLAGS = 4 + 14 * 4,              /* bit15, signed, depth, block, busy, full, in, out */
    MD_QUANT = MD_FLAGS + 8,
    MD_COUNTS = MD_BYTES - 16,
    MD_AGE = MD_BYTES - 8
};
static uint8_t s_md[MD_BYTES];

static void md_put(uint32_t at, uint32_t v) { for (int i = 0; i < 4; i++) s_md[at + i] = (uint8_t)(v >> (8 * i)); }
static uint32_t md_get(const uint8_t* p, uint32_t at)
{ return p[at] | (uint32_t)p[at + 1] << 8 | (uint32_t)p[at + 2] << 16 | (uint32_t)p[at + 3] << 24; }

static void md_idle(void)
{
    memset(s_md, 0, MD_QUANT);
    md_put(0, 2);                       /* version */
    s_md[MD_FLAGS + 2] = 3;
    s_md[MD_FLAGS + 3] = 4;
    md_put(MD_COUNTS, 0);
    md_put(MD_COUNTS + 4, 0);
}
void mdec_init(void)
{
    memset(s_md, 0, sizeof s_md);
    md_idle();
    memset(s_md + MD_QUANT, 1, 128);
    memset(s_md + MD_AGE, 0xFF, 8);     /* nunca decodifico */
}
uint32_t mdec_snapshot_bytes(void) { return MD_BYTES; }
void     mdec_snapshot_write(uint8_t* p) { if (p) memcpy(p, s_md, MD_BYTES); }
int mdec_snapshot_validate(const uint8_t* p, uint32_t len)
{
    /* Sin datos en transito: este juego nunca los tiene. */
    return p && len >= MD_BYTES && (md_get(p, 0) == 2u || md_get(p, 0) == 1u) &&
           !md_get(p, MD_COUNTS) && !md_get(p, MD_COUNTS + 4);
}
int mdec_snapshot_read(const uint8_t* p, uint32_t len)
{
    if (!mdec_snapshot_validate(p, len)) return 0;
    memcpy(s_md, p, MD_BYTES);
    md_put(0, 2);
    memset(s_md + MD_AGE, 0xFF, 8);
    return 1;
}
