// The same random requests through psxrecomp's dma.c + timers.c and through
// sfex_dma.c + sfex_timers.c: it compares registers, save states, deadlines,
// memory and everything sent to drawing, sound and interrupts.
// Usage: comparar.sh [millions of steps]
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#define BOTH(r, n, a) extern "C" r n a; extern "C" r new_##n a;
BOTH(void, dma_init, (void)) BOTH(uint32_t, dma_read, (uint32_t)) BOTH(void, dma_write_masked, (uint32_t, uint32_t, uint32_t))
BOTH(void, dma_advance, (uint32_t)) BOTH(uint32_t, dma_cycles_to_irq, (uint32_t)) BOTH(uint32_t, dma_cycles_to_internal_event, (void))
BOTH(uint32_t, dma_cycles_to_deliverable_irq, (uint32_t)) BOTH(int, dma_host_cdrom_write, (uint32_t, const uint8_t*, uint32_t, int))
BOTH(uint32_t, dma_snapshot_bytes, (void)) BOTH(void, dma_snapshot_write, (uint8_t*)) BOTH(int, dma_snapshot_read, (const uint8_t*, uint32_t))
BOTH(void, timers_init, (void)) BOTH(uint32_t, timers_read, (uint32_t)) BOTH(void, timers_write, (uint32_t, uint32_t))
BOTH(void, timers_advance, (uint32_t)) BOTH(uint32_t, timers_cycles_to_irq, (uint32_t))
BOTH(void, timers_get_snapshot, (uint16_t*, uint32_t*, uint16_t*, int32_t*, uint32_t*))
BOTH(void, timers_set_snapshot, (const uint16_t*, const uint32_t*, const uint16_t*, const int32_t*, const uint32_t*))

static uint8_t g_ram[2][0x200000];
static int g_who;
static std::vector<uint32_t> g_log[2];
static void note(std::initializer_list<uint32_t> v) { g_log[g_who].insert(g_log[g_who].end(), v); }

extern "C" {
uint32_t i_stat, g_debug_last_store_pc, g_debug_current_func_addr;
uint64_t s_frame_count, psx_cycle_count, g_io_openbus_reads, g_io_openbus_writes;
int g_psx_render_pass_active, psx_in_device_service, g_ls_replay_active, g_psx_guest_time_frozen;
int g_ls_mode, g_ram_read_watch_active; volatile int g_ds_recording;
uint32_t g_psx_hblank_cycles = 2146, g_psx_lines_per_frame = 263;
uint8_t* memory_get_ram_ptr(void) { return g_ram[g_who]; }
uint32_t psx_read_word(uint32_t a) { uint32_t v; memcpy(&v, g_ram[g_who] + (a & 0x1FFFFC), 4); return v; }
void psx_write_word(uint32_t a, uint32_t v) { memcpy(g_ram[g_who] + (a & 0x1FFFFC), &v, 4); }
uint32_t psx_mod_gpu_dma_resolve_address(uint32_t a) { return a & 0x1FFFFC; }
const uint8_t* psx_mod_gpu_dma_read_view(uint32_t, uint32_t) { return nullptr; }
void psx_irq_raise(uint32_t b, uint32_t d) { note({ 1, b, d }); }
void gpu_submit_gp0_node(uint32_t a, uint32_t n, const uint32_t* w) { note({ 2, a, n }); g_log[g_who].insert(g_log[g_who].end(), w, w + n); }
void gpu_set_gp0_source(uint32_t a) { note({ 3, a }); }
void gpu_write_gp0(uint32_t v) { note({ 4, v }); }
uint32_t gpu_read_gpuread(void) { return (uint32_t)g_log[g_who].size() * 77u; }
void spu_dma_write(uint32_t v) { note({ 5, v }); }
uint32_t spu_dma_read(void) { note({ 6 }); return (uint32_t)g_log[g_who].size() * 99u; }
void dirty_ram_mark_executable_range(uint32_t a, uint32_t n) { note({ 7, a, n }); }
void psx_advance_cycles_slow(uint32_t c) { note({ 8, c }); }
static uint64_t g_seen;                                  // psx_advance_cycles adds here
void psx_devices_service_to_now_cause(unsigned) { note({ 9, (uint32_t)(psx_cycle_count - g_seen) }); g_seen = psx_cycle_count; (g_who ? new_dma_advance : dma_advance)(17); }
void psx_fatal_halt(const char*) { note({ 10 }); }
void sfex_logf(const char*, ...) {}
#include "apagado.inc"
}

