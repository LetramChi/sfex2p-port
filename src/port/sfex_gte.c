/* sfex2p-port: el calculo 3D del juego (el GTE de la consola), exacto al bit.
 *
 * Reemplaza gte.cpp de psxrecomp (2.900 lineas). El juego usa 10 de las 22
 * operaciones, en 17 variantes; todas estan aca. Los registros viven en
 * CPUState (gte_data / gte_ctrl), que tambien es lo que guarda un estado: el
 * codigo del juego los lee y escribe directo, asi que entre operacion y
 * operacion tienen que quedar en su forma normal (16 bits con signo o sin el,
 * los espejos 15, 28, 29 y 31 al dia).
 *
 * PGXP (opcion) recibe la posicion sin redondear de cada vertice; lo que ve el
 * juego no cambia nunca.
 *
 * Prueba: tools/prueba/gte/comparar.sh, contra gte.cpp. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cpu_state.h"
#include "pgxp.h"
#include "sfex_log.h"

enum {   /* registros */
    V0 = 0, RGBC = 6, OTZ = 7, IR0 = 8, IR1 = 9, SXY0 = 12, SXY2 = 14, SXYP = 15,
    SZ0 = 16, SZ3 = 19, RGB0 = 20, MAC0 = 24, MAC1 = 25, IRGB = 28, ORGB = 29, LZCS = 30, LZCR = 31,
    ROT = 0, TR = 5, LIGHT = 8, BK = 13, COLOR = 16, OFX = 24, OFY = 25, H = 26, DQA = 27, DQB = 28,
    ZSF3 = 29, ZSF4 = 30, FLAG = 31
};
enum { F_ERROR = 0x7F87E000 };           /* cualquiera de estos prende el bit 31 */

static uint32_t s_flag;                  /* FLAG de la operacion en curso */

static uint32_t s16(uint32_t v) { return (uint32_t)(int32_t)(int16_t)v; }

/* --- limites ---------------------------------------------------------------------- */
static int32_t clamp(int64_t v, int32_t low, int32_t high, uint32_t flag)
{
    if (v < low) { s_flag |= flag; return low; }
    if (v > high) { s_flag |= flag; return high; }
    return (int32_t)v;
}
/* n = 1..3. El acumulador es de 44 bits: avisa si se pasa y da la vuelta. */
static void check44(int64_t v, int n)
{
    if (v > 0x7FFFFFFFFFFLL) s_flag |= 1u << (31 - n);
    if (v < -0x80000000000LL) s_flag |= 1u << (28 - n);
}
static int64_t wrap44(int64_t v, int n)
{
    check44(v, n);
    return (int64_t)((uint64_t)v << 20) >> 20;
}
static void check32(int64_t v)
{
    if (v > 0x7FFFFFFFLL) s_flag |= 1u << 16;
    if (v < -0x80000000LL) s_flag |= 1u << 15;
}
static uint32_t ir_flag(int n) { return 1u << (25 - n); }
static void set_ir(struct CPUState* cpu, int n, int32_t mac, int lm)
{
    cpu->gte_data[MAC1 + n - 1] = (uint32_t)mac;
    cpu->gte_data[IR1 + n - 1] = (uint32_t)clamp(mac, lm ? 0 : -0x8000, 0x7FFF, ir_flag(n));
}
static void set_mac(struct CPUState* cpu, int n, int64_t v, int shift, int lm)
{
    set_ir(cpu, n, (int32_t)(wrap44(v, n) >> shift), lm);
}

/* --- registros --------------------------------------------------------------------- */
static int32_t ir(const struct CPUState* cpu, int n) { return (int16_t)cpu->gte_data[IR0 + n]; }
/* Nueve numeros de 16 bits seguidos, de a dos por registro. */
static void matrix(const struct CPUState* cpu, int reg, int16_t m[3][3])
{
    for (int i = 0; i < 9; i++)
        m[i / 3][i % 3] = (int16_t)(cpu->gte_ctrl[reg + i / 2] >> (i & 1 ? 16 : 0));
}
static void vertex(const struct CPUState* cpu, int n, int16_t v[3])
{
    const uint32_t xy = cpu->gte_data[V0 + n * 2];
    v[0] = (int16_t)xy;
    v[1] = (int16_t)(xy >> 16);
    v[2] = (int16_t)cpu->gte_data[V0 + n * 2 + 1];
}
static uint32_t rgb555(const struct CPUState* cpu)
{
    uint32_t out = 0;
    for (int i = 0; i < 3; i++) {
        const int32_t c = ir(cpu, i + 1) >> 7;
        out |= (uint32_t)(c < 0 ? 0 : c > 31 ? 31 : c) << (5 * i);
    }
    return out;
}
static uint32_t leading(uint32_t v)      /* bits iguales al del signo */
{
    if (v & 0x80000000u) v = ~v;
    return v ? (uint32_t)__builtin_clz(v) : 32u;
}
static void mirrors(struct CPUState* cpu)
{
    uint32_t* d = cpu->gte_data;
    d[SXYP] = d[SXY2];
    d[IRGB] = d[ORGB] = rgb555(cpu);
    d[LZCR] = leading(d[LZCS]);
}

