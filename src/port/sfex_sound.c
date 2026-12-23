/* sfex_sound.c - el mezclador de sonido del juego.
 *
 * Reemplaza spu.c de psxrecomp (2.250 lineas: el chip de sonido completo). El
 * juego usa una parte chica, medida con peleas, menus y bonus: 24 voces ADPCM con
 * tono, volumen y envolvente, mas la musica que decodifica sfex_cd.c. Nunca
 * enciende reverberacion, ruido, modulacion de tono, barridos de volumen,
 * captura ni interrupciones del chip, y aqui no estan.
 *
 * El sonido avanza con el reloj del juego (768 ciclos por muestra de 44,1 kHz) y
 * da las mismas muestras que antes, una por una (tools/prueba/sonido).
 *
 * Se conservan los nombres spu_* porque por ahi entran las escrituras del codigo
 * traducido y los estados guardados. */
#include "spu.h"

#include "psx_cycles.h"
#include "sfex_gauss.h"
#include "sfex_log.h"

#include <string.h>

#define VOICES       24
#define BLOCK        28                 /* muestras por bloque ADPCM de 16 bytes */
#define RAM_SIZE     0x80000u
#define RAM_MASK     (RAM_SIZE - 1u)
#define SAMPLE_CYC   768u
#define CHUNK        512u               /* muestras que se mezclan de una vez */
#define OUT_FRAMES   16384u
#define MUSIC_FRAMES 0x40000u           /* ~6 s; potencia de 2 */

/* Registros, como indice desde 0x1F801C00 (de a 16 bits). */
#define REG(a)       ((a) >> 1)
#define MAIN_VOL     REG(0x180)
#define KEY_ON       REG(0x188)
#define KEY_OFF      REG(0x18C)
#define TRANSFER     REG(0x1A6)
#define FIFO         REG(0x1A8)
#define CONTROL      REG(0x1AA)
#define STATUS       REG(0x1AE)
#define MUSIC_VOL    REG(0x1B0)
enum { V_LEFT, V_RIGHT, V_PITCH, V_START, V_ADSR, V_ADSR2, V_LEVEL, V_LOOP };
enum { ATTACK, DECAY, SUSTAIN, RELEASE };

typedef struct Voice {
    int32_t  active;
    uint32_t addr, loop;                /* bloque siguiente y punto de repeticion */
    int16_t  pcm[3 + BLOCK];            /* 3 del bloque anterior + el actual */
    int32_t  pos;                       /* muestra dentro del bloque */
    uint32_t frac;                      /* 0..0xFFF */
    int16_t  h1, h2;                    /* historia del ADPCM */
    uint8_t  flags;
    uint16_t level;                     /* envolvente, 0..0x7FFF */
    uint32_t divider;
    uint8_t  phase;
} Voice;

static uint8_t  s_ram[RAM_SIZE];
static uint16_t s_reg[256];
static Voice    s_voice[VOICES];
static uint32_t s_transfer;
static uint64_t s_clock;                /* hasta donde esta calculado, en ciclos del juego */
static int16_t  s_music[MUSIC_FRAMES][2];
static uint32_t s_music_at, s_music_n;
static int16_t  s_out[OUT_FRAMES][2];
static uint32_t s_out_at, s_out_n;
static int    (*s_muted)(void);

static int16_t clamp16(int32_t v)
{
    return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}
static int32_t volume(uint32_t reg) { return (int16_t)(uint16_t)(s_reg[reg] << 1); }

/* --- voces ------------------------------------------------------------------------- */
static void decode(Voice* v)
{
    static const int k1[16] = { 0, 60, 115, 98, 122 }, k2[16] = { 0, 0, -52, -55, -60 };
    const uint8_t* in = s_ram + (v->addr & RAM_MASK & ~15u);
    const int shift = (in[0] & 15) > 12 ? 12 : in[0] & 15, filter = in[0] >> 4;

    memmove(v->pcm, v->pcm + BLOCK, 3 * sizeof(int16_t));
    for (int i = 0; i < BLOCK; i++) {
        const int nibble = in[2 + i / 2] >> (i & 1 ? 4 : 0) & 15;
        const int32_t s = ((nibble ^ 8) - 8) * 4096 >> shift;
        const int16_t out = clamp16(s + ((v->h1 * k1[filter] + v->h2 * k2[filter] + 32) >> 6));
        v->h2 = v->h1;
        v->h1 = v->pcm[3 + i] = out;
    }
    v->flags = in[1];
    if (v->flags & 4u) v->loop = v->addr;
    v->addr = (v->addr + 16u) & RAM_MASK;
}

