// Las mismas lecturas, escrituras y consultas al azar por memory.c de psxrecomp
// y por sfex_memory.c: compara lo leido, los ciclos cobrados, la memoria, las
// paginas marcadas, lo que se decide sobre el codigo y cada pedido a los
// dispositivos. Uso: comparar.sh [millones de pasos]
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <vector>
#include "cpu_state.h"
#include "psx_bios_image.h"

#define BOTH(r, n, a) extern "C" r n a; extern "C" r new_##n a;
BOTH(uint32_t, psx_read_word, (uint32_t)) BOTH(uint16_t, psx_read_half, (uint32_t)) BOTH(uint8_t, psx_read_byte, (uint32_t))
BOTH(void, psx_write_word, (uint32_t, uint32_t)) BOTH(void, psx_write_half, (uint32_t, uint16_t)) BOTH(void, psx_write_byte, (uint32_t, uint8_t))
BOTH(void, psx_host_write_word, (uint32_t, uint32_t)) BOTH(void, psx_host_write_half, (uint32_t, uint16_t)) BOTH(void, psx_host_write_byte, (uint32_t, uint8_t))
BOTH(uint8_t, psx_cyc_load_byte, (CPUState*, uint32_t, uint32_t, uint32_t)) BOTH(uint32_t, psx_cyc_lwc2_read, (CPUState*, uint32_t))
BOTH(uint16_t, psx_cyc_load_half_slow, (CPUState*, uint32_t, uint32_t, uint32_t)) BOTH(uint32_t, psx_cyc_load_word_slow, (CPUState*, uint32_t, uint32_t, uint32_t))
BOTH(int, dirty_ram_is_dirty, (uint32_t)) BOTH(void, dirty_ram_mark_executable_range, (uint32_t, uint32_t)) BOTH(void, dirty_ram_clear_image_baseline, (void))
BOTH(uint32_t, dirty_ram_get_bitmap_word, (uint32_t)) BOTH(uint32_t, dirty_ram_get_bitmap_word_count, (void)) BOTH(void, dirty_ram_set_bitmap_words, (const uint32_t*, uint32_t))
BOTH(void, dirty_ram_register_text_image, (uint32_t, const uint8_t*, uint32_t)) BOTH(int, dirty_ram_text_native_ok_ranges, (const uint32_t*, uint32_t))
BOTH(uint32_t, dirty_ram_text_note_source_image, (const uint8_t*, uint32_t, uint32_t, const uint32_t*, uint32_t, uint32_t, uint32_t, uint32_t*))
BOTH(uint64_t, dirty_ram_text_native_blocked, (void)) BOTH(void, dirty_ram_text_exact_mismatch_stats, (uint64_t*, uint32_t*))
extern "C" void new_sfex_code_watch(uint32_t, uint32_t); extern "C" uint32_t new_sfex_code_version(uint32_t, uint32_t); BOTH(void, overlay_watch_invalidate_after_ram_restore, (void))
BOTH(void, memory_init, (const char*)) BOTH(void, memory_control_get, (uint32_t*)) BOTH(int, psx_peek_word, (uint32_t, uint32_t*))
BOTH(uint8_t*, memory_get_ram_ptr, (void)) BOTH(uint8_t*, memory_get_scratchpad_ptr, (void))
extern "C" uint32_t i_stat, i_mask, new_i_stat, new_i_mask, g_dirty_ram_code_gen, new_g_dirty_ram_code_gen;
extern "C" uint64_t g_vblank_ack_count, new_g_vblank_ack_count;

static int g_who;
static std::vector<uint32_t> g_log[2];
static uint64_t g_cycles[2];
static void note(std::initializer_list<uint32_t> v) { g_log[g_who].insert(g_log[g_who].end(), v); }
static uint32_t answer() { return (uint32_t)g_log[g_who].size() * 0x9E3779B1u; }

