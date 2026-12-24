/* sfex2p-port: la memoria de la consola.
 *
 * Reemplaza memory.c de psxrecomp (3.100 lineas). El juego usa 2 MB de memoria,
 * 1 KB rapido y los registros de los dispositivos; lo demas no existe y queda
 * anotado en sfex_port.log si alguna vez se pide.
 *
 * Tambien vigila el codigo: el programa del juego esta traducido de antemano,
 * asi que si alguien escribe encima, esa parte ya no se puede usar traducida.
 * De cada pagina de 4 KB se anota si cambio, y con eso se decide. */
#include <stdint.h>
#include <string.h>

#include "cdrom.h"
#include "cpu_state.h"
#include "dirty_ram_interp.h"
#include "dma.h"
#include "gpu.h"
#include "mod_memory.h"
#include "pgxp.h"
#include "psx_bios_image.h"
#include "psx_cycles.h"
#include "psx_memory.h"
#define PSX_MEMORY_INTERNAL 1
#include "psx_direct_memory.h"
#include "sfex_log.h"
#include "sio.h"
#include "spu.h"
#include "text_source_guard.h"
#include "timers.h"

#define RAM_BYTES   PSX_MAIN_RAM_RETAIL_BYTES
#define FAST_BYTES  0x400u
#define PAGE_SHIFT  12
#define PAGES       (RAM_BYTES >> PAGE_SHIFT)
#define SYSTEM_END  0x10000u             /* 64 KB del sistema */

static uint8_t s_ram[RAM_BYTES] __attribute__((aligned(16)));
static uint8_t s_fast[FAST_BYTES] __attribute__((aligned(16)));
uint8_t *g_psx_ram = s_ram, *g_psx_scratchpad = s_fast;
uint8_t* memory_get_ram_ptr(void) { return s_ram; }
uint8_t* memory_get_scratchpad_ptr(void) { return s_fast; }

extern void     psx_irq_refresh_cause_ip2(void);
extern void     overlay_loader_note_code_write(void);
extern void     overlay_loader_active_write_check(uint32_t phys, uint32_t size);
extern void     overlay_loader_resync_validation_after_restore(void);

static uint32_t unexpected(const char* what, uint32_t addr, uint32_t answer)
{
    static int told;
    extern uint32_t g_debug_last_store_pc;
    if (told++ < 16) sfex_logf("sfex: memoria: %s %08X no estaba prevista (PC %08X)\n", what, (unsigned)addr, (unsigned)g_debug_last_store_pc);
    return answer;
}

/* --- vigilancia del codigo ------------------------------------------------------------- */
enum { DIRTY = 1,                        /* cargo codigo aca, o es del sistema y se escribio */
       CHANGED = 2,                      /* se escribio algo distinto del programa del disco */
       FOREIGN = 4,                      /* el programa del disco no es el que se tradujo */
       WATCHED = 8 };                    /* tiene codigo cargado que alguien ya reviso */
static uint8_t  s_page[PAGES];
static uint32_t s_version[PAGES];        /* sube con cada escritura en una pagina WATCHED */
static const uint8_t* s_program;         /* el programa, como viene en el disco */
uint32_t g_psx_text_write_lo, g_psx_text_write_hi;
uint32_t g_dirty_ram_code_gen = 1;
static uint32_t s_foreign;
static uint64_t s_refused, s_mismatches;
static uint32_t s_mismatch[5];           /* rango, largo, direccion, byte actual, byte del disco */

static int last_page(uint32_t phys, uint32_t len, uint32_t* last)
{
    if (!len || phys >= RAM_BYTES) return 0;
    const uint32_t end = phys + len - 1u;
    *last = (end >= RAM_BYTES || end < phys ? RAM_BYTES - 1u : end) >> PAGE_SHIFT;
    return 1;
}

