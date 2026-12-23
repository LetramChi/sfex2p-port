/* sfex2p-port: los archivos y la musica, sin simular el lector de CD
 * (docs/NATIVO.md, etapa 3).
 *
 * Todo lo que el juego hace con el CD pasa por una rutina suya que corre una vez
 * por cuadro, 0x80144F98, con el estado en CD_STATE:
 *
 *   0       nada; si hay una pista pedida (MUSIC_REQ), empieza a tocarla
 *   1       archivo pedido (LoadFile, 0x80145A7C, duerme hasta que vuelva a 0)
 *   2..6    el lector ubicando y leyendo ese archivo
 *   9       musica por empezar      10  sonando
 *   11      bajando el volumen: al llegar a 0 repite la pista o se detiene
 *   12      en pausa (la pide MUSIC_HOLD), al soltarla sigue donde iba
 *
 * Aqui esta esa rutina hecha de nuevo: el archivo se copia de una vez a la RAM y
 * la musica (XA) se decodifica en el port y entra al SPU por donde entraba. Los
 * tiempos que se notan (volumen, espera de 60 cuadros, revision del final cada
 * 128) son los del juego.
 *
 * Nada se guarda fuera de la memoria del juego, para que savestates,
 * repeticiones y el retroceso de red den siempre lo mismo. La posicion usa la
 * variable del juego (MUSIC_POS); el resto va en MARK, 16 bytes con el nombre
 * del ultimo archivo buscado, que el juego nunca lee.
 *
 * MARK dice ademas quien lleva el CD: una repeticion grabada antes de esto no la
 * trae y se reproduce con el lector simulado, como se grabo. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cdrom.h"
#include "cpu_state.h"
#include "mod_plugins.h"
#include "replay_session.h"
#include "sfex_cd.h"
#include "sfex_loads.h"
#include "sfex_log.h"
#include "spu.h"

#define FN_CD_TASK   0x80144F98u
#define CD_STATE     0x801D0E2Cu
#define MUSIC_HOLD   0x801D0E30u
#define MUSIC_REQ    0x801D0E34u   /* pista, + 0x100 si se repite; 0 = nada */
#define MUSIC_TRACK  0x801D0E38u   /* la que suena; -1 = ninguna */
#define XA_NAMES     0x801D0E40u   /* 5 punteros: "STR/M00.XA" ... */
#define TRACKS       0x801D0E54u   /* 33 x { archivo, canal, largo en sectores (u16) } */
#define FILE_TABLE   0x801DD7B8u   /* { nombre, min/seg/sector BCD, tamano } hasta nombre 0 */
#define MUSIC_START  0x801E4D40u
#define MUSIC_END    0x801E4D44u
#define MUSIC_POS    0x801E4D48u
#define CD_FILE      SFEX_CD_FILE  /* CdlFILE: min, seg, sector (BCD), pista; tamano; nombre */
#define MARK         (CD_FILE + 8u)
#define MARK_HIST    (MARK + 4u)   /* 4 x s16: las dos ultimas muestras de cada lado */
#define CD_DEST      0x801E4D68u
#define MUSIC_CHAN   0x801E4D6Cu
#define MUSIC_LOOP   0x801E4D6Eu
#define MUSIC_VOL    0x801E4D70u
#define MUSIC_TICK   0x801E4D74u
#define MUSIC_WAIT   0x801E4D76u
#define MUSIC_MIX    0x801E4D78u   /* CdlATV: izq->izq, izq->der, der->der, der->izq */
#define OPT_VOLUME   0x801E5DBCu   /* volumen de musica de OPTION */
#define OPT_STEREO   0x801F51E2u
#define FRAMES       0x801E64D8u   /* cuadros (u16) */
#define NOTICE       0x801F4F18u   /* aviso de carga puesto: alguien espera un archivo */

#define MAGIC        0x31444358u   /* "XCD1" */
#define SECTOR       2048u
#define RAW          2352u
#define MAX_FILE     0x100000u
#define TAIL         0x18Bu        /* el juego corta la pista 395 sectores antes */
#define FADE_EXTRA   18u           /* esperando un archivo: 6 cuadros en vez de 22 */
#define QUEUE        3528u         /* audio en espera: sector y medio (80 ms) */

