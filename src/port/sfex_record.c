/* sfex2p-port: recording and playing back fights (.psxrpl).
 *
 * It replaces psxrecomp's replay_session.c, replay_file.c, replay_identity.c,
 * replay_frontend.cpp, replay_checkpoint.cpp, replay_input_scope.c,
 * replay_recording_policy.c and netplay_state_digest.c. When to record, the names and the
 * menu belong to sfex_replay.c. The file is the same: those of earlier versions can be watched.
 *
 * A .psxrpl is a savestate (where it starts from), the memory cards and the buttons of both
 * players on each frame. To know whether it came out the same it also has, every 60 frames, four
 * checksums of the state, and at the end the signature of the memory and the cycle.
 *
 *   "PSXRTI3", 3, 12, frames, 0, length of the entries; entries {type, length, data up to a
 *   multiple of 4}; and per frame {number, buttons, sticks LY LX RY RX, 0}. */
#include "sfex_file.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sfex_hash.h"
#include "sfex_console.h"
#include "sfex_execution.h"
#include "sfex_record.h"
#include "sfex_rollback.h"
#include "sfex_log.h"

/* The system it was recorded on; on another one, the .exe is different and there is no reason to warn. */
static const char *replay_platform_name(void)
{
#if defined(__x86_64__)
#define ARCH "-x64"
#elif defined(__aarch64__)
#define ARCH "-arm64"
#else
#define ARCH "-unknown"
#endif
#ifdef _WIN32
    return "windows" ARCH;
#elif defined __APPLE__
    return "macos" ARCH;
#elif defined __linux__
    return "linux" ARCH;
#else
    return "unknown" ARCH;
#endif
}

#define RAM_BYTES   0x200000u
#define PAGES       REPLAY_FILE_RAM_PAGES
#define CARD_BYTES  REPLAY_FILE_CARD_BYTES
#define MOST_FRAMES REPLAY_FILE_MAX_FRAMES
#define MOST_SUMS   (MOST_FRAMES / REPLAY_DIGEST_INTERVAL + 2u)
#define KERNEL_TEXT "bios_crc32=53464b31"     /* KERNEL_ID of sfex_kernel_dispatch.c */
#define SUMS_THAT_COUNT (REPLAY_DIGEST_AUX | REPLAY_DIGEST_EXT)   /* the other two include the picture and the simulated cache */

static ReplayState s_state;
static ReplayResult s_result;
static int s_pair, s_takeover = 1;       /* options of sfex_replay.c */

/* The recording or replay in progress: there are never two. */
typedef struct {
    uint32_t frames, sums, mask;
    ReplayWord *p1, *p2;                 /* one per frame */
    uint32_t (*sum)[5];                  /* frame, core, picture, sound, rest */
    uint8_t *start, *cards;
    size_t start_len;
    char settings[REPLAY_FILE_SETTINGS_MAX + 1];
    ReplayCheckpoint end;
} Tape;
static Tape s_tape;

static void drop(Tape* t)
{
    free(t->p1); free(t->p2); free(t->sum); free(t->start); free(t->cards);
    memset(t, 0, sizeof *t);
}
static void word_from(ReplayWord* w, uint16_t buttons, const uint8_t stick[4])
{
    w->buttons = buttons;
    for (int i = 0; i < 4; i++) w->axes_ly_lx_ry_rx[i] = stick[i ^ 1];
}
static void word_to(const ReplayWord* w, uint16_t* buttons, uint8_t stick[4])
{
    *buttons = w->buttons;
    for (int i = 0; i < 4; i++) stick[i] = w->axes_ly_lx_ry_rx[i ^ 1];
}
static int same(const ReplayWord* a, const ReplayWord* b) { return a->buttons == b->buttons && !memcmp(a->axes_ly_lx_ry_rx, b->axes_ly_lx_ry_rx, 4); }
static const ReplayWord k_none = { 0xFFFFu, { 0x80, 0x80, 0x80, 0x80 } };

/* --- checksums of the state --------------------------------------------------------------------- */
extern uint32_t i_stat, i_mask, g_psx_icache_tv[1024];
extern uint8_t* memory_get_scratchpad_ptr(void);
extern uint8_t* spu_get_ram_ptr(void);
extern uint32_t spu_get_ram_bytes(void);
extern void timers_get_snapshot(uint16_t*, uint32_t*, uint16_t*, int32_t*, uint32_t*);
#define PART(n) extern uint32_t n##_snapshot_bytes(void); extern void n##_snapshot_write(uint8_t*);
PART(gpu) PART(spu) PART(cdrom) PART(dma) PART(sio) PART(mdec)
extern void sio_snapshot_section_ends(uint32_t out[5]);

static uint8_t s_part[65536];
static uint32_t part(uint32_t bytes, void (*write)(uint8_t*))
{
    if (!bytes || bytes > sizeof s_part) return 0;
    write(s_part);
    return bytes;
}
static uint32_t add(uint32_t crc, const void* p, size_t n) { return crc32_update(crc, (const uint8_t*)p, n); }
static uint32_t sum(const void* p, size_t n) { return crc32_compute((const uint8_t*)p, n); }

