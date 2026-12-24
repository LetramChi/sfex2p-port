/* sfex2p-port: savestates.
 *
 * Reemplaza boot_state.c, savestate.c y mod_snapshot.c de psxrecomp. El archivo es el
 * mismo de siempre, asi que los estados y repeticiones ya guardados abren:
 *
 *   9 palabras: "PSXB", 15, nucleo, entrada del juego, traductor, 0x29, 18, cuantos
 *   bloques, identidad (sfex_execution.h). Despues los bloques: tipo, 1 si va
 *   comprimido, largo (64 bits) y los datos (comprimidos: largo real + zlib).
 *
 * Primero se revisa el archivo entero y despues se aplica. Guardar y cargar esperan a
 * un punto entre dos bloques de codigo (savestate_poll, que llama sfex_irq.c); si una
 * carga falla a mitad de camino vuelve a como estaba. */
#include <recomp_persistence/atomic_file.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <zlib.h>
#ifdef _WIN32
#include <direct.h>
#endif

#include "boot_state.h"
#include "dirty_ram_interp.h"
#include "execution_profile.h"
#include "fntrace.h"
#include "func_override.h"
#include "gpu.h"
#include "gpu_render.h"
#include "interrupts.h"
#include "memcard.h"
#include "psx_cycles.h"
#include "psx_icache.h"
#include "psx_memory.h"
#include "psx_scheduler.h"
#include "savestate.h"
#include "sfex_log.h"
#include "sfex_state.h"

#define RAM_BYTES     0x200000u
#define FAST_BYTES    0x400u
#define VRAM_BYTES    (1024u * 512u * 2u)
#define CPU_BYTES     524u
#define TIMER_BYTES   48u
#define WAIT_BYTES    48u
#define LOAD_BYTES    36u               /* lectura a medias del interprete: siempre en cero */
#define HEADER        36u
#define MOST          (64u * 1024u * 1024u)
#define TRANSLATOR    0x729ED52Cu       /* solo se escribe: lo miraban las versiones anteriores */
#define GIVE_UP       (2ull * 33868800ull)   /* 2 segundos del juego */

extern uint32_t i_stat, i_mask, g_psx_icache_tv[1024];
extern uint8_t* memory_get_ram_ptr(void);
extern uint8_t* memory_get_scratchpad_ptr(void);
extern void timers_get_snapshot(uint16_t*, uint32_t*, uint16_t*, int32_t*, uint32_t*);
extern void timers_set_snapshot(const uint16_t*, const uint32_t*, const uint16_t*, const int32_t*, const uint32_t*);
extern uint8_t* spu_get_ram_ptr(void);
extern uint32_t spu_get_ram_bytes(void);
extern void spu_catch_up(void);
extern int  psx_mod_function_entry_active(void);
#define PART(n) extern uint32_t n##_snapshot_bytes(void); extern void n##_snapshot_write(uint8_t*); \
                extern int n##_snapshot_read(const uint8_t*, uint32_t);
PART(gpu) PART(spu) PART(cdrom) PART(dma) PART(sio) PART(mdec) PART(spu_cd)
extern int cdrom_snapshot_validate(const uint8_t*, uint32_t), sio_snapshot_validate(const uint8_t*, uint32_t);
extern int mdec_snapshot_validate(const uint8_t*, uint32_t);

int g_psx_savestate_pending;
int g_boot_state_cpu_timing_restored;    /* el estado traia las esperas del procesador (sfex_time.c) */
const SfexStateProbe* g_sfex_state_probe;

/* --- armar un estado ------------------------------------------------------------------------- */
typedef struct { uint8_t* data; size_t len, cap; int failed; } Out;

static uint8_t* room(Out* o, size_t n)
{
    if (o->failed || o->len + n > o->cap) {
        const size_t cap = o->len + n + 65536u;
        uint8_t* const p = o->failed ? NULL : (uint8_t*)realloc(o->data, cap);
        if (!p) { o->failed = 1; return NULL; }
        o->data = p;
        o->cap = cap;
    }
    o->len += n;
    return o->data + o->len - n;
}
static uint8_t* block_as(Out* o, uint32_t tag, uint32_t packed, size_t n)
{
    uint8_t* const p = room(o, 16u + n);
    const uint32_t head[4] = { tag, packed, (uint32_t)n, 0 };
    if (!p) return NULL;
    memcpy(p, head, sizeof head);
    return p + 16u;
}
static uint8_t* block(Out* o, uint32_t tag, size_t n) { return block_as(o, tag, 0, n); }
static void block_from(Out* o, uint32_t tag, const void* data, size_t n)
{
    uint8_t* const p = block(o, tag, n);
    if (p) memcpy(p, data, n);
}
static void block_part(Out* o, uint32_t tag, uint32_t n, void (*write)(uint8_t*))
{
    uint8_t* const p = block(o, tag, n);
    if (p) write(p);
}

