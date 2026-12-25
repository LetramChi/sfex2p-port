// Posiciones exactas (PGXP): los mismos vertices, escrituras y copias a memoria, al azar, por el
// calculo 3D y el PGXP de psxrecomp y por los del port; compara los registros del juego y lo que
// contesta cada uno al dibujar.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "cpu_state.h"
#include "pgxp.h"
#include "sfex_exact.h"

extern "C" {
#define BOTH(r, n, a) r n a; r new_##n a;
BOTH(void, gte_execute, (CPUState*, uint32_t))
BOTH(void, gte_write_data, (CPUState*, uint8_t, uint32_t))
BOTH(void, gte_write_ctrl, (CPUState*, uint8_t, uint32_t))
BOTH(void, gte_canonicalize_cpu_state, (CPUState*))
BOTH(void, gte_precision_store_word, (uint32_t, uint8_t))
void gte_geometry_correction_set(int);
int  gte_precision_load_word(uint32_t, uint32_t, int32_t*, int32_t*, uint16_t*);
// lo demas que piden los viejos, apagado como en el port
uint32_t g_debug_last_store_pc, g_psx_ram_mask = 0x1FFFFF, g_psx_ram_size = 0x200000; uint64_t s_frame_count;
int  gpu_render_projective_enabled(void) { return 0; }
void gpu_ws_note_gte_sxy(int32_t, int32_t) {}
int  gpu_ws_precise_nclip_enabled(void) { return 0; }
int  gpu_ws_present_native_43(void) { return 1; }
int  gpu_ws_projective_clipping_supported(void) { return 0; }
void psx_mod_counter_add(const char*, uint64_t) {}
int  psx_mod_gpu_dma_memory_contains(uint32_t, uint32_t) { return 0; }
int  psx_netplay_active(void) { return 0; }
int  psx_overlay_shadow_diff_active(void) { return 0; }
void psx_ws_note_gte_project(int) {}
void psx_gte_set(CPUState*, uint32_t) {}
uint32_t psx_gte_cmd_latency(uint32_t) { return 0; }
void gpu_pgxp_rederive_enable(void) {}
void sfex_logf(const char*, ...) {}
}
static uint64_t g_seed = 88172645463325252ull;
static uint32_t rnd() { g_seed ^= g_seed << 13; g_seed ^= g_seed >> 7; g_seed ^= g_seed << 17; return (uint32_t)(g_seed >> 16); }