int iso_mounted_read_raw(uint32_t lba, uint8_t* buffer);   /* patch 0022 */
uint32_t spu_cd_snapshot_bytes(void);                      /* spu.c: 4 + 4 por cuadro */

static uint32_t s_files, s_quiet;  /* para el registro */

static uint32_t rd(uint32_t a) { return psx_mod_read_word(a); }
static void     wr(uint32_t a, uint32_t v) { psx_mod_write_word(a, v); }
static uint32_t rd16(uint32_t a) { return psx_mod_read_byte(a) | (uint32_t)psx_mod_read_byte(a + 1u) << 8; }
static void     wr16(uint32_t a, uint32_t v) { psx_mod_write_byte(a, (uint8_t)v); psx_mod_write_byte(a + 1u, (uint8_t)(v >> 8)); }
static uint32_t bcd(uint32_t v) { return (v >> 4 & 15u) * 10u + (v & 15u); }
static uint32_t msf_lba(uint32_t w) { return (bcd(w) * 60u + bcd(w >> 8)) * 75u + bcd(w >> 16) - 150u; }

int sfex_cd_native(void)
{
    if (rd(MARK) == MAGIC) return 1;
    const ReplayState r = replay_session_state();
    return r != REPLAY_LOADING && r != REPLAY_PLAYING;
}

void sfex_cd_mark(void)
{
    wr(MARK, MAGIC);
    wr(MARK_HIST, 0);
    wr(MARK_HIST + 4u, 0);
}

/* Audio que el SPU aun no toca. Con 0 muestras solo se pone al dia. */
static uint32_t queued(void)
{
    static const int16_t none[2];
    spu_cd_audio_push(none, 0);
    return (spu_cd_snapshot_bytes() - 4u) / 4u;
}

/* El comando Pause, directo al lector. */
static void stop_drive(void)
{
    cdrom_write(0x1F801800u, 0);
    cdrom_write(0x1F801801u, 9);
}