static int capture(Out* o, const CPUState* cpu, uint32_t kernel, uint32_t entry)
{
    psx_cyc_batch_flush();
    psx_devices_service_to_now();
    spu_catch_up();
    const uint32_t head[9] = { BOOT_STATE_MAGIC, 15u, kernel, entry, TRANSLATOR, 0x29u, 18u, 20u, PSX_EXECUTION_COOKIE };
    uint8_t* p = room(o, HEADER);
    if (p) memcpy(p, head, HEADER);

    if ((p = block(o, BS_SEC_CPU, CPU_BYTES))) {
        uint32_t w[131];
        memcpy(w, cpu->gpr, 128);
        w[32] = cpu->pc; w[33] = cpu->hi; w[34] = cpu->lo;
        memcpy(w + 35, cpu->cop0, 128);
        memcpy(w + 67, cpu->gte_data, 128);
        memcpy(w + 99, cpu->gte_ctrl, 128);
        uint32_t bits = w[67 + 30], zeros = 0;          /* el registro 31 se calcula del 30 */
        if (bits & 0x80000000u) bits = ~bits;
        while (zeros < 32u && !(bits & 0x80000000u >> zeros)) zeros++;
        w[67 + 31] = zeros;
        memcpy(p, w, CPU_BYTES);
    }
    block_from(o, BS_SEC_RAM, memory_get_ram_ptr(), RAM_BYTES);
    block_from(o, BS_SEC_SPAD, memory_get_scratchpad_ptr(), FAST_BYTES);
    const uint32_t irq[3] = { i_stat, i_mask, interrupts_get_cycles_since_vblank() };
    block_from(o, BS_SEC_IRQ, irq, sizeof irq);
    if ((p = block(o, BS_SEC_TIMER, TIMER_BYTES))) {
        uint16_t count[3], target[3];
        uint32_t mode[3], part[3];
        int32_t line[3];
        timers_get_snapshot(count, mode, target, line, part);
        memcpy(p, count, 6); memcpy(p + 6, mode, 12); memcpy(p + 18, target, 6); memcpy(p + 24, line, 12); memcpy(p + 36, part, 12);
    }
    psx_cyc_batch_flush();
    block_from(o, BS_SEC_CLOCK, &psx_cycle_count, 8);
    block_part(o, BS_SEC_GPU, gpu_snapshot_bytes(), gpu_snapshot_write);
    /* Las filas de video se copian de a 16 bits y un bloque puede caer en direccion impar. */
    if ((p = block(o, BS_SEC_VRAM, VRAM_BYTES))) {
        static uint16_t picture[VRAM_BYTES / 2u];
        gr_vram_transfer_out(0, 0, 1024, 512, picture);
        memcpy(p, picture, VRAM_BYTES);
    }
    block_part(o, BS_SEC_SPU, spu_snapshot_bytes(), spu_snapshot_write);
    block_from(o, BS_SEC_SPURAM, spu_get_ram_ptr(), spu_get_ram_bytes());
    block_part(o, BS_SEC_CDROM, cdrom_snapshot_bytes(), cdrom_snapshot_write);
    block_part(o, BS_SEC_DMA, dma_snapshot_bytes(), dma_snapshot_write);
    block_part(o, BS_SEC_SIO, sio_snapshot_bytes(), sio_snapshot_write);
    block_part(o, BS_SEC_MDEC, mdec_snapshot_bytes(), mdec_snapshot_write);
    block_from(o, BS_SEC_ICACHE, g_psx_icache_tv, sizeof g_psx_icache_tv);
    uint32_t pages[64] = { 0 };
    const uint32_t n = dirty_ram_get_bitmap_word_count();
    for (uint32_t i = 0; i < n && i < 64u; i++) pages[i] = dirty_ram_get_bitmap_word(i);
    block_from(o, BS_SEC_DIRTY, pages, n * 4u);
    const uint32_t started = fntrace_is_game_started() ? 1u : 0u;
    block_from(o, BS_SEC_GAME_START, &started, 4);
    block_part(o, BS_SEC_SPUCD, spu_cd_snapshot_bytes(), spu_cd_snapshot_write);
    if ((p = block(o, BS_SEC_CPUTIM, WAIT_BYTES))) {
        const uint64_t t = psx_cycle_count;
        const uint32_t left[2] = { cpu->gte_ts_done > t ? (uint32_t)(cpu->gte_ts_done - t) : 0u,
                                   cpu->muldiv_ts_done > t ? (uint32_t)(cpu->muldiv_ts_done - t) : 0u };
        memcpy(p, left, 8);
        memcpy(p + 8, cpu->read_absorb, 33);
        p[41] = cpu->read_absorb_which; p[42] = cpu->read_fudge; p[43] = cpu->ld_which_t;
        memcpy(p + 44, &cpu->ld_absorb, 4);
    }
    if ((p = block(o, BS_SEC_CPU_EXEC, LOAD_BYTES))) memset(p, 0, LOAD_BYTES);
    return !o->failed;
}