/* --- proyeccion --------------------------------------------------------------------- */
/* H / SZ como la consola: un inverso aproximado con tabla, no la division
 * exacta. Difiere en 1 en una de cada cuatro, y el juego compara con eso. */
static uint32_t divide(uint32_t h, uint32_t z)
{
    static uint8_t table[0x101];
    if (!table[0]) {
        for (uint32_t i = 0; i < 0x100u; i++) {
            uint32_t x = 512;
            for (int n = 1; n < 5; n++) x = (x * (1024u * 512u - (0x100u + i) * x)) >> 18;
            table[i] = (uint8_t)(((x + 1) >> 1) - 0x101);
        }
        table[0x100] = table[0xFF];
    }
    if (z * 2 <= h) { s_flag |= 1u << 17; return 0x1FFFF; }
    const int up = __builtin_clz(z) - 16;
    const int32_t d = (int32_t)(z << up);
    const int32_t x = 0x101 + table[((d & 0x7FFF) + 0x40) >> 7];
    const int32_t inverse = (x * (131072 + ((d * -x + 0x80) >> 8)) + 0x80) >> 8;
    const uint32_t q = (uint32_t)(((uint64_t)(h << up) * (uint32_t)inverse + 32768) >> 16);
    return q > 0x1FFFF ? 0x1FFFF : q;
}

/* PGXP, respaldo: la ultima posicion sin redondear vista en cada punto de la
 * pantalla, para los vertices que el juego copio por un camino que no se sigue.
 * Si en un mismo punto cayeron dos posiciones distintas, no se adivina. */
#define SIDE 2048u
typedef struct { int32_t x16, y16; uint32_t age, unsure; } Seen;
static Seen*    s_seen;                  /* se reserva al encender PGXP (64 MB) */
static uint32_t s_age = 1;
static int      s_geometry;              /* opcion PGXP del menu */
static void forget_seen(void)
{
    if (++s_age) return;
    if (s_seen) memset(s_seen, 0, (size_t)SIDE * SIDE * sizeof *s_seen);
    s_age = 1;
}
static Seen* seen_at(uint32_t word)
{
    const int32_t x = (int16_t)word, y = (int16_t)(word >> 16);
    if (x < -1024 || x > 1023 || y < -1024 || y > 1023) return NULL;
    return &s_seen[(uint32_t)(y + 1024) * SIDE + (uint32_t)(x + 1024)];
}
static void note_seen(uint32_t word, int64_t x16, int64_t y16)
{
    const int32_t x = (int16_t)word, y = (int16_t)(word >> 16);
    if (!s_geometry || !s_seen || !pgxp_active() || !pgxp_position_fallback()) return;
    if (x <= -0x400 || x >= 0x3FF || y <= -0x400 || y >= 0x3FF) return;     /* en el limite */
    Seen* const e = seen_at(word);
    if (e->age == s_age) {
        if (e->x16 != (int32_t)x16 || e->y16 != (int32_t)y16) e->unsure = 1;
        return;
    }
    e->x16 = (int32_t)x16;
    e->y16 = (int32_t)y16;
    e->unsure = 0;
    e->age = s_age;
}