/* Un paso de la envolvente (psx-spx, "SPU Volume and ADSR Generator"). */
static void envelope(Voice* v, uint32_t adsr)
{
    if (v->phase == ATTACK && v->level == 0x7FFF) v->phase = DECAY;

    int rate, exponential, down;
    switch (v->phase) {
    case ATTACK:  rate = adsr >> 8 & 0x7F;       exponential = adsr >> 15 & 1; down = 0; break;
    case DECAY:   rate = (int)(adsr >> 4 & 15) << 2; exponential = 1;          down = 1; break;
    case SUSTAIN: rate = adsr >> 22 & 0x7F;      exponential = adsr >> 31;
                  down = adsr >> 30 & 1; break;
    default:      rate = (int)(adsr >> 16 & 31) << 2; exponential = adsr >> 21 & 1; down = 1;
    }
    const int slow = rate >> 2;
    int step = 7 - (rate & 3);
    uint32_t advance = 0x8000;
    if (down) step = ~step;
    if (slow < 11) step *= 1 << (11 - slow);
    else advance >>= slow - 11;
    if (exponential && down) {
        step = v->level * step >> 15;
    } else if (exponential && v->level >= 0x6000) {     /* el ultimo tramo, 4 veces mas lento */
        if (slow < 10) step >>= 2;
        else if (slow == 10) { step >>= 1; advance >>= 1; }
        else advance >>= 2;
    }
    if (!advance && rate < (v->phase == DECAY || v->phase == RELEASE ? 0x7C : 0x7F)) advance = 1;

    v->divider += advance;
    if (!(v->divider & 0x8000u)) return;
    v->divider = 0;
    const int level = v->level + step;
    v->level = (uint16_t)(level < 0 ? 0 : level > 0x7FFF ? 0x7FFF : level);
    if (v->phase == DECAY && v->level < ((adsr & 15u) + 1u) << 11) v->phase = SUSTAIN;
}

static void mix_voice(int n, int32_t (*mix)[2], uint32_t frames)
{
    Voice* v = &s_voice[n];
    const uint16_t* reg = s_reg + n * 8;
    const uint32_t adsr = reg[V_ADSR] | (uint32_t)reg[V_ADSR2] << 16;
    const uint32_t pitch = reg[V_PITCH] > 0x3FFF ? 0x4000u : reg[V_PITCH];
    const int32_t left = volume((uint32_t)n * 8u + V_LEFT), right = volume((uint32_t)n * 8u + V_RIGHT);

    for (uint32_t f = 0; f < frames && v->active; f++) {
        if (v->pos >= BLOCK) {
            const int over = v->pos - BLOCK;
            if (v->flags & 1u) {                /* fin de la muestra: repite o se apaga */
                v->addr = v->loop;
                if (!(v->flags & 2u)) {
                    v->phase = RELEASE;
                    v->divider = 0;
                    v->level = 0;
                }
            }
            decode(v);
            v->pos = over;
        }
        const int16_t* p = v->pcm + v->pos;     /* p[3] es la muestra actual */
        const uint32_t g = v->frac >> 4;
        const int32_t raw = (k_gauss[0x0FF - g] * p[0] + k_gauss[0x1FF - g] * p[1] +
                             k_gauss[0x100 + g] * p[2] + k_gauss[g] * p[3]) >> 15;
        const int32_t s = (int16_t)raw * v->level >> 15;
        mix[f][0] += s * left >> 15;
        mix[f][1] += s * right >> 15;

        envelope(v, adsr);
        if (v->phase == RELEASE && !v->level) v->active = 0;
        v->frac += pitch;
        v->pos += (int32_t)(v->frac >> 12);
        v->frac &= 0xFFFu;
    }
}