/* Lo mismo con los bloques comprimidos. */
static int pack(const Out* raw, Out* o)
{
    uint8_t* const head = room(o, HEADER);
    if (head) memcpy(head, raw->data, HEADER);
    for (size_t at = HEADER; at < raw->len && !o->failed;) {
        uint32_t tag, len;
        memcpy(&tag, raw->data + at, 4);
        memcpy(&len, raw->data + at + 8, 4);
        const uint8_t* const data = raw->data + at + 16;
        at += 16u + len;
        uLong size = compressBound(len);
        const size_t start = o->len;
        uint8_t* p = len < 256u ? NULL : block_as(o, tag, 1, 4u + size);
        if (p && compress2(p + 4, &size, data, len, Z_BEST_SPEED) == Z_OK) {
            const uint32_t full = 4u + (uint32_t)size;
            memcpy(p, &len, 4);
            memcpy(p - 8, &full, 4);
            o->len = start + 16u + full;
        } else if (!o->failed) {
            o->len = start;
            block_from(o, tag, data, len);
        }
    }
    return !o->failed;
}
static int packed_state(const CPUState* cpu, uint32_t kernel, uint32_t entry, Out* o)
{
    Out raw = { 0 };
    raw.data = (uint8_t*)malloc(raw.cap = 4u * 1024u * 1024u);
    raw.failed = !raw.data;
    const int ok = capture(&raw, cpu, kernel, entry) && pack(&raw, o);
    free(raw.data);
    if (ok) return 1;
    free(o->data);
    memset(o, 0, sizeof *o);
    return 0;
}
/* Sin comprimir, reusando la memoria de la vez anterior (sfex_netbench.c). */
int boot_state_capture_raw(const CPUState* cpu, uint32_t kernel, uint32_t entry, uint8_t** data, size_t* cap, size_t* len)
{
    Out o = { *data, 0, *cap, 0 };
    const int ok = capture(&o, cpu, kernel, entry);
    *data = o.data;
    *cap = o.cap;
    *len = ok ? o.len : 0;
    return ok;
}

/* --- abrir un estado -------------------------------------------------------------------------- */
typedef struct { const uint8_t* p; uint32_t len; uint8_t* own; } Part;

