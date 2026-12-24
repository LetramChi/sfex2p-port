// Pasa los mismos registros y operaciones, al azar, por gte.cpp de psxrecomp y
// por src/port/sfex_gte.c, y compara todos los registros y todo lo que se le
// avisa a PGXP. Uso: comparar.sh [millones]
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "cpu_state.h"
#include "pgxp.h"

#define BOTH(r, n, a) extern "C" r n a; extern "C" r new_##n a;
BOTH(void, gte_execute, (CPUState*, uint32_t))
BOTH(uint32_t, gte_read_data, (CPUState*, uint8_t))
BOTH(uint32_t, gte_read_ctrl, (CPUState*, uint8_t))
BOTH(void, gte_write_data, (CPUState*, uint8_t, uint32_t))
BOTH(void, gte_write_ctrl, (CPUState*, uint8_t, uint32_t))
BOTH(void, gte_canonicalize_cpu_state, (CPUState*))
BOTH(void, gte_geometry_correction_set, (int))
BOTH(int, gte_geometry_correction_lookup, (uint32_t, int32_t*, int32_t*))
BOTH(void, gte_precision_store_word, (uint32_t, uint8_t))

// --- PGXP de mentira: anota cada llamada ---
static uint8_t g_log[2][4096];
static size_t g_len[2];
static int g_who, g_active, g_preserve, g_tracking, g_fallback = 1;
static uint32_t g_answer;
static void put(int tag, const void* d, size_t n)
{
    if (g_len[g_who] + n + 1 > sizeof g_log[0]) abort();
    g_log[g_who][g_len[g_who]++] = (uint8_t)tag;
    memcpy(g_log[g_who] + g_len[g_who], d, n);
    g_len[g_who] += n;
}
template <class... A> static void note(int tag, A... a) { const int64_t v[] = { (int64_t)a... }; put(tag, v, sizeof v); }
extern "C" {
int pgxp_active(void) { return g_active; }
int pgxp_preserve_projection(void) { return g_preserve; }
int pgxp_projection_tracking(void) { return g_tracking; }
int pgxp_position_fallback(void) { return g_fallback; }
int pgxp_culling(void) { return 0; }
int pgxp_project_precise(int64_t a, int64_t b, int64_t c, int s, int32_t i, int32_t j, uint32_t z, uint32_t h,
                         int32_t ox, int32_t oy, int64_t n, int64_t d, int32_t* x, int32_t* y)
{
    note(1, a, b, c, s, i, j, z, h, ox, oy, n, d);
    *x = (int32_t)(a * 7 + z); *y = (int32_t)(b * 3 - z);
    return (int)(g_answer % 3u);
}
int pgxp_ppp_accept(int32_t x, int32_t y, uint32_t w) { note(2, x, y, w); return g_answer >> 4 & 1u; }
void pgxp_gte_push_sxy(int32_t x, int32_t y, uint16_t z, uint32_t w) { if (g_active) note(3, x, y, z, w); }
void pgxp_gte_mark_unclamped(uint32_t d) { if (g_active) note(4, d); }
void pgxp_gte_set_projection(const PGXPProjection* p) { if (g_active) put(5, p, sizeof *p); }
void pgxp_gte_mvmva(const PGXPMvmva* o)
{
    if (!g_active) return;
    note(6, o->mx, o->vv, o->tv, o->shift, o->flag);
    put(6, o->m, sizeof o->m); put(6, o->v, sizeof o->v); put(6, o->t, sizeof o->t);
    put(6, o->mac, sizeof o->mac); put(6, o->ir, sizeof o->ir);
}
void pgxp_gte_op_end(uint32_t f) { if (g_active) note(7, f); }
void pgxp_gte_reg_written(int r, uint32_t v) { if (g_active) note(8, r, v); }
void pgxp_store_gte_reg(uint32_t a, uint8_t r) { note(9, a, r); }
void pgxp_invalidate_all(void) { note(10, 0); }
int pgxp_gte_nclip_precise(const uint32_t*, int64_t*) { return 0; }
void psx_gte_set(CPUState*, uint32_t n) { note(11, n); }
uint32_t psx_gte_cmd_latency(uint32_t c) { return c & 0x3Fu; }
void gpu_pgxp_rederive_enable(void) {}
// lo demas que pide gte.cpp, apagado como en el port
uint32_t g_debug_last_store_pc; uint64_t s_frame_count;
int gpu_render_projective_enabled(void) { return 0; }
void gpu_ws_note_gte_sxy(int32_t, int32_t) {}
int gpu_ws_precise_nclip_enabled(void) { return 0; }
int gpu_ws_present_native_43(void) { return 1; }
int gpu_ws_projective_clipping_supported(void) { return 0; }
void pgxp_checkpoint_begin(void) {}
void pgxp_checkpoint_rollback(void) {}
int pgxp_get_gte_projection(uint32_t, uint32_t, PGXPProjection*) { return 0; }
int pgxp_get_gte_sxy_checked(uint32_t, uint32_t, int, int32_t*, int32_t*) { return 0; }
int pgxp_load_precise_word(uint32_t, uint32_t, int32_t*, int32_t*, uint16_t*) { return 0; }
void pgxp_note_nclip(int, int) {}
void pgxp_set_enabled(int) {}
void pgxp_suppress_begin(void) {}
void pgxp_suppress_end(void) {}
void psx_mod_counter_add(const char*, uint64_t) {}
int psx_netplay_active(void) { return 0; }
int psx_overlay_shadow_diff_active(void) { return 0; }
void psx_ws_note_gte_project(int) {}
void sfex_logf(const char* f, ...) { printf("AVISO: %s", f); }
}

