/* sfex2p-port: las partes de la consola, como las ven la memoria, el reloj y el programa: leer y
 * escribir sus registros, avanzar ciclos y preguntar cuanto falta para su proximo aviso. */
#ifndef SFEX_CONSOLE_H
#define SFEX_CONSOLE_H
#include <stddef.h>
#include <stdint.h>
#include "sfex_cpu.h"
#ifdef __cplusplus
extern "C" {
#endif

/* --- tiempo (sfex_time.c) y avisos (sfex_irq.c) --- */
void psx_devices_mmio_sync(void);
uint64_t psx_get_cycle_count(void);
void psx_cycles_resync_after_restore(CPUState *cpu);
void psx_cycles_reset_for_boot(void);
void psx_icache_reset(void);
unsigned psx_snapshot_host_call_depth(void);
#define IRQ_VBLANK  0
void interrupts_resync_after_restore(void);
void psx_irq_raise(uint32_t bit, uint32_t detail);
void interrupts_advance_cycles(uint32_t cycles);
void interrupts_service_scheduled_events(void);
uint32_t interrupts_cycles_to_vblank(void);
uint32_t interrupts_get_cycles_since_vblank(void);
void     interrupts_set_cycles_since_vblank(uint32_t v);
int psx_get_in_exception(void);

/* --- pantalla: 60 cuadros por segundo en NTSC, 50 en PAL --- */
#define PSX_VBLANK_CYCLES_NTSC   564480u
#define PSX_VBLANK_CYCLES_PAL    677376u
#define PSX_LINES_PER_FRAME_NTSC 263u
#define PSX_LINES_PER_FRAME_PAL  314u
#define PSX_HBLANK_CYCLES_NTSC   (PSX_VBLANK_CYCLES_NTSC / PSX_LINES_PER_FRAME_NTSC)
#define PSX_HBLANK_CYCLES_PAL    (PSX_VBLANK_CYCLES_PAL / PSX_LINES_PER_FRAME_PAL)
extern uint32_t g_psx_vblank_cycles;
extern uint32_t g_psx_hblank_cycles;
static inline int psx_gp1_display_mode_is_pal(uint32_t word) {
    return (int)((word >> 3) & 1u);
}
int      psx_video_timing_set_pal(int pal);
int      psx_video_timing_is_pal(void);
static inline int psx_vblank_edge_due(uint32_t cycles_since_vblank) {
    return cycles_since_vblank >= g_psx_vblank_cycles;
}
static inline uint32_t psx_vblank_cycles_to_edge(uint32_t cycles_since_vblank) {
    return cycles_since_vblank >= g_psx_vblank_cycles
         ? 0u : g_psx_vblank_cycles - cycles_since_vblank;
}
static inline void psx_vblank_consume_edge(uint32_t *cycles_since_vblank) {
    *cycles_since_vblank -= g_psx_vblank_cycles;
}

/* --- tareas (sfex_threads.c) --- */
typedef enum {
    PSX_RUN_CONTINUE = 0,
    PSX_RUN_YIELD_TO_TCB,
    PSX_RUN_RESUME_CURRENT,
    PSX_RUN_GUEST_EXIT,
    PSX_RUN_RETURN_TO_LOBBY,
    PSX_RUN_FATAL,
} psx_run_reason_t;
int psx_is_dispatchable(uint32_t pc);
int psx_scheduler_can_resume_at(uint32_t resume_pc);
void psx_scheduler_rfe_resume(CPUState* cpu, uint32_t resume_pc, uint32_t tcb);
void psx_scheduler_run(CPUState* cpu);
int  psx_return_to_lobby_requested(void);
void psx_scheduler_resume_at(uint32_t resume_pc);
void psx_scheduler_top_level_resume_clear(void);
int  psx_hle_scheduler_enabled(void);

/* --- video (sfex_gpu.c) --- */
void     gpu_init(void);
uint32_t gpu_read_gpustat(void);
uint32_t gpu_read_gpuread(void);
void     gpu_write_gp0(uint32_t val);
void     gpu_write_gp1(uint32_t val);
void     gpu_set_gp0_source(uint32_t addr);
void     gpu_vblank_tick(void);
void     gpu_set_power_on_video_mode(int pal);
const uint16_t* gpu_get_vram(void);
typedef struct {
    uint32_t display_x, display_y;
    uint32_t width, height;
    uint32_t screen_height;
    uint32_t screen_origin_y;
    uint32_t screen_source_skip_y;
    int32_t  screen_offset_y;
    int      depth24;
    int      disabled;
} GpuDisplayInfo;
void gpu_get_display_info(GpuDisplayInfo* out);
uint32_t gpu_display_pixel_argb(const GpuDisplayInfo* di, uint32_t x, uint32_t y);
void gpu_get_gp0_stats(uint64_t* nop, uint64_t* fill, uint64_t* draw, uint64_t* env, uint64_t* copy);
void gpu_set_reveal_top_rows(int top_a, int top_b, int height, int rows);
void gpu_set_whole_page_rects(int on);
typedef void (*gpu_vblank_cb)(void);
void gpu_set_vblank_callback(gpu_vblank_cb cb);
void gpu_vblank_clear_deferred_present(void);
void gpu_submit_gp0_node(uint32_t addr, uint32_t count, const uint32_t *words);

/* --- sonido (sfex_sound.c) --- */
void spu_init(void);
void spu_catch_up(void);
uint32_t spu_output_available(void);
uint32_t spu_output_pop(int16_t* out_stereo, uint32_t max_frames);
void spu_output_drop(uint32_t frames);
void spu_output_flush(void);
uint32_t spu_read(uint32_t addr);
void spu_write(uint32_t addr, uint32_t value);
void spu_cd_audio_push(const int16_t* stereo, int frames);

/* --- controles (sfex_input.c) --- */
enum {
    SIO_PAD_DIGITAL = 0,
    SIO_PAD_DUALSHOCK = 1,
    SIO_PAD_JOGCON = 2,
    SIO_PAD_NEGCON = 3
};
void sio_init(void);
uint32_t sio_read(uint32_t addr);
void sio_write(uint32_t addr, uint32_t value);
void sio_set_pads_swapped(int swapped);
void sio_set_pad_state_slot(int slot, uint16_t buttons);
void sio_set_pad_type(int slot, int type,
                      uint8_t lx, uint8_t ly, uint8_t rx, uint8_t ry);
void sio_set_pad_sticks(int slot, uint8_t lx, uint8_t ly, uint8_t rx, uint8_t ry);
void sio_request_pad_type(int slot, int type);
uint64_t sio_pad_host_type_generation(void);
void sio_set_pad_connected(int slot, int connected);
void sio_set_pad_config_capable(int slot, int capable);
void sio_get_pad_rumble(int slot, uint8_t *small, uint8_t *large);
uint16_t sio_get_pad_buttons_slot(int slot);
int sio_get_pad_connected(int slot);
int sio_get_pad_analog(int slot);
int sio_get_pad_config_capable(int slot);
void sio_get_pad_sticks(int slot, uint8_t out[4]);

/* --- disco (sfex_disc.c), copias a memoria (sfex_dma.c) y relojes (sfex_timers.c) --- */
void cdrom_init(const char* cue_path);
int cdrom_has_disc(void);
uint32_t cdrom_read(uint32_t addr);
void cdrom_write(uint32_t addr, uint32_t value);
void cdrom_advance(uint32_t cycles);
uint32_t cdrom_cycles_to_irq(uint32_t i_mask);
uint32_t dma_read(uint32_t addr);
void     dma_write_masked(uint32_t addr, uint32_t val, uint32_t mask);
void     dma_advance(uint32_t cycles);
uint32_t dma_cycles_to_internal_event(void);
extern int g_dma_exec_depth;                       /* copiando: escribe el chip, no el juego */
int      dma_host_cdrom_write(uint32_t dest, const uint8_t* src, uint32_t bytes, int lba);
#define TIMER_BASE 0x1F801100
uint32_t timers_read(uint32_t addr);
void     timers_write(uint32_t addr, uint32_t value);
void timers_advance(uint32_t cycles);
uint32_t timers_cycles_to_irq(uint32_t i_mask);

/* --- codigo que cambia mientras corre (sfex_memory.c) --- */
#define DIRTY_RAM_KERNEL_WINDOW_END 0x00010000u
extern uint32_t g_overlay_region_floor;
extern uint32_t g_text_image_lo;
static inline int phys_is_overlay_region(uint32_t phys) {
    return phys >= g_overlay_region_floor ||
           (phys >= DIRTY_RAM_KERNEL_WINDOW_END && phys < g_text_image_lo);
}
uint32_t dirty_ram_get_bitmap_word(uint32_t word_index);
uint32_t dirty_ram_get_bitmap_word_count(void);
void     dirty_ram_set_bitmap_words(const uint32_t* words, uint32_t count);
void     overlay_watch_invalidate_after_ram_restore(void);

#ifdef __cplusplus
}
#endif
#endif