int boot_state_check_buffer(const uint8_t* file, size_t len, uint32_t kernel, uint32_t entry, char* why, size_t room_)
{
    uint32_t h[9];
    const char* bad = NULL;
    if (!file || len < HEADER || len > MOST) bad = "not a save state";
    else {
        memcpy(h, file, HEADER);
        if (h[0] != BOOT_STATE_MAGIC) bad = "not a save state";
        else if (h[1] != 15u || h[2] != kernel || h[8] != PSX_EXECUTION_COOKIE) bad = "made by another version";
        else if (h[3] != entry) bad = "made with another game";
    }
    if (why && room_) snprintf(why, room_, "%s", bad ? bad : "");
    return !bad;
}
static int part_ok(uint32_t tag, const uint8_t* p, uint32_t n)
{
    switch (tag) {
    case BS_SEC_CPU:        return n == CPU_BYTES;
    case BS_SEC_RAM:        return n == RAM_BYTES;
    case BS_SEC_SPAD:       return n == FAST_BYTES;
    case BS_SEC_IRQ:        return n == 12u;
    case BS_SEC_TIMER:      return n == TIMER_BYTES;
    case BS_SEC_CLOCK:      return n == 8u;
    case BS_SEC_GPU:        return n == gpu_snapshot_bytes();
    case BS_SEC_VRAM:       return n == VRAM_BYTES;
    case BS_SEC_SPU:        return n == spu_snapshot_bytes();
    case BS_SEC_SPURAM:     return n == spu_get_ram_bytes();
    case BS_SEC_CDROM:      return cdrom_snapshot_validate(p, n);
    case BS_SEC_DMA:        return n == dma_snapshot_bytes();
    case BS_SEC_SIO:        return sio_snapshot_validate(p, n);
    case BS_SEC_MDEC:       return mdec_snapshot_validate(p, n);
    case BS_SEC_ICACHE:     return n == sizeof g_psx_icache_tv;
    case BS_SEC_DIRTY:      return !(n & 3u) && n <= dirty_ram_get_bitmap_word_count() * 4u;
    case BS_SEC_GAME_START: return n == 4u && p[0] <= 1u;
    case BS_SEC_SPUCD:      return n >= 4u && !(n & 3u);
    case BS_SEC_CPUTIM:     return n == WAIT_BYTES;
    case BS_SEC_CPU_EXEC:   return n == LOAD_BYTES;
    default:                return 1;                    /* de otra epoca: se pasa por alto */
    }
}
static int open_parts(const uint8_t* file, size_t len, Part part[32])
{
    size_t at = HEADER;
    uint32_t count;
    memcpy(&count, file + 28, 4);
    if (count > 32u) return 0;
    while (count--) {
        uint32_t h[4];
        if (len - at < 16u) return 0;
        memcpy(h, file + at, 16);
        at += 16;
        if (h[3] || h[2] > len - at || h[1] > 1u || h[0] >= 32u || part[h[0]].p) return 0;
        Part* const s = &part[h[0]];
        s->p = file + at;
        s->len = h[2];
        at += h[2];
        if (h[1]) {
            uint32_t full;
            if (s->len < 4u) return 0;
            memcpy(&full, s->p, 4);
            uLong got = full;
            if (!full || full > MOST || !(s->own = (uint8_t*)malloc(full)) ||
                uncompress(s->own, &got, s->p + 4, s->len - 4u) != Z_OK || got != full) return 0;
            s->p = s->own;
            s->len = full;
        }
        if (!part_ok(h[0], s->p, s->len)) return 0;
    }
    /* Todos menos tres: sin ellos el juego sigue igual, solo cambia algun tiempo. */
    for (uint32_t tag = BS_SEC_CPU; tag <= BS_SEC_MDEC; tag++) if (!part[tag].p) return 0;
    return part[BS_SEC_GAME_START].p && part[BS_SEC_CPU_EXEC].p;
}
static int apply(const Part part[32], CPUState* cpu)
{
#define P(t) part[t].p, part[t].len
    uint32_t w[131];
    memcpy(w, part[BS_SEC_CPU].p, CPU_BYTES);
    memcpy(cpu->gpr, w, 128);
    cpu->pc = w[32]; cpu->hi = w[33]; cpu->lo = w[34];
    memcpy(cpu->cop0, w + 35, 128);
    memcpy(cpu->gte_data, w + 67, 128);
    memcpy(cpu->gte_ctrl, w + 99, 128);
    gte_canonicalize_cpu_state(cpu);
    memcpy(memory_get_ram_ptr(), part[BS_SEC_RAM].p, RAM_BYTES);
    memcpy(memory_get_scratchpad_ptr(), part[BS_SEC_SPAD].p, FAST_BYTES);
    memcpy(w, part[BS_SEC_IRQ].p, 12);
    i_stat = w[0];
    i_mask = w[1];
    interrupts_set_cycles_since_vblank(w[2]);
    {
        const uint8_t* const p = part[BS_SEC_TIMER].p;
        uint16_t count[3], target[3];
        uint32_t mode[3], rest[3];
        int32_t line[3];
        memcpy(count, p, 6); memcpy(mode, p + 6, 12); memcpy(target, p + 18, 6); memcpy(line, p + 24, 12); memcpy(rest, p + 36, 12);
        timers_set_snapshot(count, mode, target, line, rest);
    }
    memcpy(&psx_cycle_count, part[BS_SEC_CLOCK].p, 8);
    int ok = gpu_snapshot_read(P(BS_SEC_GPU));
    static uint16_t picture[VRAM_BYTES / 2u];
    memcpy(picture, part[BS_SEC_VRAM].p, VRAM_BYTES);
    gr_vram_transfer_in(0, 0, 1024, 512, picture);
    ok = ok && spu_snapshot_read(P(BS_SEC_SPU));
    memcpy(spu_get_ram_ptr(), part[BS_SEC_SPURAM].p, part[BS_SEC_SPURAM].len);
    ok = ok && cdrom_snapshot_read(P(BS_SEC_CDROM)) && dma_snapshot_read(P(BS_SEC_DMA)) &&
         sio_snapshot_read(P(BS_SEC_SIO)) && mdec_snapshot_read(P(BS_SEC_MDEC));
    if (part[BS_SEC_ICACHE].p) memcpy(g_psx_icache_tv, part[BS_SEC_ICACHE].p, sizeof g_psx_icache_tv);
    uint32_t pages[64] = { 0 };
    memcpy(pages, part[BS_SEC_DIRTY].p, part[BS_SEC_DIRTY].len < sizeof pages ? part[BS_SEC_DIRTY].len : sizeof pages);
    dirty_ram_set_bitmap_words(pages, part[BS_SEC_DIRTY].len / 4u);
    fntrace_restore_game_started(part[BS_SEC_GAME_START].p[0]);
    if (part[BS_SEC_SPUCD].p) ok = ok && spu_cd_snapshot_read(P(BS_SEC_SPUCD));
    if (part[BS_SEC_CPUTIM].p) {
        const uint8_t* const p = part[BS_SEC_CPUTIM].p;
        memcpy(w, p, 8);
        cpu->gte_ts_done = psx_cycle_count + w[0];
        cpu->muldiv_ts_done = psx_cycle_count + w[1];
        memcpy(cpu->read_absorb, p + 8, 33);
        cpu->read_absorb_which = p[41]; cpu->read_fudge = p[42]; cpu->ld_which_t = p[43];
        memcpy(&cpu->ld_absorb, p + 44, 4);
        g_boot_state_cpu_timing_restored = 1;
    }
    overlay_watch_invalidate_after_ram_restore();
    return ok;
#undef P
}
int boot_state_load_buffer_checked(const uint8_t* file, size_t len, uint32_t kernel, uint32_t entry, CPUState* cpu, BootStateResumeAccept accept)
{
    char why[64];
    Part part[32];
    memset(part, 0, sizeof part);
    if (!boot_state_check_buffer(file, len, kernel, entry, why, sizeof why)) {
        sfex_logf("sfex: estado: no se puede abrir (%s)\n", why);
        return 0;
    }
    int ok = open_parts(file, len, part);
    if (!ok) sfex_logf("sfex: estado: archivo danado\n");
    ok = ok && apply(part, cpu) && (!accept || accept(cpu->pc));
    for (int i = 0; i < 32; i++) free(part[i].own);
    return ok;
}

