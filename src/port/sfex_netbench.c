/* sfex_netbench.c - prueba de factibilidad del rollback (netplay GekkoNet).
 *
 * Con SFEX_NET_BENCH=1 mide, cuadro a cuadro, lo que el rollback necesita del
 * runtime y lo escribe en sfex_port.log cada 600 cuadros:
 *   - simulacion: tiempo del juego por cuadro (del fin de un present al
 *     inicio del siguiente, como guest_work de psxrecomp). Re-simular N
 *     cuadros cuesta N veces esto.
 *   - guardado: boot_state completo en memoria en el primer borde seguro de
 *     cada cuadro. Cuenta los cuadros en que no
 *     hubo borde seguro: ahi el rollback no podria guardar.
 *   - carga: cada 120 guardados recarga el estado recien guardado (identico
 *     al actual, asi que el juego no cambia) y vuelve al planificador; mide
 *     la carga y la vuelta.
 * Ganchos: patches/psxrecomp/0012-netbench-hooks.patch (principio y fin de cuadro) y
 * sfex_state.c (el borde seguro). */
#include "sfex_log.h"
#include "sfex_netbench.h"
#include "sfex_state.h"

#include "boot_state.h"
#include "cpu_state.h"
#include "interrupts.h"
#include "psx_cycles.h"
#include "psx_rewind.h"
#include "psx_scheduler.h"
#include "savestate.h"
#include "psx_sdl.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define REPORT_FRAMES 600
#define LOAD_EVERY    120

static uint32_t s_bios, s_entry;
static int s_configured;

static uint64_t s_freq;
static uint64_t s_last_end, s_due_t, s_load_t0, s_load_t1;
/* CPU del hilo (no reloj de pared): el tiempo de pared entre presents puede
 * incluir esperas del propio runtime; la CPU dice cuanto cuesta de verdad. */
static double s_cpu_last_end, s_cpu_last_begin;
static double s_cpu_sim_sum, s_cpu_sim_max, s_cpu_frame_sum;
static uint32_t s_cpu_n;
static int s_due;

/* ventana de reporte */
static uint32_t s_frames, s_saved, s_missed, s_save_fail;
static double s_save_sum, s_save_max, s_lat_sum, s_lat_max;
static double s_sim[REPORT_FRAMES];
static uint32_t s_sim_n;
static uint32_t s_loads, s_load_fail;
static double s_load_sum, s_load_max, s_resume_sum, s_resume_max;
static size_t s_size;
static uint32_t s_total_saved;
static uint8_t* s_buf;
static size_t s_cap, s_len;

static double ms(uint64_t ticks) { return (double)ticks * 1000.0 / (double)s_freq; }
static double cpu_ms(void)
{
#if defined(CLOCK_THREAD_CPUTIME_ID)
    struct timespec ts;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0)
        return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
#endif
    return -1.0;
}
static uint64_t now(void) { return SDL_GetPerformanceCounter(); }

static int cmp_d(const void* a, const void* b)
{
    double x = *(const double*)a, y = *(const double*)b;
    return x < y ? -1 : x > y;
}

static void report(void)
{
    double avg = 0, p95 = 0, mx = 0;
    if (s_sim_n) {
        for (uint32_t i = 0; i < s_sim_n; i++) avg += s_sim[i];
        avg /= s_sim_n;
        qsort(s_sim, s_sim_n, sizeof(double), cmp_d);
        p95 = s_sim[(s_sim_n * 95) / 100 < s_sim_n ? (s_sim_n * 95) / 100 : s_sim_n - 1];
        mx = s_sim[s_sim_n - 1];
    }
    if (s_cpu_n)
        sfex_logf("sfex: netbench cpu del hilo: juego %.2f ms (max %.2f), cuadro completo %.2f ms\n",
                  s_cpu_sim_sum / s_cpu_n, s_cpu_sim_max, s_cpu_frame_sum / s_cpu_n);
    s_cpu_sim_sum = s_cpu_sim_max = s_cpu_frame_sum = 0;
    s_cpu_n = 0;
    sfex_logf("sfex: netbench %u cuadros | simulacion %.2f ms (p95 %.2f, max %.2f) | "
              "guardado %u/%u ok, %u sin borde seguro, %u fallos, %.2f ms (max %.2f), "
              "%zu KB, espera al borde %.2f ms (max %.2f) | carga %u ok %u fallos, "
              "%.2f ms (max %.2f) + vuelta %.2f ms (max %.2f)\n",
              s_frames, avg, p95, mx,
              s_saved, s_frames, s_missed, s_save_fail,
              s_saved ? s_save_sum / s_saved : 0.0, s_save_max, s_size / 1024,
              s_saved ? s_lat_sum / s_saved : 0.0, s_lat_max,
              s_loads, s_load_fail,
              s_loads ? s_load_sum / s_loads : 0.0, s_load_max,
              s_loads ? s_resume_sum / s_loads : 0.0, s_resume_max);
    s_frames = s_saved = s_missed = s_save_fail = 0;
    s_save_sum = s_save_max = s_lat_sum = s_lat_max = 0;
    s_sim_n = 0;
    s_loads = s_load_fail = 0;
    s_load_sum = s_load_max = s_resume_sum = s_resume_max = 0;
}