/* Cada escritura en la memoria pasa por aca, antes de hacerse. */
static inline void note_write(uint32_t phys, uint32_t value, uint32_t size)
{
    const uint32_t page = phys >> PAGE_SHIFT, f = s_page[page];
    if (phys < SYSTEM_END && !(f & DIRTY)) {
        s_page[page] |= DIRTY;
        g_dirty_ram_code_gen++;
    }
    if (s_program && !(f & CHANGED) && phys >= g_psx_text_write_lo && phys + size <= g_psx_text_write_hi &&
        memcmp(s_program + (phys - g_psx_text_write_lo), &value, size))
        s_page[page] |= CHANGED;
    if (g_dirty_ram_exec_page_bitmap[page >> 5] >> (page & 31u) & 1u) {      /* el interprete paso por aca */
        const uint32_t words = 4096u / 4u / 32u;
        memset(&g_dirty_ram_exec_pc_bitmap[page * words], 0, words * sizeof(uint32_t));
        dirty_ram_dispatch_evidence_clear(page * words, words);
        g_dirty_ram_exec_page_bitmap[page >> 5] &= ~(1u << (page & 31u));
    }
    if (f & WATCHED) {
        s_version[page]++;
        overlay_loader_note_code_write();
        overlay_loader_active_write_check(phys, size);
    }
    if (g_dma_exec_depth > 0 || g_host_store_depth > 0) pgxp_invalidate_word(phys);
}

int dirty_ram_is_dirty(uint32_t phys)
{
    phys = psx_ram_map_read(phys);
    return phys < RAM_BYTES && (phys_is_overlay_region(phys) || (s_page[phys >> PAGE_SHIFT] & DIRTY));
}
/* Se cargo codigo en este rango. */
void dirty_ram_mark_executable_range(uint32_t phys, uint32_t len)
{
    uint32_t last;
    if (!last_page(phys, len, &last)) return;
    for (uint32_t p = phys >> PAGE_SHIFT; p <= last; p++) s_page[p] |= DIRTY;
    g_dirty_ram_code_gen++;
}
/* El juego empieza: su programa recien cargado cuenta como limpio. */
void dirty_ram_clear_image_baseline(void)
{
    const uint32_t end = g_overlay_region_floor < RAM_BYTES ? g_overlay_region_floor : RAM_BYTES;
    const uint32_t start = g_text_image_lo > SYSTEM_END ? g_text_image_lo : SYSTEM_END;
    for (uint32_t p = start >> PAGE_SHIFT; start < end && p <= (end - 1u) >> PAGE_SHIFT; p++) s_page[p] &= (uint8_t)~DIRTY;
}
/* Los estados guardan que paginas tienen codigo cargado. */
uint32_t dirty_ram_get_bitmap_word_count(void) { return PAGES / 32u; }
uint32_t dirty_ram_get_bitmap_word(uint32_t word)
{
    uint32_t bits = 0;
    for (uint32_t i = 0; word < PAGES / 32u && i < 32u; i++) bits |= (uint32_t)(s_page[word * 32u + i] & DIRTY) << i;
    return bits;
}
void dirty_ram_set_bitmap_words(const uint32_t* words, uint32_t count)
{
    for (uint32_t p = 0; p < PAGES; p++)
        s_page[p] = (uint8_t)((s_page[p] & ~DIRTY) | (p >> 5 < count ? words[p >> 5] >> (p & 31u) & 1u : 0u));
    g_dirty_ram_code_gen++;
}

void dirty_ram_register_text_image(uint32_t phys, const uint8_t* bytes, uint32_t len)
{
    if (!bytes || !len || phys >= RAM_BYTES) return;
    s_program = bytes;
    g_psx_text_write_lo = phys;
    g_psx_text_write_hi = phys + (len < RAM_BYTES - phys ? len : RAM_BYTES - phys);
    for (uint32_t p = 0; p < PAGES; p++) s_page[p] &= (uint8_t)~(CHANGED | FOREIGN);
    s_foreign = 0;
    s_refused = s_mismatches = 0;
    memset(s_mismatch, 0, sizeof s_mismatch);
}
int dirty_ram_text_image_registered(void) { return s_program != NULL; }
/* Compara el programa del disco con la firma del que se tradujo. */
uint32_t dirty_ram_text_note_source_image(const uint8_t* loaded, uint32_t phys, uint32_t len, const uint32_t* crc,
                                          uint32_t count, uint32_t source_phys, uint32_t source_len, uint32_t* first)
{
    uint32_t bits[PAGES / 32u] = { 0 };
    if (first) *first = 0;
    s_foreign = 0;
    if (phys < RAM_BYTES)
        s_foreign = psx_text_source_mismatch(loaded, phys, len < RAM_BYTES - phys ? len : RAM_BYTES - phys, crc, count,
                                             source_phys, source_len, bits, PAGES / 32u, first);
    for (uint32_t p = 0; p < PAGES; p++)
        s_page[p] = (uint8_t)((s_page[p] & ~FOREIGN) | (bits[p >> 5] >> (p & 31u) & 1u ? FOREIGN : 0));
    return s_foreign;
}