/* --- pedidos ------------------------------------------------------------------------------------- */
static char s_root[512], s_dir[528], s_scope[71];
static uint32_t s_kernel, s_entry;
static int s_ready, s_blocked, s_scope_ok = 1;

enum { NOTHING = -1, MEMORY = -2 };      /* que hay pedido: una ranura, un estado en memoria o nada */
static int s_save = NOTHING, s_load = NOTHING;
static uint64_t s_save_since;
static uint8_t* s_blob;                  /* estado en memoria por cargar */
static size_t s_blob_len;
static int s_quiet;
static struct { int saving, loading, result; uint8_t* data; size_t len; uint8_t cards[2u * MEMCARD_SIZE]; uint32_t mask; } s_anchor;
static int s_loaded, s_load_failed;
static PSXSavestateStatus s_status = { .last_slot = -1 };

static void update_pending(void) { g_psx_savestate_pending = s_save != NOTHING || s_load != NOTHING || (g_sfex_state_probe && g_sfex_state_probe->due()); }
void sfex_state_wake(void) { g_psx_savestate_pending = 1; }
static void drop_blob(void) { free(s_blob); s_blob = NULL; s_blob_len = 0; s_quiet = 0; }
static void anchor_done(int result)
{
    s_anchor.saving = s_anchor.loading = 0;
    s_anchor.result = result;
    if (result > 0) return;
    free(s_anchor.data);
    s_anchor.data = NULL;
    s_anchor.len = 0;
}
static void finished(int ok) { s_status.last_ok = ok; s_status.generation++; }
static void cancel(void)
{
    if (s_load != NOTHING) s_load_failed = 1;
    s_save = s_load = NOTHING;
    drop_blob();
    if (s_anchor.saving || s_anchor.loading) anchor_done(-1);
    update_pending();
}
int  savestate_title_blocked(void) { return s_blocked; }
void savestate_set_title_blocked(int blocked) { if ((s_blocked = blocked != 0)) cancel(); }