uint32_t netplay_core_digest(const CPUState* cpu)
{
    uint32_t h[5], crc = ~0u;
    uint16_t count[3], target[3];
    uint32_t mode[3], rest[3];
    int32_t line[3];
    crc = add(crc, cpu->gpr, 128); crc = add(crc, &cpu->pc, 4); crc = add(crc, &cpu->hi, 4); crc = add(crc, &cpu->lo, 4);
    crc = add(crc, &cpu->cop0[12], 12); crc = add(crc, cpu->gte_data, 128); crc = add(crc, cpu->gte_ctrl, 128);
    h[0] = ~crc;
    const uint32_t since = interrupts_get_cycles_since_vblank();
    crc = add(~0u, &psx_cycle_count, 8); crc = add(crc, &i_stat, 4); crc = add(crc, &i_mask, 4); crc = add(crc, &since, 4);
    h[1] = ~add(crc, g_psx_icache_tv, sizeof g_psx_icache_tv);
    timers_get_snapshot(count, mode, target, line, rest);
    crc = add(~0u, count, 6); crc = add(crc, mode, 12); crc = add(crc, target, 6); crc = add(crc, line, 12);
    h[2] = ~add(crc, rest, 12);
    h[3] = sum(replay_host_ram(), RAM_BYTES);
    crc = ~0u;
    for (uint32_t i = 0; i < dirty_ram_get_bitmap_word_count(); i++) { const uint32_t w = dirty_ram_get_bitmap_word(i); crc = add(crc, &w, 4); }
    h[4] = ~crc;
    return sum(h, sizeof h);
}
uint32_t netplay_av_digest(void)
{
    const uint32_t n = part(gpu_snapshot_bytes(), gpu_snapshot_write);
    if (n >= 12u) memset(s_part + n - 12u, 0, 12);         /* the phase of the frame does not count */
    return ~add(add(~0u, s_part, n), gpu_get_vram(), 1024u * 512u * 2u);
}
uint32_t netplay_aux_digest(void)
{
    uint32_t h[2], n = part(spu_snapshot_bytes(), spu_snapshot_write);
    h[0] = sum(s_part, n);
    h[0] = ~add(add(~0u, &h[0], 4), spu_get_ram_ptr(), spu_get_ram_bytes());
    n = part(mdec_snapshot_bytes(), mdec_snapshot_write);
    h[1] = sum(s_part, n);
    return sum(h, sizeof h);
}
static uint32_t rest_digest(uint32_t aux)
{
    uint32_t h[5] = { aux }, ends[5], n = part(cdrom_snapshot_bytes(), cdrom_snapshot_write);
    h[1] = sum(s_part, n);
    h[2] = sum(memory_get_scratchpad_ptr(), 1024);
    n = part(dma_snapshot_bytes(), dma_snapshot_write);
    h[3] = sum(s_part, n);
    part(sio_snapshot_bytes(), sio_snapshot_write);
    sio_snapshot_section_ends(ends);
    h[4] = sum(s_part, ends[3]);
    return sum(h, sizeof h);
}
uint32_t netplay_baseline_ext_digest(void) { return rest_digest(netplay_aux_digest()); }

static void sign(ReplayCheckpoint* out, uint32_t frame, uint64_t cycle, const uint8_t* ram)
{
    out->frame = frame;
    out->cycle = cycle;
    psx_sha256_compute(ram, RAM_BYTES, out->ram_sha256);
    for (uint32_t p = 0; p < PAGES; p++) {
        uint64_t h = 14695981039346656037ull;
        for (uint32_t i = 0; i < 4096u; i++) h = (h ^ ram[p * 4096u + i]) * 1099511628211ull;
        out->pages[p] = h;
    }
}

/* --- the file ---------------------------------------------------------------------------------- */
typedef struct { uint8_t* data; size_t len, cap; int failed; } Out;
static void put(Out* o, const void* p, size_t n)
{
    if (o->failed) return;
    if (o->len + n > o->cap) {
        uint8_t* const d = (uint8_t*)realloc(o->data, (o->len + n) * 5u / 4u + 65536u);
        if (!d) { o->failed = 1; return; }
        o->data = d;
        o->cap = (o->len + n) * 5u / 4u + 65536u;
    }
    if (n) memcpy(o->data + o->len, p, n);
    o->len += n;
}
static void put32(Out* o, uint32_t v) { put(o, &v, 4); }
static void entry(Out* o, uint32_t tag, const void* a, size_t an, const void* b, size_t bn)
{
    static const uint8_t zero[4];
    put32(o, tag);
    put32(o, (uint32_t)(an + bn));
    put(o, a, an);
    put(o, b, bn);
    put(o, zero, (4u - (an + bn) % 4u) % 4u);
}
static void entry_text(Out* o, uint32_t tag, const char* s) { entry(o, tag, s, strlen(s), NULL, 0); }