static void to_pgxp(const struct CPUState* cpu, const int64_t mac[3], int shift, int lm,
                    int64_t sx16, int64_t sy16)
{
    const int64_t limit = (int64_t)4096 << 16;      /* que no de la vuelta en 32 bits */
    int32_t x = (int32_t)(sx16 < -limit ? -limit : sx16 > limit - 1 ? limit - 1 : sx16);
    int32_t y = (int32_t)(sy16 < -limit ? -limit : sy16 > limit - 1 ? limit - 1 : sy16);
    const uint32_t sxy = cpu->gte_data[SXY2], z = cpu->gte_data[SZ3], h = cpu->gte_ctrl[H] & 0xFFFFu;
    int unclamped = 0;
    if (pgxp_preserve_projection()) {
        int32_t ex, ey;
        const int precise = pgxp_project_precise(mac[0], mac[1], mac[2], shift, ir(cpu, 1), ir(cpu, 2),
                                                 z, h, (int32_t)cpu->gte_ctrl[OFX],
                                                 (int32_t)cpu->gte_ctrl[OFY], 1, 1, &ex, &ey);
        if (precise == 2 || (precise == 1 && pgxp_ppp_accept(ex, ey, sxy))) {
            unclamped = precise == 2;
            x = ex;
            y = ey;
        }
    }
    pgxp_gte_push_sxy(x, y, (uint16_t)z, sxy);
    if (unclamped) pgxp_gte_mark_unclamped((uint32_t)(mac[2] >> 12));
    if (pgxp_projection_tracking() && shift == 12 && !lm) {
        const double depth = (double)(mac[2] >> 12);
        const PGXPProjection p = {
            (float)((int32_t)cpu->gte_ctrl[OFX] / 65536.0 * depth + (double)(int32_t)cpu->gte_data[MAC1] * h),
            (float)((int32_t)cpu->gte_ctrl[OFY] / 65536.0 * depth + (double)(int32_t)cpu->gte_data[MAC1 + 1] * h),
            (float)depth, (float)h / 2.0f };
        pgxp_gte_set_projection(&p);
    }
}

/* RTPS (un vertice) y RTPT (tres; la profundidad de niebla, solo del ultimo). */
static void project(struct CPUState* cpu, int count, int shift, int lm)
{
    uint32_t* d = cpu->gte_data;
    const uint32_t* c = cpu->gte_ctrl;
    int16_t m[3][3], v[3];
    uint32_t q = 0;
    matrix(cpu, ROT, m);
    for (int n = 0; n < count; n++) {
        int64_t mac[3];
        vertex(cpu, n, v);
        for (int r = 0; r < 3; r++) {
            int64_t a = wrap44((int64_t)(int32_t)c[TR + r] * 4096 + (int64_t)m[r][0] * v[0], r + 1);
            a = wrap44(a + (int64_t)m[r][1] * v[1], r + 1);
            mac[r] = a + (int64_t)m[r][2] * v[2];
        }
        for (int r = 0; r < 3; r++) check44(mac[r], r + 1);
        set_ir(cpu, 1, (int32_t)(mac[0] >> shift), lm);
        set_ir(cpu, 2, (int32_t)(mac[1] >> shift), lm);
        /* IR3 avisa segun el valor / 4096 sin lm, y guarda el otro. */
        const int32_t z = (int32_t)(mac[2] >> 12);
        const uint32_t before = s_flag;
        set_ir(cpu, 3, (int32_t)(mac[2] >> shift), lm);
        s_flag = before;
        clamp(z, -0x8000, 0x7FFF, ir_flag(3));

        d[SZ0] = d[SZ0 + 1];
        d[SZ0 + 1] = d[SZ0 + 2];
        d[SZ0 + 2] = d[SZ3];
        d[SZ3] = (uint32_t)clamp(z, 0, 0xFFFF, 1u << 18);

        q = divide(c[H] & 0xFFFFu, d[SZ3]);
        const int64_t sx16 = (int32_t)c[OFX] + (int64_t)ir(cpu, 1) * q;
        const int64_t sy16 = (int32_t)c[OFY] + (int64_t)ir(cpu, 2) * q;
        check32(sx16);
        check32(sy16);
        const int32_t sx = clamp(sx16 >> 16, -0x400, 0x3FF, 1u << 14);
        const int32_t sy = clamp(sy16 >> 16, -0x400, 0x3FF, 1u << 13);
        d[SXY0] = d[SXY0 + 1];
        d[SXY0 + 1] = d[SXY2];
        d[SXY2] = (uint32_t)sy << 16 | ((uint32_t)sx & 0xFFFFu);
        if (pgxp_active()) {
            to_pgxp(cpu, mac, shift, lm, sx16, sy16);
            note_seen(d[SXY2], sx16, sy16);
        }
    }
    const int64_t fog = (int64_t)(int16_t)c[DQA] * q + (int32_t)c[DQB];
    check32(fog);
    d[MAC0] = (uint32_t)fog;
    d[IR0] = (uint32_t)clamp((int32_t)(fog >> 12), 0, 0x1000, 1u << 12);
}

