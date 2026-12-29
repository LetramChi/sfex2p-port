/* sfex2p-port: volver atras unos cuadros y jugarlos de nuevo.
 *
 * Un cuadro va de un fin de cuadro (gpu_vblank_tick) al siguiente. Se guarda en el primer
 * punto entre dos bloques de codigo, ya con los botones de ese cuadro leidos; volver ahi y
 * seguir usa los del cuadro que viene.
 *
 * Guardar: la memoria del juego (2 MB), la de sonido (512 KB) y las texturas y paletas van en
 * paginas de 4 KB y solo se copian las que cambiaron desde el guardado anterior; el resto se
 * comparte entre momentos. Lo demas (procesador, relojes, chips) son unos KB y se copia
 * entero. Las dos pantallas de la memoria de video no se guardan: el juego las dibuja de
 * nuevo en cada cuadro. */
#include "sfex_rollback.h"

#include "sfex_console.h"
#include "sfex_crash.h"
#include "sfex_cpu.h"
#include "sfex_draw.h"
#include "sfex_input.h"
#include "sfex_kernel.h"
#include "sfex_log.h"
#include "../net/sfex_net.h"
#include "sfex_overlay.h"
#include "sfex_record.h"
#include "sfex_replay.h"
#include "sfex_sdl.h"
#include "sfex_state.h"
#include "sfex_wide.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern uint8_t* memory_get_ram_ptr(void);
extern uint8_t* spu_get_ram_ptr(void);

int g_sfex_resimulating;

/* --- los momentos guardados ------------------------------------------------------------------ */
#define PAGE      4096u
#define RAM_PAGES (0x200000u / PAGE)
#define TEX_PAGE  (RAM_PAGES + 0x80000u / PAGE)
#define PAGES     (TEX_PAGE + 0x100000u / PAGE)
#define SLOTS     (SFEX_ROLLBACK_MOST + 2)
#define CHUNK     1024u                   /* las copias se piden de a 4 MB, cuando hacen falta */
#define CHUNKS    48u                     /* 192 MB: solo se llega al ver repeticiones largas */
#define COPIES    (CHUNK * CHUNKS)

static uint8_t* s_chunk[CHUNKS];
static uint32_t s_chunks;
static uint32_t s_sum[COPIES];            /* de cada copia, para comparar con el otro PC */
static uint16_t s_uses[COPIES];
static uint16_t s_free[COPIES];
static uint32_t s_free_n;
static uint8_t* copy_at(uint32_t c) { return s_chunk[c / CHUNK] + (size_t)(c % CHUNK) * PAGE; }
typedef struct { uint16_t page[PAGES]; uint8_t* rest; size_t cap, len; int full; } Moment;
_Static_assert(SFEX_WIDE_MOMENTS == SLOTS, "sfex_wide.h");
static Moment    s_moment[SLOTS];
static const Moment* s_last;              /* contra este se compara al guardar */

/* Texturas y paletas: copia de lo que el juego subio, para no leersela a la tarjeta. */
static uint16_t s_tex[512][1024], s_shown[512][1024];    /* la del juego; la que tiene la tarjeta */
static uint8_t  s_tex_new[256], s_tex_late[256];         /* paginas (2 filas) sin guardar; sin subir */

static uint8_t* page_at(uint32_t p)
{
    if (p < RAM_PAGES) return memory_get_ram_ptr() + p * PAGE;
    if (p < TEX_PAGE) return spu_get_ram_ptr() + (p - RAM_PAGES) * PAGE;
    return (uint8_t*)s_tex[(p - TEX_PAGE) * 2u];
}
static int ready(void)
{
    while (s_free_n < PAGES) {            /* lo mas que puede pedir un momento */
        if (s_chunks == CHUNKS || !(s_chunk[s_chunks] = malloc((size_t)CHUNK * PAGE))) return 0;
        for (uint32_t i = CHUNK; i--;) s_free[s_free_n++] = (uint16_t)(s_chunks * CHUNK + i);
        s_chunks++;
    }
    return 1;
}
static uint32_t sum_page(const uint8_t* p)
{
    uint64_t h = 0x9E3779B97F4A7C15ull, w;
    for (uint32_t i = 0; i < PAGE; i += 8) { memcpy(&w, p + i, 8); h = (h ^ w) * 0xFF51AFD7ED558CCDull; h ^= h >> 32; }
    return (uint32_t)h;
}
static void drop(uint16_t copy) { if (!--s_uses[copy]) s_free[s_free_n++] = copy; }

