/* sfex_disc.c - lo que queda del lector de CD: contestar que esta listo.
 *
 * Reemplaza cdrom.c de psxrecomp (4.100 lineas que imitan el lector). Los archivos
 * y la musica los entrega sfex_cd.c; el juego solo le habla al lector al arrancar
 * (CdInit: estado, inicio y quitar silencio) y espera dos interrupciones.
 *
 * Los nombres cdrom_* son los que usa el resto de psxrecomp: casi todas las
 * respuestas son "no hay lectura en curso". */
#include "cdrom.h"

#include "sfex_log.h"

#include <string.h>

#define IDLE      0x02u             /* estado: motor andando, nada mas */
#define IRQ_CD    2u
#define ACK_WAIT  50000             /* ciclos hasta el "recibido", como un lector */
#define DONE_WAIT 80000             /* y hasta el "terminado" */

extern void* iso_open(const char* path);
extern void  iso_close(void* image);
extern void  psx_irq_raise(uint32_t bit, uint32_t detail);

typedef struct Drive {
    uint8_t index, enable, flag, unread;    /* flag: 3 = recibido, 2 = terminado */
    uint8_t waiting, then;                  /* proximo aviso y el que le sigue */
    uint8_t request, spare;
    int32_t wait;                           /* ciclos que faltan para `waiting` */
} Drive;

static Drive s_drive;
static char  s_path[1024];
static void* s_image;

static void command(uint8_t code)
{
    if (code != 1 && code != 0x0A && code != 0x0C && code != 0x0B && code != 9)
        sfex_logf("sfex: comando de CD sin respuesta propia: %02X\n", (unsigned)code);
    s_drive.waiting = 3;
    s_drive.then = code == 0x0A || code == 9 ? 2 : 0;       /* iniciar y pausar avisan dos veces */
    s_drive.wait = ACK_WAIT;
}

void cdrom_advance(uint32_t cycles)
{
    Drive* d = &s_drive;
    if (!d->waiting) return;
    if (d->wait > 0) d->wait -= (int32_t)(cycles > 0x7FFFFFu ? 0x7FFFFFu : cycles);
    if (d->wait > 0 || d->flag) return;     /* el aviso anterior aun no se atiende */
    d->flag = d->waiting;
    d->unread = 1;
    d->waiting = d->then;
    d->then = 0;
    d->wait = DONE_WAIT;
    if (d->enable & d->flag) psx_irq_raise(IRQ_CD, d->flag);
}
uint32_t cdrom_cycles_to_irq(uint32_t mask)
{
    const Drive* d = &s_drive;
    if (!(mask >> IRQ_CD & 1u) || !d->waiting || d->flag) return 0xFFFFFFFFu;
    return d->wait > 0 ? (uint32_t)d->wait : 0u;
}

uint32_t cdrom_read(uint32_t addr)
{
    Drive* d = &s_drive;
    switch (addr & 3u) {
    case 0:  return d->index | 0x18u | (d->unread ? 0x20u : 0u);
    case 1:  { const uint32_t v = d->unread ? IDLE : 0u; d->unread = 0; return v; }
    case 3:  return d->index & 1u ? d->flag | 0xE0u : d->enable;
    default: return 0;
    }
}
void cdrom_write(uint32_t addr, uint32_t value)
{
    Drive* d = &s_drive;
    switch ((addr & 3u) << 4 | d->index) {
    case 0x00: case 0x01: case 0x02: case 0x03: d->index = value & 3u; break;
    case 0x10: command((uint8_t)value); break;
    case 0x21: d->enable = value & 0x1Fu; break;
    case 0x31: d->flag &= (uint8_t)~(value & 0x1Fu); break;
    }
}

void cdrom_init(const char* path)
{
    /* La imagen (o data/) queda montada: de ahi leen sfex_cd.c y sfex_kernel.c. */
    if (path && s_image) iso_close(s_image);
    if (path) s_image = iso_open(path);
    memset(&s_drive, 0, sizeof(s_drive));
    s_drive.enable = 0x1F;
}