static void write_tape(Out* o, const Tape* t, const ReplayIdentity* id)
{
    char text[160];
    const uint32_t head[7] = { 0x52585350u, 0x00334954u, 3u, REPLAY_FILE_RECORD_BYTES, t->frames, 0, 0 };
    put(o, head, sizeof head);
    entry_text(o, REPLAY_TAG_BUILD, id->build);
    entry_text(o, REPLAY_TAG_DISC_SERIAL, id->disc_serial);
    entry_text(o, REPLAY_TAG_BIOS_STEM, id->bios_stem);
    entry_text(o, REPLAY_TAG_BOOT_MODE, id->boot_mode);
    entry(o, REPLAY_TAG_DISC_DIGEST, &id->disc_digest_kind, 4, id->disc_digest, 32);
    entry(o, REPLAY_TAG_ANCHOR, t->start, t->start_len, NULL, 0);
    put32(o, REPLAY_TAG_CARDS);
    put32(o, 4u + replay_file_card_count(t->mask) * CARD_BYTES);
    put32(o, t->mask);
    for (uint32_t i = 0; i < 2; i++) if (t->mask >> i & 1u) put(o, t->cards + i * CARD_BYTES, CARD_BYTES);
    snprintf(text, sizeof text, KERNEL_TEXT "\nplatform=%s\n", replay_platform_name());
    entry_text(o, REPLAY_TAG_PRODUCT, text);
    entry_text(o, REPLAY_TAG_SETTINGS, t->settings);
    entry(o, REPLAY_TAG_DIGESTS, &t->sums, 4, t->sum, t->sums * sizeof *t->sum);
    if (t->p2) {                         /* by equal stretches: it is almost always just one */
        const size_t at = o->len;
        uint32_t runs = 0;
        put32(o, REPLAY_TAG_P2_INPUT); put32(o, 0); put32(o, 0);
        for (uint32_t i = 0, n; i < t->frames; i += n, runs++) {
            uint8_t r[12] = { 0 };
            for (n = 1; i + n < t->frames && same(&t->p2[i], &t->p2[i + n]); n++) {}
            memcpy(r, &n, 4); memcpy(r + 4, &t->p2[i].buttons, 2); memcpy(r + 6, t->p2[i].axes_ly_lx_ry_rx, 4);
            put(o, r, 12);
        }
        if (!o->failed) { const uint32_t n[2] = { 4u + runs * 12u, runs }; memcpy(o->data + at + 4, n, 8); }
    }
    const uint32_t end[2] = { t->frames, REPLAY_MARKER_END }, mark[2] = { t->end.frame, 0 };
    entry(o, REPLAY_TAG_MARKER, end, 8, NULL, 0);
    uint8_t last[8 + 32 + PAGES * 8];
    memcpy(last, &t->end.cycle, 8); memcpy(last + 8, t->end.ram_sha256, 32); memcpy(last + 40, t->end.pages, PAGES * 8);
    entry(o, REPLAY_TAG_CHECKPOINT, mark, 8, last, sizeof last);
    if (!o->failed) { const uint32_t n = (uint32_t)(o->len - REPLAY_FILE_HEADER_BYTES); memcpy(o->data + 24, &n, 4); }
    for (uint32_t i = 0; i < t->frames; i++) {
        uint8_t r[12] = { 0 };
        const uint32_t n = i + 1u;
        memcpy(r, &n, 4); memcpy(r + 4, &t->p1[i].buttons, 2); memcpy(r + 6, t->p1[i].axes_ly_lx_ry_rx, 4);
        put(o, r, 12);
    }
}
static void* copy(const uint8_t* p, size_t n) { void* const d = malloc(n ? n : 1u); if (d) memcpy(d, p, n); return d; }
/* NULL or why it cannot be watched. */
static const char* read_tape(const uint8_t* d, size_t len, Tape* t, ReplayIdentity* id, int* old_kernel)
{
    static const char* const bad = "the file is damaged";
    uint32_t h[5], ended = 0;
    if (len < REPLAY_FILE_HEADER_BYTES || memcmp(d, "PSXRTI3", 8)) return "it is not a replay";
    memcpy(h, d + 8, 20);
    const uint32_t frames = h[2], ext = h[4];
    if (h[0] != 3u || h[1] != 12u || !frames || frames > MOST_FRAMES || (ext & 3u) || len != 28u + (uint64_t)ext + (uint64_t)frames * 12u) return bad;
    t->frames = frames;
    for (uint32_t at = 28; at < 28u + ext;) {
        uint32_t tag, n, first = 0;
        const uint32_t left = 28u + ext - at;
        if (left < 8u) return bad;
        memcpy(&tag, d + at, 4); memcpy(&n, d + at + 4, 4);
        if (n > left - 8u || ((n + 3u) & ~3u) > left - 8u) return bad;
        const uint8_t* const p = d + at + 8;
        if (n >= 4u) memcpy(&first, p, 4);
        at += 8u + ((n + 3u) & ~3u);
        switch (tag) {
        case REPLAY_TAG_DISC_SERIAL: if (n < sizeof id->disc_serial) memcpy(id->disc_serial, p, n); break;
        case REPLAY_TAG_DISC_DIGEST:
            if (n != 36u) return bad;
            id->disc_digest_kind = first;
            memcpy(id->disc_digest, p + 4, 32);
            break;
        case REPLAY_TAG_PRODUCT: {
            static const char want[] = KERNEL_TEXT;
            *old_kernel = 1;
            for (uint32_t i = 0; i + sizeof want - 1u <= n; i++) if (!memcmp(p + i, want, sizeof want - 1u)) *old_kernel = 0;
            break;
        }
        case REPLAY_TAG_ANCHOR:
            if (t->start || !n) return bad;
            if (!(t->start = (uint8_t*)copy(p, n))) return "out of memory";
            t->start_len = n;
            break;
        case REPLAY_TAG_CARDS:
            if (t->cards || n < 4u || first > 3u || n != 4u + replay_file_card_count(first) * CARD_BYTES) return bad;
            if (!(t->cards = (uint8_t*)calloc(2, CARD_BYTES))) return "out of memory";
            t->mask = first;
            for (uint32_t i = 0, from = 4; i < 2; i++) if (first >> i & 1u) { memcpy(t->cards + i * CARD_BYTES, p + from, CARD_BYTES); from += CARD_BYTES; }
            break;
        case REPLAY_TAG_SETTINGS:
            if (n >= sizeof t->settings) return bad;
            memcpy(t->settings, p, n);
            break;
        case REPLAY_TAG_DIGESTS:
            if (t->sum || n < 4u || first > frames + 1u || n != 4u + first * 20u) return bad;
            if (!(t->sum = (uint32_t(*)[5])copy(p + 4, first * 20u))) return "out of memory";
            t->sums = first;
            break;
        case REPLAY_TAG_P2_INPUT:
            if (t->p2 || n < 4u || first > frames || n != 4u + first * 12u) return bad;
            if (!(t->p2 = (ReplayWord*)malloc(frames * sizeof *t->p2))) return "out of memory";
            {
                uint32_t to = 0;
                for (uint32_t i = 0; i < first; i++) {
                    ReplayWord w;
                    uint32_t run;
                    memcpy(&run, p + 4 + i * 12u, 4); memcpy(&w.buttons, p + 8 + i * 12u, 2); memcpy(w.axes_ly_lx_ry_rx, p + 10 + i * 12u, 4);
                    if (run > frames - to) return bad;
                    while (run--) t->p2[to++] = w;
                }
                if (to != frames) return bad;
            }
            break;
        case REPLAY_TAG_CHECKPOINT:
            if (n != REPLAY_FILE_CHECKPOINT_BYTES) return bad;
            t->end.frame = first;
            memcpy(&t->end.cycle, p + 8, 8); memcpy(t->end.ram_sha256, p + 16, 32); memcpy(t->end.pages, p + 48, PAGES * 8);
            ended = first == frames;
            break;
        case REPLAY_TAG_POWER_ON: return "it starts at power-on";
        default: if (!(tag & REPLAY_TAG_SKIPPABLE)) return "it was made by a newer version"; break;
        }
    }
    if (!t->start || !t->cards || !ended) return bad;
    if (!(t->p1 = (ReplayWord*)malloc(frames * sizeof *t->p1))) return "out of memory";
    for (uint32_t i = 0; i < frames; i++) {
        const uint8_t* const r = d + 28 + ext + i * 12u;
        uint32_t n;
        memcpy(&n, r, 4); memcpy(&t->p1[i].buttons, r + 4, 2); memcpy(t->p1[i].axes_ly_lx_ry_rx, r + 6, 4);
        if (n != i + 1u) return bad;
    }
    return NULL;
}
static uint8_t* load_file(const char* path, size_t* len)
{
    FILE* const f = fopen(path, "rb");
    uint8_t* d = NULL;
    long n = -1;
    if (f && !fseek(f, 0, SEEK_END)) n = ftell(f);
    if (n > 0 && n < 64L << 20 && !fseek(f, 0, SEEK_SET) && (d = (uint8_t*)malloc((size_t)n)) && fread(d, 1, (size_t)n, f) != (size_t)n) { free(d); d = NULL; }
    if (f) fclose(f);
    *len = d ? (size_t)n : 0;
    return d;
}