/* Devuelve cuantas paginas copio, o -1. */
static int save(Moment* m, const CPUState* cpu)
{
    uint16_t old[PAGES];
    const int had = m->full;
    int copied = 0;
    if (!ready() || !sfex_state_rest_save(cpu, &m->rest, &m->cap, &m->len)) return -1;
    if (had) memcpy(old, m->page, sizeof old);
    for (uint32_t p = 0; p < PAGES; p++) {
        const uint8_t* const now = page_at(p);
        uint16_t c = 0;
        const int same = s_last && ((c = s_last->page[p]), (p >= TEX_PAGE && !s_tex_new[p - TEX_PAGE]) || !memcmp(copy_at(c), now, PAGE));
        if (!same) {
            c = s_free[--s_free_n];
            memcpy(copy_at(c), now, PAGE);
            if (p < TEX_PAGE) s_sum[c] = sum_page(now);
            copied++;
        }
        s_uses[c]++;
        m->page[p] = c;
    }
    if (had) for (uint32_t p = 0; p < PAGES; p++) drop(old[p]);
    memset(s_tex_new, 0, sizeof s_tex_new);
    m->full = 1;
    s_last = m;
    if (m >= s_moment && m < s_moment + SLOTS) sfex_wide_moment((int)(m - s_moment), 1);
    return copied;
}
static int load(const Moment* m, CPUState* cpu)
{
    if (!m->full || !sfex_state_rest_load(m->rest, m->len, cpu)) return 0;
    for (uint32_t p = 0; p < PAGES; p++) {
        uint8_t* const now = page_at(p);
        if (!memcmp(now, copy_at(m->page[p]), PAGE)) continue;
        memcpy(now, copy_at(m->page[p]), PAGE);
        if (p >= TEX_PAGE) s_tex_late[p - TEX_PAGE] = 1;
    }
    memset(s_tex_new, 0, sizeof s_tex_new);
    overlay_watch_invalidate_after_ram_restore();
    psx_cycles_resync_after_restore(cpu);
    interrupts_resync_after_restore();
    s_last = m;
    if (m >= s_moment && m < s_moment + SLOTS) sfex_wide_moment((int)(m - s_moment), 0);
    return 1;
}

/* --- jugar de nuevo sin dibujar ----------------------------------------------------------------
 * s_live anota lo que el juego sube y se lo pasa a quien dibuja; s_quiet solo lo anota, y al
 * volver a dibujar se sube junto lo que quedo distinto. */
static const SfexDraw* s_real;
static SfexDraw s_live, s_quiet;
static struct { uint32_t frames, puts, copies, late, odd; } s_video;

static int in_picture(int x, int y) { return (x & 1023) < 512 && (y & 511) < 480; }
static void set_tex(int x, int y, uint16_t v, int late)
{
    x &= 1023; y &= 511;
    if (in_picture(x, y)) return;
    s_tex[y][x] = v;
    s_tex_new[y / 2] = 1;
    if (late) s_tex_late[y / 2] = 1;
    else s_shown[y][x] = v;
}
static void note_put(int x, int y, int w, int h, const uint16_t* p)
{
    for (int r = 0; r < h; r++) for (int c = 0; c < w; c++) set_tex(x + c, y + r, p[r * w + c], 0);
}
static void note_fill(int x, int y, int w, int h, uint16_t v, int late)
{
    if (in_picture(x, y) && in_picture(x + w - 1, y + h - 1)) return;
    for (int r = 0; r < h; r++) for (int c = 0; c < w; c++) set_tex(x + c, y + r, v, late);
}
static void note_copy(int sx, int sy, int dx, int dy, int w, int h, int late)
{
    if (in_picture(dx, dy)) return;
    if (in_picture(sx, sy)) { s_video.odd++; return; }           /* un pedazo de pantalla como textura */
    uint16_t line[1024];
    for (int r = 0; r < h; r++) {
        for (int c = 0; c < w && c < 1024; c++) line[c] = s_tex[(sy + r) & 511][(sx + c) & 1023];
        for (int c = 0; c < w && c < 1024; c++) set_tex(dx + c, dy + r, line[c], late);
    }
}
static uint32_t s_live_puts;               /* subidas del juego a la tarjeta */
static void live_put(int x, int y, int w, int h, const uint16_t* p) { s_live_puts++; s_real->put(x, y, w, h, p); note_put(x, y, w, h, p); }
static void live_fill(int x, int y, int w, int h, uint16_t c) { s_real->fill(x, y, w, h, c); note_fill(x, y, w, h, c, 0); }
static void live_copy(int sx, int sy, int dx, int dy, int w, int h) { s_real->copy(sx, sy, dx, dy, w, h); note_copy(sx, sy, dx, dy, w, h, 0); }