static int allowed(int load, int slot)
{
    const char* why = !s_scope_ok ? "Save states require a verified content plan" : s_blocked ? "Save states are unavailable in this game mode"
                    : !s_ready ? "Save states are not available yet" : NULL;
    if (s_anchor.saving || s_anchor.loading) return 0;
    if (why) psx_frontend_on_savestate_refused(load, slot, why);
    return !why;
}
static int request(int load, int slot)
{
    if (slot < 0 || slot > SAVESTATE_QUICK_SLOT || !allowed(load, slot)) return 0;
    if (load) {
        drop_blob();
        s_load = slot;
        s_loaded = s_load_failed = 0;
    } else {
        s_save = slot;
        s_save_since = psx_cycle_count;
    }
    s_status.last_load = load;
    s_status.last_slot = slot;
    g_psx_savestate_pending = 1;
    return 1;
}
int savestate_request_save(int slot) { return request(0, slot); }
int savestate_request_load(int slot) { return request(1, slot); }
int savestate_request_load_blob_quiet(const void* data, size_t len)
{
    if (!data || !len || len > MOST || !allowed(1, -1)) return 0;
    uint8_t* const copy = (uint8_t*)malloc(len);
    if (!copy) return 0;
    memcpy(copy, data, len);
    drop_blob();
    s_blob = copy;
    s_blob_len = len;
    s_quiet = 1;
    s_load = MEMORY;
    s_loaded = s_load_failed = 0;
    g_psx_savestate_pending = 1;
    return 1;
}
static uint8_t* read_file(const char* path, size_t* len)
{
    FILE* const f = fopen(path, "rb");
    uint8_t* data = NULL;
    long n = -1;
    if (f && !fseek(f, 0, SEEK_END)) n = ftell(f);
    if (n > 0 && n <= (long)MOST && !fseek(f, 0, SEEK_SET) && (data = (uint8_t*)malloc((size_t)n)) &&
        fread(data, 1, (size_t)n, f) != (size_t)n) { free(data); data = NULL; }
    if (f) fclose(f);
    *len = data ? (size_t)n : 0;
    return data;
}
int savestate_request_load_file_quiet(const char* path)
{
    char why[64] = "cannot read the file";
    size_t len = 0;
    uint8_t* const data = path ? read_file(path, &len) : NULL;
    int ok = data && boot_state_check_buffer(data, len, s_kernel, s_entry, why, sizeof why);
    if (!ok) fprintf(stderr, "savestate: cannot load '%s': %s\n", path ? path : "", why);
    ok = ok && savestate_request_load_blob_quiet(data, len);
    free(data);
    return ok;
}
int savestate_pending(void) { return s_save != NOTHING || s_load != NOTHING; }
/* Guardar en memoria y cargar eso mismo: la repeticion parte exactamente de ahi. */
int savestate_request_anchor(void)
{
    if (savestate_pending() || !request(0, 0)) return 0;
    s_save = MEMORY;
    anchor_done(0);
    s_anchor.saving = 1;
    return 1;
}
int savestate_take_anchor(uint8_t** data, size_t* len, uint8_t* cards, uint32_t* mask)
{
    const int result = s_anchor.result;
    s_anchor.result = 0;
    if (result <= 0) return result;
    *data = s_anchor.data;
    *len = s_anchor.len;
    memcpy(cards, s_anchor.cards, sizeof s_anchor.cards);
    *mask = s_anchor.mask;
    s_anchor.data = NULL;
    s_anchor.len = 0;
    return result;
}
int savestate_take_load_completed(void) { const int v = s_loaded; s_loaded = 0; return v; }
int savestate_take_load_failed(void) { const int v = s_load_failed; s_load_failed = 0; return v; }
void savestate_get_status(PSXSavestateStatus* out) { *out = s_status; out->pending = savestate_pending(); }
void savestate_status_json(char* out, size_t cap)
{
    snprintf(out, cap, "\"generation\":%u,\"pending\":%d,\"last_ok\":%d,\"last_op\":\"%s\",\"last_slot\":%d",
             (unsigned)s_status.generation, savestate_pending(), s_status.last_ok, s_status.last_load ? "load" : "save", s_status.last_slot);
}