/* NCLIP: de que lado se ve la cara. */
static void facing(struct CPUState* cpu)
{
    int32_t x[3], y[3];
    for (int i = 0; i < 3; i++) {
        x[i] = (int16_t)cpu->gte_data[SXY0 + i];
        y[i] = (int16_t)(cpu->gte_data[SXY0 + i] >> 16);
    }
    const int64_t area = (int64_t)x[0] * (y[1] - y[2]) + (int64_t)x[1] * (y[2] - y[0]) +
                         (int64_t)x[2] * (y[0] - y[1]);
    check32(area);
    cpu->gte_data[MAC0] = (uint32_t)area;
}

/* AVSZ3 / AVSZ4: profundidad de la cara para ordenar el dibujo. */
static void average(struct CPUState* cpu, int first, int scale)
{
    int64_t sum = 0;
    for (int i = first; i <= SZ3; i++) sum += cpu->gte_data[i] & 0xFFFFu;
    sum *= (int16_t)cpu->gte_ctrl[scale];
    check32(sum);
    cpu->gte_data[MAC0] = (uint32_t)sum;
    cpu->gte_data[OTZ] = (uint32_t)clamp((int32_t)(sum >> 12), 0, 0xFFFF, 1u << 18);
}

/* --- vectores y luces ----------------------------------------------------------------- */
/* MVMVA: matriz por vector, mas un desplazamiento. */
static int transform(struct CPUState* cpu, uint32_t op, int shift, int lm)
{
    static const int8_t k_matrix[4] = { ROT, LIGHT, COLOR, -1 };
    static const int8_t k_add[4] = { TR, BK, -1, 0 };
    const uint32_t mx = op >> 17 & 3u, vv = op >> 15 & 3u, tv = op >> 13 & 3u;
    int16_t m[3][3], v[3];
    int64_t t[3] = { 0, 0, 0 };
    if (k_matrix[mx] < 0 || k_add[tv] < 0) return 0;     /* rarezas del chip que el juego no usa */
    matrix(cpu, k_matrix[mx], m);
    if (vv < 3u) vertex(cpu, (int)vv, v);
    else for (int i = 0; i < 3; i++) v[i] = (int16_t)ir(cpu, i + 1);
    if (tv != 3u) for (int i = 0; i < 3; i++) t[i] = (int64_t)(int32_t)cpu->gte_ctrl[k_add[tv] + i] * 4096;
    for (int r = 0; r < 3; r++) {
        int64_t a = wrap44(t[r] + (int64_t)m[r][0] * v[0], r + 1);
        a = wrap44(a + (int64_t)m[r][1] * v[1], r + 1);
        set_mac(cpu, r + 1, a + (int64_t)m[r][2] * v[2], shift, lm);
    }
    if (pgxp_active()) {
        PGXPMvmva p;
        memset(&p, 0, sizeof p);
        p.mx = mx; p.vv = vv; p.tv = tv; p.shift = shift;
        memcpy(p.m, m, sizeof p.m);
        memcpy(p.v, v, sizeof p.v);
        memcpy(p.t, t, sizeof p.t);
        for (int i = 0; i < 3; i++) {
            p.mac[i] = (int32_t)cpu->gte_data[MAC1 + i];
            p.ir[i] = (int16_t)ir(cpu, i + 1);
        }
        p.flag = s_flag & F_ERROR ? s_flag | 0x80000000u : s_flag;
        pgxp_gte_mvmva(&p);
    }
    return 1;
}

static void push_color(struct CPUState* cpu)
{
    uint32_t* d = cpu->gte_data;
    uint32_t out = d[RGBC] & 0xFF000000u;
    for (int i = 0; i < 3; i++)
        out |= (uint32_t)clamp((int32_t)d[MAC1 + i] >> 4, 0, 255, 1u << (21 - i)) << (8 * i);
    d[RGB0] = d[RGB0 + 1];
    d[RGB0 + 1] = d[RGB0 + 2];
    d[RGB0 + 2] = out;
}