/* Las subidas si se hacen: son pocas, y sfex_gpu.c ya las escribio en su memoria de video. */
static void quiet_put(int x, int y, int w, int h, const uint16_t* p) { s_video.puts++; live_put(x, y, w, h, p); }
static void quiet_fill(int x, int y, int w, int h, uint16_t c) { note_fill(x, y, w, h, c, 1); }
static void quiet_copy(int sx, int sy, int dx, int dy, int w, int h) { s_video.copies++; note_copy(sx, sy, dx, dy, w, h, 1); }
/* El juego tambien dibuja sobre las paletas: las oscurece con un rectangulo que resta. */
static int s_area[4] = { 0, 0, 1023, 511 }, s_semi, s_mode, s_mask_set, s_mask_check;
static void set_area(int a, int b, int c, int d) { s_area[0] = a; s_area[1] = b; s_area[2] = c; s_area[3] = d; s_real->set_area(a, b, c, d); }
static void set_semi(int on, int mode) { s_semi = on; s_mode = mode; s_real->set_semi(on, mode); }
static void set_mask(int set, int check) { s_mask_set = set; s_mask_check = check; s_real->set_mask(set, check); }
static int touches_tex(int x0, int y0, int x1, int y1)       /* cae fuera de las dos pantallas? */
{
    if (s_area[2] < 512 && s_area[3] < 480) return 0;
    if (x0 < s_area[0]) x0 = s_area[0];
    if (y0 < s_area[1]) y0 = s_area[1];
    if (x1 > s_area[2]) x1 = s_area[2];
    if (y1 > s_area[3]) y1 = s_area[3];
    return x0 <= x1 && y0 <= y1 && (x1 >= 512 || y1 >= 480);
}
static int mix(int back, int add)
{
    const int v = s_mode == 0 ? (back + add) >> 1 : s_mode == 1 ? back + add : s_mode == 2 ? back - add : back + (add >> 2);
    return v < 0 ? 0 : v > 31 ? 31 : v;
}
static void note_rect(int x, int y, int w, int h, uint16_t c, int late)
{
    if (!touches_tex(x, y, x + w - 1, y + h - 1)) return;
    for (int r = y < s_area[1] ? s_area[1] : y; r < y + h && r <= s_area[3]; r++)
        for (int q = x < s_area[0] ? s_area[0] : x; q < x + w && q <= s_area[2]; q++) {
            const uint16_t back = s_tex[r & 511][q & 1023];
            uint16_t v = c;
            if (s_mask_check && (back & 0x8000)) continue;
            if (s_semi) v = (uint16_t)(mix(back & 31, c & 31) | mix(back >> 5 & 31, c >> 5 & 31) << 5 | mix(back >> 10 & 31, c >> 10 & 31) << 10);
            set_tex(q, r, s_mask_set ? v | 0x8000 : v, late);
        }
}
static void odd3(const int* x, const int* y)
{
    int a = x[0], b = y[0], c = a, d = b;
    for (int i = 1; i < 3; i++) { if (x[i] < a) a = x[i]; if (x[i] > c) c = x[i]; if (y[i] < b) b = y[i]; if (y[i] > d) d = y[i]; }
    s_video.odd += touches_tex(a, b, c - 1, d - 1);
}
static void live_rect(int x, int y, int w, int h, uint16_t c) { s_real->rect(x, y, w, h, c); note_rect(x, y, w, h, c, 0); }
static void quiet_rect(int x, int y, int w, int h, uint16_t c) { note_rect(x, y, w, h, c, 1); }
static void quiet_triangle(const int* x, const int* y, const uint16_t* c, int s) { (void)c; (void)s; odd3(x, y); }
static void quiet_tex_triangle(const int* x, const int* y, const int* u, const int* v, const uint32_t* c, uint16_t a, uint16_t b, uint16_t p, int r)
{ (void)u; (void)v; (void)c; (void)a; (void)b; (void)p; (void)r; odd3(x, y); }
static void quiet_tex_rect(int x, int y, int w, int h, int a, int b, int c, int d, uint32_t e, uint16_t f, uint16_t g, uint16_t i, int r)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)i; (void)r; s_video.odd += touches_tex(x, y, x + w - 1, y + h - 1); }
static void quiet_line(int a, int b, uint16_t c, int d, int e, uint16_t f, int s) { (void)c; (void)f; (void)s; s_video.odd += touches_tex(a < d ? a : d, b < e ? b : e, a > d ? a : d, b > e ? b : e); }

static uint16_t quiet_read(int x, int y) { return in_picture(x, y) ? s_real->read(x, y) : s_tex[y & 511][x & 1023]; }   /* la tarjeta va adelantada */
static void follow_video(void)            /* desde ahora se anota lo que sube el juego */
{
    if (s_real) return;
    s_real = sfex_draw;
    s_real->get_all(&s_tex[0][0]);
    memcpy(s_shown, s_tex, sizeof s_tex);
    s_live = *s_real;
    s_live.set_area = set_area; s_live.set_semi = set_semi; s_live.set_mask = set_mask;
    s_quiet = s_live;
    s_live.fill = live_fill; s_live.copy = live_copy; s_live.put = live_put; s_live.rect = live_rect;
    s_quiet.read = quiet_read;
    s_quiet.fill = quiet_fill; s_quiet.copy = quiet_copy; s_quiet.put = quiet_put;
    s_quiet.triangle = quiet_triangle; s_quiet.tex_triangle = quiet_tex_triangle;
    s_quiet.rect = quiet_rect; s_quiet.tex_rect = quiet_tex_rect; s_quiet.line = quiet_line;
    sfex_draw = &s_live;
}
static void unfollow_video(void)
{
    if (!s_real) return;
    sfex_draw = s_real;
    s_real = NULL;
    s_last = NULL;
    memset(s_tex_late, 0, sizeof s_tex_late);
}
static void drawing(int on)
{
    sfex_draw = on ? &s_live : &s_quiet;
    if (!on) return;
    for (int y = 0; y < 512; y++) {
        if (!s_tex_late[y / 2]) continue;
        if (y & 1) s_tex_late[y / 2] = 0;
        int a = y < 480 ? 512 : 0, b = 1024;
        while (a < b && s_tex[y][a] == s_shown[y][a]) a++;
        while (b > a && s_tex[y][b - 1] == s_shown[y][b - 1]) b--;
        if (a == b) continue;
        s_real->put(a, y, b - a, 1, &s_tex[y][a]);
        memcpy(&s_shown[y][a], &s_tex[y][a], (size_t)(b - a) * 2u);
        s_video.late++;
    }
}