// lo que ve cada lado: dispositivos que contestan segun lo pedido hasta ahora
#include "dirty_ram_interp.h"
extern "C" {
uint32_t g_dirty_ram_exec_page_bitmap[DIRTY_RAM_EXEC_PAGE_BITMAP_WORDS], g_dirty_ram_exec_pc_bitmap[DIRTY_RAM_EXEC_BITMAP_WORDS];
uint32_t g_overlay_region_floor = 0xE0000, g_text_image_lo = 0x10000;
uint32_t sio_read(uint32_t a) { note({ 1, a }); return answer(); }
void     sio_write(uint32_t a, uint32_t v) { note({ 2, a, v }); }
uint32_t dma_read(uint32_t a) { note({ 3, a }); return answer(); }
void     dma_write_masked(uint32_t a, uint32_t v, uint32_t m) { note({ 4, a, v, m }); }
void     dma_write(uint32_t a, uint32_t v) { dma_write_masked(a, v, 0xFFFFFFFFu); }
uint32_t timers_read(uint32_t a) { note({ 5, a }); return answer(); }
void     timers_write(uint32_t a, uint32_t v) { note({ 6, a, v }); }
uint32_t cdrom_read(uint32_t a) { note({ 7, a }); return answer(); }
void     cdrom_write(uint32_t a, uint32_t v) { note({ 8, a, v }); }
uint32_t spu_read(uint32_t a) { note({ 9, a }); return answer(); }
void     spu_write(uint32_t a, uint32_t v) { note({ 10, a, v }); }
uint32_t gpu_read_gpuread(void) { note({ 11 }); return answer(); }
uint32_t gpu_read_gpustat(void) { note({ 12 }); return answer(); }
void     gpu_set_gp0_source(uint32_t a) { note({ 13, a }); }
void     gpu_write_gp0(uint32_t v) { note({ 14, v }); }
void     gpu_write_gp1(uint32_t v) { note({ 15, v }); }
void     psx_irq_refresh_cause_ip2(void) { note({ 16, g_who ? new_i_stat : i_stat, g_who ? new_i_mask : i_mask }); }
void     pgxp_invalidate_word(uint32_t a) { note({ 17, a }); }
void     overlay_loader_note_code_write(void) {}
void     overlay_loader_active_write_check(uint32_t a, uint32_t n) {}
void     overlay_loader_resync_validation_after_restore(void) {}
void     psx_devices_mmio_sync(void) { note({ 22 }); }
uint64_t psx_cycle_count, psx_next_service_cycle = ~0ull, g_psx_cycle_fast_limit;
int      psx_in_device_service, g_event_step_conservative, g_psx_guest_time_frozen, g_psx_render_pass_active, g_psx_cyc_bb_defer, g_psx_gcs_batch;
uint32_t g_psx_cyc_batch, g_psx_cyc_batch_limit, *g_psx_cyc_local_acc, g_psx_gcs_recip_q16 = 65536, g_psx_gcs_frac;
void     psx_advance_cycles_slow(uint32_t c) { psx_cycle_count += c; }
void     psx_devices_service_to_now(void) {}
void     psx_devices_service_to_now_cause(unsigned) {}
int      g_ls_mode, g_ls_replay_active, g_ls_suppress_record, g_dma_exec_depth, g_dma_cur_ch, g_ram_read_watch_active;
volatile int g_ds_recording, g_card_data_write_armed;
uint32_t g_parity_trace_armed, g_debug_last_store_pc, g_debug_current_func_addr, g_dma_initiator_pc, g_dma_cur_madr, g_dma_cur_bcr;
uint64_t s_frame_count;
CPUState* debug_cpu_ptr;
void   (*g_overlay_flush_pending_cycles)(void);
PsxBiosImageInfo psx_bios_image;
const PsxKernelBody* psx_bios_kernel_bodies;
uint32_t psx_bios_kernel_body_count, psx_bios_kernel_patch_range_count;
const PsxKernelPatchRange* psx_bios_kernel_patch_ranges;
uint32_t g_dirty_ram_dispatch_pc_bitmap[DIRTY_RAM_EXEC_BITMAP_WORDS], g_dirty_ram_dispatch_seg_bitmap[PSX_CODE_SEGMENT_COUNT][DIRTY_RAM_EXEC_BITMAP_WORDS];
void psx_icache_isc_store(uint32_t, uint32_t, uint32_t) {}
int psx_get_in_exception(void) { return 0; }
uint32_t crc32_compute(const uint8_t* p, size_t n) { uint32_t h = 7; while (n--) h = h * 31u + *p++; return h; }
void     sfex_logf(const char*, ...) {}
#define NADA(n) void n(...) {}
#define CERO(n) int n(...) { return 0; }
CERO(sio_tick) NADA(sio_card_handoff_on_imask) CERO(card_data_writes_check) NADA(parity_trace_note_write) NADA(debug_server_trace_write_check)
NADA(debug_server_trace_mmio_write) NADA(debug_server_trace_mmio_read) NADA(debug_server_trace_ram_read_watch)
CERO(mdec_read) NADA(mdec_write) CERO(ls_read_hook) NADA(ls_write_hook) NADA(ls_shadow_record_unreplayable) NADA(ds_note_read) NADA(ds_note_write)
NADA(ds_note_dma_write) CERO(render_pass_mmio_read_allowed) CERO(render_pass_store_to) CERO(fntrace_is_game_started)
CERO(psx_known_bios_by_stem) NADA(psx_fatal_halt) CERO(psx_mod_host_output_scope)
}