/* Se puede usar la version traducida de estos rangos {inicio, largo}? */
static int refuse(void) { s_refused++; return 0; }
int dirty_ram_text_native_ok_ranges_from(const uint32_t* ranges, uint32_t count, uint32_t pc)
{
    (void)pc;
    if (!s_program || !ranges || !count) return 0;
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t phys = ranges[i * 2u] & 0x1FFFFFFFu, len = ranges[i * 2u + 1u];
        if (!len || phys < g_psx_text_write_lo || phys >= g_psx_text_write_hi || len > g_psx_text_write_hi - phys) return refuse();
        uint32_t seen = 0;
        for (uint32_t p = phys >> PAGE_SHIFT; p <= (phys + len - 1u) >> PAGE_SHIFT; p++)
            seen |= s_page[p] | (uint32_t)phys_is_overlay_region(p << PAGE_SHIFT);
        if (seen & FOREIGN) return refuse();
        if (!(seen & (DIRTY | CHANGED))) continue;
        const uint8_t *live = s_ram + phys, *disc = s_program + (phys - g_psx_text_write_lo);
        if (!memcmp(live, disc, len)) continue;      /* se escribio en la pagina, no en este codigo */
        uint32_t at = 0;
        while (live[at] == disc[at]) at++;
        s_mismatches++;
        s_mismatch[0] = phys; s_mismatch[1] = len; s_mismatch[2] = phys + at; s_mismatch[3] = live[at]; s_mismatch[4] = disc[at];
        return refuse();
    }
    return 1;
}
int dirty_ram_text_native_ok_ranges(const uint32_t* ranges, uint32_t count) { return dirty_ram_text_native_ok_ranges_from(ranges, count, 0); }
/* Para el informe de cierre. */
uint64_t dirty_ram_text_native_blocked(void) { return s_refused; }
uint32_t dirty_ram_text_diverged_pages(void) { return 0; }
void dirty_ram_text_exact_mismatch_stats(uint64_t* count, uint32_t out[5])
{
    if (count) *count = s_mismatches;
    if (out) memcpy(out, s_mismatch, sizeof s_mismatch);
}
int dirty_ram_text_image_range(uint32_t* lo, uint32_t* hi)
{
    if (lo) *lo = g_psx_text_write_lo;
    if (hi) *hi = g_psx_text_write_hi;
    return s_program != NULL;
}

/* El cargador (overlay_loader.c) pide que le avisen si cambia lo que reviso. */
void overlay_watch_set_range(uint32_t phys, uint32_t len)
{
    uint32_t last;
    if (last_page(phys, len, &last)) for (uint32_t p = phys >> PAGE_SHIFT; p <= last; p++) s_page[p] |= WATCHED;
}
uint32_t overlay_watch_pagegen_sum(uint32_t phys, uint32_t len)
{
    uint32_t last, sum = 0;
    if (last_page(phys, len, &last)) for (uint32_t p = phys >> PAGE_SHIFT; p <= last; p++) sum += s_version[p];
    return sum;
}
/* Un estado cargado reemplaza la memoria entera sin pasar por note_write. */
void overlay_watch_invalidate_after_ram_restore(void)
{
    for (uint32_t p = 0; p < PAGES; p++) {
        const uint32_t start = p << PAGE_SHIFT, end = start + (1u << PAGE_SHIFT);
        const uint32_t lo = start > g_psx_text_write_lo ? start : g_psx_text_write_lo;
        const uint32_t hi = end < g_psx_text_write_hi ? end : g_psx_text_write_hi;
        s_version[p]++;
        s_page[p] &= (uint8_t)~CHANGED;
        if (s_program && lo < hi && memcmp(s_ram + lo, s_program + (lo - g_psx_text_write_lo), hi - lo)) s_page[p] |= CHANGED;
    }
    overlay_loader_note_code_write();
    overlay_loader_resync_validation_after_restore();
}
void dirty_ram_reset_for_boot(void)
{
    for (uint32_t p = 0; p < PAGES; p++) s_page[p] &= FOREIGN;
    memset(s_version, 0, sizeof s_version);
    memset(g_dirty_ram_exec_page_bitmap, 0, sizeof g_dirty_ram_exec_page_bitmap);
    memset(g_dirty_ram_exec_pc_bitmap, 0, sizeof g_dirty_ram_exec_pc_bitmap);
    dirty_ram_dispatch_evidence_clear(0u, DIRTY_RAM_EXEC_BITMAP_WORDS);
    g_dirty_ram_code_gen++;
}