static uint64_t g_seed = 88172645463325252ull;
static uint32_t rnd() { g_seed ^= g_seed << 13; g_seed ^= g_seed >> 7; g_seed ^= g_seed << 17; return (uint32_t)(g_seed >> 16); }
static uint32_t value()          // mezcla: cualquiera, chicos (lo normal del juego) y limites
{
    static const uint32_t edge[] = { 0, 1, 0xFFFFFFFFu, 0x7FFFFFFFu, 0x80000000u, 0x7FFF, 0x8000, 0x7FFF7FFFu,
                                     0x80008000u, 0x1000, 0xF000F000u, 0x10001000u, 0xFFFF, 0x03FF03FFu, 0xFC00FC00u };
    switch (rnd() & 7u) {
    case 0: return edge[rnd() % (sizeof edge / sizeof *edge)];
    case 1: case 2: return rnd();
    case 3: return (uint32_t)((int32_t)rnd() >> (rnd() & 31u));
    case 4: return (uint32_t)(((int32_t)rnd() >> 20) & 0xFFFF) | (uint32_t)((int32_t)rnd() >> 20) << 16;
    default: return (uint32_t)(((int32_t)rnd() >> 22) & 0xFFFF) | (uint32_t)((int32_t)rnd() >> 22) << 16;
    }
}
static const uint32_t k_ops[] = {       // las 17 variantes del juego
    0x0180001, 0x0280030, 0x1400006, 0x158002D, 0x168002E, 0x049E012, 0x0480012, 0x0486012, 0x041E012,
    0x108041B, 0x118043F, 0x108043F, 0x170000C, 0x178000C, 0x0A00428, 0x190003D, 0x198003D };

