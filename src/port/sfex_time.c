/* sfex2p-port: el tiempo de la consola.
 *
 * Reemplaza psx_cycles.c de psxrecomp. El codigo del juego va sumando ciclos a
 * un solo contador. Los relojes, el envio de datos, el lector y la pantalla se
 * ponen al dia recien cuando llega el proximo aviso de alguno, o cuando el
 * juego los mira; y se hace pasando por cada aviso en su ciclo exacto, asi que
 * el resultado es el mismo que avanzar de a uno.
 *
 * Aca van tambien las esperas del procesador: multiplicar, dividir y el
 * calculo 3D tardan, y el que lee el resultado antes de tiempo espera. */
#include <stdint.h>
#include <string.h>

#include "cdrom.h"
#include "cpu_state.h"
#include "dma.h"
#include "interrupts.h"
#include "psx_cycle_freeze.h"
#include "psx_cycles.h"
#include "timers.h"

#define ANY_IRQ     0xFFFFFFFFu
#define LONGEST_GAP 16384u               /* nunca se deja pasar mas que esto */
#define PULSE       65536u

/* --- lo que suman a mano el codigo generado y los .h de psxrecomp ------------------- */
uint64_t psx_cycle_count;
uint64_t psx_next_service_cycle;         /* 0 = hay que calcularlo */
int      psx_in_device_service;
uint64_t g_psx_cycle_fast_limit;
uint32_t g_psx_cyc_batch, g_psx_cyc_batch_limit;
int      g_psx_cyc_bb_defer;
uint32_t* g_psx_cyc_local_acc;

static uint64_t s_done;                  /* hasta aca estan al dia los dispositivos */
static uint64_t s_next_pulse;
extern void starvation_watchdog_check(void);

/* --- dispositivos ---------------------------------------------------------------------- */
static uint32_t next_event(void)
{
    uint32_t best = interrupts_cycles_to_vblank(), n;
    if ((n = timers_cycles_to_irq(ANY_IRQ)) < best) best = n;
    if ((n = cdrom_cycles_to_irq(ANY_IRQ)) < best) best = n;
    if ((n = dma_cycles_to_internal_event()) < best) best = n;
    return best ? best : 1u;
}
static void advance(uint32_t cycles)
{
    psx_cycle_count += cycles;
    cdrom_advance(cycles);
    dma_advance(cycles);
    timers_advance(cycles);
    interrupts_advance_cycles(cycles);
}
static void set_next(void)
{
    const uint32_t n = next_event();
    psx_next_service_cycle = psx_cycle_count + (n < LONGEST_GAP ? n : LONGEST_GAP);
}

void psx_devices_service_to_now(void)
{
    const uint64_t target = psx_cycle_count;
    if (psx_in_device_service) return;
    g_psx_cycle_fast_limit = 0;
    psx_in_device_service = 1;
    if (s_done < target) {
        psx_cycle_count = s_done;
        interrupts_service_scheduled_events();
        while (psx_cycle_count < target) {
            const uint32_t left = (uint32_t)(target - psx_cycle_count), event = next_event();
            uint32_t step = event < left ? event : left;
            /* El ciclo del aviso va solo: lo que un dispositivo deja listo en
             * ese ciclo, el siguiente no puede contarlo desde antes. */
            if (step > 1u && step == event) {
                advance(step - 1u);
                step = 1u;
            }
            advance(step);
            interrupts_service_scheduled_events();
        }
        s_done = target;
    }
    set_next();
    psx_in_device_service = 0;
    if (target >= s_next_pulse) {
        s_next_pulse = target + PULSE;
        starvation_watchdog_check();
    }
}
void psx_devices_service_to_now_cause(unsigned request) { (void)request; psx_devices_service_to_now(); }

/* El juego va a leer o escribir un registro de la consola. */
void psx_devices_mmio_sync(void)
{
    psx_cyc_batch_flush();
    if (s_done != psx_cycle_count) psx_devices_service_to_now();
    else set_next();
}