/* --- registros de los dispositivos -------------------------------------------------------- */
uint32_t i_stat, i_mask;                 /* avisos pendientes y permitidos */
uint64_t g_vblank_ack_count;
static uint32_t s_control[16], s_ram_size, s_cache;     /* se guardan y se devuelven, nada mas */

void memory_control_get(uint32_t out[PSX_MEMORY_CONTROL_WORDS])
{
    memcpy(out, s_control, sizeof s_control);
    out[16] = s_ram_size;
    out[17] = s_cache;
}
void memory_control_set(const uint32_t in[PSX_MEMORY_CONTROL_WORDS])
{
    memcpy(s_control, in, sizeof s_control);
    s_ram_size = in[16];
    s_cache = in[17];
}

/* Registros que son un simple numero de 32 bits. */
static uint32_t* plain_register(uint32_t addr)
{
    if (addr < 0x1F801040u) return &s_control[(addr & 0x3Fu) >> 2];
    switch (addr & ~3u) {
    case 0x1F801060u: return &s_ram_size;
    case 0x1F801070u: return &i_stat;
    case 0x1F801074u: return &i_mask;
    default: return NULL;
    }
}
enum { SIO = 0x1F801040, DMA = 0x1F801080, TIMERS = 0x1F801100, CD = 0x1F801800, GP0 = 0x1F801810, GP1 = 0x1F801814,
       SPU = 0x1F801C00, POST = 0x1F802000, IO_END = 0x1F804000 };
static inline int within(uint32_t addr, uint32_t start, uint32_t len) { return addr - start < len; }

static uint32_t io_read(uint32_t addr, uint32_t size)
{
    const uint32_t shift = 8u * (addr & 3u);
    const uint32_t* plain;
    psx_devices_mmio_sync();
    if ((plain = plain_register(addr)) != NULL) return *plain >> shift;
    if (within(addr, SIO, 0x20)) return sio_read(size == 1u ? addr & ~3u : addr);
    if (within(addr, DMA, 0x80)) return dma_read(addr & ~3u) >> shift;
    if (within(addr, TIMERS, 0x30) && size > 1u) return timers_read(addr);
    if (within(addr, CD, 0x10) && size != 2u) return cdrom_read(CD | (addr & 3u));
    if (within(addr, SPU, 0x400) && size == 2u) return spu_read(addr);
    if (within(addr, SPU, 0x400) && size == 4u) {
        const uint32_t low = spu_read(addr) & 0xFFFFu;
        return low | spu_read(addr + 2u) << 16;
    }
    if (addr == GP0 && size == 4u) return gpu_read_gpuread();
    if (addr == GP1 && size == 4u) return gpu_read_gpustat();
    if (within(addr, POST, 0x1000)) return 0;
    return unexpected("lectura de", addr, 0);
}