/* --- lo que usa el juego en red (src/net/sfex_net.c) ----------------------------------------------- */
int sfex_moment_save(uint32_t slot, const CPUState* cpu, unsigned* sum)
{
    Moment* const m = &s_moment[slot % SLOTS];
    uint32_t h = 0;
    follow_video();
    if (save(m, cpu) < 0) return 0;
    for (uint32_t p = 0; p < TEX_PAGE; p++) h = (h ^ s_sum[m->page[p]]) * 16777619u;
    *sum = h;
    return 1;
}
int sfex_moment_load(uint32_t slot, CPUState* cpu)
{
    g_sfex_resimulating = 1;
    if (!load(&s_moment[slot % SLOTS], cpu)) { g_sfex_resimulating = 0; return 0; }
    drawing(0);
    return 1;
}
void sfex_moment_live(void)
{
    if (!g_sfex_resimulating) return;
    g_sfex_resimulating = 0;
    drawing(1);
}

static int s_rw_on;                       /* rebobinar: mas abajo */

/* --- la prueba ----------------------------------------------------------------------------------- */
typedef struct { uint16_t buttons[2]; uint8_t sticks[2][4]; } Pads;
enum { LIVE, WRONG, AGAIN };
enum { PAUSE = 30 };                      /* cuadros entre dos vueltas de --rollback-test */

static int      s_back, s_every;          /* cuantos cuadros; en todos los cuadros */
static int      s_phase, s_due, s_left;
static uint32_t s_now;                    /* cuadro del juego */
static uint32_t s_end;                    /* donde estaba antes de volver */
static uint32_t s_wait;
static uint32_t s_history;                /* cuantos cuadros seguidos hay guardados */
static Pads     s_pads[SLOTS];
static uint32_t s_random = 0x5FE2B105u;
static uint32_t s_tests, s_bad, s_logged;

typedef struct { double sum, most; uint32_t n; } Time;
static Time     s_game, s_whole, s_work, s_save, s_load, s_resume, s_sim, s_edge, s_total;
static uint64_t s_polygons;               /* incluye los que se repiten sin dibujar */
static uint64_t s_pages, s_t_edge, s_t_sim, s_t_total, s_t_frame, s_t_resume;
static double   s_disc_at, s_disc_most;
static uint32_t s_put_pauses, s_fetch_pauses, s_show_pauses, s_puts_seen;
static double   s_slept_at, s_show_at, s_fetch_at;
static Time     s_slept, s_show, s_fetch;
static uint32_t s_pauses, s_disc_pauses;  /* cuadros de mas de 50 ms; los que esperaban al disco */
static double   s_disc_sum;
static double   s_save_last, s_check, s_spent;                  /* de la medicion misma: no cuenta */
static uint32_t s_frames, s_no_edge, s_slow, s_rest_len;

static uint64_t clock_now(void) { return SDL_GetPerformanceCounter(); }
static double   ms_since(uint64_t t) { return (double)(clock_now() - t) * 1000.0 / (double)SDL_GetPerformanceFrequency(); }
static void     add(Time* t, double ms) { t->sum += ms; t->n++; if (ms > t->most) t->most = ms; }
static double   mean(const Time* t) { return t->n ? t->sum / t->n : 0.0; }
static Moment*  moment(uint32_t frame) { return &s_moment[frame % SLOTS]; }

static void read_pads(Pads* p) { for (int i = 0; i < 2; i++) { p->buttons[i] = sio_get_pad_buttons_slot(i); sio_get_pad_sticks(i, p->sticks[i]); } }
static void give_pads(const Pads* p)
{
    for (int i = 0; i < 2; i++) {
        sio_set_pad_state_slot(i, p->buttons[i]);
        sio_set_pad_sticks(i, p->sticks[i][0], p->sticks[i][1], p->sticks[i][2], p->sticks[i][3]);
    }
}
static uint32_t dice(void) { s_random ^= s_random << 13; s_random ^= s_random >> 17; return s_random ^= s_random << 5; }

/* Que cambio entre lo que hay y lo guardado: pagina de memoria o bloque del resto. */
static int differs(const Moment* m, const CPUState* cpu, uint32_t frame)
{
    static uint8_t* rest;
    static size_t cap;
    size_t len = 0;
    int bad = 0;
    char where[300] = "";
    if (!sfex_state_rest_save(cpu, &rest, &cap, &len)) return 1;
    if (len != m->len || memcmp(rest, m->rest, len)) { bad = 1; sfex_state_rest_diff(rest, len, m->rest, m->len, where, sizeof where); }
    for (uint32_t p = 0; p < PAGES; p++) {
        const uint8_t *now = page_at(p), *was = copy_at(m->page[p]);
        if (!memcmp(now, was, PAGE)) continue;
        bad = 1;
        uint32_t at = 0;
        while (now[at] == was[at]) at++;
        const size_t n = strlen(where);
        if (n < sizeof where - 48)
            snprintf(where + n, sizeof where - n, " %s %05X(%02X era %02X)", p < RAM_PAGES ? "ram" : p < TEX_PAGE ? "sonido" : "textura",
                     (p < RAM_PAGES ? p : p < TEX_PAGE ? p - RAM_PAGES : p - TEX_PAGE) * PAGE + at, now[at], was[at]);
    }
    if (sfex_wide_moment_differs((int)(m - s_moment))) { bad = 1; snprintf(where + strlen(where), sizeof where - strlen(where), " medidor"); }
    if (bad && s_logged++ < 40) sfex_logf("rollback: DISTINTO en el cuadro %u (vuelta de %d):%s\n", frame, s_back, where);
    return bad;
}

