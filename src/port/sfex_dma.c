/* sfex2p-port: el envio de datos en bloque de la consola (DMA).
 *
 * Reemplaza dma.c y dma_gpu_ll.c de psxrecomp (2.000 lineas). El juego usa tres
 * de los siete canales: 2 (dibujo: la lista de cada cuadro y las texturas),
 * 4 (sonido) y 6 (dejar en blanco la tabla que ordena el dibujo). Los videos no
 * existen en este juego y los archivos los trae sfex_cd.c.
 *
 * Los datos se mueven en el acto. Lo que tarda es el aviso de "listo": un ciclo
 * por palabra al dibujo y 48 al sonido; con la lista, el juego se detiene hasta
 * que termina, como en la consola.
 *
 * Prueba: tools/prueba/dma/comparar.sh, contra dma.c. */
#include <stdint.h>
#include <string.h>

#include "dma.h"
#include "gpu.h"
#include "interrupts.h"
#include "psx_cycles.h"
#include "sfex_log.h"

extern uint8_t* memory_get_ram_ptr(void);
extern uint32_t psx_read_word(uint32_t addr);
extern void     psx_write_word(uint32_t addr, uint32_t value);
extern void     dirty_ram_mark_executable_range(uint32_t addr, uint32_t bytes);
extern void     spu_dma_write(uint32_t word);
extern uint32_t spu_dma_read(void);
extern uint32_t g_debug_last_store_pc;
extern void     psx_irq_raise(uint32_t bit, uint32_t detail);

#define RAM_MASK   0x001FFFFCu
#define RAM_BYTES  0x00200000u
#define LIST_END   0x00FFFFFFu
#define MAX_NODES  0x40000u              /* una lista en circulo no cuelga el juego */
#define MAX_WORDS  0x80000u
#define NEVER      0xFFFFFFFFu
enum { DRAW = 2, FILES = 3, SOUND = 4, ORDER = 6, CHANNELS = 7 };
enum { BUSY = 1 << 24, MANUAL = 1 << 28 };
enum { FROM_RAM = 1, BACKWARD = 2 };

typedef struct { uint32_t address, blocks, control; } Channel;
static Channel  s_ch[CHANNELS];
static struct { uint32_t on, words, cycles; } s_wait[CHANNELS];   /* lo que falta para el aviso */
static uint32_t s_enable, s_irq;                                   /* DPCR y DICR */

/* La ultima lista de dibujo: solo la guarda el estado (y la comparan las repeticiones). */
static struct {
    uint32_t start, last, next, count, nodes, words, empty;
    uint8_t  sent, endless;
} s_list = { .empty = 0 };
static uint32_t s_list_max;

/* Lo miran las escrituras a memoria de psxrecomp mientras se mueven datos. */
int      g_dma_exec_depth;
int      g_dma_cur_ch = -1;
uint32_t g_dma_cur_madr, g_dma_cur_bcr, g_dma_initiator_pc;

static int      usable(int ch)       { return s_enable >> (ch * 4 + 3) & 1u; }
static uint32_t pending(uint32_t v)  /* bit 31: hay un aviso sin atender */
{
    return (v & 1u << 15) || ((v & 1u << 23) && (v & 0x7F000000u)) ? 0x80000000u : 0;
}
static void tell(uint32_t before)
{
    if (!pending(before) && pending(s_irq)) psx_irq_raise(3, s_irq >> 24 & 0x7Fu);
}
static void done(int ch)
{
    const uint32_t before = s_irq;
    s_ch[ch].control &= ~(uint32_t)(BUSY | MANUAL);
    if (s_irq >> (16 + ch) & s_irq >> 23 & 1u) {
        s_irq |= 1u << (24 + ch);
        tell(before);
    }
}
static void done_later(int ch, uint32_t words, uint32_t cycles_each)
{
    if (!words) { done(ch); return; }
    s_wait[ch].on = 1;
    s_wait[ch].words = words;
    s_wait[ch].cycles = words * cycles_each;
}

static uint32_t length(int ch)
{
    uint32_t size = s_ch[ch].blocks & 0xFFFFu, count = s_ch[ch].blocks >> 16;
    if (!size) size = 0x10000u;
    if ((s_ch[ch].control >> 9 & 3u) != 1u) return size;
    return size * (count ? count : 1u);
}