static void io_write(uint32_t addr, uint32_t value, uint32_t size)
{
    const uint32_t shift = 8u * (addr & 3u), mask = (size == 4u ? 0xFFFFFFFFu : (1u << 8u * size) - 1u) << shift;
    const uint32_t lane = value << shift & mask;
    uint32_t* plain;
    psx_devices_mmio_sync();
    if ((plain = plain_register(addr)) != NULL) {
        if (plain == &i_stat) {                          /* escribir 0 en un aviso lo da por atendido */
            const uint32_t before = i_stat, off = mask & 0x7FFu;
            i_stat = (i_stat & ~off) | (i_stat & lane & off);
            g_vblank_ack_count += before & ~i_stat & 1u;
        } else {
            *plain = (*plain & ~mask) | lane;
            if (plain == &i_mask) i_mask &= 0x7FFu;
        }
        if (plain == &i_stat || plain == &i_mask) psx_irq_refresh_cause_ip2();
    }
    else if (within(addr, SIO, 0x20)) sio_write(size == 1u ? addr & ~3u : addr, value);
    else if (within(addr, DMA, 0x80)) dma_write_masked(addr & ~3u, lane, mask);
    else if (within(addr, TIMERS, 0x30) && size > 1u) timers_write(addr, value);
    else if (within(addr, CD, 0x10) && size != 2u) cdrom_write(CD | (addr & 3u), value);
    else if (within(addr, SPU, 0x400) && size == 2u) spu_write(addr, value);
    else if (within(addr, SPU, 0x400) && size == 4u) {
        spu_write(addr, value & 0xFFFFu);
        spu_write(addr + 2u, value >> 16);
    }
    else if (addr == GP0 && size == 4u) { gpu_set_gp0_source(addr); gpu_write_gp0(value); }
    else if (addr == GP1 && size == 4u) gpu_write_gp1(value);
    else if (!within(addr, POST, 0x1000)) unexpected("escritura en", addr, 0);
}

/* --- leer y escribir ------------------------------------------------------------------------- */
int g_host_store_depth;                  /* escribe el port, no el juego */
const uint32_t* g_psx_memory_sr_ptr;
void memory_set_sr_ptr(const uint32_t* p) { g_psx_memory_sr_ptr = p; }

/* Donde esta el dato, o NULL si no es memoria. */
static inline uint8_t* place(uint32_t addr, uint32_t phys)
{
    if (addr >= 0xC0000000u) return NULL;
    if (phys < PSX_MAIN_RAM_WINDOW_BYTES) return s_ram + (phys & (RAM_BYTES - 1u));
    return phys - 0x1F800000u < FAST_BYTES ? s_fast + (phys & (FAST_BYTES - 1u)) : NULL;
}
static uint32_t __attribute__((noinline)) read_other(uint32_t addr, uint32_t size)
{
    const uint32_t phys = addr & 0x1FFFFFFFu;
    if (addr >= 0xC0000000u) return addr == 0xFFFE0130u && size == 4u ? s_cache : unexpected("lectura de", addr, 0);
    if (within(phys, 0x1F801000u, IO_END - 0x1F801000u)) return io_read(phys, size);
    if (within(phys, 0x1F000000u, 0x800000u)) return unexpected("lectura de", addr, 0xFFFFFFFFu);
    return unexpected("lectura de", addr, 0);
}
static void __attribute__((noinline)) write_other(uint32_t addr, uint32_t value, uint32_t size)
{
    const uint32_t phys = addr & 0x1FFFFFFFu;
    if (addr == 0xFFFE0130u && size == 4u) s_cache = value;
    else if (addr < 0xC0000000u && within(phys, 0x1F801000u, IO_END - 0x1F801000u)) io_write(phys, value, size);
    else unexpected("escritura en", addr, 0);
}

