/* sfex2p-port: the console's time.
 *
 * It replaces psxrecomp's psx_cycles.c. The game's code keeps adding cycles to
 * a single counter. The clocks, the data transfer, the reader and the screen are
 * brought up to date only when the next notice of one of them comes, or when the
 * game looks at them; and it is done going through each notice at its exact cycle, so
 * the result is the same as advancing one by one.
 *
 * The processor's waits are here too: multiplying, dividing and the
 * 3D math take time, and whoever reads the result too early waits. */
#include <stdint.h>
#include <string.h>

#include "sfex_console.h"
#include "sfex_cpu.h"

#define ANY_IRQ     0xFFFFFFFFu
#define LONGEST_GAP 16384u               /* never let more than this go by */

/* --- what the translated code adds (sfex_cpu.h) -------------------------------------- */
uint64_t psx_cycle_count;
uint64_t psx_next_service_cycle;         /* 0 = it has to be computed */
int      psx_in_device_service;

/* The screen sets the pace: 60 frames of 263 lines in NTSC, 50 of 314 in PAL. */
uint32_t g_psx_vblank_cycles = PSX_VBLANK_CYCLES_NTSC, g_psx_hblank_cycles = PSX_HBLANK_CYCLES_NTSC;
static int s_pal;
int  psx_video_timing_is_pal(void) { return s_pal; }
int  psx_video_timing_set_pal(int pal)
{
    pal = pal != 0;
    if (pal == s_pal) return 0;
    s_pal = pal;
    g_psx_vblank_cycles = pal ? PSX_VBLANK_CYCLES_PAL : PSX_VBLANK_CYCLES_NTSC;
    g_psx_hblank_cycles = pal ? PSX_HBLANK_CYCLES_PAL : PSX_HBLANK_CYCLES_NTSC;
    return 1;
}

static uint64_t s_done;                  /* the devices are up to date up to here */

/* --- devices --------------------------------------------------------------------------- */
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
    psx_in_device_service = 1;
    if (s_done < target) {
        psx_cycle_count = s_done;
        interrupts_service_scheduled_events();
        while (psx_cycle_count < target) {
            const uint32_t left = (uint32_t)(target - psx_cycle_count), event = next_event();
            uint32_t step = event < left ? event : left;
            /* The cycle of the notice goes alone: what a device leaves ready on
             * that cycle, the next one cannot count from before. */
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
}

/* The game is about to read or write a register of the console. */
void psx_devices_mmio_sync(void)
{
    if (s_done != psx_cycle_count) psx_devices_service_to_now();
    else set_next();
}

uint64_t psx_get_cycle_count(void) { return psx_cycle_count; }

/* --- waits of the processor ---------------------------------------------------------------- */
static uint32_t mult_cycles(uint32_t v)
{
    const int zeros = __builtin_clz(v | 0x400u);
    return zeros < 12 ? 14u : zeros < 21 ? 10u : 7u;
}
uint32_t psx_mult_latency_s(uint32_t v) { return mult_cycles(v ^ (uint32_t)((int32_t)v >> 31)); }
uint32_t psx_mult_latency_u(uint32_t v) { return mult_cycles(v); }

void psx_muldiv_set(CPUState* cpu, uint32_t cycles)
{
    cpu->muldiv_ts_done = psx_cycle_count + cycles;
}
void psx_muldiv_stall(CPUState* cpu)
{
    if (cpu->muldiv_ts_done <= psx_cycle_count) return;
    const uint32_t wait = (uint32_t)(cpu->muldiv_ts_done - psx_cycle_count);
    if (wait == 1u) { cpu->muldiv_ts_done--; return; }          /* one cycle away, it does not wait */
    uint8_t* const spare = &cpu->read_absorb[cpu->read_absorb_which];
    *spare = (uint8_t)(*spare > wait ? *spare - wait : 0u);     /* spends what was left of a read */
    psx_advance_cycles(wait);
}

/* Cycles of each 3D operation, minus the instruction's. */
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
    if (cpu->gte_ts_done > psx_cycle_count) psx_advance_cycles((uint32_t)(cpu->gte_ts_done - psx_cycle_count));
}
void psx_gte_set(CPUState* cpu, uint32_t cycles)
{
    psx_gte_stall(cpu);
    cpu->gte_ts_done = psx_cycle_count + cycles;
}
void psx_gte_read(CPUState* cpu, uint32_t reg)
{
    cpu->ld_absorb = cpu->gte_ts_done > psx_cycle_count ? (uint32_t)(cpu->gte_ts_done - psx_cycle_count) : 0u;
    if (cpu->ld_absorb) psx_advance_cycles(cpu->ld_absorb);
    cpu->ld_which_t = (uint8_t)reg;
}

/* --- start and loaded states ---------------------------------------------------------------------- */
void psx_cycles_reset_for_boot(void)
{
    psx_next_service_cycle = 0;
    psx_in_device_service = 0;
    psx_cycle_count = s_done = 0;
}
void psx_cycles_resync_after_restore(CPUState* cpu)
{
    extern int  g_boot_state_cpu_timing_restored;       /* the state brought the waits */
    psx_next_service_cycle = 0;
    psx_in_device_service = 0;
    s_done = psx_cycle_count;
    if (cpu && !g_boot_state_cpu_timing_restored) {
        cpu->gte_ts_done = cpu->muldiv_ts_done = psx_cycle_count;
        memset(cpu->read_absorb, 0, sizeof cpu->read_absorb);
        cpu->read_absorb_which = 0;
        cpu->read_fudge = cpu->ld_which_t = 0x20u;      /* no pending read */
        cpu->ld_absorb = 0;
    }
    g_boot_state_cpu_timing_restored = 0;
}

/* --- the processor's instruction memory ----------------------------------------------- */
/* 4 KB in 256 lines of 4 instructions. What is already in it costs nothing; if not, it is brought
 * from memory from that instruction to the end of the line. Each slot stores which
 * address it is; bit 1 says that that part of the line was not brought. */
uint32_t g_psx_icache_tv[1024];
void psx_icache_reset(void) { for (int i = 0; i < 1024; i++) g_psx_icache_tv[i] = 1u; }
