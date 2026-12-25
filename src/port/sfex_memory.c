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
#include "crc32.h"
#include "mod_plugins.h"
#include "sfex_code.h"
#include "sfex_kernel.h"
#include "dma.h"
#include "gpu.h"
#include "mod_memory.h"
#include "pgxp.h"
#include "psx_cycles.h"
#include "psx_memory.h"
#define PSX_MEMORY_INTERNAL 1
#include "psx_direct_memory.h"
#include "sfex_log.h"
#include "sio.h"
#include "spu.h"
#include "timers.h"

#define RAM_BYTES   PSX_MAIN_RAM_RETAIL_BYTES
#define FAST_BYTES  0x400u
#define PAGE_SHIFT  12
#define PAGES       (RAM_BYTES >> PAGE_SHIFT)
#define SYSTEM_END  0x10000u             /* 64 KB del sistema */

static uint8_t s_ram[RAM_BYTES] __attribute__((aligned(16)));
static uint8_t s_fast[FAST_BYTES] __attribute__((aligned(16)));
uint8_t *g_psx_ram = s_ram, *g_psx_scratchpad = s_fast;
uint32_t g_psx_ram_size = RAM_BYTES, g_psx_ram_mask = RAM_BYTES - 1u;
uint8_t* memory_get_ram_ptr(void) { return s_ram; }
uint8_t* memory_get_scratchpad_ptr(void) { return s_fast; }

extern void     psx_irq_refresh_cause_ip2(void);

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
       WATCHED = 8 };                    /* tiene codigo de un modulo que ya se reviso (sfex_code.c) */
static uint8_t  s_page[PAGES];
static uint32_t s_version[PAGES];        /* sube al escribir en ese codigo; sus variables no cuentan */
static uint32_t s_code[RAM_BYTES / 128u]; /* que palabras son codigo: un bit cada una */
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
    if ((f & WATCHED) && (s_code[phys >> 7] >> (phys >> 2 & 31u) & 1u)) s_version[page]++;
    if (g_dma_exec_depth > 0 || g_host_store_depth > 0) pgxp_invalidate_word(phys);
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
    if (first) *first = 0;
    s_foreign = 0;
    for (uint32_t p = 0; p < PAGES; p++) s_page[p] &= (uint8_t)~FOREIGN;
    /* Una suma por pagina, la primera y la ultima incompletas. */
    for (uint32_t i = 0, at = 0; i < count && at < source_len; i++) {
        const uint32_t addr = source_phys + at, page = addr >> PAGE_SHIFT;
        uint32_t n = (1u << PAGE_SHIFT) - (addr & ((1u << PAGE_SHIFT) - 1u));
        if (n > source_len - at) n = source_len - at;
        if (page >= PAGES) break;
        if (phys != source_phys || at + n > len || crc32_compute(loaded + at, n) != crc[i]) {
            s_page[page] |= FOREIGN;
            if (!s_foreign++ && first) *first = page << PAGE_SHIFT;
        }
        at += n;
    }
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
int dirty_ram_text_image_range(uint32_t* lo, uint32_t* hi)
{
    if (lo) *lo = g_psx_text_write_lo;
    if (hi) *hi = g_psx_text_write_hi;
    return s_program != NULL;
}

/* Codigo de los modulos: sfex_code.c lo revisa una vez y pregunta si cambio. */
void sfex_code_watch(uint32_t phys, uint32_t len)
{
    uint32_t last;
    if (!last_page(phys, len, &last)) return;
    for (uint32_t p = phys >> PAGE_SHIFT; p <= last; p++) s_page[p] |= WATCHED;
    for (uint32_t at = phys & ~3u; at < phys + len && at < RAM_BYTES; at += 4u) s_code[at >> 7] |= 1u << (at >> 2 & 31u);
}
uint32_t sfex_code_version(uint32_t phys, uint32_t len)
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
}
void dirty_ram_reset_for_boot(void)
{
    for (uint32_t p = 0; p < PAGES; p++) {
        s_page[p] &= FOREIGN | WATCHED;
        s_version[p]++;                  /* la memoria se borro entera */
    }
    g_dirty_ram_code_gen++;
}

/* --- registros de los dispositivos -------------------------------------------------------- */
uint32_t i_stat, i_mask;                 /* avisos pendientes y permitidos */
static uint32_t s_control[16], s_ram_size, s_cache;     /* se guardan y se devuelven, nada mas */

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
            const uint32_t off = mask & 0x7FFu;
            i_stat = (i_stat & ~off) | (i_stat & lane & off);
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

/* --- lo que tarda una lectura (lo normal va dentro del codigo traducido) ----------- */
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
void     psx_cyc_load_word_timing_only(CPUState* c, uint32_t addr, uint32_t reg, uint32_t uses) { load_time(c, addr, 4u, reg, uses); }

/* --- escribir desde el port ---------------------------------------------------------------------------- */
int psx_mod_host_write_ram(uint32_t address, const void* data, uint32_t bytes)
{
    const uint8_t* p = data;
    const uint32_t phys = address & 0x1FFFFFFFu;
    if ((!p && bytes) || address >= 0xC0000000u || phys >= RAM_BYTES || bytes > RAM_BYTES - phys) return 0;
    while (bytes) {
        uint32_t word;
        if (address & 3u || bytes < 4u) {
            psx_host_write_byte(address++, *p++);
            bytes--;
            continue;
        }
        memcpy(&word, p, 4);
        psx_host_write_word(address, word);
        address += 4u;
        p += 4;
        bytes -= 4u;
    }
    return 1;
}
int psx_mod_dma_write_ram(uint32_t address, const void* data, uint32_t bytes, int lba) { return dma_host_cdrom_write(address, data, bytes, lba); }

/* --- arranque ----------------------------------------------------------------------------------------- */
uint32_t memory_get_bios_checksum(void) { return SFEX_KERNEL_ID; }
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
int      psx_mod_gpu_dma_memory_contains(uint32_t addr, uint32_t bytes) { (void)addr; (void)bytes; return 0; }
uint32_t psx_mod_gpu_dma_resolve_address(uint32_t addr) { return addr & (RAM_BYTES - 4u); }
uint32_t psx_gpu_packet_key(uint32_t addr) { return addr & (RAM_BYTES - 4u); }
int      psx_mod_memory_begin_session(int own) { (void)own; return 1; }
/* Sin BIOS traducida: no hay nada que comparar con su ROM. */
/* Contadores de prueba. */
PSXDirectMemoryStats g_psx_direct_memory_stats;
PSXMemoryWidthStats  g_psx_memory_width_stats;
uint64_t psx_hr_runtime_fast_loads[3], psx_hr_bus_callbacks[2][3];
uint64_t g_guest_store_count, g_shadow_mmio_hits;
int      g_psx_track_last_store, g_shadow_mmio_watch;
uint32_t g_guest_last_store_addr = 0xFFFFFFFFu, g_guest_last_store_val;