static uint64_t g_seed = 88172645463325252ull;
static uint32_t rnd() { g_seed ^= g_seed << 13; g_seed ^= g_seed >> 7; g_seed ^= g_seed << 17; return (uint32_t)(g_seed >> 16); }
#define ON(f, ...) (g_who ? new_##f(__VA_ARGS__) : f(__VA_ARGS__))

static const uint32_t TEXT = 0x10000, TEXT_LEN = 0xCF123;
static uint32_t segment() { static const uint32_t s[3] = { 0, 0x80000000u, 0xA0000000u }; return s[rnd() % 3]; }
static uint32_t g_near[8];
static uint32_t memory_address()
{
    if (rnd() % 3 == 0) return segment() | 0x1F800000u | (rnd() & 0x3FF);
    uint32_t a = rnd() % 4 ? g_near[rnd() % 8] + rnd() % 256 : rnd();
    return segment() | (a & (rnd() % 8 ? 0x1FFFFF : 0x7FFFFF));
}
// direccion y tamano de registro que el juego puede usar
static uint32_t register_address(uint32_t size)
{
    static const uint32_t w[] = { 0x1F801000, 0x1F801014, 0x1F80103C, 0x1F801040, 0x1F801060, 0x1F801070, 0x1F801074, 0x1F8010A0, 0x1F8010F0,
                                  0x1F8010F4, 0x1F801100, 0x1F801114, 0x1F801128, 0x1F801800, 0x1F801810, 0x1F801814, 0x1F801D80, 0x1F802040 };
    static const uint32_t h[] = { 0x1F801002, 0x1F80104A, 0x1F80104E, 0x1F801062, 0x1F801070, 0x1F801072, 0x1F801074, 0x1F801076, 0x1F8010F6,
                                  0x1F801104, 0x1F801120, 0x1F801C06, 0x1F801DAA };
    static const uint32_t b[] = { 0x1F801001, 0x1F801043, 0x1F801061, 0x1F801070, 0x1F801075, 0x1F8010F7, 0x1F801800, 0x1F801803, 0x1F802041 };
    return size == 4 ? w[rnd() % std::size(w)] : size == 2 ? h[rnd() % std::size(h)] : b[rnd() % std::size(b)];
}