const char* replay_file_inputs(const char* path, ReplayInputs* out)
{
    static Tape t;
    ReplayIdentity id;
    int old_kernel = 1;
    size_t len;
    uint8_t* const d = load_file(path, &len);
    const char* error = d ? read_tape(d, len, &t, &id, &old_kernel) : "cannot open the file";
    free(d);
    if (!error && old_kernel) error = "it was recorded with an older version";
    if (!error && !t.p2) error = "it has no P2 buttons";
    if (error) { drop(&t); return error; }
    memset(out, 0, sizeof *out);
    out->p1 = (uint16_t*)malloc(t.frames * 4u);
    if (!out->p1) { drop(&t); return "out of memory"; }
    out->p2 = out->p1 + t.frames;
    for (uint32_t i = 0; i < t.frames; i++) { out->p1[i] = t.p1[i].buttons; out->p2[i] = t.p2[i].buttons; }
    out->frames = t.frames;
    out->mask = t.mask;
    out->state = t.start;
    out->state_len = t.start_len;
    out->cards = t.cards;
    memcpy(out->end_sha256, t.end.ram_sha256, 32);
    out->end_cycle = t.end.cycle;
    t.start = t.cards = NULL;
    drop(&t);
    return NULL;
}

/* --- which game it is from -------------------------------------------------------------------------- */
static char s_serial[REPLAY_FILE_TEXT], s_disc[4096];
static ReplayContentHasher s_hash;
static uint8_t s_disc_sum[32];
static int s_disc_known;
void replay_identity_set_content_hasher(ReplayContentHasher fn) { s_hash = fn; }
void replay_identity_set_product(const char* serial, const char* disc, const char* unused)
{
    (void)unused;
    snprintf(s_serial, sizeof s_serial, "%s", serial ? serial : "");
    snprintf(s_disc, sizeof s_disc, "%s", disc ? disc : "");
    s_disc_known = 0;
}
int replay_identity_current(ReplayIdentity* id, int a, int b, char* why, size_t cap)
{
    (void)a; (void)b;
    if (!s_disc_known) s_disc_known = s_serial[0] && s_hash && s_hash(s_disc, s_disc_sum);
    if (!s_disc_known) { snprintf(why, cap, "cannot read the game files"); return 0; }
    memset(id, 0, sizeof *id);
    snprintf(id->build, sizeof id->build, "%.40s", PSX_EXECUTION_ID);
    snprintf(id->disc_serial, sizeof id->disc_serial, "%s", s_serial);
    snprintf(id->bios_stem, sizeof id->bios_stem, "SFEX-KERNEL");
    snprintf(id->boot_mode, sizeof id->boot_mode, "lle");
    id->disc_digest_kind = REPLAY_DISC_DIGEST_CONTENT;
    memcpy(id->disc_digest, s_disc_sum, 32);
    return 1;
}