/* --- dibujo ------------------------------------------------------------------------ */
/* La lista de un cuadro: grupos de ordenes enlazados, del fondo hacia adelante. */
static void draw_list(void)
{
    const uint8_t* const ram = memory_get_ram_ptr();
    uint32_t at = s_ch[DRAW].address & RAM_MASK, words = 0, head = 0;
    memset(&s_list, 0, sizeof s_list);
    s_list.start = at;
    s_list.empty = NEVER;
    s_list_max = MAX_NODES;
    while (s_list.nodes < MAX_NODES) {
        uint32_t copy[256];
        memcpy(&head, ram + at, 4);
        const uint32_t count = head >> 24;
        if (at + 4u + count * 4u <= RAM_BYTES) memcpy(copy, ram + at + 4u, count * 4u);
        else for (uint32_t i = 0; i < count; i++) memcpy(copy + i, ram + ((at + 4u + i * 4u) & RAM_MASK), 4);
        gpu_submit_gp0_node(at, count, copy);
        s_list.nodes++;
        words += count;
        if (!count) s_list.empty++;
        if ((head & LIST_END) == LIST_END) break;
        at = head & RAM_MASK;
    }
    s_list.last = at;
    s_list.next = head & LIST_END;
    s_list.count = head >> 24;
    s_list.words = words + s_list.nodes;
    s_list.sent = 1;
    s_list.endless = s_list.next != LIST_END;
    psx_advance_cycles(s_list.words);        /* el juego espera a que termine */
    psx_devices_service_to_now_cause(PSX_HR_REQUEST_GPU_HOLD);
    s_ch[DRAW].address = s_list.endless ? at : LIST_END;
    done(DRAW);
}

/* Texturas y ordenes sueltas. */
static void draw_block(void)
{
    const uint32_t mode = s_ch[DRAW].control >> 9 & 3u, step = s_ch[DRAW].control & BACKWARD ? -4u : 4u;
    uint32_t words = 0, at = s_ch[DRAW].address & RAM_MASK;
    if (mode == 1u) words = (s_ch[DRAW].blocks & 0xFFFFu) * (s_ch[DRAW].blocks >> 16);
    else if (s_ch[DRAW].control & FROM_RAM) words = length(DRAW);
    for (uint32_t i = 0; i < words; i++, at = (at + step) & RAM_MASK) {
        if (s_ch[DRAW].control & FROM_RAM) {
            const uint32_t word = psx_read_word(at);
            gpu_set_gp0_source(at);
            gpu_write_gp0(word);
        } else {
            psx_write_word(at, gpu_read_gpuread());
        }
    }
    if (words || mode == 1u) s_ch[DRAW].address = at;
    done_later(DRAW, words, 1);
}

/* --- sonido y tabla de orden ---------------------------------------------------------- */
static void sound(void)
{
    const uint32_t words = length(SOUND), step = s_ch[SOUND].control & BACKWARD ? -4u : 4u;
    uint32_t at = s_ch[SOUND].address & RAM_MASK;
    for (uint32_t i = 0; i < words; i++, at = (at + step) & RAM_MASK) {
        if (s_ch[SOUND].control & FROM_RAM) spu_dma_write(psx_read_word(at));
        else psx_write_word(at, spu_dma_read());
    }
    s_ch[SOUND].address = at;
    done_later(SOUND, words, 48);
}

/* Cada casillero apunta al anterior; el primero cierra la lista. */
static void order_table(void)
{
    uint32_t left = s_ch[ORDER].blocks & 0xFFFFu, at = s_ch[ORDER].address & RAM_MASK;
    if (!left) left = 0x10000u;
    for (; left; left--, at = (at - 4u) & RAM_MASK)
        psx_write_word(at, left == 1u ? LIST_END : (at - 4u) & LIST_END);
    done(ORDER);
}