static void key_on(uint32_t mask)
{
    for (int n = 0; n < VOICES; n++) {
        if (!(mask >> n & 1u)) continue;
        Voice* v = &s_voice[n];
        memset(v, 0, sizeof(*v));
        v->active = 1;
        v->addr = (s_reg[n * 8 + V_START] & ~1u) << 3;
        v->loop = (s_reg[n * 8 + V_LOOP] & ~1u) << 3;
        v->pos = BLOCK;
    }
}
static void key_off(uint32_t mask)
{
    for (int n = 0; n < VOICES; n++) {
        if (!(mask >> n & 1u) || !s_voice[n].active) continue;
        s_voice[n].phase = RELEASE;
        s_voice[n].divider = 0;
    }
}

/* --- mezcla, al ritmo del reloj del juego -------------------------------------------- */
static void render(uint32_t frames, int keep)
{
    static int32_t mix[CHUNK][2];
    const uint16_t control = s_reg[CONTROL];
    const int32_t main_l = volume(MAIN_VOL), main_r = volume(MAIN_VOL + 1);
    const int32_t music_l = (int16_t)s_reg[MUSIC_VOL], music_r = (int16_t)s_reg[MUSIC_VOL + 1];

    memset(mix, 0, frames * sizeof(mix[0]));
    if (control & 0x8000u) {
        for (int n = 0; n < VOICES; n++)
            if (s_voice[n].active) mix_voice(n, mix, frames);
        const uint32_t have = s_music_n < frames ? s_music_n : frames;
        for (uint32_t f = 0; f < have && (control & 1u); f++) {
            const int16_t* m = s_music[(s_music_at + f) % MUSIC_FRAMES];
            mix[f][0] += m[0] * music_l >> 15;
            mix[f][1] += m[1] * music_r >> 15;
        }
        s_music_at = (s_music_at + have) % MUSIC_FRAMES;
        s_music_n -= have;
    }
    if (!keep) return;
    for (uint32_t f = 0; f < frames; f++) {
        int16_t* o = s_out[(s_out_at + s_out_n) % OUT_FRAMES];
        o[0] = clamp16(clamp16(mix[f][0]) * main_l >> 15);
        o[1] = clamp16(clamp16(mix[f][1]) * main_r >> 15);
        if (s_out_n < OUT_FRAMES) s_out_n++;
        else s_out_at = (s_out_at + 1u) % OUT_FRAMES;   /* nadie lo saca: se pierde lo viejo */
    }
}

void spu_catch_up(void)
{
    static int busy;
    const uint64_t now = psx_get_cycle_count();
    if (now < s_clock) s_clock = now;
    uint64_t owed = (now - s_clock) / SAMPLE_CYC;
    if (!owed || busy) return;
    busy = 1;
    s_clock += owed * SAMPLE_CYC;
    const int keep = !(s_muted && s_muted());
    while (owed) {
        const uint32_t n = owed > CHUNK ? CHUNK : (uint32_t)owed;
        render(n, keep);
        owed -= n;
    }
    busy = 0;
}

void spu_init(void)
{
    memset(s_ram, 0, sizeof(s_ram));
    memset(s_reg, 0, sizeof(s_reg));
    memset(s_voice, 0, sizeof(s_voice));
    s_transfer = 0;
    s_music_at = s_music_n = 0;
    s_clock = psx_get_cycle_count();
    spu_output_flush();
}

/* --- lo que saca el programa hacia la tarjeta de sonido -------------------------------- */
void     spu_set_output_gate(int (*muted)(void)) { s_muted = muted; }
uint32_t spu_output_available(void) { return s_out_n; }
void     spu_output_flush(void) { s_out_at = s_out_n = 0; }
void     spu_output_drop(uint32_t frames)
{
    if (frames > s_out_n) frames = s_out_n;
    s_out_at = (s_out_at + frames) % OUT_FRAMES;
    s_out_n -= frames;
}
uint32_t spu_output_pop(int16_t* out, uint32_t frames)
{
    if (frames > s_out_n) frames = s_out_n;
    for (uint32_t f = 0; f < frames; f++)
        memcpy(out + f * 2u, s_out[(s_out_at + f) % OUT_FRAMES], 4);
    spu_output_drop(frames);
    return frames;
}