uint64_t psx_get_cycle_count(void)
{
    return psx_cycle_count + g_psx_cyc_batch + (g_psx_cyc_local_acc ? *g_psx_cyc_local_acc : 0u);
}

/* --- esperas del procesador ---------------------------------------------------------------- */
static uint32_t mult_cycles(uint32_t v)
{
    const int zeros = __builtin_clz(v | 0x400u);
    return zeros < 12 ? 14u : zeros < 21 ? 10u : 7u;
}
uint32_t psx_mult_latency_s(uint32_t v) { return mult_cycles(v ^ (uint32_t)((int32_t)v >> 31)); }
uint32_t psx_mult_latency_u(uint32_t v) { return mult_cycles(v); }

void psx_muldiv_set(CPUState* cpu, uint32_t cycles)
{
    psx_cyc_batch_flush();
    cpu->muldiv_ts_done = psx_cycle_count + cycles;
}
void psx_muldiv_stall(CPUState* cpu)
{
    psx_cyc_batch_flush();
    if (cpu->muldiv_ts_done <= psx_cycle_count) return;
    const uint32_t wait = (uint32_t)(cpu->muldiv_ts_done - psx_cycle_count);
    if (wait == 1u) { cpu->muldiv_ts_done--; return; }          /* a un ciclo, no espera */
    uint8_t* const spare = &cpu->read_absorb[cpu->read_absorb_which];
    *spare = (uint8_t)(*spare > wait ? *spare - wait : 0u);     /* gasta lo que quedaba de una lectura */
    psx_advance_cycles(wait);
}

/* Ciclos de cada operacion 3D, menos el de la instruccion. */
uint32_t psx_gte_cmd_latency(uint32_t op)
{
    static const uint8_t k_cycles[64] = {
        [0x00] = 14, [0x01] = 14, [0x06] = 7, [0x0C] = 5, [0x10] = 7, [0x11] = 7, [0x12] = 7, [0x13] = 18,
        [0x14] = 12, [0x16] = 43, [0x1A] = 7, [0x1B] = 16, [0x1C] = 10, [0x1E] = 13, [0x20] = 29, [0x28] = 4,
        [0x29] = 7, [0x2A] = 16, [0x2D] = 4, [0x2E] = 4, [0x30] = 22, [0x3D] = 4, [0x3E] = 4, [0x3F] = 38 };
    return k_cycles[op & 0x3Fu];
}
void psx_gte_stall(CPUState* cpu)
{
    psx_cyc_batch_flush();
    if (cpu->gte_ts_done > psx_cycle_count) psx_advance_cycles((uint32_t)(cpu->gte_ts_done - psx_cycle_count));
}
void psx_gte_set(CPUState* cpu, uint32_t cycles)
{
    psx_gte_stall(cpu);
    cpu->gte_ts_done = psx_cycle_count + cycles;
}
void psx_gte_read(CPUState* cpu, uint32_t reg)
{
    psx_cyc_batch_flush();
    cpu->ld_absorb = cpu->gte_ts_done > psx_cycle_count ? (uint32_t)(cpu->gte_ts_done - psx_cycle_count) : 0u;
    if (cpu->ld_absorb) psx_advance_cycles(cpu->ld_absorb);
    cpu->ld_which_t = (uint8_t)reg;
}