/* --- archivos --------------------------------------------------------------------------------------- */
void savestate_configure(const char* dir, uint32_t kernel, uint32_t entry, const char* folder, uint32_t unused)
{
    (void)unused;
    s_kernel = kernel;
    s_entry = entry;
    s_ready = 1;
    snprintf(s_root, sizeof s_root, "%s", dir ? dir : "");
    for (size_t n = strlen(s_root); n > 1 && (s_root[n - 1] == '/' || s_root[n - 1] == '\\');) s_root[--n] = 0;
    snprintf(s_dir, sizeof s_dir, "%s/%s", s_root[0] ? s_root : ".", folder && folder[0] ? folder : "states");
    char part[sizeof s_dir];
    for (size_t i = 0; ; i++) {
        part[i] = s_dir[i];
        if (i && (!s_dir[i] || s_dir[i] == '/' || s_dir[i] == '\\')) {
            part[i] = 0;
#ifdef _WIN32
            _mkdir(part);
#else
            mkdir(part, 0755);
#endif
            part[i] = s_dir[i];
        }
        if (!s_dir[i]) break;
    }
}
const char* savestate_root_dir(void) { return s_root; }
void savestate_bios_token_for_image(const char* id, int own, char* out, size_t cap) { (void)id; (void)own; snprintf(out, cap, "states"); }
/* Con archivos del juego cambiados (mods de contenido) los estados llevan su firma en el nombre. */
int savestate_set_content_scope(const char* sign)
{
    char scope[sizeof s_scope] = "";
    const size_t n = sign ? strlen(sign) : 0;
    const int ok = !n || (n == 64 && strspn(sign, "0123456789abcdef") == 64);
    if (ok && n) snprintf(scope, sizeof scope, "_mods_%s", sign);
    if (ok != s_scope_ok || strcmp(scope, s_scope)) cancel();
    s_scope_ok = ok;
    strcpy(s_scope, scope);
    return ok;
}
static int slot_file(int slot, const char* kind, char* out, size_t cap)
{
    char name[16];
    if (!s_ready || !s_scope_ok || slot < 0 || slot > SAVESTATE_QUICK_SLOT) return 0;
    if (slot == SAVESTATE_QUICK_SLOT) snprintf(name, sizeof name, "quick");
    else snprintf(name, sizeof name, "slot%02d", slot);
    return snprintf(out, cap, "%s/state_%08X%s_%s.%s", s_dir, (unsigned)s_entry, s_scope, name, kind) < (int)cap;
}
int savestate_slot_path(int slot, char* out, size_t cap) { return slot_file(slot, "pst", out, cap); }
int savestate_slot_mtime(int slot, int64_t* when)
{
    char path[640];
#ifdef _WIN32
    struct _stat64 st;
    const int ok = slot_file(slot, "pst", path, sizeof path) && !_stat64(path, &st) && st.st_size > 0;
#else
    struct stat st;
    const int ok = slot_file(slot, "pst", path, sizeof path) && !stat(path, &st) && st.st_size > 0;
#endif
    if (when) *when = ok ? (int64_t)st.st_mtime : 0;
    return ok;
}
int savestate_slot_exists(int slot) { return savestate_slot_mtime(slot, NULL); }
/* La miniatura: "PSTH", ancho, alto y los pixeles. */
typedef struct { char magic[4]; uint32_t w, h, px[SAVESTATE_THUMB_W * SAVESTATE_THUMB_H]; } Thumb;
static void save_thumb(int slot)
{
    static Thumb t = { "PSTH", SAVESTATE_THUMB_W, SAVESTATE_THUMB_H, { 0 } };
    char path[640];
    GpuDisplayInfo d;
    memcpy(t.magic, "PSTH", 4);
    gpu_get_display_info(&d);
    const uint32_t w = d.width ? d.width : 320u, h = d.height ? d.height : 240u;
    for (uint32_t i = 0; i < SAVESTATE_THUMB_W * SAVESTATE_THUMB_H; i++)
        t.px[i] = 0xFF000000u | (d.disabled ? 0u : gpu_display_pixel_argb(&d, i % SAVESTATE_THUMB_W * w / SAVESTATE_THUMB_W,
                                                                          i / SAVESTATE_THUMB_W * h / SAVESTATE_THUMB_H));
    if (slot_file(slot, "thumb", path, sizeof path)) (void)recomp_atomic_file_store(path, &t, sizeof t);
}
int savestate_read_thumb(int slot, uint32_t* out, int w, int h)
{
    char path[640];
    size_t len = 0;
    if (!out || w != SAVESTATE_THUMB_W || h != SAVESTATE_THUMB_H || !slot_file(slot, "thumb", path, sizeof path)) return 0;
    uint8_t* const data = read_file(path, &len);
    const Thumb* const t = (const Thumb*)data;
    const int ok = len == sizeof *t && !memcmp(t->magic, "PSTH", 4) && t->w == (uint32_t)w && t->h == (uint32_t)h;
    if (ok) memcpy(out, t->px, sizeof t->px);
    free(data);
    return ok;
}