/* --- la musica (sfex_cd.c) -------------------------------------------------------------- */
void spu_cd_audio_reset(void)
{
    spu_catch_up();
    s_music_at = s_music_n = 0;
}
void spu_cd_audio_push(const int16_t* stereo, int frames)
{
    spu_catch_up();
    if (!stereo) return;
    for (int f = 0; f < frames && s_music_n < MUSIC_FRAMES; f++, s_music_n++)
        memcpy(s_music[(s_music_at + s_music_n) % MUSIC_FRAMES], stereo + f * 2, 4);
}

/* --- lo que hace el juego ----------------------------------------------------------------- */
uint32_t spu_read(uint32_t addr)
{
    const uint32_t r = REG(addr - 0x1F801C00u);
    spu_catch_up();
    if (r >= 256u) return 0;
    if (r == STATUS) return (s_reg[CONTROL] & 0x3Fu) | (s_reg[CONTROL] >> 5 & 1u) << 7;
    if (r < VOICES * 8u && (r & 7u) == V_LEVEL) return s_voice[r >> 3].level;
    if (r == REG(0x1B8) || r == REG(0x1BA)) return (uint16_t)volume(r - REG(0x38));
    return s_reg[r];
}

/* Si alguna pantalla pidiera algo que este mezclador no tiene, que quede en el log. */
static void note_missing(uint32_t r, uint32_t value)
{
    static uint32_t s_told;
    const int bit = r >= REG(0x190) && r <= REG(0x19A) ? 0          /* modulacion, ruido, eco */
                  : r == REG(0x184) || r == REG(0x186) ? 1          /* volumen del eco */
                  : r == CONTROL && (value & 0x00C4u) ? 2           /* eco o interrupcion */
                  : (r < VOICES * 8u ? (r & 7u) < 2u : r == MAIN_VOL || r == MAIN_VOL + 1) &&
                    (value & 0x8000u) ? 3 : -1;                     /* barrido de volumen */
    if (bit < 0 || !value || s_told >> bit & 1u) return;
    s_told |= 1u << bit;
    sfex_logf("sfex: el juego pidio un efecto de sonido que no esta (%03X = %04X)\n",
              (unsigned)(r << 1), (unsigned)value);
}

static void store(uint32_t value, uint32_t bytes)
{
    for (uint32_t i = 0; i < bytes; i++) s_ram[(s_transfer + i) & RAM_MASK] = (uint8_t)(value >> i * 8u);
    s_transfer = (s_transfer + bytes) & RAM_MASK;
}
void spu_write(uint32_t addr, uint32_t value)
{
    const uint32_t r = REG(addr - 0x1F801C00u);
    spu_catch_up();
    if (r >= 256u) return;
    value &= 0xFFFFu;
    s_reg[r] = (uint16_t)value;
    note_missing(r, value);
    if (r < VOICES * 8u) {
        if ((r & 7u) == V_LOOP) s_voice[r >> 3].loop = (value & ~1u) << 3;
        return;
    }
    switch (r) {
    case KEY_ON:      key_on(value); break;
    case KEY_ON + 1:  key_on(value << 16); break;
    case KEY_OFF:     key_off(value); break;
    case KEY_OFF + 1: key_off(value << 16); break;
    case TRANSFER:    s_transfer = value << 3; break;
    case FIFO:        store(value, 2); break;
    }
}
void spu_dma_write(uint32_t word)
{
    spu_catch_up();
    store(word, 4);
}
uint32_t spu_dma_read(void)
{
    uint32_t word;
    spu_catch_up();
    memcpy(&word, s_ram + (s_transfer & ~3u), 4);
    s_transfer = (s_transfer + 4u) & RAM_MASK;
    return word;
}
uint16_t spu_ctrl_read(void) { return s_reg[CONTROL]; }
int      spu_irq_can_raise(void) { return 0; }