/* Las peores, en orden de cuadro: si dos corridas de la misma pelea paran en los mismos, es el
 * juego; si no, el PC. */
enum { WORST = 60 };
typedef struct { uint32_t frame; double ms, disc, show, fetch, slept; uint32_t puts, faults; float save; double back; } Pause;
static Pause  s_worst[WORST];
static double s_back_last;
static uint32_t s_faults_at;
static int by_frame(const void* a, const void* b) { const Pause *x = a, *y = b; return (x->frame > y->frame) - (x->frame < y->frame); }
static void write_worst(FILE* f)
{
    qsort(s_worst, WORST, sizeof *s_worst, by_frame);
    fputs("  pausas (cuadro: ms [de eso: d disco, m mostrar, t traer, e espera, v volver atras; s subidas; p paginas de memoria traidas]):", f);
    for (int i = 0, n = 0; i < WORST; i++) {
        const Pause* const p = &s_worst[i];
        if (p->ms <= 0) continue;
        fprintf(f, "%s%u: %.0f [d%.0f m%.0f t%.0f e%.0f v%.0f s%u p%u]", n++ % 5 ? "  " : "\n    ", p->frame, p->ms, p->disc, p->show, p->fetch, p->slept, p->back + p->save, p->puts, p->faults);
    }
    fputs("\n", f);
    sfex_stall_write(f);
}
static void note_disc(double frame)
{
    const double ms = g_sfex_disc_ms - s_disc_at;
    s_disc_at = g_sfex_disc_ms;
    s_disc_sum += ms;
    if (ms > s_disc_most) s_disc_most = ms;
    const double slept = g_sfex_slept_ms - s_slept_at, show = g_sfex_show_ms - s_show_at, fetch = g_sfex_fetch_ms - s_fetch_at;
    s_slept_at = g_sfex_slept_ms; s_show_at = g_sfex_show_ms; s_fetch_at = g_sfex_fetch_ms;
    add(&s_slept, slept); add(&s_show, show); add(&s_fetch, fetch);
    if (frame > 50.0) {
        s_put_pauses += s_live_puts != s_puts_seen;
        s_fetch_pauses += fetch > frame / 2;
        s_show_pauses += show > frame / 2;
    }
    const uint32_t faults = sfex_page_faults();
    if (frame > 50.0) {
        int at = 0;
        for (int i = 1; i < WORST; i++) if (s_worst[i].ms < s_worst[at].ms) at = i;
        if (frame > s_worst[at].ms)
            s_worst[at] = (Pause){ s_frames, frame, ms, show, fetch, slept, s_live_puts - s_puts_seen, faults - s_faults_at, (float)(s_save_last), s_back_last };
    }
    s_puts_seen = s_live_puts;
    s_faults_at = faults;
    s_pauses += frame > 50.0;
    s_disc_pauses += frame > 50.0 && ms > frame / 2;
}
static const char* power(void)
{
    int percent = -1;
    static char text[40];
    const SDL_PowerState state = SDL_GetPowerInfo(NULL, &percent);
    if (state != SDL_POWERSTATE_ON_BATTERY) return "con corriente";
    snprintf(text, sizeof text, "con BATERIA (%d%%)", percent);
    return text;
}
static void start_over(void)
{
    memset(s_worst, 0, sizeof s_worst);
    s_disc_at = g_sfex_disc_ms;
    s_disc_sum = s_disc_most = 0;
    s_pauses = s_disc_pauses = s_put_pauses = s_fetch_pauses = s_show_pauses = 0;
    s_slept_at = g_sfex_slept_ms; s_show_at = g_sfex_show_ms; s_fetch_at = g_sfex_fetch_ms;
    s_slept = s_show = s_fetch = (Time){ 0 };
    s_game = s_whole = s_work = s_save = s_load = s_resume = s_sim = s_edge = s_total = (Time){ 0 };
    memset(&s_video, 0, sizeof s_video);
    s_pages = s_polygons = 0;
    s_tests = s_bad = s_frames = s_no_edge = s_slow = 0;
}
/* Al registro y, agregado al final, a rollback-result.txt al lado del ejecutable. */
void sfex_rollback_report(void)
{
    if (!s_back || !s_frames) return;
    char text[2100];
    snprintf(text, sizeof text,
             "rollback %d%s, escenario %d: %u cuadros, %u vueltas, %u distintas, %u sin punto para guardar\n"
             "  trabajo por cuadro %.2f ms (max %.1f) | cuadro completo %.2f ms (max %.1f), %u de mas de 20 ms\n"
             "  juego %.2f ms (max %.1f) | vuelta completa %.2f ms (max %.1f) | re-simular un cuadro %.2f ms (max %.1f)\n"
             "  guardar %.3f ms (max %.2f), %.0f paginas + %u KB | volver %.3f ms (max %.2f)\n"
             "  al re-simular: %u cuadros, %u subidas, %u copias, %u filas repuestas, %u dibujos sobre texturas\n"
             "  dibujos por cuadro: %.0f | pausas de mas de 50 ms: %u, por el disco: %u | disco: %.0f ms en total, max %.1f\n"
             "  mostrar %.2f ms (max %.1f) | traer de la tarjeta %.2f ms (max %.1f) | espera libre %.2f ms | pausas: %u con subida, %u trayendo, %u mostrando | %s\n",
             s_back, s_every ? " en todos los cuadros" : " cada tanto", sfex_test_stage, s_frames, s_tests, s_bad, s_no_edge,
             mean(&s_work), s_work.most, mean(&s_whole), s_whole.most, s_slow,
             mean(&s_game), s_game.most, mean(&s_total), s_total.most, mean(&s_sim), s_sim.most,
             mean(&s_save), s_save.most, s_save.n ? (double)s_pages / s_save.n : 0.0, s_rest_len / 1024u, mean(&s_load), s_load.most,
             s_video.frames, s_video.puts, s_video.copies, s_video.late, s_video.odd,
             (double)s_polygons / (s_frames + s_video.frames), s_pauses, s_disc_pauses, s_disc_sum, s_disc_most,
             mean(&s_show), s_show.most, mean(&s_fetch), s_fetch.most, mean(&s_slept), s_put_pauses, s_fetch_pauses, s_show_pauses, power());
    sfex_logf("%s", text);
    FILE* const f = fopen("rollback-result.txt", "a");
    if (f) { fputs(text, f); if (s_pauses) write_worst(f); fclose(f); }
    start_over();
}