/* NCCS / NCCT: luz de cada vertice segun hacia donde mira, por su color. */
static void light(struct CPUState* cpu, int count, int shift, int lm)
{
    int16_t dir[3][3], tint[3][3], v[3];
    matrix(cpu, LIGHT, dir);
    matrix(cpu, COLOR, tint);
    for (int n = 0; n < count; n++) {
        int32_t in[3];
        vertex(cpu, n, v);
        for (int r = 0; r < 3; r++) {
            const int64_t a = wrap44((int64_t)dir[r][0] * v[0] + (int64_t)dir[r][1] * v[1], r + 1);
            set_mac(cpu, r + 1, a + (int64_t)dir[r][2] * v[2], shift, lm);
        }
        for (int i = 0; i < 3; i++) in[i] = ir(cpu, i + 1);
        for (int r = 0; r < 3; r++) {
            int64_t a = wrap44((int64_t)(int32_t)cpu->gte_ctrl[BK + r] * 4096 + (int64_t)tint[r][0] * in[0], r + 1);
            a = wrap44(a + (int64_t)tint[r][1] * in[1], r + 1);
            set_mac(cpu, r + 1, a + (int64_t)tint[r][2] * in[2], shift, lm);
        }
        for (int i = 0; i < 3; i++)
            set_mac(cpu, i + 1, (int64_t)(cpu->gte_data[RGBC] >> (8 * i) & 0xFFu) * ir(cpu, i + 1) * 16, shift, lm);
        push_color(cpu);
    }
}

/* OP (producto cruz con la diagonal), SQR (cuadrados) y GPF (por IR0). */
static void cross(struct CPUState* cpu, int shift, int lm)
{
    const int64_t a = (int16_t)cpu->gte_ctrl[ROT], b = (int16_t)cpu->gte_ctrl[ROT + 2],
                  c = (int16_t)cpu->gte_ctrl[ROT + 4];
    const int64_t x = ir(cpu, 1), y = ir(cpu, 2), z = ir(cpu, 3);
    set_ir(cpu, 1, (int32_t)((b * z - c * y) >> shift), lm);
    set_ir(cpu, 2, (int32_t)((c * x - a * z) >> shift), lm);
    set_ir(cpu, 3, (int32_t)((a * y - b * x) >> shift), lm);
}
static void scale(struct CPUState* cpu, int square, int shift, int lm)
{
    const int64_t by = ir(cpu, 0);
    for (int n = 1; n <= 3; n++) {
        const int64_t v = ir(cpu, n);
        set_ir(cpu, n, (int32_t)((square ? v * v : by * v) >> shift), lm);
    }
}

/* --- lo que llama el codigo del juego ------------------------------------------------------ */
void gte_execute(struct CPUState* cpu, uint32_t op)
{
    const int shift = op & 1u << 19 ? 12 : 0, lm = (op & 1u << 10) != 0;
    int known = 1;
    s_flag = 0;
    switch (op & 0x3Fu) {
    case 0x01: project(cpu, 1, shift, lm); break;
    case 0x30: project(cpu, 3, shift, lm); break;
    case 0x06: facing(cpu); break;
    case 0x2D: average(cpu, SZ0 + 1, ZSF3); break;
    case 0x2E: average(cpu, SZ0, ZSF4); break;
    case 0x12: known = transform(cpu, op, shift, lm); break;
    case 0x1B: light(cpu, 1, shift, lm); break;
    case 0x3F: light(cpu, 3, shift, lm); break;
    case 0x0C: cross(cpu, shift, lm); break;
    case 0x28: scale(cpu, 1, shift, lm); break;
    case 0x3D: scale(cpu, 0, shift, lm); push_color(cpu); break;
    default: known = 0; break;
    }
    if (!known) {
        static int told;
        if (!told++) sfex_logf("sfex: 3D: operacion %08X, que no estaba prevista\n", (unsigned)op);
    }
    if (pgxp_active()) pgxp_gte_op_end(op & 0x3Fu);
    mirrors(cpu);
    cpu->gte_ctrl[FLAG] = s_flag & F_ERROR ? s_flag | 0x80000000u : s_flag;
    psx_gte_set(cpu, psx_gte_cmd_latency(op));
}

static int is_signed(int reg) { return (reg < 6 && (reg & 1)) || (reg >= IR0 && reg <= IR0 + 3); }
static int is_signed_ctrl(int reg)
{
    return reg == 4 || reg == 12 || reg == 20 || reg == H || reg == DQA || reg == ZSF3 || reg == ZSF4;
}

uint32_t gte_read_data(struct CPUState* cpu, uint8_t reg)
{
    if (reg >= 32) return 0;
    if (reg == SXYP) return cpu->gte_data[SXY2];
    if (reg == IRGB || reg == ORGB) return rgb555(cpu);
    if (reg == LZCR) return leading(cpu->gte_data[LZCS]);
    return cpu->gte_data[reg];
}
uint32_t gte_read_ctrl(struct CPUState* cpu, uint8_t reg) { return reg < 32 ? cpu->gte_ctrl[reg] : 0; }