/* --- estados guardados ----------------------------------------------------------------------
 * El mismo formato que escribia spu.c, con en cero lo que aqui no existe: los estados
 * y repeticiones ya hechos abren. */
#include "pst_wire.h"

enum { SNAP_VOICE = 114, SNAP_TAIL = 64, SNAP_BASE = 512 + VOICES * SNAP_VOICE + SNAP_TAIL,
       SNAP_SIZE = SNAP_BASE + 4 };
int g_spu_cd_restored;                          /* lo mira psx_netplay_rb.c */

uint32_t spu_snapshot_bytes(void) { return SNAP_SIZE; }
int      spu_snapshot_len_ok(uint32_t len) { return len == SNAP_SIZE; }

void spu_snapshot_write(uint8_t* out)
{
    PstW w;
    spu_catch_up();
    memset(out, 0, SNAP_SIZE);
    pst_w_init(&w, out, SNAP_SIZE);
    for (int i = 0; i < 256; i++) pst_w_u16(&w, s_reg[i]);
    for (int n = 0; n < VOICES; n++) {
        const Voice* v = &s_voice[n];
        pst_w_i32(&w, v->active);
        pst_w_u32(&w, v->addr);
        pst_w_u32(&w, v->loop);
        pst_w_u32(&w, 0);
        pst_w_u32(&w, 0);
        for (int i = 0; i < BLOCK; i++) pst_w_i16(&w, v->pcm[3 + i]);
        for (int i = 0; i < 3; i++) pst_w_i16(&w, v->pcm[i]);
        pst_w_i32(&w, v->pos);
        pst_w_u32(&w, v->frac);
        pst_w_i16(&w, v->h1);
        pst_w_i16(&w, v->h2);
        pst_w_u8(&w, v->flags);
        pst_w_u16(&w, v->level);
        pst_w_u32(&w, v->divider);
        pst_w_u8(&w, v->phase);
        for (uint32_t side = 0; side < 2u; side++) {
            pst_w_i16(&w, (int16_t)volume((uint32_t)n * 8u + side));
            pst_w_u32(&w, 0);
        }
    }
    pst_w_u32(&w, s_transfer);
    pst_w_init(&w, out + SNAP_BASE, 4);
    pst_w_u32(&w, (uint32_t)(psx_get_cycle_count() - s_clock));
}
int spu_snapshot_read(const uint8_t* in, uint32_t len)
{
    PstR r;
    if (!in || !spu_snapshot_len_ok(len)) return 0;
    pst_r_init(&r, in, SNAP_BASE);
    for (int i = 0; i < 256; i++) pst_r_u16(&r, &s_reg[i]);
    for (int n = 0; n < VOICES; n++) {
        Voice* v = &s_voice[n];
        uint32_t skip;
        int16_t  skip16;
        pst_r_i32(&r, &v->active);
        pst_r_u32(&r, &v->addr);
        pst_r_u32(&r, &v->loop);
        pst_r_u32(&r, &skip);
        pst_r_u32(&r, &skip);
        for (int i = 0; i < BLOCK; i++) pst_r_i16(&r, &v->pcm[3 + i]);
        for (int i = 0; i < 3; i++) pst_r_i16(&r, &v->pcm[i]);
        pst_r_i32(&r, &v->pos);
        pst_r_u32(&r, &v->frac);
        pst_r_i16(&r, &v->h1);
        pst_r_i16(&r, &v->h2);
        pst_r_u8(&r, &v->flags);
        pst_r_u16(&r, &v->level);
        pst_r_u32(&r, &v->divider);
        pst_r_u8(&r, &v->phase);
        for (int side = 0; side < 2; side++) {
            pst_r_i16(&r, &skip16);
            pst_r_u32(&r, &skip);
        }
        v->frac &= 0xFFFu;
        v->addr &= RAM_MASK;
        v->loop &= RAM_MASK;
        if (v->pos < 0 || v->pos > BLOCK + 3) v->pos = BLOCK;
        if (v->level > 0x7FFF) v->level = 0x7FFF;
    }
    pst_r_u32(&r, &s_transfer);
    s_transfer &= RAM_MASK;
    uint32_t phase = 0;
    pst_r_init(&r, in + SNAP_BASE, 4);
    pst_r_u32(&r, &phase);
    const uint64_t now = psx_get_cycle_count();
    phase %= SAMPLE_CYC;
    s_clock = now > phase ? now - phase : now;
    spu_output_flush();
    return 1;
}