static int rewind_again(void);
static void rewind_frame(void);
int sfex_rollback_frame_begin(void)
{
    if (s_rw_on) return rewind_again();
    if (sfex_net_on()) { if (g_sfex_resimulating) sfex_net_tick(); return 0; }
    if (!s_back) return 0;
    if (g_sfex_resimulating) {            /* aca no hay programa: solo los botones */
        add(&s_sim, ms_since(s_t_sim) - s_spent);
        s_spent = 0;
        s_t_sim = clock_now();
        s_video.frames++;
        s_now++;
        if (s_phase == WRONG) {
            Pads p = s_pads[s_now % SLOTS];
            for (int i = 0; i < 2; i++) p.buttons[i] = (uint16_t)(dice() | dice() | 0x0909u);   /* sin START ni SELECT */
            give_pads(&p);
        } else give_pads(&s_pads[s_now % SLOTS]);
        s_due = 1;
        sfex_state_wake();
        return 0;
    }
    if (s_t_edge) {
        const double ms = ms_since(s_t_edge);
        add(&s_work, ms - s_check);
        add(&s_game, ms - s_spent);
    }
    s_spent = s_check = 0;
    return 0;
}
static void demo_frame(void);
void sfex_rollback_frame_end(void)
{
    static int s_replay;
    static uint64_t s_drawn;
    uint64_t nop, fill, draw, env, copy;
    if (s_rw_on) { rewind_frame(); return; }
    if (sfex_net_on()) { sfex_net_tick(); return; }
    if (!s_back || g_sfex_resimulating) return;
    if (replay_session_state() == REPLAY_PLAYING && !s_replay) { s_replay = 1; start_over(); sfex_stall_watch(); }      /* antes solo hubo menus */
    if (s_due) { s_no_edge++; s_history = 0; }
    if (s_t_frame) { const double ms = ms_since(s_t_frame); add(&s_whole, ms); s_slow += ms > 20.0; note_disc(ms); }
    s_t_frame = s_t_edge = clock_now();
    s_now++;
    read_pads(&s_pads[s_now % SLOTS]);
    s_due = 1;
    sfex_state_wake();
    s_frames++;
    demo_frame();
    gpu_get_gp0_stats(&nop, &fill, &draw, &env, &copy);
    s_polygons += draw - s_drawn;
    s_drawn = draw;
}

static int s_demo;                        /* cuadros que faltan de la demo: 600 de carga y 1500 medidos */
void sfex_rollback_fight(void) { if (!s_demo && !sfex_replay_playing()) s_demo = 2100; }
static void demo_frame(void)
{
    if (!s_demo) return;
    s_demo--;
    if (s_demo == 1500) start_over();
    if (!s_demo) replay_host_exit(0, "rollback-stage");
}