/* --- playing back ------------------------------------------------------------------------------------- */
static uint32_t s_at, s_next_sum, s_div_at;
static unsigned s_div, s_div_all;        /* different checksums: the first time and in total */
static int s_diverged, s_armed, s_cards_in, s_settings_in, s_seat = -1, s_seat_wait;
static ReplayWord s_p2_now;
static char s_verdict[1024];

ReplayState  replay_session_state(void) { return s_state; }
ReplayResult replay_session_last_result(void) { return s_result; }
int  replay_session_owns_p1(void) { return s_state == REPLAY_PLAYING; }
int  replay_session_seat(void) { return s_state == REPLAY_PLAYING ? s_seat : -1; }
void replay_session_set_two_players(int on) { s_pair = on != 0; }
int  replay_session_two_players(void) { return s_pair; }
void replay_session_set_takeover(int on) { s_takeover = on != 0; }
int  replay_session_first_divergence(uint32_t* frame, unsigned* parts)
{
    if (s_diverged && frame) *frame = s_div_at;
    if (s_diverged && parts) *parts = s_div;
    return s_diverged;
}
uint32_t replay_session_position(void) { return s_at; }
uint32_t replay_session_frames(void) { return s_state == REPLAY_PLAYING ? s_tape.frames : 0; }
/* Rewinding: the game's state is already that frame's. */
void replay_session_go_to(uint32_t at)
{
    s_at = at;
    s_seat = -1;
    for (s_next_sum = 0; s_next_sum < s_tape.sums && s_tape.sum[s_next_sum][0] < at;) s_next_sum++;
}
static void end_play(ReplayResult result, const char* text)
{
    sfex_rewind_stop();
    static const char* const name[] = { "incomplete", "in_sync", "diverged", "stopped_by_input", "failed" };
    FILE* const f = s_verdict[0] ? fopen(s_verdict, "wb") : NULL;
    if (f) {                             /* --replay-verdict: for tests */
        fprintf(f, "{\"result\": \"%s\", \"frames_played\": %u, \"frames_total\": %u, \"first_divergence_frame\": %d}\n",
                name[result], (unsigned)s_at, (unsigned)s_tape.frames, s_diverged ? (int)s_div_at : -1);
        fclose(f);
    }
    if (s_settings_in) replay_host_settings_restore();
    if (s_cards_in) replay_host_cards_restore();
    s_settings_in = s_cards_in = 0;
    drop(&s_tape);
    s_seat = -1;
    s_state = REPLAY_IDLE;
    s_result = result;
    if (text) replay_host_osd(text, 2400);
}
int replay_session_play_file(const char* path)
{
    ReplayIdentity id, mine;
    char why[256] = "", differs[512] = "", text[320];
    size_t len = 0;
    int old_kernel = 1;
    const char* error = NULL;
    if (s_state != REPLAY_IDLE) error = "a replay is already playing or recording";
    else {
        uint8_t* const d = path ? load_file(path, &len) : NULL;
        memset(&id, 0, sizeof id);
        drop(&s_tape);
        s_at = s_next_sum = s_div = s_div_all = 0;
        s_diverged = s_armed = s_seat_wait = 0;
        s_seat = -1;
        error = d ? read_tape(d, len, &s_tape, &id, &old_kernel) : "cannot open the file";
        free(d);
        if (!error && !replay_identity_current(&mine, 0, 0, why, sizeof why)) error = why;
        if (!error && old_kernel) error = "it was recorded with an older version";
        if (!error && (strcmp(id.disc_serial, mine.disc_serial) || id.disc_digest_kind != mine.disc_digest_kind || memcmp(id.disc_digest, mine.disc_digest, 32)))
            error = "it was recorded on a different game or disc image";
        if (!error) {
            replay_host_settings_apply(s_tape.settings, differs, sizeof differs);
            s_settings_in = 1;
            s_cards_in = replay_host_cards_install(s_tape.cards, s_tape.mask);
            if (!s_cards_in) error = "its memory cards cannot be inserted";
            else if (!replay_host_load_anchor(s_tape.start, s_tape.start_len)) error = "its starting state cannot be loaded";
        }
        if (error) {
            snprintf(text, sizeof text, "Replay not played: %s", error);
            end_play(REPLAY_RESULT_FAILED, NULL);
        }
    }
    if (error) {
        if (s_state != REPLAY_IDLE) snprintf(text, sizeof text, "Replay not played: %s", error);
        fprintf(stderr, "replay: %s\n", text);
        replay_host_osd(text, 2600);
        return 0;
    }
    if (differs[0]) sfex_logf("sfex: replay: settings differ from the recording's: %s\n", differs);
    s_p2_now = k_none;
    s_result = REPLAY_RESULT_NONE;
    s_state = REPLAY_LOADING;
    replay_host_osd("Replay playing", 1200);
    fprintf(stdout, "replay_playing: path=%s frames=%u\n", path, (unsigned)s_tape.frames);
    fflush(stdout);
    return 1;
}
static int pressed(uint16_t buttons, const uint8_t stick[4])
{
    for (int i = 0; i < 4; i++) if (stick[i] < 0x50u || stick[i] > 0xB0u) return 1;
    return buttons != 0xFFFFu;
}
static void check_sums(void)
{
    uint32_t now[4];
    unsigned differs = 0;
    if (s_next_sum >= s_tape.sums || s_tape.sum[s_next_sum][0] != s_at) return;
    const uint32_t* const want = &s_tape.sum[s_next_sum++][1];
    if (!replay_host_state_digest(now)) return;
    for (int i = 0; i < 4; i++) differs |= (unsigned)(now[i] != want[i]) << i;
    s_div_all |= differs;
    if (!differs || s_diverged) return;
    s_diverged = 1;
    s_div_at = s_at;
    s_div = differs;
    fprintf(stdout, "replay_diverged: frame=%u core=%08x/%08x av=%08x/%08x aux=%08x/%08x ext=%08x/%08x\n", (unsigned)s_at,
            now[0], want[0], now[1], want[1], now[2], want[2], now[3], want[3]);
}
static void finish_play(void)
{
    static ReplayCheckpoint now;
    unsigned pages = 0;
    char text[160] = "Replay finished (in sync)";
    sign(&now, s_at, replay_host_cycle(), replay_host_ram());
    for (uint32_t p = 0; p < PAGES; p++) pages += now.pages[p] != s_tape.end.pages[p];
    const long long late = (long long)(now.cycle - s_tape.end.cycle);
    const int ok = !memcmp(now.ram_sha256, s_tape.end.ram_sha256, 32) && !late && !(s_div_all & SUMS_THAT_COUNT);
    fprintf(stdout, "replay_end: frames=%u result=%s cycle=%llu recorded_cycle=%llu differing_pages=%u digests_checked=%u first_divergence=%d\n",
            (unsigned)s_at, ok ? "in_sync" : "out_of_sync", (unsigned long long)now.cycle, (unsigned long long)s_tape.end.cycle,
            pages, (unsigned)s_next_sum, s_diverged ? (int)s_div_at : -1);
    fflush(stdout);
    if (!ok) snprintf(text, sizeof text, "Replay finished (out of sync: %u RAM pages, cycle %+lld)", pages, late);
    end_play(ok ? REPLAY_RESULT_IN_SYNC : REPLAY_RESULT_OUT_OF_SYNC, text);
}
/* The player takes one side in the middle of the replay; the other keeps the recorded buttons. */
int replay_session_take_seat(int side)
{
    if (s_state != REPLAY_PLAYING || (side != 0 && side != 1) || s_seat >= 0) return 0;
    s_seat = side;
    s_seat_wait = 1;                     /* until they release what they had pressed */
    fprintf(stdout, "replay_seat_taken: side=%d frame=%u\n", side + 1, (unsigned)s_at);
    fflush(stdout);
    return 1;
}
static int play_frame(uint16_t live, const uint8_t stick[4], uint16_t* buttons, uint8_t out[4])
{
    ReplayWord hands;
    if (s_seat < 0) {
        check_sums();
        if (s_at == s_tape.frames) { finish_play(); return 0; }
        if (!pressed(live, stick)) s_armed = 1;
        else if (s_takeover && s_armed) { end_play(REPLAY_RESULT_TAKEN_OVER, "Playback stopped: you have control"); return 0; }
    }
    const int more = s_at < s_tape.frames;
    const ReplayWord p1 = more ? s_tape.p1[s_at] : k_none;
    if (s_tape.p2) s_p2_now = more ? s_tape.p2[s_at] : k_none;
    else if (!more) s_p2_now = k_none;
    word_to(&p1, buttons, out);
    if (s_seat >= 0) {
        word_from(&hands, live, stick);
        if (s_seat_wait) { if (pressed(live, stick)) hands = k_none; else s_seat_wait = 0; }
        if (s_seat) s_p2_now = hands; else word_to(&hands, buttons, out);
    }
    s_at++;
    return 1;
}
int replay_session_p2(uint16_t* buttons, uint8_t stick[4])
{
    if ((!s_tape.p2 && s_seat != 1) || (s_state != REPLAY_PLAYING && s_state != REPLAY_LOADING)) return 0;
    word_to(&s_p2_now, buttons, stick);
    return 1;
}