/* --- musica ---------------------------------------------------------------- */
static int clamp16(int v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

/* Un sector XA de 4 bits: 18 grupos de 128 bytes, 8 unidades de 28 muestras. */
static int decode(const uint8_t* data, int stereo, int hist[4], int16_t* out)
{
    static const int k0[4] = { 0, 60, 115, 98 }, k1[4] = { 0, 0, -52, -55 };
    int frames = 0;
    for (int g = 0; g < 18; g++, data += 128) {
        for (int unit = 0; unit < 8; unit++) {
            const uint8_t h = data[4 + unit];
            const int shift = (h & 15) > 12 ? 0 : 12 - (h & 15), f = h >> 4 & 3;
            const int side = stereo ? unit & 1 : 0;
            int* p = hist + side * 2;
            int at = frames + (stereo ? unit / 2 : unit) * 28;
            for (int i = 0; i < 28; i++, at++) {
                int n = data[16 + unit / 2 + i * 4] >> (unit & 1 ? 4 : 0) & 15;
                if (n >= 8) n -= 16;
                const int v = clamp16(n * (1 << shift) + ((k0[f] * p[0] + k1[f] * p[1] + 32) >> 6));
                p[1] = p[0];
                p[0] = v;
                out[at * 2 + side] = (int16_t)v;
                if (!stereo) out[at * 2 + 1] = (int16_t)v;
            }
        }
        frames += (stereo ? 4 : 8) * 28;
    }
    return frames;
}

/* De la frecuencia del XA a 44100, y el volumen que pide el juego. */
static int resample(const int16_t* in, int n, int rate, int16_t* out)
{
    const int m0 = psx_mod_read_byte(MUSIC_MIX), m1 = psx_mod_read_byte(MUSIC_MIX + 1u),
              m2 = psx_mod_read_byte(MUSIC_MIX + 2u), m3 = psx_mod_read_byte(MUSIC_MIX + 3u);
    int frames = 0, phase = 0;
    for (int i = 0; i < n; frames++) {
        const int j = i + 1 < n ? i + 1 : i;
        const int l = in[i * 2] + (int)((int64_t)(in[j * 2] - in[i * 2]) * phase / 44100);
        const int r = in[i * 2 + 1] + (int)((int64_t)(in[j * 2 + 1] - in[i * 2 + 1]) * phase / 44100);
        out[frames * 2] = (int16_t)clamp16((l * m0 >> 7) + (r * m3 >> 7));
        out[frames * 2 + 1] = (int16_t)clamp16((l * m1 >> 7) + (r * m2 >> 7));
        for (phase += rate; phase >= 44100; phase -= 44100) i++;
    }
    return frames;
}

/* Mantiene la cola del SPU con entre 80 y 130 ms: aguanta que el juego se atrase
 * unos cuadros. */
static void feed(void)
{
    static uint8_t raw[RAW];
    static int16_t pcm[4032 * 2], out[(4032 * 7 / 3 + 8) * 2];
    const uint32_t end = rd(MUSIC_END);
    const uint32_t channel = psx_mod_read_byte(MUSIC_CHAN);
    uint32_t pos = rd(MUSIC_POS);
    int hist[4];
    for (int i = 0; i < 4; i++) hist[i] = (int16_t)rd16(MARK_HIST + 2u * (uint32_t)i);
    for (int looked = 0; looked < 256 && pos < end && queued() < QUEUE; looked++) {
        if (!iso_mounted_read_raw(pos, raw)) break;
        pos++;
        /* archivo 1, el canal de la pista, sector de audio, 4 bits */
        if (raw[16] != 1 || raw[17] != channel || !(raw[18] & 4u) || (raw[19] & 0x30u)) continue;
        const int n = decode(raw + 24, raw[19] & 1, hist, pcm);
        spu_cd_audio_push(out, resample(pcm, n, raw[19] & 4u ? 18900 : 37800, out));
    }
    wr(MUSIC_POS, pos);
    for (int i = 0; i < 4; i++) wr16(MARK_HIST + 2u * (uint32_t)i, (uint32_t)hist[i]);
}

/* 0x80145750: volumen (0..0x80) por el de OPTION, estereo o mono. */
static void set_volume(uint32_t v)
{
    const uint32_t p = v * psx_mod_read_byte(OPT_VOLUME) >> 4;
    wr(MUSIC_VOL, v);
    if (rd16(OPT_STEREO) & 1u) wr(MUSIC_MIX, (p & 0xFFu) | (p & 0xFFu) << 16);
    else wr(MUSIC_MIX, ((p & 0xFFu) >> 1) * 0x01010101u);
}

static uint32_t fade_down(uint32_t extra)
{
    const uint32_t v = rd(MUSIC_VOL), step = 6u + extra;
    if (v) set_volume(v > step ? v - step : 0);
    return rd(MUSIC_VOL);
}

/* 0x801456C4: desde el principio de la pista. */
static void start(void)
{
    wr(MUSIC_POS, rd(MUSIC_START));
    sfex_cd_mark();
}

/* 0x80145804: una pista de la tabla. */
static void play(uint32_t track, uint32_t loop)
{
    const uint32_t entry = TRACKS + track * 4u;
    const uint8_t file = psx_mod_read_byte(entry);
    if (file & 0x80u) return;
    set_volume(0);
    wr(MUSIC_TRACK, track);
    const uint32_t name = rd(XA_NAMES + file * 4u);
    uint32_t at = FILE_TABLE;
    for (int i = 0; i < 256 && rd(at) && rd(at) != name; i++) at += 12u;
    if (rd(at) != name) {
        sfex_logf("sfex: musica: pista %u sin archivo\n", track);
        return;
    }
    const uint32_t lba = msf_lba(rd(at + 4u)), length = rd16(entry + 2u);
    wr(CD_FILE, rd(at + 4u));
    wr(CD_FILE + 4u, length);
    wr16(MUSIC_LOOP, loop);
    wr16(MUSIC_CHAN, psx_mod_read_byte(entry + 1u));
    wr(MUSIC_START, lba);
    wr(MUSIC_END, lba + length);
    start();
    wr(CD_STATE, 9);
}

static int near_end(void) { return (int32_t)rd(MUSIC_POS) > (int32_t)(rd(MUSIC_END) - TAIL); }

static void playing(void)
{
    wr(CD_STATE, 10);
    wr16(MUSIC_WAIT, 60);
    wr16(MUSIC_TICK, rd16(FRAMES));
}

/* --- archivos -------------------------------------------------------------- */
static int deliver(void)
{
    const uint32_t lba = msf_lba(rd(CD_FILE)), size = rd(CD_FILE + 4u), dest = rd(CD_DEST);
    if (!size || size > MAX_FILE || (dest & 3u)) return 0;
    const uint32_t sectors = (size + SECTOR - 1u) / SECTOR;
    uint8_t* data = (uint8_t*)malloc(sectors * SECTOR);
    if (!data) return 0;
    int ok = 1;
    uint8_t raw[RAW];
    for (uint32_t i = 0; ok && i < sectors; i++) {
        ok = iso_mounted_read_raw(lba + i, raw) && raw[15] == 2 && !(raw[18] & 0x20u);
        if (ok) memcpy(data + i * SECTOR, raw + 24, SECTOR);
    }
    ok = ok && psx_mod_dma_write_ram(dest, data, sectors * SECTOR, (int)lba);
    free(data);
    return ok;
}

/* --- la rutina -------------------------------------------------------------- */
static int cd_task(struct CPUState* cpu, uint32_t address)
{
    (void)cpu; (void)address;
    if (!sfex_cd_native()) return 0;
    const uint32_t state = rd(CD_STATE);
    if (rd(MARK) != MAGIC) {
        /* Al arrancar, o un estado guardado antes de esto: la musica sigue
         * donde la llevaba el lector. */
        if (state >= 9u && state <= 12u) {
            const uint32_t from = rd(MUSIC_START), pos = rd(MUSIC_POS);
            stop_drive();
            if (pos < from || pos >= rd(MUSIC_END)) wr(MUSIC_POS, from);
        }
        sfex_cd_mark();
    }
    sfex_loads_clean();
    if (s_files && ++s_quiet >= 30u) {
        sfex_logf("sfex: carga: %u archivos\n", s_files);
        s_files = 0;
    }
    switch (state) {
    case 0: {
        const uint32_t want = rd(MUSIC_REQ);
        if (want) {
            play(want & 0xFFu, want & 0x100u);
            wr(MUSIC_REQ, 0);
        }
        return 1;
    }
    case 1:
        if (!deliver()) {
            sfex_logf("sfex: carga: sector %u, %u bytes: se lee del lector\n",
                      msf_lba(rd(CD_FILE)), rd(CD_FILE + 4u));
            return 0;
        }
        wr(CD_STATE, 0);
        s_files++;
        s_quiet = 0;
        return 1;
    case 9:
        playing();
        feed();
        return 1;
    case 10: {
        const uint32_t v = rd(MUSIC_VOL), wait = rd16(MUSIC_WAIT);
        if (v != 0x80u) set_volume(v + 3u > 0x80u ? 0x80u : v + 3u);
        feed();
        if (wait) {
            wr16(MUSIC_WAIT, wait - 1u);
            if (wait > 1u) return 1;
        } else {
            const uint32_t now = rd16(FRAMES);
            if (!((now ^ rd16(MUSIC_TICK)) & 0x80u)) return 1;
            wr16(MUSIC_TICK, now);
        }
        if (near_end()) wr(CD_STATE, 11);
        return 1;
    }
    case 11:
        if (fade_down(psx_mod_read_byte(NOTICE) ? FADE_EXTRA : 0)) {
            feed();
        } else if (rd16(MUSIC_LOOP)) {
            start();
            playing();
        } else {
            wr(MUSIC_TRACK, 0xFFFFFFFFu);
            wr(CD_STATE, 0);
        }
        return 1;
    case 12:
        if (rd(MUSIC_HOLD)) {
            if (rd(MUSIC_VOL) && fade_down(0)) feed();
        } else if (rd(MUSIC_VOL) && !near_end()) {
            wr(CD_STATE, 10);
        } else {
            wr(CD_STATE, 9);
        }
        return 1;
    default:
        return 0;                    /* 2..6: el lector termina lo que empezo */
    }
}

void sfex_cd_activate(void)
{
    s_files = s_quiet = 0;
    if (!psx_mod_set_function_replacement(FN_CD_TASK, cd_task))
        sfex_logf("sfex: carga: no se pudo reemplazar la rutina del CD\n");
}