static int due(void) { return s_due || s_t_resume; }
static void go_back(CPUState* cpu, uint32_t to)
{
    g_sfex_resimulating = 1;
    const uint64_t t = clock_now();
    if (!load(moment(to), cpu)) { sfex_logf("rollback: no se pudo volver al cuadro %u\n", to); g_sfex_resimulating = 0; s_phase = LIVE; s_back = 0; return; }
    drawing(0);
    add(&s_load, ms_since(t));
    give_pads(&s_pads[to % SLOTS]);       /* el juego los lee recien despues de este punto */
    s_now = to;
    s_due = 0;
    s_t_resume = clock_now();
    psx_scheduler_resume_at(cpu->pc);     /* no vuelve */
}
static void poll(CPUState* cpu, uint32_t pc, int (*can_resume)(uint32_t))
{
    (void)can_resume;
    if (s_t_resume) {                     /* recien volvio */
        add(&s_resume, ms_since(s_t_resume));
        s_t_resume = 0;
        s_t_sim = clock_now();
        s_spent = 0;
    }
    if (!s_due) return;
    s_due = 0;
    const uint64_t t0 = clock_now();
    CPUState at = *cpu;
    at.pc = pc;
    if (s_phase == LIVE) {
        add(&s_edge, ms_since(s_t_edge));
        follow_video();
        const int copied = save(moment(s_now), &at);
        const double ms = ms_since(t0);
        if (copied < 0) { sfex_logf("rollback: no se pudo guardar\n"); s_back = 0; return; }
        s_pages += (uint32_t)copied;
        s_rest_len = (uint32_t)moment(s_now)->len;
        if (s_history) add(&s_save, ms);  /* el primero copia todo */
        s_history++;
        s_spent += s_save_last = ms;
        if (s_history <= (uint32_t)s_back || (!s_every && ++s_wait < PAUSE + (uint32_t)s_back)) return;
        s_wait = 0;
        s_end = s_now;
        s_left = s_back;
        s_phase = s_every ? AGAIN : WRONG;
        s_t_total = clock_now();
        go_back(cpu, s_now - (uint32_t)s_back);
        return;
    }
    s_left--;
    if (s_phase == WRONG) {
        if (s_left) return;
        s_phase = AGAIN;
        s_left = s_back;
        go_back(cpu, s_end - (uint32_t)s_back);
        return;
    }
    const int last = !s_left;
    if (!last && s_every) { save(moment(s_now), &at); return; }        /* como en la red */
    if (last || !s_every) {
        if (last) add(&s_total, s_back_last = ms_since(s_t_total));
        const uint64_t t1 = clock_now();
        if (differs(moment(s_now), &at, s_now)) s_bad++;
        s_check += ms_since(t1);
    }
    if (!last) { s_spent += ms_since(t0); return; }
    s_tests++;
    s_phase = LIVE;
    g_sfex_resimulating = 0;
    drawing(1);
    s_spent = ms_since(s_t_total) + s_save_last;
}
static const SfexStateProbe k_probe = { due, poll };

int sfex_rollback_testing(void) { return s_back > 0; }
void sfex_rollback_test(int frames, int every_frame)
{
    if (frames < 1 || frames > SFEX_ROLLBACK_MOST) return;
    s_back = frames;
    s_every = every_frame;
    g_sfex_state_probe = &k_probe;
    sfex_logf("rollback: prueba de %d cuadros%s\n", frames, every_frame ? ", en todos los cuadros" : "");
}

/* --- rebobinar una repeticion ---------------------------------------------------------------------
 * Mientras se ve, se guarda un punto cada KEY_EVERY cuadros. Para ir a un cuadro se vuelve al punto
 * anterior y se juega hasta ahi con los botones de la cinta, sin imagen ni sonido; los ultimos se
 * dibujan, porque las dos pantallas no se guardan. Como la pelea sale siempre igual, los puntos de
 * mas adelante siguen sirviendo. Si se acaba el lugar se suelta uno de cada dos de los viejos: se
 * llega igual, jugando mas cuadros. `at` es la posicion de la cinta (replay_session_position). */
enum { KEY_EVERY = 15, KEY_MOST = 2400, KEY_DRAW = 4, KEY_RECENT = 16 };
#define NO_FRAME UINT32_MAX
typedef struct { uint32_t at; void* look; Moment m; } Key;
static Key*     s_key[KEY_MOST];
static uint32_t s_keys, s_rw_frames;
static uint32_t s_rw_want = NO_FRAME, s_rw_target;
static int      s_rw_due, s_rw_drawing, s_rw_landing, s_rw_test, s_rw_jumps;
static uint32_t s_rw_most_keys;
static Pads*    s_rw_pads;                /* los de cada cuadro de la cinta */
static Time     s_rw_time;

