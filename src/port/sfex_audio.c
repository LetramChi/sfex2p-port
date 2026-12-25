/* sfex2p-port: el sonido, desde el juego hasta el parlante.
 *
 * El juego produce sonido a su ritmo (un cuadro por vez) y la placa lo consume al suyo;
 * los dos relojes nunca coinciden. Entre ambos hay una reserva: si crece se lee apenas
 * mas rapido y si baja, apenas mas lento (hasta 0,5 %, no se nota). Para leer entre dos
 * muestras se usa un filtro de 32 puntos. Si la reserva se vacia, el sonido baja en 3 ms,
 * espera a llenarse otra vez y vuelve igual: sin chasquidos. */
#include "sfex_audio.h"

#include <math.h>
#include <string.h>

#include "sfex_sdl.h"
#include "sfex_osd.h"
#include "sfex_log.h"
#include "sfex_console.h"

#define TAPS     32
#define HALF     (TAPS / 2)
#define PHASES   512
#define RING_MAX (SFEX_AUDIO_RATE)      /* un segundo */
#define PI       3.14159265358979323846

static float    s_filter[PHASES][TAPS];
static float    s_ring[RING_MAX][2];
static int64_t  s_cap;                  /* lo que se usa de s_ring */
static double   s_target;               /* reserva buscada, en ms */
static uint64_t s_in;                   /* muestras recibidas en total */
static double   s_out;                  /* por donde va la lectura */
static double   s_level, s_nudge;       /* error suavizado de la reserva y ajuste del ritmo */
static double   s_gain;
static int      s_ready;                /* la reserva se lleno: se puede sonar */
static float    s_last[2];
static SDL_AudioStream* s_stream;

static void reset(int target_ms)
{
    for (int p = 0; p < PHASES; p++) {
        double sum = 0;
        for (int k = 0; k < TAPS; k++) {
            const double t = (double)(k - (HALF - 1)) - (double)p / PHASES, n = t / HALF, x = PI * 0.92 * t;
            const double window = n <= -1.0 || n >= 1.0 ? 0.0 : 0.42 - 0.5 * cos(PI * (n + 1.0)) + 0.08 * cos(2.0 * (PI * (n + 1.0)));
            const double h = 0.92 * (0.92 * t > -1e-9 && 0.92 * t < 1e-9 ? 1.0 : sin(x) / x) * window;
            s_filter[p][k] = (float)h;
            sum += h;
        }
        for (int k = 0; k < TAPS; k++) s_filter[p][k] *= (float)(1.0 / sum);
    }
    s_target = target_ms;
    const double room = s_target + 40.0 > 280.0 ? s_target + 40.0 : 280.0;
    s_cap = (int64_t)(SFEX_AUDIO_RATE * room / 1000.0) + TAPS + 2;
    if (s_cap > RING_MAX) s_cap = RING_MAX;
    memset(s_ring, 0, sizeof s_ring);
    s_in = 0;
    s_out = HALF - 1;
    s_level = s_nudge = s_gain = 0;
    s_last[0] = s_last[1] = 0;
    s_ready = 0;
}

static void put(const int16_t* in, int frames)
{
    double fill = (double)s_in - s_out;
    for (int f = 0; f < frames; f++) {
        if (fill >= (double)(s_cap - 1)) {          /* llena: se pierde lo mas viejo */
            s_out += 1.0;
            fill -= 1.0;
        }
        float* const at = s_ring[s_in++ % (uint64_t)s_cap];
        at[0] = (float)in[f * 2] * (1.0f / 32768.0f);
        at[1] = (float)in[f * 2 + 1] * (1.0f / 32768.0f);
        fill += 1.0;
    }
}

static double limit(double v, double most) { return v > most ? most : v < -most ? -most : v; }

/* El ritmo de lectura para los proximos `frames`. */
static double read_step(int frames)
{
    double fill = (double)s_in - s_out;
    if (fill < 0) fill = 0;
    fill = fill * 1000.0 / SFEX_AUDIO_RATE;
    if (fill >= s_target) s_ready = 1;
    double ms = frames * 1000.0 / SFEX_AUDIO_RATE;
    if (ms < 0.1) ms = 0.1;
    if (ms > 100.0) ms = 100.0;
    const double error = fill > s_target - 1.0 && fill < s_target + 1.0 ? 0.0 : (fill - s_target) / s_target;
    s_level += ms / (75.0 + ms) * (error - s_level);
    s_nudge += limit(limit(0.02 * s_level, 0.005) - s_nudge, 0.0075 * (ms / 1000.0));
    return 1.0 + s_nudge;
}

