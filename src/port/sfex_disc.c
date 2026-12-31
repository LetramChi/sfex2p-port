/* sfex_disc.c - what is left of the CD reader: answering that it is ready.
 *
 * It replaces psxrecomp's cdrom.c (4,100 lines that imitate the reader). The files
 * and the music are delivered by sfex_cd.c; the game only talks to the reader at start
 * (CdInit: status, init and unmute) and waits for two interrupts.
 *
 * The cdrom_* names are the ones the rest of psxrecomp uses: almost all the
 * answers are "no read in progress". */
#include "sfex_console.h"

#include "sfex_log.h"

#include <string.h>

#define IDLE      0x02u             /* state: motor running, nothing else */
#define IRQ_CD    2u
#define ACK_WAIT  50000             /* cycles until the "received", like a reader */
#define DONE_WAIT 80000             /* and until the "finished" */

extern void* iso_open(const char* path);
extern void  iso_close(void* image);
extern void  psx_irq_raise(uint32_t bit, uint32_t detail);

typedef struct Drive {
    uint8_t index, enable, flag, unread;    /* flag: 3 = received, 2 = finished */
    uint8_t waiting, then;                  /* next notice and the one after it */
    uint8_t request, spare;
    int32_t wait;                           /* cycles left for `waiting` */
} Drive;

static Drive s_drive;
static char  s_path[1024];
static void* s_image;

static void command(uint8_t code)
{
    if (code != 1 && code != 0x0A && code != 0x0C && code != 0x0B && code != 9)
        sfex_logf("sfex: CD command without an answer of our own: %02X\n", (unsigned)code);
    s_drive.waiting = 3;
    s_drive.then = code == 0x0A || code == 9 ? 2 : 0;       /* init and pause notify twice */
    s_drive.wait = ACK_WAIT;
}

void cdrom_advance(uint32_t cycles)
{
    Drive* d = &s_drive;
    if (!d->waiting) return;
    if (d->wait > 0) d->wait -= (int32_t)(cycles > 0x7FFFFFu ? 0x7FFFFFu : cycles);
    if (d->wait > 0 || d->flag) return;     /* the previous notice has not been handled yet */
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
    /* The image (or data/) stays mounted: sfex_cd.c and sfex_kernel.c read from there. */
    if (path && s_image) iso_close(s_image);
    if (path) s_image = iso_open(path);
    memset(&s_drive, 0, sizeof(s_drive));
    s_drive.enable = 0x1F;
}

/* --- save states: the earlier ones bring the whole reader, at rest -------------------- */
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
        s_drive.enable = 7;                 /* what CdInit leaves */
    }
    return 1;
}

/* --- the disc, for the launcher and the menu ------------------------------------------ */
int  cdrom_has_disc(void) { return s_image != NULL; }

/* --- what is no longer there ------------------------------------------------------------ */