void gte_write_data(struct CPUState* cpu, uint8_t reg, uint32_t value)
{
    uint32_t* d = cpu->gte_data;
    if (reg >= 32) return;
    if (reg == SXYP) {                               /* entra por el final de la fila */
        d[SXY0] = d[SXY0 + 1];
        d[SXY0 + 1] = d[SXY2];
        d[SXY2] = value;
    } else if (reg == IRGB) {
        for (int i = 0; i < 3; i++) d[IR1 + i] = (value >> (5 * i) & 0x1Fu) << 7;
    } else if (reg == OTZ || (reg >= SZ0 && reg <= SZ3)) {
        d[reg] = value & 0xFFFFu;
    } else if (is_signed(reg)) {
        d[reg] = s16(value);
    } else if (reg != ORGB && reg != LZCR) {
        d[reg] = value;
    }
    mirrors(cpu);
    if (reg >= SXY0 && reg <= SXYP && pgxp_active()) pgxp_gte_reg_written(reg, value);
}
void gte_write_ctrl(struct CPUState* cpu, uint8_t reg, uint32_t value)
{
    if (reg >= 32) return;
    if (is_signed_ctrl(reg)) value = s16(value);
    if (reg == FLAG) {
        value &= 0x7FFFF000u;
        if (value & F_ERROR) value |= 0x80000000u;
    }
    cpu->gte_ctrl[reg] = value;
    mirrors(cpu);
}

/* Estado cargado: registros a su forma normal, y PGXP olvida lo de antes. */
void gte_canonicalize_cpu_state(struct CPUState* cpu)
{
    for (int i = 0; i < 32; i++) {
        if (is_signed(i)) cpu->gte_data[i] = s16(cpu->gte_data[i]);
        if (i == OTZ || (i >= SZ0 && i <= SZ3)) cpu->gte_data[i] &= 0xFFFFu;
        if (is_signed_ctrl(i)) cpu->gte_ctrl[i] = s16(cpu->gte_ctrl[i]);
    }
    mirrors(cpu);
    pgxp_invalidate_all();
    forget_seen();
}

/* --- lo que pregunta psxrecomp --------------------------------------------------------------- */
void gpu_pgxp_rederive_enable(void);
void gte_geometry_correction_set(int on)
{
    if (on && !s_seen) s_seen = (Seen*)calloc((size_t)SIDE * SIDE, sizeof *s_seen);
    s_geometry = on && s_seen;
    forget_seen();
    gpu_pgxp_rederive_enable();
}
int  gte_geometry_correction_enabled(void) { return s_geometry; }
void gte_precision_store_word(uint32_t addr, uint8_t reg)
{
    if (reg >= SXY0 && reg <= SXYP) pgxp_store_gte_reg(addr, reg);
}
int gte_precision_load_word(uint32_t addr, uint32_t word, int32_t* x16, int32_t* y16, uint16_t* z)
{
    return pgxp_load_precise_word(addr, word, x16, y16, z);
}
int gte_geometry_correction_lookup(uint32_t word, int32_t* x16, int32_t* y16)
{
    const Seen* const e = s_geometry && s_seen ? seen_at(word) : NULL;
    if (!e || e->age != s_age || e->unsure) return 0;
    if (x16) *x16 = e->x16;
    if (y16) *y16 = e->y16;
    return 1;
}
int gte_geometry_correction_lookup_probe(uint32_t word, int32_t* x16, int32_t* y16)
{
    return gte_geometry_correction_lookup(word, x16, y16);
}
int32_t gte_nclip_exact_sign(int32_t mac0, uint32_t pc) { (void)pc; return (mac0 > 0) - (mac0 < 0); }
/* Comparador de overlays de psxrecomp: corre dos veces lo mismo. Se va con el. */
void gte_precision_speculative_begin(void) { pgxp_suppress_begin(); }
void gte_precision_speculative_end(void) { pgxp_suppress_end(); }
int  gte_replay_side_effects_begin(void) { pgxp_suppress_begin(); return 1; }
void gte_replay_side_effects_end(void) { pgxp_suppress_end(); }
/* Pantalla ancha y campo de vision: no se usan. */
void gte_set_display_aspect(int num, int den) { (void)num; (void)den; }
void gte_set_fov_scale(int num, int den) { (void)num; (void)den; }
void gte_ws_configure_dome_sites(const uint32_t* sites, int count) { (void)sites; (void)count; }