static void nb_configure(uint32_t bios, uint32_t entry)
{
    s_bios = bios;
    s_entry = entry;
    s_configured = 1;
    sfex_logf("sfex: netbench listo (bios %08x, entrada %08x)\n", bios, entry);
}

static void nb_frame_begin(void)
{
    uint64_t t = now();
    double c = cpu_ms();
    if (c >= 0 && s_cpu_last_end > 0 && s_cpu_last_begin > 0) {
        double sim = c - s_cpu_last_end, fr = c - s_cpu_last_begin;
        s_cpu_sim_sum += sim;
        if (sim > s_cpu_sim_max) s_cpu_sim_max = sim;
        s_cpu_frame_sum += fr;
        s_cpu_n++;
    }
    s_cpu_last_begin = c;
    if (s_last_end && s_sim_n < REPORT_FRAMES) s_sim[s_sim_n++] = ms(t - s_last_end);
    if (s_due) s_missed++;                      /* el cuadro anterior no guardo */
    s_due = s_configured;
    s_due_t = t;
    if (s_due) sfex_state_wake();
    if (++s_frames >= REPORT_FRAMES) report();
}

static void nb_frame_end(void)
{
    s_last_end = now();
    s_cpu_last_end = cpu_ms();
}

static int nb_due(void) { return s_due || s_load_t0; }
static void nb_poll(CPUState* cpu, uint32_t resume_pc, int (*accept)(uint32_t))
{
    if (s_load_t0) {                            /* volvio de una carga */
        double d = ms(now() - s_load_t1);
        s_resume_sum += d;
        if (d > s_resume_max) s_resume_max = d;
        s_load_t0 = 0;
    }
    if (!s_due || !cpu) return;
    s_due = 0;
    uint64_t t0 = now();
    CPUState snap = *cpu;
    snap.pc = resume_pc;
    if (!boot_state_capture_raw(&snap, s_bios, s_entry, &s_buf, &s_cap, &s_len) || !s_len) {
        s_save_fail++;
        return;
    }
    uint64_t t1 = now();
    double sv = ms(t1 - t0), lat = ms(t0 - s_due_t);
    s_save_sum += sv;
    if (sv > s_save_max) s_save_max = sv;
    s_lat_sum += lat;
    if (lat > s_lat_max) s_lat_max = lat;
    s_size = s_len;
    s_saved++;
    if (++s_total_saved % LOAD_EVERY) return;

    /* recarga del mismo estado: mide la carga completa del rollback */
    if (!psx_hle_scheduler_enabled()) return;
    uint64_t t2 = now();
    if (!boot_state_load_buffer_checked(s_buf, s_len, s_bios, s_entry, cpu, accept)) {
        s_load_fail++;
        return;
    }
    psx_cycles_resync_after_restore(cpu);
    interrupts_resync_after_restore();
    psx_frontend_on_savestate_loaded();
    uint64_t t3 = now();
    double ld = ms(t3 - t2);
    s_load_sum += ld;
    if (ld > s_load_max) s_load_max = ld;
    s_loads++;
    s_load_t0 = t2;
    s_load_t1 = t3;
    psx_scheduler_resume_at(cpu->pc);          /* no vuelve */
}

static const PsxNetbenchHooks k_hooks = {
    .configure = nb_configure, .frame_begin = nb_frame_begin, .frame_end = nb_frame_end,
};
static const SfexStateProbe k_probe = { nb_due, nb_poll };

void sfex_netbench_install(void)
{
    const char* e = getenv("SFEX_NET_BENCH");
    if (!e || !e[0] || e[0] == '0') return;
    s_freq = SDL_GetPerformanceFrequency();
    if (!s_freq) s_freq = 1;
    g_psx_netbench = &k_hooks;
    g_sfex_state_probe = &k_probe;
}