int main(int argc, char** argv)
{
    static CPUState a, b;
    const uint64_t rounds = (uint64_t)(argc > 1 ? atof(argv[1]) * 1e6 : 20e6);
    uint64_t asked = 0, found[3] = {}, deep = 0, far_away = 0;
    int geometry = 0, perspective = 0;
    static uint32_t word[256];                          // lo que hay en la memoria del juego
    pgxp_set_tolerance(0.5f); pgxp_set_position_fallback(1); pgxp_set_preserve_projection(1);
    for (uint64_t n = 0; n < rounds; n++) {
        if (n % 4096u == 0) {
            if (n % (1u << 20) == 0) {
                geometry = rnd() % 4u != 0; perspective = !geometry || rnd() % 2u;
                gte_geometry_correction_set(geometry); pgxp_set_enabled(1); pgxp_invalidate_all();
                sfex_exact_set(geometry, perspective);
            }
            for (int i = 0; i < 32; i++) { a.gte_data[i] = rnd(); a.gte_ctrl[i] = rnd(); }
            for (int i = 0; i < 5; i++) a.gte_ctrl[i] = (rnd() & 0x0FFF0FFFu) ^ (rnd() & 1u ? 0xF000F000u : 0);
            a.gte_ctrl[24] = (rnd() % 400u) << 16; a.gte_ctrl[25] = 120u << 16 | (rnd() & 0xFFFF);
            b = a;
            gte_canonicalize_cpu_state(&a); new_gte_canonicalize_cpu_state(&b);
        }
        const uint32_t what = rnd() % 16u;
        if (what < 5u) {
            const uint32_t op = rnd() & 1u ? 0x0180001 : 0x0280030;     // RTPS, RTPT
            if (rnd() % 8u == 0) {                      // otra camara: cerca, lejos o cualquiera
                const int far = (int)(rnd() % 4u);
                const uint32_t h = rnd() % 16u ? 200 + rnd() % 800 : rnd() & 0xFFFF;
                const uint32_t t[3] = { (uint32_t)((int32_t)rnd() >> (far ? 18 : 12)), (uint32_t)((int32_t)rnd() >> 18),
                                        far == 3 ? 60000 + rnd() % 20000 : rnd() % 9000 };
                for (int i = 0; i < 3; i++) { gte_write_ctrl(&a, 5 + i, t[i]); new_gte_write_ctrl(&b, 5 + i, t[i]); }
                gte_write_ctrl(&a, 26, h); new_gte_write_ctrl(&b, 26, h);
            }
            for (int i = 0; i < 6; i++) {
                const uint32_t v = (uint32_t)(((int32_t)rnd() >> 21) & 0xFFFF) | (uint32_t)((int32_t)rnd() >> 21) << 16;
                gte_write_data(&a, (uint8_t)i, v); new_gte_write_data(&b, (uint8_t)i, v);
            }
            gte_execute(&a, op); new_gte_execute(&b, op);
        } else if (what < 10u) {                        // SWC2 de un vertice
            const uint32_t at = rnd() & 255u; const uint8_t reg = (uint8_t)(12 + rnd() % 4u);
            word[at] = a.gte_data[reg == 15 ? 14 : reg];
            gte_precision_store_word(0x80100000u + at * 4u, reg); new_gte_precision_store_word(0x80100000u + at * 4u, reg);
        } else if (what == 10u && rnd() % 4u == 0) {    // el juego pone un vertice suyo
            const uint8_t reg = (uint8_t)(12 + rnd() % 4u); const uint32_t v = word[rnd() & 255u];
            gte_write_data(&a, reg, v); new_gte_write_data(&b, reg, v);
        } else if (what == 11u && rnd() % 4u == 0) {    // memoria que cambia: por DMA o por la CPU
            const uint32_t at = rnd() & 255u;
            if (rnd() & 1u) { pgxp_invalidate_word(0x100000u + at * 4u); sfex_exact_erase(0x100000u + at * 4u); }
            else word[at] ^= 1u << (rnd() & 31u);
        } else {                                        // al dibujar
            const uint32_t at = rnd() & 255u, w = word[at], addr = rnd() % 64u ? 0x100000u + at * 4u : 0xFFFFFFFFu;
            const int32_t x = (int32_t)(w << 21) >> 21, y = (int32_t)(w << 5) >> 21;
            int32_t p[4]; uint16_t z = 0, zw = 0; float zf;
            const int r = pgxp_get_precise_vertex(addr, w, x, y, &p[0], &p[1], &z);
            const int s = sfex_exact_find(addr, w, &p[2], &p[3], &zf);
            float want = z; if (z == 65535u && pgxp_get_unclamped_depth(addr, w) > 0) want = pgxp_get_unclamped_depth(addr, w);
            float depth = addr == 0xFFFFFFFFu || !gte_precision_load_word(addr, w, nullptr, nullptr, &zw) ? 0 : zw;
            if (zw == 65535u && pgxp_get_unclamped_depth(addr, w) > 0) depth = pgxp_get_unclamped_depth(addr, w);
            const float got = addr == 0xFFFFFFFFu ? 0 : sfex_exact_depth(addr, w);
            asked++; found[r]++; deep += depth > 0; far_away += depth >= 65535;
            // sin la opcion de geometria nadie pide la posicion de respaldo
            if (r != s || p[0] != p[2] || p[1] != p[3] || want != zf || depth != got) {
                printf("DISTINTO en %llu: palabra %08X: %d/%d  %08X,%08X / %08X,%08X  z %g/%g  %g/%g\n", (unsigned long long)n, w,
                       r, s, p[0], p[1], p[2], p[3], want, zf, depth, got);
                return 1;
            }
        }
        if (memcmp(a.gte_data, b.gte_data, sizeof a.gte_data) || memcmp(a.gte_ctrl, b.gte_ctrl, sizeof a.gte_ctrl)) {
            printf("registros DISTINTOS en %llu\n", (unsigned long long)n);
            return 1;
        }
    }
    printf("%llu pasos, 0 distintos; consultas %llu: sin dato %llu, por pixel %llu, seguidas %llu; con distancia %llu (%llu recortadas)\n",
           (unsigned long long)rounds, (unsigned long long)asked, (unsigned long long)found[0], (unsigned long long)found[1],
           (unsigned long long)found[2], (unsigned long long)deep, (unsigned long long)far_away);
    return 0;
}