/* --- entre dos bloques ------------------------------------------------------------------------------- */
static int can_resume(uint32_t pc)
{
    return pc && !(pc & 3u) && pc != 0x80000080u && pc != 0xBFC00180u && pc != 0x80000000u && psx_is_dispatchable(pc);
}
static void save_now(const CPUState* cpu, uint32_t pc)
{
    const int slot = s_save;
    char path[640] = "";
    Out o = { 0 };
    CPUState at = *cpu;
    at.pc = pc;
    s_save = NOTHING;
    if (slot == MEMORY) {
        s_anchor.saving = 0;
        s_anchor.mask = 0;
        memset(s_anchor.cards, 0, sizeof s_anchor.cards);
        for (int i = 0; i < 2; i++)
            if (!memcard_export_raw(i, s_anchor.cards + (size_t)i * MEMCARD_SIZE)) s_anchor.mask |= 1u << i;
        const int ok = memcard_replay_supported() && packed_state(&at, s_kernel, s_entry, &o) && savestate_request_load_blob_quiet(o.data, o.len);
        if (ok) {
            s_anchor.data = o.data;
            s_anchor.len = o.len;
            s_anchor.loading = 1;
        } else {
            free(o.data);
            anchor_done(-1);
        }
        finished(ok);
        return;
    }
    const int ok = slot_file(slot, "pst", path, sizeof path) && packed_state(&at, s_kernel, s_entry, &o) && recomp_atomic_file_store(path, o.data, o.len);
    free(o.data);
    if (ok) save_thumb(slot);
    finished(ok);
    fprintf(stderr, "savestate: %s slot %d @ pc=0x%08X -> %s\n", ok ? "SAVED" : "SAVE FAILED", slot, (unsigned)pc, path);
    psx_frontend_on_savestate_notify(0, slot, ok);
}
static void load_now(CPUState* cpu)
{
    const int slot = s_load, quiet = s_quiet;
    char path[640];
    uint8_t *data = s_blob, *before = NULL;
    size_t len = s_blob_len, cap = 0, before_len = 0;
    s_blob = NULL;
    drop_blob();
    s_load = NOTHING;
    if (slot != MEMORY) data = slot_file(slot, "pst", path, sizeof path) ? read_file(path, &len) : NULL;
    int ok = data && boot_state_capture_raw(cpu, s_kernel, s_entry, &before, &cap, &before_len);
    if (ok && !boot_state_load_buffer_checked(data, len, s_kernel, s_entry, cpu, can_resume)) {
        ok = 0;
        boot_state_load_buffer_checked(before, before_len, s_kernel, s_entry, cpu, NULL);
    }
    free(before);
    free(data);
    finished(ok);
    if (s_anchor.loading) anchor_done(ok ? 1 : -1);
    if (!ok) {
        s_load_failed = 1;
        fprintf(stderr, "savestate: LOAD FAILED slot %d\n", slot);
        if (!quiet) psx_frontend_on_savestate_notify(1, slot, 0);
        return;
    }
    psx_cycles_resync_after_restore(cpu);
    interrupts_resync_after_restore();
    s_loaded = 1;
    psx_frontend_on_savestate_loaded();
    fprintf(stderr, "savestate: LOADED slot %d -> resuming pc=0x%08X\n", slot, (unsigned)cpu->pc);
    if (!quiet) psx_frontend_on_savestate_notify(1, slot, 1);
    update_pending();
    psx_scheduler_resume_at(cpu->pc);    /* no vuelve */
}
void savestate_poll(CPUState* cpu, uint32_t hint)
{
    if (!g_psx_savestate_pending) return;
    if (psx_mod_function_entry_active() || psx_snapshot_host_call_depth() || func_override_active()) return;
    const uint32_t pc = can_resume(hint) ? hint : can_resume(cpu->pc) ? cpu->pc : 0u;
    if (s_save != NOTHING) {
        if (pc) save_now(cpu, pc);
        else if (psx_cycle_count - s_save_since > GIVE_UP) {
            const int slot = s_save;
            s_save = NOTHING;
            if (s_anchor.saving) anchor_done(-1);
            else psx_frontend_on_savestate_notify(0, slot, 0);
            finished(0);
        }
    }
    if (s_load != NOTHING) load_now(cpu);
    if (g_sfex_state_probe && pc && g_sfex_state_probe->due()) g_sfex_state_probe->poll(cpu, pc, can_resume);
    update_pending();
}

/* --- lo que preguntan otras partes de psxrecomp y el port no usa ----------------------------------------- */
void boot_state_trigger_capture(const CPUState* cpu) { (void)cpu; }
/* Un solo disco. */
void savestate_set_disc_scope(int disc) { (void)disc; }
int  savestate_disc_scope(void) { return 0; }
int  savestate_slot_disc(int slot) { (void)slot; return 0; }
void savestate_set_disc_roster(const int* discs, int n) { (void)discs; (void)n; }
void savestate_set_cross_disc(int on) { (void)on; }