static void free_key(Key* k)
{
    if (s_last == &k->m) s_last = NULL;
    if (k->m.full) for (uint32_t p = 0; p < PAGES; p++) drop(k->m.page[p]);
    free(k->m.rest);
    free(k->look);
    free(k);
}
static void thin_keys(void)
{
    uint32_t n = 1;                       /* el primero queda: es el inicio */
    if (s_keys <= KEY_RECENT + 2u) return;
    const uint32_t old = s_keys - KEY_RECENT;
    for (uint32_t i = 1; i < s_keys; i++) {
        if (i < old && (i & 1u) && s_last != &s_key[i]->m) free_key(s_key[i]);
        else s_key[n++] = s_key[i];
    }
    s_keys = n;
}
static void add_key(const CPUState* cpu)
{
    if (s_keys == KEY_MOST) thin_keys();
    for (int i = 0; i < 8 && !ready(); i++) thin_keys();
    Key* const k = s_keys < KEY_MOST && ready() ? calloc(1, sizeof *k) : NULL;
    if (!k) return;
    k->at = replay_session_position();
    k->look = sfex_wide_look_save();
    if (!k->look || save(&k->m, cpu) < 0) { free_key(k); return; }
    s_key[s_keys++] = k;
    if (s_keys > s_rw_most_keys) s_rw_most_keys = s_keys;
}
static int rewind_due(void) { return s_rw_due; }
static void rewind_poll(CPUState* cpu, uint32_t pc, int (*can_resume)(uint32_t))
{
    (void)can_resume;
    s_rw_due = 0;
    if (!s_real) { memset(s_tex_late, 0, sizeof s_tex_late); follow_video(); }
    if (s_rw_want == NO_FRAME) {
        CPUState at = *cpu;
        at.pc = pc;
        add_key(&at);
        return;
    }
    const uint64_t t = clock_now();
    uint32_t i = s_keys;
    s_rw_target = s_rw_want;
    s_rw_want = NO_FRAME;
    while (i > 1 && s_key[i - 1]->at + KEY_DRAW > s_rw_target) i--;
    Key* const k = s_key[i - 1];
    if (!load(&k->m, cpu)) { sfex_logf("repeticion: no se pudo volver al cuadro %u\n", (unsigned)k->at); return; }
    replay_session_go_to(k->at);
    sfex_wide_look_load(k->look);
    give_pads(&s_rw_pads[k->at - 1u]);
    g_sfex_resimulating = s_rw_landing = 1;
    s_rw_drawing = 0;
    drawing(0);
    s_t_total = t;
    psx_scheduler_resume_at(cpu->pc);     /* no vuelve */
}
static const SfexStateProbe k_rewind = { rewind_due, rewind_poll };

/* Fin de un cuadro. 1: es uno de los que no se muestran. */
static int rewind_again(void)
{
    if (!g_sfex_resimulating) return 0;
    const uint32_t at = replay_session_position();
    replay_session_go_to(at + 1u);
    give_pads(&s_rw_pads[at]);
    if (!s_rw_drawing && at + 1u + KEY_DRAW >= s_rw_target) { s_rw_drawing = 1; drawing(1); }
    if (at + 1u >= s_rw_target) {         /* el que viene ya se muestra */
        g_sfex_resimulating = 0;
        add(&s_rw_time, ms_since(s_t_total));
        if (psx_host_pause_depth() > 0) psx_host_pause_step();
    }
    return 1;
}
static void rewind_frame(void)
{
    const uint32_t at = replay_session_position();
    if (s_rw_want == NO_FRAME) {
        s_rw_landing = 0;
        if (replay_session_seat() >= 0 || !at || at > s_rw_frames) return;    /* TAKE OVER: ya no es la cinta */
        read_pads(&s_rw_pads[at - 1u]);
        if (s_rw_test && s_keys && at % 200u == 0 && s_rw_jumps < (int)(at / 200u)) {
            s_rw_jumps++;
            sfex_rewind_to(s_rw_jumps == 3 ? 0 : (int64_t)at - 1 - dice() % 150u);
        }
    }
    if (s_rw_want == NO_FRAME && s_keys && at < s_key[s_keys - 1]->at + KEY_EVERY) return;
    s_rw_due = 1;
    sfex_state_wake();
}

void sfex_rewind_start(uint32_t frames)
{
    if (s_rw_on || sfex_net_on() || g_sfex_state_probe || !frames || !(s_rw_pads = calloc(frames + 1u, sizeof *s_rw_pads))) return;
    unfollow_video();                     /* pudo quedar de antes, y cargar la repeticion cambio la imagen */
    s_rw_frames = frames;
    s_rw_want = NO_FRAME;
    s_rw_due = s_rw_landing = s_rw_jumps = 0;
    s_rw_most_keys = 0;
    memset(&s_rw_time, 0, sizeof s_rw_time);
    g_sfex_state_probe = &k_rewind;
    s_rw_on = 1;
}
void sfex_rewind_stop(void)
{
    if (!s_rw_on) return;
    sfex_logf("repeticion: %u puntos guardados (%u MB), %u vueltas de %.1f ms (max %.1f)\n", (unsigned)s_rw_most_keys,
              (unsigned)(s_chunks * CHUNK * PAGE >> 20), (unsigned)s_rw_time.n, mean(&s_rw_time), s_rw_time.most);
    s_rw_on = s_rw_due = s_rw_landing = 0;
    s_rw_want = NO_FRAME;
    g_sfex_state_probe = NULL;
    g_sfex_resimulating = 0;
    unfollow_video();
    while (s_keys) free_key(s_key[--s_keys]);
    free(s_rw_pads);
    s_rw_pads = NULL;
    if (s_free_n == s_chunks * CHUNK) {   /* nadie mas los usa */
        while (s_chunks) free(s_chunk[--s_chunks]);
        s_free_n = 0;
    }
}
int sfex_rewind_to(int64_t at)
{
    if (!s_rw_on || !s_keys || g_sfex_resimulating) return 0;
    const int64_t first = (int64_t)s_key[0]->at + KEY_DRAW, now = replay_session_position();
    if (at < first) at = first;
    if (at + 1 >= now) return 0;
    s_rw_want = (uint32_t)at;
    return 1;
}
int  sfex_rewind_pending(void) { return s_rw_want != NO_FRAME; }
int  sfex_rewind_busy(void) { return s_rw_on && (s_rw_landing || s_rw_want != NO_FRAME); }
void sfex_rewind_test(void) { s_rw_test = 1; }
int  sfex_rewind_testing(void) { return s_rw_test; }