static void start(int ch)
{
    const uint32_t mode = s_ch[ch].control >> 9 & 3u;
    const int list = ch == DRAW && mode == 2u;
    if (!usable(ch) || (ch == ORDER && !(s_ch[ch].control & MANUAL))) return;
    s_ch[ch].control &= ~(uint32_t)MANUAL;
    g_dma_initiator_pc = g_debug_last_store_pc;
    g_dma_exec_depth++;
    g_dma_cur_ch = ch;
    g_dma_cur_madr = s_ch[ch].address;
    g_dma_cur_bcr = s_ch[ch].blocks;
    if ((ch != DRAW && ch != SOUND && ch != ORDER) || (!list && length(ch) > MAX_WORDS)) {
        static int told;
        if (told++ < 8) sfex_logf("sfex: dma: pedido que no estaba previsto (canal %d, %08X %08X %08X)\n", ch,
                                  (unsigned)s_ch[ch].address, (unsigned)s_ch[ch].blocks, (unsigned)s_ch[ch].control);
        done(ch);
    } else if (list && (s_ch[ch].control & FROM_RAM)) draw_list();
    else if (ch == DRAW) draw_block();
    else if (ch == SOUND) sound();
    else order_table();
    g_dma_exec_depth--;
    g_dma_cur_ch = -1;
}

/* --- registros -------------------------------------------------------------------------- */
uint32_t dma_read(uint32_t addr)
{
    if (addr == 0x1F8010F0u) return s_enable;
    if (addr == 0x1F8010F4u) return s_irq | pending(s_irq);
    const uint32_t at = addr - 0x1F801080u;
    if (at >= CHANNELS * 16u) return 0;
    const Channel* const c = &s_ch[at >> 4];
    return (at & 15u) == 0 ? c->address : (at & 15u) == 4u ? c->blocks : (at & 15u) == 8u ? c->control : 0;
}
void dma_write_masked(uint32_t addr, uint32_t value, uint32_t mask)
{
    const uint32_t at = addr - 0x1F801080u;
    value &= mask;
    if (addr == 0x1F8010F0u) {
        s_enable = (s_enable & ~mask) | value;
    } else if (addr == 0x1F8010F4u) {            /* 24-30: escribir un 1 lo da por atendido */
        const uint32_t before = s_irq;
        s_irq = (s_irq & ~(0x00FF807Fu & mask)) | (value & 0x00FF807Fu);
        s_irq &= ~(value & 0x7F000000u);
        tell(before);
    } else if (at < CHANNELS * 16u) {
        Channel* const c = &s_ch[at >> 4];
        if ((at & 15u) == 0) c->address = (c->address & ~mask) | value;
        if ((at & 15u) == 4u) c->blocks = (c->blocks & ~mask) | value;
        if ((at & 15u) != 8u) return;
        c->control = (c->control & ~mask) | value;
        if (!(mask & BUSY)) return;
        if (c->control & BUSY) start((int)(at >> 4));
        else memset(&s_wait[at >> 4], 0, sizeof s_wait[0]);
    }
}
void dma_write(uint32_t addr, uint32_t value) { dma_write_masked(addr, value, 0xFFFFFFFFu); }

/* --- tiempo --------------------------------------------------------------------------------- */
void dma_advance(uint32_t cycles)
{
    if (!cycles) return;
    for (int ch = 0; ch < CHANNELS; ch++) {
        if (!s_wait[ch].on) continue;
        if (cycles < s_wait[ch].cycles) { s_wait[ch].cycles -= cycles; continue; }
        memset(&s_wait[ch], 0, sizeof s_wait[ch]);
        done(ch);
    }
}
uint32_t dma_cycles_to_internal_event(void)
{
    uint32_t best = NEVER;
    for (int ch = 0; ch < CHANNELS; ch++)
        if (s_wait[ch].on && s_wait[ch].cycles < best) best = s_wait[ch].cycles;
    return best;
}
uint32_t dma_cycles_to_irq(uint32_t i_mask) { return i_mask & 1u << 3 ? dma_cycles_to_internal_event() : NEVER; }
uint32_t dma_cycles_to_deliverable_irq(uint32_t i_mask)
{
    uint32_t best = NEVER;
    for (int ch = 0; ch < CHANNELS; ch++)
        if (s_wait[ch].on && s_wait[ch].cycles < best && (s_irq >> (16 + ch) & s_irq >> 23 & 1u)) best = s_wait[ch].cycles;
    return i_mask & 1u << 3 ? best : NEVER;
}

void dma_init(void)
{
    memset(s_ch, 0, sizeof s_ch);
    memset(s_wait, 0, sizeof s_wait);
    memset(&s_list, 0, sizeof s_list);
    s_list_max = 0;
    s_enable = 0x07654321u;
    s_irq = 0;
}