int main(int argc, char** argv)
{
    const uint64_t steps = (argc > 1 ? strtoull(argv[1], nullptr, 0) : 20) * 1000000ull;
    static uint8_t program[2][TEXT_LEN];
    static CPUState cpu[2];
    static uint32_t exec_pages[2][DIRTY_RAM_EXEC_PAGE_BITMAP_WORDS];
    uint64_t counts[16] = {};
    psx_bios_image.image_id = decltype(psx_bios_image.image_id)("prueba");
    for (auto& c : program[0]) c = (uint8_t)rnd();
    memcpy(program[1], program[0], TEXT_LEN);
    for (g_who = 0; g_who < 2; g_who++) {
        ON(memory_init, "");
        ON(dirty_ram_register_text_image, TEXT, program[g_who], TEXT_LEN);
        memcpy(ON(memory_get_ram_ptr) + TEXT, program[g_who], TEXT_LEN);
        cpu[g_who].ld_which_t = cpu[g_who].read_fudge = 0x20;
    }
    uint8_t* ram[2] = { memory_get_ram_ptr(), new_memory_get_ram_ptr() };
    uint8_t* fast[2] = { memory_get_scratchpad_ptr(), new_memory_get_scratchpad_ptr() };

    for (uint64_t i = 0; i < steps; i++) {
        uint32_t out[2][4] = {};
        const uint32_t kind = rnd() % 4096, size = 1u << rnd() % 3;
        if (i % 1024 == 0) for (auto& n : g_near) n = rnd() & 0x1FFFFF;
        const int io = rnd() % 8 == 0;
        uint32_t a = io ? register_address(size) | (rnd() % 2 ? 0x80000000u : 0) : memory_address() & ~(size - 1);
        const uint32_t reg = rnd() % 32, uses = rnd() & rnd(), v0 = rnd(), len = rnd() % 5000 + 1, pick = rnd();
        const int port = rnd() % 16 == 0, dma = !io && rnd() % 32 == 0, odd = !io && rnd() % 64 == 0;
        if (odd && port && (a & 0x1FFFFFFF) < 0x1FFFF0) a += rnd() % size;
        // a veces se escribe lo mismo que habia: es lo que distingue "cambio" de "se escribio"
        uint32_t v = v0;
        if (!io && pick % 3 == 0 && (a & 0x1FFFFFFF) < 0x7FFFF0) memcpy(&v, ram[0] + (a & 0x1FFFFC), 4), v >>= 8 * (a & 3);
        uint32_t ranges[4];
        for (int r = 0; r < 2; r++) { ranges[r * 2] = 0x80000000u | (TEXT + rnd() % TEXT_LEN & ~3u); ranges[r * 2 + 1] = rnd() % 900 & ~3u; }
        if (rnd() % 2) { ranges[0] = 0x80000000u | (g_near[pick % 8] & ~3u); }
        const uint32_t bits_seed = rnd();
        if (kind < 3900) counts[io]++; else counts[2 + (kind & 7)]++;
        for (g_who = 0; g_who < 2; g_who++) {
            uint32_t* o = out[g_who];
            psx_cycle_count = g_cycles[g_who];
            g_dma_exec_depth = dma;
            if (kind < 1500) o[0] = size == 4 ? ON(psx_read_word, a) : size == 2 ? ON(psx_read_half, a) : ON(psx_read_byte, a);
            else if (kind < 2900) {
                if (port) size == 4 ? ON(psx_host_write_word, a, v) : size == 2 ? ON(psx_host_write_half, a, v) : ON(psx_host_write_byte, a, v);
                else size == 4 ? ON(psx_write_word, a, v) : size == 2 ? ON(psx_write_half, a, v) : ON(psx_write_byte, a, v);
            }
            else if (kind < 3300) {
                CPUState* c = &cpu[g_who];
                if (size == 4 && (pick & 1)) o[0] = ON(psx_cyc_lwc2_read, c, a);
                else o[0] = size == 4 ? ON(psx_cyc_load_word_slow, c, a, reg, uses) : size == 2 ? ON(psx_cyc_load_half_slow, c, a, reg, uses) : ON(psx_cyc_load_byte, c, a, reg, uses);
            }
            else if (kind < 3900) o[0] = ON(dirty_ram_text_native_ok_ranges, ranges, 1 + pick % 2);
            else switch (kind & 7) {
            // Codigo vigilado: si cambio un byte, la version tiene que haber cambiado.
            case 0: case 1: {
                static struct { uint32_t at, len, version, crc; } code[16];
                auto& c = code[pick % 16];
                if (!g_who) break;
                if ((kind & 7) == 1 && c.len && c.version == new_sfex_code_version(c.at, c.len) && c.crc != crc32_compute(ram[1] + c.at, c.len)) o[0] = 1;
                if ((kind & 7) == 0 || !c.len) { c.at = a & 0x1FFFFC; c.len = 4u + (len & 0xFFCu); if (c.len > 0x200000 - c.at) c.len = 0x200000 - c.at; new_sfex_code_watch(c.at, c.len); }
                c.version = new_sfex_code_version(c.at, c.len);
                c.crc = crc32_compute(ram[1] + c.at, c.len);
                break;
            }
            case 2: o[0] = ON(dirty_ram_is_dirty, a); break;
            case 3: if (pick % 8 == 0) ON(dirty_ram_mark_executable_range, a & 0x3FFFFF, len); break;
            case 4: if (pick % 16 == 0) ON(dirty_ram_clear_image_baseline); break;
            case 5: if (!io) o[0] = ON(psx_peek_word, a, &o[1]); break;
            case 6:
                if (pick % 64 == 0) {                                  // cargar un estado
                    uint32_t w[16]; for (int k = 0; k < 16; k++) w[k] = bits_seed * (k * 2 + 1) & bits_seed >> k;
                    ON(dirty_ram_set_bitmap_words, w, 16);
                    memcpy(ram[g_who] + TEXT, program[g_who], TEXT_LEN);
                    ram[g_who][TEXT + bits_seed % TEXT_LEN] ^= 1;
                    ON(overlay_watch_invalidate_after_ram_restore);
                }
                break;
            case 7:
                if (pick % 512 == 0) {                            // otro disco: una pagina no es la que se tradujo
                    static uint32_t crc[2][TEXT_LEN / 4096 + 2]; const uint32_t n = TEXT_LEN / 4096 + 1;
                    for (uint32_t k = 0; k < n; k++) crc[g_who][k] = crc32_compute(program[g_who] + k * 4096, k == n - 1 ? TEXT_LEN - k * 4096 : 4096);
                    if (bits_seed & 1) crc[g_who][bits_seed % n]++;
                    o[0] = ON(dirty_ram_text_note_source_image, program[g_who], TEXT, TEXT_LEN, crc[g_who], n, TEXT, TEXT_LEN, &o[1]);
                }
                break;
            }
            g_dma_exec_depth = 0;
            if (g_psx_cyc_batch) { psx_cycle_count += g_psx_cyc_batch; g_psx_cyc_batch = 0; }
            g_cycles[g_who] = psx_cycle_count;
        }
        const char* bad = nullptr;
        if (memcmp(out[0], out[1], sizeof out[0])) bad = "resultado";
        else if (g_log[0] != g_log[1]) bad = "pedidos";
        else if (g_cycles[0] != g_cycles[1]) bad = "ciclos";
        else if (i_stat != new_i_stat || i_mask != new_i_mask || g_vblank_ack_count != new_g_vblank_ack_count) bad = "avisos";
        else if (g_dirty_ram_code_gen != new_g_dirty_ram_code_gen) bad = "cambios de codigo";
        else if (dirty_ram_text_native_blocked() != new_dirty_ram_text_native_blocked()) bad = "rechazos";
        else if (i % 8192 == 0 || i == steps - 1) {
            uint32_t c[2][18], m[2][5]; uint64_t n[2];
            memory_control_get(c[0]); new_memory_control_get(c[1]);
            dirty_ram_text_exact_mismatch_stats(&n[0], m[0]); new_dirty_ram_text_exact_mismatch_stats(&n[1], m[1]);
            if (memcmp(ram[0], ram[1], 0x200000) || memcmp(fast[0], fast[1], 0x400)) bad = "memoria";
            if (memcmp(c[0], c[1], sizeof c[0])) bad = "control";
            if (n[0] != n[1] || memcmp(m[0], m[1], sizeof m[0])) bad = "diferencias";
            if (memcmp(&cpu[0], &cpu[1], sizeof cpu[0])) bad = "procesador";
            for (uint32_t w = 0; w < 16; w++) if (dirty_ram_get_bitmap_word(w) != new_dirty_ram_get_bitmap_word(w)) bad = "paginas";
            if (dirty_ram_get_bitmap_word_count() != new_dirty_ram_get_bitmap_word_count()) bad = "largo";
        }
        if (bad) {
            printf("DISTINTO en el paso %llu: %s. tipo %u, direccion %08X, %u bytes, valor %08X, port %d, dma %d\n  original %08X %08X\n  port     %08X %08X\n",
                   (unsigned long long)i, bad, kind, a, size, v, port, dma, out[0][0], out[0][1], out[1][0], out[1][1]);
            for (int w = 0; w < 2; w++) { printf("  %s:", w ? "port" : "orig"); for (uint32_t x : g_log[w]) printf(" %X", x); puts(""); }
            return 1;
        }
        if (g_log[0].size() > 512) g_log[0].clear(), g_log[1].clear();
    }
    printf("iguales: %llu pasos (%llu en memoria, %llu en registros), %llu rechazos de codigo\n", (unsigned long long)steps,
           (unsigned long long)counts[0], (unsigned long long)counts[1], (unsigned long long)dirty_ram_text_native_blocked());
}