/* --- recording -------------------------------------------------------------------------------------------- */
static char s_path[1024];
static ReplayIdentity s_id;
static uint64_t s_pads;
static int s_stop, s_ready, s_amend;
static ReplayWord s_p2_note;
/* The last point where the recording can be cut. The signature is computed at the end. */
static uint8_t s_ram_then[RAM_BYTES];
static uint64_t s_cycle_then;
static uint32_t s_frames_then;

int replay_sio_input_contract(uint64_t* pads, char* why, size_t cap)
{
    (void)why; (void)cap;
    *pads = sio_pad_host_type_generation() << 4 | (uint64_t)(sio_get_pad_connected(0) | sio_get_pad_connected(1) << 1);
    return 1;
}
static int not_recorded(const char* why)
{
    char text[320];
    snprintf(text, sizeof text, "Replay not recorded: %s", why);
    fprintf(stderr, "replay: %s\n", text);
    replay_host_osd(text, 2200);
    drop(&s_tape);
    s_state = REPLAY_IDLE;
    return 0;
}
int replay_session_record_to(const char* path)
{
    char why[256] = "";
    FILE* f;
    if (s_state != REPLAY_IDLE) { replay_host_osd("Replay not recorded: a replay is playing or recording", 2200); return 0; }
    if (!path || !path[0] || strlen(path) >= sizeof s_path) return not_recorded("no file name");
    if ((f = fopen(path, "rb"))) { fclose(f); return not_recorded("the file already exists"); }
    if (!replay_host_can_record(why, sizeof why) || !replay_host_recording_input_contract(&s_pads, why, sizeof why) ||
        !replay_host_identity(&s_id, why, sizeof why)) return not_recorded(why);
    drop(&s_tape);
    s_tape.p1 = (ReplayWord*)malloc(MOST_FRAMES * sizeof *s_tape.p1);
    s_tape.p2 = s_pair ? (ReplayWord*)malloc(MOST_FRAMES * sizeof *s_tape.p2) : NULL;
    s_tape.sum = (uint32_t(*)[5])malloc(MOST_SUMS * sizeof *s_tape.sum);
    s_tape.cards = (uint8_t*)calloc(2, CARD_BYTES);
    if (!s_tape.p1 || (s_pair && !s_tape.p2) || !s_tape.sum || !s_tape.cards) return not_recorded("out of memory");
    if (!replay_host_request_anchor()) return not_recorded("the starting state cannot be saved now");
    replay_host_settings_capture(s_tape.settings, sizeof s_tape.settings);
    strcpy(s_path, path);
    s_p2_note = k_none;
    s_stop = s_ready = s_amend = 0;
    s_frames_then = 0;
    s_result = REPLAY_RESULT_NONE;
    s_state = REPLAY_ARMING;
    return 1;
}
void replay_session_stop_record(void) { if (s_state == REPLAY_ARMING || s_state == REPLAY_RECORDING) s_stop = 1; }
void replay_session_checkpoint_at_boundary(void)
{
    if (s_state != REPLAY_RECORDING || !s_tape.frames || s_frames_then == s_tape.frames) return;
    memcpy(s_ram_then, replay_host_ram(), RAM_BYTES);
    s_cycle_then = replay_host_cycle();
    s_frames_then = s_tape.frames;
}
static void finish_record(void)
{
    const char* text = "Replay not saved: nothing was recorded";
    s_state = REPLAY_IDLE;
    if (s_frames_then) {
        static Tape check;
        ReplayIdentity id;
        Out o = { 0 };
        int old_kernel;
        s_tape.frames = s_frames_then;
        while (s_tape.sums && s_tape.sum[s_tape.sums - 1u][0] > s_tape.frames) s_tape.sums--;
        sign(&s_tape.end, s_frames_then, s_cycle_then, s_ram_then);
        write_tape(&o, &s_tape, &s_id);
        const int ok = !o.failed && !read_tape(o.data, o.len, &check, &id, &old_kernel) && sfex_write_file(s_path, o.data, o.len);
        drop(&check);
        free(o.data);
        text = ok ? "Replay saved" : "Replay not saved: the file cannot be written";
        fprintf(stdout, ok ? "replay_recorded: path=%s frames=%u\n" : "replay_not_recorded: path=%s frames=%u\n", s_path, (unsigned)s_tape.frames);
        fflush(stdout);
    }
    drop(&s_tape);
    replay_host_osd(text, 2200);
}
/* Loading a state cuts the timeline: what goes up to the last point is saved. */
void replay_session_on_state_restore(void)
{
    if (s_state != REPLAY_RECORDING) return;
    fprintf(stderr, "replay_recording_stopped: a save state was restored; valid_frames=%u\n", (unsigned)s_frames_then);
    finish_record();
    replay_host_osd("Replay recording stopped: a save state was restored", 3000);
}
static int start_ready(void)
{
    const int r = replay_host_take_anchor(&s_tape.start, &s_tape.start_len, s_tape.cards, &s_tape.mask);
    if (!r) return 0;
    if (r < 0 || !s_tape.start) return not_recorded("the starting state could not be saved");
    if (s_stop) {
        drop(&s_tape);
        s_state = REPLAY_IDLE;
        replay_host_osd("Replay cancelled", 1200);
        return 0;
    }
    s_state = REPLAY_RECORDING;
    replay_host_osd("Recording replay", 1200);
    fprintf(stdout, "replay_recording: path=%s\n", s_path);
    fflush(stdout);
    return 1;
}
/* Before reading the controllers: the previous frame already ended. */
void replay_session_prepare_record_boundary(void)
{
    s_amend = 0;
    if (s_state == REPLAY_ARMING && !start_ready()) return;
    if (s_state != REPLAY_RECORDING || s_ready) return;
    s_ready = 1;
    if (s_tape.frames == 1u || s_tape.frames % REPLAY_DIGEST_INTERVAL == 0) replay_session_checkpoint_at_boundary();
    if (s_tape.frames % REPLAY_DIGEST_INTERVAL == 0 && s_tape.sums < MOST_SUMS && replay_host_state_digest(&s_tape.sum[s_tape.sums][1]))
        s_tape.sum[s_tape.sums++][0] = s_tape.frames;
}
static void record_frame(uint16_t buttons, const uint8_t stick[4])
{
    uint64_t pads = 0;
    char why[256] = "", text[320];
    replay_session_prepare_record_boundary();
    if (s_state != REPLAY_RECORDING) return;
    const int same_pads = replay_host_recording_input_contract(&pads, why, sizeof why) && pads == s_pads;
    if (s_stop || !same_pads || s_tape.frames == MOST_FRAMES) {
        replay_session_checkpoint_at_boundary();
        finish_record();
        if (s_stop) return;
        snprintf(text, sizeof text, "Replay recording stopped: %s", same_pads ? "it reached the longest length" : why[0] ? why : "the controllers changed");
        replay_host_osd(text, 3000);
        return;
    }
    if (s_tape.p2) s_tape.p2[s_tape.frames] = s_p2_note;
    word_from(&s_tape.p1[s_tape.frames++], buttons, stick);
    s_amend = 1;
    s_ready = 0;
}
void replay_session_note_p2(uint16_t buttons, const uint8_t stick[4]) { word_from(&s_p2_note, buttons, stick); }
/* The controllers were read again for this same frame. */
void replay_session_amend_boundary(uint16_t b1, const uint8_t st1[4], uint16_t b2, const uint8_t st2[4])
{
    if (s_state != REPLAY_RECORDING || !s_amend || !s_tape.frames) return;
    word_from(&s_tape.p1[s_tape.frames - 1u], b1, st1);
    if (s_tape.p2) word_from(&s_tape.p2[s_tape.frames - 1u], b2, st2);
}
void replay_session_shutdown(void)
{
    if (s_state == REPLAY_RECORDING) finish_record();
    else if (s_state == REPLAY_ARMING) { drop(&s_tape); s_state = REPLAY_IDLE; }
    else if (s_state != REPLAY_IDLE) end_play(s_seat >= 0 ? REPLAY_RESULT_TAKEN_OVER : REPLAY_RESULT_NONE, NULL);
}