/* El juego nunca usa direcciones mal alineadas; el port podria. */
static uint32_t read_bytes(uint32_t addr, uint32_t size)
{
    uint32_t v = 0;
    for (uint32_t i = 0; i < size; i++) v |= (uint32_t)psx_read_byte(addr + i) << 8u * i;
    return v;
}
static void write_bytes(uint32_t addr, uint32_t value, uint32_t size)
{
    for (uint32_t i = 0; i < size; i++) psx_write_byte(addr + i, (uint8_t)(value >> 8u * i));
}
static inline uint32_t read_any(uint32_t addr, uint32_t size)
{
    const uint8_t* const p = place(addr, addr & 0x1FFFFFFFu);
    uint32_t v = 0;
    if (!p) return read_other(addr, size);
    if (addr & (size - 1u)) return read_bytes(addr, size);
    memcpy(&v, p, size);
    return v;
}
static inline void write_any(uint32_t addr, uint32_t value, uint32_t size)
{
    uint8_t* const p = place(addr, addr & 0x1FFFFFFFu);
    if (g_overlay_flush_pending_cycles) g_overlay_flush_pending_cycles();
    if (!p) { write_other(addr, value, size); return; }
    if (addr & (size - 1u)) { write_bytes(addr, value, size); return; }
    if (p < s_ram + RAM_BYTES && p >= s_ram) note_write((uint32_t)(p - s_ram), value, size);
    else if (g_dma_exec_depth > 0 || g_host_store_depth > 0) pgxp_invalidate_word(addr & 0x1FFFFFFFu);
    memcpy(p, &value, size);
}
uint32_t psx_read_word(uint32_t addr) { return read_any(addr, 4u); }
uint16_t psx_read_half(uint32_t addr) { return (uint16_t)read_any(addr, 2u); }
uint8_t  psx_read_byte(uint32_t addr) { return (uint8_t)read_any(addr, 1u); }
void psx_write_word(uint32_t addr, uint32_t v) { write_any(addr, v, 4u); }
void psx_write_half(uint32_t addr, uint16_t v) { write_any(addr, v, 2u); }
void psx_write_byte(uint32_t addr, uint8_t v) { write_any(addr, v, 1u); }
void psx_host_write_word(uint32_t addr, uint32_t v) { g_host_store_depth++; write_any(addr, v, 4u); g_host_store_depth--; }
void psx_host_write_half(uint32_t addr, uint16_t v) { g_host_store_depth++; write_any(addr, v, 2u); g_host_store_depth--; }
void psx_host_write_byte(uint32_t addr, uint8_t v) { g_host_store_depth++; write_any(addr, v, 1u); g_host_store_depth--; }
/* Mirar sin tocar nada. */
int psx_peek_word(uint32_t addr, uint32_t* out)
{
    const uint8_t* const p = place(addr, addr & 0x1FFFFFFFu);
    if (!p || (addr & 3u)) return 0;
    if (out) memcpy(out, p, 4);
    return 1;
}
uint32_t psx_peek_word_untraced(uint32_t addr) { uint32_t v = 0; psx_peek_word(addr, &v); return v; }

/* --- lo que tarda una lectura (para el interprete; el codigo traducido lo lleva dentro) ----------- */
int g_psx_load_delay = 1;
int psx_load_delay_enabled(void) { return 1; }

static uint32_t device_wait(uint32_t phys, uint32_t size)
{
    if (phys < PSX_MAIN_RAM_WINDOW_BYTES) return 3u;
    if (within(phys, SPU, 0x400)) return size == 4u ? 36u : 16u;
    if (within(phys, CD, 0x10)) return 6u * size;
    return within(phys, 0x1F801000u, 0x24) || within(phys, SIO, 0x20) || within(phys, 0x1F801070u, 8) ||
           within(phys, DMA, 0x80) || within(phys, TIMERS, 0x40) || within(phys, GP0, 8) || within(phys, 0x1F801820u, 8);
}
static void read_time(CPUState* cpu, uint32_t phys, uint32_t size, uint32_t finish, uint32_t reg)
{
    cpu->read_absorb[cpu->read_absorb_which] = 0;
    cpu->read_absorb_which = 0;
    cpu->ld_absorb = 0;
    if (!within(phys, 0x1F800000u, FAST_BYTES)) {
        cpu->ld_absorb = device_wait(phys, size) + finish;
        psx_cpu_charge((cpu->read_fudge >> 4 & 2u) + cpu->ld_absorb);
    }
    cpu->ld_which_t = (uint8_t)reg;
}
static void load_time(CPUState* cpu, uint32_t addr, uint32_t size, uint32_t reg, uint32_t uses)
{
    psx_cyc_base(cpu);
    psx_cyc_deps(cpu, uses);
    if (cpu->ld_which_t == reg) cpu->ld_which_t = 0;
    psx_cyc_lds(cpu);
    read_time(cpu, addr & 0x1FFFFFFFu, size, 2u, reg);
}
uint32_t psx_cyc_load_word_slow(CPUState* c, uint32_t addr, uint32_t reg, uint32_t uses) { load_time(c, addr, 4u, reg, uses); return psx_read_word(addr); }
uint16_t psx_cyc_load_half_slow(CPUState* c, uint32_t addr, uint32_t reg, uint32_t uses) { load_time(c, addr, 2u, reg, uses); return psx_read_half(addr); }
uint8_t  psx_cyc_load_byte(CPUState* c, uint32_t addr, uint32_t reg, uint32_t uses) { load_time(c, addr, 1u, reg, uses); return psx_read_byte(addr); }
void     psx_cyc_load_word_timing_only(CPUState* c, uint32_t addr, uint32_t reg, uint32_t uses) { load_time(c, addr, 4u, reg, uses); }
uint32_t psx_cyc_lwc2_read(CPUState* c, uint32_t addr) { read_time(c, addr & 0x1FFFFFFFu, 4u, 1u, 0x20u); return psx_read_word(addr); }