static uint64_t g_seed = 88172645463325252ull;
static uint32_t rnd() { g_seed ^= g_seed << 13; g_seed ^= g_seed >> 7; g_seed ^= g_seed << 17; return (uint32_t)(g_seed >> 16); }
#define ON(f, ...) (g_who ? new_##f : f)(__VA_ARGS__)

static void write(uint32_t a, uint32_t v, uint32_t m = 0xFFFFFFFFu) { for (g_who = 0; g_who < 2; g_who++) ON(dma_write_masked, a, v, m); }
static uint32_t near_end() { return rnd() % 64u ? rnd() : 0x1FFF00u + rnd() % 0x100u; }

int main(int argc, char** argv)
{
    const uint64_t rounds = (uint64_t)(argc > 1 ? atof(argv[1]) * 1e6 : 5e6);
    uint64_t kinds[16] = {};
    for (int i = 0; i < 0x200000; i++) g_ram[0][i] = g_ram[1][i] = (uint8_t)rnd();
    for (g_who = 0; g_who < 2; g_who++) { ON(dma_init, ); ON(timers_init, ); }
    write(0x1F8010F0u, 0x0B0BBB00u | 0x08888888u);
    for (uint64_t n = 0; n < rounds; n++) {
        const uint32_t what = rnd() % 13u;
        const uint32_t reg = rnd(), v = rnd() >> (rnd() & 31u), cycles = rnd() >> (rnd() % 16u + 14u);
        uint32_t got[2] = { 0, 0 };
        kinds[what]++;
        switch (what) {
        case 0: {                                        // drawing list, sometimes circular or crossing the end
            uint32_t at = near_end() & 0x1FFFFC, first = at;
            const int nodes = 1 + (int)(rnd() % 40u);
            for (int i = 0; i < nodes; i++) {
                const uint32_t count = rnd() & 1u ? 0 : rnd() % 24u;
                const uint32_t next = (at + (count + 1u + rnd() % 2000u) * 4u) & 0x1FFFFC;   // they do not overlap
                const uint32_t head = count << 24 | (i == nodes - 1 ? (rnd() % 4096u ? 0xFFFFFFu : first) : next | (rnd() % 4u ? 0 : 0x800000u));
                memcpy(g_ram[0] + at, &head, 4); memcpy(g_ram[1] + at, &head, 4);
                at = next;
            }
            write(0x1F8010A0u, first | 0x80000000u); write(0x1F8010A4u, 0); write(0x1F8010A8u, 0x01000401u);
            break;
        }
        case 1: write(0x1F8010A0u, near_end()); write(0x1F8010A4u, (rnd() % 9u) << 16 | rnd() % 17u);
                write(0x1F8010A8u, 0x01000000u | (rnd() & 0x3u) | (rnd() % 8u ? 0x200u : 0u) | (rnd() & 1u) << 28); break;
        case 2: write(0x1F8010C0u, near_end()); write(0x1F8010C4u, (rnd() % 9u) << 16 | (1u + rnd() % 17u));
                write(0x1F8010C8u, 0x01000200u | (rnd() & 0x3u)); break;
        case 3: write(0x1F8010E0u, near_end()); write(0x1F8010E4u, 1u + rnd() % 300u);
                write(0x1F8010E8u, 0x01000002u | (rnd() % 8u ? 0x10000000u : 0u)); break;
        case 4: write(0x1F8010F4u, rnd() & 1u ? rnd() : 0x00FF0000u | rnd() << 24, rnd() % 4u ? 0xFFFFFFFFu : 0xFFFFu << (rnd() & 16u)); break;
        case 5: if (rnd() % 8u == 0) write(0x1F8010F0u, rnd() % 4u ? 0x0FFFFFFFu : rnd());
                else write(0x1F801080u + (2u + (rnd() % 3u) * 2u) * 16u + 8u, rnd() & 0x10000703u, rnd() & 1u ? 0xFFFFFFFFu : 0xFF000000u); break;
        case 6: case 7: for (g_who = 0; g_who < 2; g_who++) { ON(dma_advance, cycles); ON(timers_advance, cycles); } break;
        case 8: case 9: {                                // clocks: values near the limits
            const uint32_t a = 0x1F801100u + (reg % 3u) * 16u + (rnd() % 3u) * 4u;
            const uint32_t w = rnd() & 1u ? rnd() : rnd() & 1u ? 0xFFF0u + rnd() % 16u : rnd() % 24u;
            for (g_who = 0; g_who < 2; g_who++) ON(timers_write, a, w);
            break;
        }
        case 10: for (g_who = 0; g_who < 2; g_who++) got[g_who] = ON(timers_read, 0x1F801100u + (reg % 4u) * 16u + (v & 12u)); break;
        case 11: {
            static uint8_t file[4096];
            for (auto& b : file) b = (uint8_t)rnd();
            const uint32_t to = near_end(), size = rnd() % 4096u & (rnd() % 8u ? ~3u : ~0u);
            for (g_who = 0; g_who < 2; g_who++) got[g_who] = (uint32_t)ON(dma_host_cdrom_write, to & (rnd() % 1u ? 0 : ~3u), file, size, 5);
            break;
        }
        default: {                                       // save in one and load in the other
            uint8_t s[2][512];
            uint16_t c[2][3], t[2][3]; uint32_t m[2][3], p[2][3]; int32_t l[2][3];
            for (g_who = 0; g_who < 2; g_who++) { ON(dma_snapshot_write, s[g_who]); ON(timers_get_snapshot, c[g_who], m[g_who], t[g_who], l[g_who], p[g_who]); }
            if (memcmp(s[0], s[1], dma_snapshot_bytes())) got[0] = 1;
            for (g_who = 0; g_who < 2; g_who++) {
                ON(dma_snapshot_read, s[!g_who], dma_snapshot_bytes());
                ON(timers_set_snapshot, c[!g_who], m[!g_who], t[!g_who], l[!g_who], p[!g_who]);
            }
        }
        }
        // compare everything
        uint8_t s[2][512];
        uint16_t c[2][3], t[2][3]; uint32_t m[2][3], p[2][3]; int32_t l[2][3];
        uint32_t q[2][6];
        for (g_who = 0; g_who < 2; g_who++) {
            ON(dma_snapshot_write, s[g_who]);
            ON(timers_get_snapshot, c[g_who], m[g_who], t[g_who], l[g_who], p[g_who]);
            q[g_who][0] = ON(dma_cycles_to_irq, reg); q[g_who][1] = ON(dma_cycles_to_internal_event, );
            q[g_who][2] = ON(dma_cycles_to_deliverable_irq, reg); q[g_who][3] = ON(timers_cycles_to_irq, reg);
            q[g_who][4] = ON(dma_read, 0x1F801080u + (reg & 0x7Cu)); q[g_who][5] = ON(timers_cycles_to_irq, 0xFFFFFFFFu);
        }
        const bool ram = n % 4096u ? true : !memcmp(g_ram[0], g_ram[1], sizeof g_ram[0]);
        if (got[0] != got[1] || memcmp(s[0], s[1], dma_snapshot_bytes()) || memcmp(c[0], c[1], sizeof c[0]) || memcmp(t[0], t[1], sizeof t[0]) ||
            memcmp(m[0], m[1], sizeof m[0]) || memcmp(l[0], l[1], sizeof l[0]) || memcmp(p[0], p[1], sizeof p[0]) || memcmp(q[0], q[1], sizeof q[0]) ||
            g_log[0] != g_log[1] || !ram || dma_snapshot_bytes() != new_dma_snapshot_bytes()) {
            printf("DIFFERENT at %llu: type %u, reg %08X; read %X/%X, notices %zu/%zu, memory %s\n", (unsigned long long)n, what, reg,
                   got[0], got[1], g_log[0].size(), g_log[1].size(), ram ? "same" : "DIFFERENT");
            for (uint32_t i = 0; i < dma_snapshot_bytes(); i++) if (s[0][i] != s[1][i]) printf("  dma state byte %u: %02X/%02X\n", i, s[0][i], s[1][i]);
            for (int i = 0; i < 3; i++) printf("  clock %d: %X/%X mode %X/%X part %u/%u\n", i, c[0][i], c[1][i], m[0][i], m[1][i], p[0][i], p[1][i]);
            for (int i = 0; i < 6; i++) if (q[0][i] != q[1][i]) printf("  deadline %d: %u/%u\n", i, q[0][i], q[1][i]);
            return 1;
        }
        g_log[0].clear(); g_log[1].clear();
    }
    printf("%llu steps, 0 different; by type:", (unsigned long long)rounds);
    for (int i = 0; i < 13; i++) printf(" %llu", (unsigned long long)kinds[i]);
    printf("\n");
    return 0;
}