/* --- estados guardados: los de antes traen el lector entero, en reposo ---------------- */
uint32_t cdrom_snapshot_bytes(void) { return sizeof(Drive); }
void     cdrom_snapshot_write(uint8_t* out) { memcpy(out, &s_drive, sizeof(s_drive)); }
int      cdrom_snapshot_validate(const uint8_t* in, uint32_t len) { return in && len >= sizeof(Drive); }
int      cdrom_snapshot_read(const uint8_t* in, uint32_t len)
{
    if (!cdrom_snapshot_validate(in, len)) return 0;
    if (len == sizeof(Drive)) {
        memcpy(&s_drive, in, sizeof(s_drive));
        s_drive.index &= 3u;
    } else {
        memset(&s_drive, 0, sizeof(s_drive));
        s_drive.enable = 7;                 /* lo que deja CdInit */
    }
    return 1;
}

/* --- el disco, para el launcher y el menu -------------------------------------------- */
int  cdrom_has_disc(void) { return s_image != NULL; }
int  cdrom_has_sbi(void) { return 0; }
void cdrom_disc_roster_set(const char* const* paths, int count, int selected)
{
    (void)selected;
    s_path[0] = 0;
    if (paths && count > 0 && paths[0] && strlen(paths[0]) < sizeof(s_path))
        memcpy(s_path, paths[0], strlen(paths[0]) + 1);
}
int         cdrom_disc_roster_count(void) { return s_path[0] != 0; }
int         cdrom_disc_selected(void) { return s_path[0] != 0; }
const char* cdrom_disc_roster_path(int index) { return index == 1 && s_path[0] ? s_path : NULL; }
int         cdrom_disc_select(int index) { return index == 1 && s_path[0]; }
int         cdrom_disc_restore_begin(int index) { return index == 1 && s_path[0]; }
void        cdrom_disc_restore_end(int keep) { (void)keep; }
void        cdrom_disc_scope_tokens_set(const int* tokens, int count) { (void)tokens; (void)count; }
void        debug_force_cd_reinsert(void) {}

/* --- lo que ya no hay ------------------------------------------------------------------- */
uint32_t cdrom_dma_read(void) { return 0; }
int      cdrom_dma_ready(void) { return 0; }
uint32_t cdrom_dma_sector_word_count(void) { return 512; }
int      cdrom_load_in_progress(void) { return 0; }
int      cdrom_data_read_active(void) { return 0; }
int      cdrom_data_load_read_now(void) { return 0; }
int      cdrom_xa_mode_enabled(void) { return 0; }
int      cdrom_xa_stream_active(void) { return 0; }
int      cdrom_fmv_stream_pending(void) { return 0; }
void     cdrom_debug_snapshot(CDROMDebugState* out) { if (out) memset(out, 0, sizeof(*out)); }
void     cdrom_silent_read_stats(uint32_t* starts, uint32_t* silent, uint32_t* longest)
{
    if (starts) *starts = 0;
    if (silent) *silent = 0;
    if (longest) *longest = 0;
}
int      cdrom_get_setloc_lba(void) { return -1; }
int      cdrom_get_delivered_lba(void) { return -1; }
int      cdrom_get_stream_start_lba(void) { return -1; }
uint64_t cdrom_get_stream_generation(void) { return 0; }
void     cdrom_set_speed(int divisor) { (void)divisor; }
int      cdrom_get_speed(void) { return 1; }
void     cdrom_set_game_speed(int divisor) { (void)divisor; }
int      cdrom_get_game_speed(void) { return 1; }
void     cdrom_set_instant_rate(int per_frame) { (void)per_frame; }
int      cdrom_get_instant_rate(void) { return 0; }
void     cdrom_set_disc_scex(const char scex[4]) { (void)scex; }
void     cdrom_notify_game_started(void) {}
void     cdrom_register_warm_route(int arm, const int* lbas, int count, int rate)
{
    (void)arm; (void)lbas; (void)count; (void)rate;
}
void     cdrom_accelerate_after_savestate(void) {}
void     cdrom_savestate_boost_vblank(void) {}
int      cdrom_savestate_cd_wait_active(void) { return 0; }
int      cdrom_savestate_boost_vblanks_remaining(void) { return 0; }
void     cdrom_resync_deadlines_after_restore(void) {}
int      cdrom_resident_complete_read(uint32_t lba, uint32_t sectors, const uint8_t* last,
                                      int (*commit)(void*), void* context)
{
    (void)lba; (void)sectors; (void)last; (void)commit; (void)context;
    return 0;
}
int      cdrom_resident_feed_sector(uint32_t lba, const uint8_t* data) { (void)lba; (void)data; return 0; }
int      cdrom_resident_feed_sector_held(uint32_t lba, const uint8_t* data) { (void)lba; (void)data; return 0; }
void     cdrom_resident_release_stream(void) {}