/* Un archivo que deja el port en la memoria (sfex_cd.c). */
int dma_host_cdrom_write(uint32_t dest, const uint8_t* src, uint32_t bytes, int lba)
{
    const uint32_t to = dest & RAM_MASK;
    (void)lba;
    if ((dest & 3u) || (bytes & 3u) || (!src && bytes) || bytes > RAM_BYTES - to) return 0;
    if (!bytes) return 1;
    const int ch = g_dma_cur_ch;
    const uint32_t address = g_dma_cur_madr, blocks = g_dma_cur_bcr;
    g_dma_exec_depth++;
    g_dma_cur_ch = FILES;
    g_dma_cur_bcr = bytes / 4u;
    for (uint32_t i = 0; i < bytes; i += 4u) {
        uint32_t word;
        memcpy(&word, src + i, 4);
        g_dma_cur_madr = to + i;
        psx_write_word(to + i, word);
    }
    dirty_ram_mark_executable_range(to, bytes);
    g_dma_cur_ch = ch;
    g_dma_cur_madr = address;
    g_dma_cur_bcr = blocks;
    g_dma_exec_depth--;
    return 1;
}
int dma_cdrom_transfer_active(void) { return 0; }

/* --- estados ----------------------------------------------------------------------------------- */
/* El mismo formato de dma.c: 84 (canales) + 8 + 54 (videos y lector: en cero)
 * + 44 (la ultima lista) + 63 (avisos pendientes). */
#define STATE_BYTES 253u
#define LIST_AT     146u
#define WAIT_AT     190u
static void put(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static uint32_t get(const uint8_t* p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

uint32_t dma_snapshot_bytes(void) { return STATE_BYTES; }
void dma_snapshot_write(uint8_t* p)
{
    const uint32_t list[10] = { s_list.start, s_list.last, s_list.next, s_list.count, s_list.count, 0,
                                s_list.nodes, s_list_max, s_list.words, s_list.empty };
    memset(p, 0, STATE_BYTES);
    for (int ch = 0; ch < CHANNELS; ch++) {
        put(p + ch * 12, s_ch[ch].address);
        put(p + ch * 12 + 4, s_ch[ch].blocks);
        put(p + ch * 12 + 8, s_ch[ch].control);
        p[WAIT_AT + ch * 9] = (uint8_t)s_wait[ch].on;
        put(p + WAIT_AT + ch * 9 + 1, s_wait[ch].words);
        put(p + WAIT_AT + ch * 9 + 5, s_wait[ch].cycles);
    }
    put(p + 84, s_enable);
    put(p + 88, s_irq);
    p[LIST_AT + 2] = s_list.sent;
    p[LIST_AT + 3] = s_list.endless;
    for (int i = 0; i < 10; i++) put(p + LIST_AT + 4 + i * 4, list[i]);
}
int dma_snapshot_read(const uint8_t* p, uint32_t size)
{
    uint32_t list[10];
    if (size != STATE_BYTES) return 0;
    for (int i = 0; i < 10; i++) list[i] = get(p + LIST_AT + 4 + i * 4);
    for (int ch = 0; ch < CHANNELS; ch++) {
        s_ch[ch].address = get(p + ch * 12);
        s_ch[ch].blocks = get(p + ch * 12 + 4);
        s_ch[ch].control = get(p + ch * 12 + 8);
        s_wait[ch].on = p[WAIT_AT + ch * 9];
        s_wait[ch].words = get(p + WAIT_AT + ch * 9 + 1);
        s_wait[ch].cycles = get(p + WAIT_AT + ch * 9 + 5);
    }
    s_enable = get(p + 84);
    s_irq = get(p + 88);
    s_list.sent = p[LIST_AT + 2];
    s_list.endless = p[LIST_AT + 3];
    s_list.start = list[0]; s_list.last = list[1]; s_list.next = list[2]; s_list.count = list[3];
    s_list.nodes = list[6]; s_list_max = list[7]; s_list.words = list[8]; s_list.empty = list[9];
    if (p[LIST_AT]) { s_wait[DRAW].on = 1; s_wait[DRAW].words = 1; s_wait[DRAW].cycles = 1; }   /* a medias: se da por terminada */
    return 1;
}