/* --- arranque y estados cargados --------------------------------------------------------------- */
static void drop_unpublished(void)
{
    if (g_psx_cyc_local_acc) *g_psx_cyc_local_acc = 0;
    g_psx_cyc_local_acc = NULL;
    g_psx_cyc_batch = g_psx_cyc_batch_limit = 0;
    g_psx_cyc_bb_defer = 0;
    psx_next_service_cycle = 0;
    psx_in_device_service = 0;
}
void psx_cycles_reset_for_boot(void)
{
    drop_unpublished();
    psx_cycle_count = s_done = s_next_pulse = g_psx_cycle_fast_limit = 0;
}
void psx_cycles_resync_after_restore(CPUState* cpu)
{
    extern int  g_boot_state_cpu_timing_restored;       /* el estado traia las esperas */
    extern void dirty_ram_ld_delay_discard(void);
    extern void dirty_ram_irq_ambient_resync_after_restore(void);
    drop_unpublished();
    s_done = psx_cycle_count;
    if (cpu && !g_boot_state_cpu_timing_restored) {
        cpu->gte_ts_done = cpu->muldiv_ts_done = psx_cycle_count;
        memset(cpu->read_absorb, 0, sizeof cpu->read_absorb);
        cpu->read_absorb_which = 0;
        cpu->read_fudge = cpu->ld_which_t = 0x20u;      /* ninguna lectura pendiente */
        cpu->ld_absorb = 0;
    }
    g_boot_state_cpu_timing_restored = 0;
    dirty_ram_ld_delay_discard();
    dirty_ram_irq_ambient_resync_after_restore();
}

/* --- lo que preguntan otras partes de psxrecomp y el port no usa ----------------------------------- */
int      g_event_step_conservative, g_psx_guest_time_frozen, g_psx_render_pass_active;
uint32_t g_psx_gcs_recip_q16 = 65536u, g_psx_gcs_frac;  /* procesador a velocidad normal */
int      g_psx_gcs_batch;
int      g_idle_skip_enabled, g_idle_skip_ext, g_idle_note_suppress, g_plp_cycle_diag;
uint64_t g_idle_skip_count, g_idle_skip_cycles, g_plp_adv_calls, g_plp_adv_sum, g_plp_svc_calls;
uint32_t g_idle_skip_last_pc, g_plp_adv_max_chunk;
uint32_t psx_cycle_sample_period;
void   (*psx_cycle_sample_hook)(uint64_t cycle, uint32_t periods);
uint32_t psx_hr_gpu_hold_depth;
uint64_t psx_hr_gpu_hold_implicit_services;
uint64_t psx_hr_service_requests[PSX_HR_REQUEST_COUNT], psx_hr_service_deadlines[PSX_HR_DEADLINE_COUNT];
void psx_advance_cycles_slow(uint32_t cycles) { psx_cycle_count += cycles; }
void psx_event_step_conservative_env_init(void) {}
int  psx_cycle_replay_begin(uint64_t start) { (void)start; return 0; }
uint64_t psx_cycle_replay_end(void) { return psx_cycle_count; }
void psx_idle_skip_set_host_writer(void (*w)(uint32_t, uint32_t)) { (void)w; }
void psx_idle_skip_set_store_tracker(int* on, const uint32_t* a, const uint32_t* v) { (void)on; (void)a; (void)v; }
void psx_idle_skip_set_store_counter_sites(const uint32_t* pc, int n) { (void)pc; (void)n; }
int  psx_idle_skip_is_enabled(void) { return 0; }
void psx_guest_cycle_scale_set(uint32_t n) { (void)n; }
void psx_guest_cycle_scale_set_gated(int on) { (void)on; }
void psx_guest_cycle_scale_set_ram_reader(uint32_t (*read)(uint32_t, uint32_t)) { (void)read; }
int  psx_guest_cycle_scale_ram_gate_add(uint32_t a, uint32_t s, uint32_t m, uint32_t v) { (void)a; (void)s; (void)m; (void)v; return 0; }
void psx_guest_cycle_scale_ram_gate_clear(void) {}
void psx_mod_set_guest_cycle_scale_gate(int open) { (void)open; }
void psx_guest_cycle_scale_snapshot(uint32_t out[3]) { out[0] = out[1] = out[2] = 0; }
void psx_guest_cycle_scale_restore(const uint32_t in[3]) { (void)in; }
uint32_t psx_guest_cycle_scale_config(void) { return 1; }
int  psx_cycle_uncharged_begin(PsxCycleFreeze* save, uint64_t budget) { (void)save; (void)budget; return 0; }
int  psx_cycle_uncharged_end(const PsxCycleFreeze* save) { (void)save; return 0; }
uint64_t psx_cycle_uncharged_counted(void) { return 0; }