int main(int argc, char** argv)
{
    static CPUState a, b;
    const uint64_t rounds = (uint64_t)(argc > 1 ? atof(argv[1]) * 1e6 : 20e6);
    int on = 0;
    uint64_t done[17] = {}, lookups = 0, hits = 0;
    for (uint64_t n = 0; n < rounds; n++) {
        if (n % 64u == 0) {                               // estado nuevo
            for (int i = 0; i < 32; i++) { a.gte_data[i] = value(); a.gte_ctrl[i] = value(); }
            if (rnd() & 1u) {                             // parecido al juego: centro, distancia, profundidad
                a.gte_ctrl[24] = 160u << 16; a.gte_ctrl[25] = 120u << 16; a.gte_ctrl[26] = 200 + rnd() % 800;
                for (int i = 5; i < 8; i++) a.gte_ctrl[i] = (uint32_t)((int32_t)rnd() >> 18);
                a.gte_ctrl[7] = 500 + rnd() % 8000;
                for (int i = 0; i < 5; i++) a.gte_ctrl[i] = (rnd() & 0x0FFF0FFFu) ^ (rnd() & 1u ? 0xF000F000u : 0);
            }
            b = a;
            g_active = rnd() & 1u; g_preserve = rnd() & 1u; g_tracking = rnd() & 1u; g_fallback = (rnd() & 3u) != 0;
            if (n % 65536u == 0) {
                on = (int)(rnd() % 4u != 0);
                g_who = 0; gte_geometry_correction_set(on);
                g_who = 1; new_gte_geometry_correction_set(on);
            }
            if (on) g_active = 1;                         // en el port, corregir implica seguir
            g_len[0] = g_len[1] = 0;
            g_who = 0; gte_canonicalize_cpu_state(&a);
            g_who = 1; new_gte_canonicalize_cpu_state(&b);
        }
        const uint32_t what = rnd() % 8u, reg = rnd() & 31u, v = value();
        uint32_t op = 0;
        g_answer = rnd();
        for (g_who = 0; g_who < 2; g_who++) {
            CPUState* c = g_who ? &b : &a;
            if (what < 4u) {
                if (!g_who) { op = rnd() % 17u; done[op]++; }
                (g_who ? new_gte_execute : gte_execute)(c, k_ops[op]);
            } else if (what == 4u) (g_who ? new_gte_write_data : gte_write_data)(c, (uint8_t)reg, v);
            else if (what == 5u) (g_who ? new_gte_write_ctrl : gte_write_ctrl)(c, (uint8_t)reg, v);
            else if (what == 6u) (g_who ? new_gte_precision_store_word : gte_precision_store_word)(v, (uint8_t)reg);
            else {
                static const uint8_t raw[] = { 0, 2, 4, 6 };        // lo que el codigo escribe directo
                c->gte_data[raw[reg & 3u]] = v;
                c->gte_ctrl[reg % 4u] = v ^ 0x1357u;
            }
        }
        bool ok = !memcmp(a.gte_data, b.gte_data, sizeof a.gte_data) && !memcmp(a.gte_ctrl, b.gte_ctrl, sizeof a.gte_ctrl) &&
                  g_len[0] == g_len[1] && !memcmp(g_log[0], g_log[1], g_len[0]);
        for (int i = 0; ok && i < 32; i += 1 + (int)(rnd() & 7u))
            ok = gte_read_data(&a, (uint8_t)i) == new_gte_read_data(&b, (uint8_t)i) &&
                 gte_read_ctrl(&a, (uint8_t)i) == new_gte_read_ctrl(&b, (uint8_t)i);
        if (ok) {
            int32_t p[4] = { 0, 0, 0, 0 };
            const uint32_t w = rnd() & 3u ? a.gte_data[12 + rnd() % 3u] : v;
            const int x = gte_geometry_correction_lookup(w, &p[0], &p[1]), y = new_gte_geometry_correction_lookup(w, &p[2], &p[3]);
            ok = x == y && p[0] == p[2] && p[1] == p[3];
            lookups++; hits += (uint64_t)x;
        }
        if (!ok) {
            printf("DISTINTO en %llu: tipo %u op %08X reg %u valor %08X (avisos a PGXP %zu / %zu)\n",
                   (unsigned long long)n, what, k_ops[op], reg, v, g_len[0], g_len[1]);
            for (int i = 0; i < 32; i++) {
                if (a.gte_data[i] != b.gte_data[i]) printf("  dato %d: %08X / %08X\n", i, a.gte_data[i], b.gte_data[i]);
                if (a.gte_ctrl[i] != b.gte_ctrl[i]) printf("  control %d: %08X / %08X\n", i, a.gte_ctrl[i], b.gte_ctrl[i]);
            }
            return 1;
        }
        g_len[0] = g_len[1] = 0;
    }
    printf("%llu pasos, 0 distintos; por variante:", (unsigned long long)rounds);
    for (int i = 0; i < 17; i++) printf(" %07X:%llu", k_ops[i], (unsigned long long)done[i]);
    printf("\nposiciones buscadas %llu, halladas %llu\n", (unsigned long long)lookups, (unsigned long long)hits);
    return 0;
}