/* --- arranque ----------------------------------------------------------------------------------------- */
uint32_t memory_get_bios_checksum(void) { return psx_bios_image.image_wordsum; }
void memory_init(const char* bios)
{
    (void)bios;                          /* el sistema es del port (sfex_kernel.c): no hay archivo que leer */
    memset(s_ram, 0, sizeof s_ram);
    memset(s_fast, 0, sizeof s_fast);
    memset(s_control, 0, sizeof s_control);
    s_ram_size = i_stat = i_mask = 0;
    dirty_ram_reset_for_boot();
}

/* --- lo que preguntan otras partes de psxrecomp y el port no usa ------------------------------------------- */
/* Sin memoria aparte para mods: los del port trabajan en la del juego. */
uint32_t psx_mod_memory_alloc(uint32_t size, uint32_t align) { (void)size; (void)align; return 0; }
uint32_t psx_mod_gpu_dma_memory_alloc(uint32_t size, uint32_t align) { (void)size; (void)align; return 0; }
int      psx_mod_gpu_dma_memory_contains(uint32_t addr, uint32_t bytes) { (void)addr; (void)bytes; return 0; }
uint32_t psx_mod_gpu_dma_resolve_address(uint32_t addr) { return addr & (RAM_BYTES - 4u); }
uint32_t psx_gpu_packet_key(uint32_t addr) { return addr & (RAM_BYTES - 4u); }
int      psx_mod_memory_begin_session(int own) { (void)own; return 1; }
uint32_t psx_mod_memory_snapshot_bytes(void) { return 0; }
uint32_t psx_mod_memory_layout_cookie(void) { return 0; }
void     psx_mod_memory_snapshot_write(uint8_t* out) { (void)out; }
int      psx_mod_memory_snapshot_read(const uint8_t* data, uint32_t size) { (void)data; (void)size; return 0; }
int      psx_mod_memory_snapshot_validate(const uint8_t* data, uint32_t size) { (void)data; (void)size; return 0; }
/* Sin BIOS traducida: no hay nada que comparar con su ROM. */
int      psx_kernel_bless_dispatchable(uint32_t phys) { (void)phys; return 0; }
int      psx_kernel_patch_range_ends_at(uint32_t phys) { (void)phys; return 0; }
void     psx_kernel_bless_note_range(uint32_t phys, uint32_t len) { (void)phys; (void)len; }
int      psx_kernel_bless_state(void) { return 0; }
void     psx_kernel_bless_stats(uint64_t out[8]) { memset(out, 0, 8 * sizeof *out); }
void     psx_kernel_bless_paranoid_stats(uint64_t out[5]) { memset(out, 0, 5 * sizeof *out); }
int      psx_kernel_bless_table_fits(uint32_t* entries, uint32_t* room) { if (entries) *entries = 0; if (room) *room = 0; return 1; }
/* Contadores de prueba. */
PSXDirectMemoryStats g_psx_direct_memory_stats;
PSXMemoryWidthStats  g_psx_memory_width_stats;
uint64_t psx_hr_runtime_fast_loads[3], psx_hr_bus_callbacks[2][3];
uint64_t g_guest_store_count, g_shadow_mmio_hits;
int      g_psx_track_last_store, g_shadow_mmio_watch;
uint32_t g_guest_last_store_addr = 0xFFFFFFFFu, g_guest_last_store_val;
const PSXDirectMemoryView* psx_direct_memory_host_view(void) { static const PSXDirectMemoryView none; return &none; }