/* --- once per frame, from main.cpp ------------------------------------------------------------------------------- */
static int s_configured, s_exit, s_fast, s_fast_before = -1;
static uint64_t s_frame = UINT64_MAX;
static char s_play_first[1024];          /* --replay file */
int      replay_frontend_configured(void) { return s_configured; }
static void normal_speed(void) { if (s_fast_before >= 0) replay_host_set_fast_forward(s_fast_before); s_fast_before = -1; }
void replay_frontend_shutdown(void)
{
    replay_session_shutdown();
    normal_speed();
    s_configured = 1;
    s_play_first[0] = s_verdict[0] = 0;
}
void replay_frontend_reset(void)
{
    replay_frontend_shutdown();
    s_configured = s_exit = s_fast = 0;
    s_frame = UINT64_MAX;
}
void replay_frontend_configure(const ReplayFrontendConfig* c)
{
    if (s_configured || !c) return;
    s_configured = 1;
    s_exit = c->exit_at_end;
    s_fast = c->fast_play;
    snprintf(s_play_first, sizeof s_play_first, "%s", c->play_path ? c->play_path : "");
    snprintf(s_verdict, sizeof s_verdict, "%s", c->verdict_path ? c->verdict_path : "");
}
int replay_frontend_prepare(uint16_t live, const uint8_t stick[4], uint16_t* buttons, uint8_t out[4])
{
    if (!s_configured) return 0;
    if (sfex_rewind_pending()) return 0;  /* this frame is discarded */
    s_frame++;
    if (s_play_first[0]) {
        const int ok = replay_session_play_file(s_play_first);
        s_play_first[0] = 0;
        if (!ok && s_exit) replay_host_exit(4, "replay_not_played");
    }
    if (s_state == REPLAY_ARMING || s_state == REPLAY_RECORDING) replay_session_prepare_record_boundary();
    if (s_state == REPLAY_LOADING) {
        const int r = replay_host_take_load_result();
        if (r > 0) {
            s_state = REPLAY_PLAYING;
            if (!s_takeover || sfex_rewind_testing()) sfex_rewind_start(s_tape.frames);
        }
        if (r < 0) end_play(REPLAY_RESULT_FAILED, "Replay not played: its starting state does not load");
    }
    return s_state == REPLAY_PLAYING && play_frame(live, stick, buttons, out);
}
void replay_frontend_observe(uint16_t buttons, const uint8_t stick[4])
{
    static int was_playing;
    if (!s_configured) return;
    if (s_state == REPLAY_RECORDING) record_frame(buttons, stick);
    const int playing = s_state == REPLAY_LOADING || s_state == REPLAY_PLAYING;
    if (s_fast && playing && s_fast_before < 0) {
        s_fast_before = replay_host_fast_forward();
        replay_host_set_fast_forward(1);
    } else if (!playing) normal_speed();
    if (s_exit && was_playing && !playing)
        replay_host_exit(s_result == REPLAY_RESULT_IN_SYNC ? 0 : s_result == REPLAY_RESULT_OUT_OF_SYNC ? 3 : 4, "replay_end");
    was_playing = playing;
}

/* --- what main.cpp asks and the port does not use ------------------------------------------------------------------- */
int  replay_recording_requested(void) { return 0; }      /* record from the start */