uint32_t spu_cd_snapshot_bytes(void) { return 4u + s_music_n * 4u; }
void spu_cd_snapshot_write(uint8_t* out)
{
    PstW w;
    pst_w_init(&w, out, spu_cd_snapshot_bytes());
    pst_w_u32(&w, s_music_n);
    for (uint32_t f = 0; f < s_music_n; f++)
        for (int side = 0; side < 2; side++)
            pst_w_i16(&w, s_music[(s_music_at + f) % MUSIC_FRAMES][side]);
}
int spu_cd_snapshot_read(const uint8_t* in, uint32_t len)
{
    PstR r;
    uint32_t n = 0;
    if (!in || len < 4u) return 0;
    pst_r_init(&r, in, len);
    pst_r_u32(&r, &n);
    if (n > MUSIC_FRAMES || len != 4u + n * 4u) return 0;
    for (uint32_t f = 0; f < n; f++)
        for (int side = 0; side < 2; side++) pst_r_i16(&r, &s_music[f][side]);
    s_music_at = 0;
    s_music_n = n;
    g_spu_cd_restored = 1;
    return 1;
}
uint8_t* spu_get_ram_ptr(void) { return s_ram; }
uint32_t spu_get_ram_bytes(void) { return RAM_SIZE; }

/* --- lo que ya no hay: voces y muestras agregadas por mods, diagnosticos ----------------------- */
void spu_set_pcm_overlay(void (*callback)(int16_t*, uint32_t)) { (void)callback; }
int  spu_register_sample_bank(uint32_t bank, const void* adpcm, uint32_t bytes)
{
    (void)bank; (void)adpcm; (void)bytes;
    return 0;
}
uint32_t spu_sample_bank_epoch(void) { return 1; }
int  spu_bind_next_voice_bank(unsigned voice, uint32_t bank) { (void)voice; (void)bank; return 0; }
int  spu_private_voice_play(unsigned slot, uint32_t bank, const uint16_t regs[8], unsigned mode)
{
    (void)slot; (void)bank; (void)regs; (void)mode;
    return 0;
}
void spu_private_voice_stop(uint32_t mask) { (void)mask; }
int  spu_private_voice_volume(unsigned slot, uint16_t left, uint16_t right)
{
    (void)slot; (void)left; (void)right;
    return 0;
}
int      spu_private_voice_claim(uint64_t owner, uint32_t mask) { (void)owner; (void)mask; return 0; }
int      spu_private_voice_release(uint64_t owner, uint32_t mask) { (void)owner; (void)mask; return 0; }
uint64_t spu_private_voice_owner(unsigned slot) { (void)slot; return 0; }
int      spu_private_voice_play_owned(uint64_t owner, unsigned slot, uint32_t bank,
                                      const uint16_t regs[8], unsigned mode)
{
    (void)owner;
    return spu_private_voice_play(slot, bank, regs, mode);
}
int      spu_private_voice_stop_owned(uint64_t owner, uint32_t mask) { (void)owner; (void)mask; return 0; }
int      spu_private_voice_volume_owned(uint64_t owner, unsigned slot, uint16_t left, uint16_t right)
{
    (void)owner;
    return spu_private_voice_volume(slot, left, right);
}
uint32_t spu_private_voice_active(void) { return 0; }
void     spu_snapshot_part_digests(SpuSnapPartDigests* out) { if (out) memset(out, 0, sizeof(*out)); }