static void take(int16_t* out, int frames)
{
    const double step = read_step(frames), fade = 1.0 / (SFEX_AUDIO_RATE * 0.003);
    for (int f = 0; f < frames; f++) {
        const int64_t i = (int64_t)floor(s_out);
        const int enough = i + HALF < (int64_t)s_in, have = s_ready && enough && i - HALF + 1 >= 0;
        if (have) {
            int phase = (int)((s_out - (double)i) * PHASES);
            if (phase >= PHASES) phase = PHASES - 1;
            float l = 0, r = 0;
            for (int k = 0; k < TAPS; k++) {
                const float* const at = s_ring[(i - HALF + 1 + k) % s_cap];
                l += s_filter[phase][k] * at[0];
                r += s_filter[phase][k] * at[1];
            }
            s_last[0] = l;
            s_last[1] = r;
            s_out += step;
        } else if (!enough) {
            s_ready = 0;                            /* vacia: a llenarla de nuevo */
        }
        if (have) { s_gain += fade; if (s_gain > 1.0) s_gain = 1.0; }
        else      { s_gain -= fade; if (s_gain < 0.0) s_gain = 0.0; }
        for (int c = 0; c < 2; c++) {
            double v = (double)s_last[c] * s_gain * 32768.0;
            if (v > 32767.0) v = 32767.0;
            if (v < -32768.0) v = -32768.0;
            out[f * 2 + c] = (int16_t)lrint(v);
        }
    }
}

/* SDL pide `more` bytes, desde su hilo y con el flujo ya bloqueado. */
static void SDLCALL feed(void* user, SDL_AudioStream* stream, int more, int total)
{
    int16_t part[2048 * 2];
    (void)user;
    (void)total;
    while (more > 0) {
        int frames = more / 4;
        if (frames < 1) frames = 1;
        if (frames > 2048) frames = 2048;
        take(part, frames);
        if (!SDL_PutAudioStreamData(stream, part, frames * 4)) return;
        more -= frames * 4;
    }
}

int sfex_audio_open(int target_ms)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, SFEX_AUDIO_RATE };
    if (s_stream) return 1;
    reset(target_ms);
    s_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, feed, NULL);
    if (!s_stream) {
        sfex_logf("sfex: sin sonido: %s\n", SDL_GetError());
        return 0;
    }
    SDL_ResumeAudioStreamDevice(s_stream);
    return 1;
}
void sfex_audio_close(void)
{
    if (s_stream) SDL_DestroyAudioStream(s_stream);
    s_stream = NULL;
}
void sfex_audio_pause(int on)
{
    if (!s_stream) return;
    if (on) SDL_PauseAudioStreamDevice(s_stream);
    else SDL_ResumeAudioStreamDevice(s_stream);
}

/* --- del juego a la reserva ----------------------------------------------------------- */
#define FADE (SFEX_AUDIO_RATE * 40 / 1000)     /* entrada suave despues de un silencio */
static int s_muted, s_restart, s_fade_left;

void sfex_audio_restart(void) { s_restart = 1; s_fade_left = 0; }

void sfex_audio_pump(void)
{
    int16_t part[2048 * 2];
    /* El sonido avanza con el reloj del juego, haya parlante o no: aqui solo se retira. */
    spu_catch_up();
    if (s_restart) {
        s_restart = 0;
        spu_output_flush();
        return;
    }
    uint32_t frames = spu_output_available();
    if (frames > 2048u) spu_output_drop(frames - 2048u);
    frames = spu_output_pop(part, 2048u);
    if (s_muted || !s_stream || !frames) return;
    const float volume = (float)host_volume_get() / 100.0f;
    for (uint32_t f = 0; f < frames; f++) {
        float g = volume;
        if (s_fade_left > 0) g *= 1.0f - (float)s_fade_left-- / (float)FADE;
        if (g == 1.0f) continue;
        part[f * 2] = (int16_t)((float)part[f * 2] * g);
        part[f * 2 + 1] = (int16_t)((float)part[f * 2 + 1] * g);
    }
    SDL_LockAudioStream(s_stream);
    put(part, (int)frames);
    SDL_UnlockAudioStream(s_stream);
}
void sfex_audio_frame(int mute)
{
    if (s_muted && !mute) s_fade_left = FADE;
    s_muted = mute;
    sfex_audio_pump();
}
