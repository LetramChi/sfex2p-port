/* sfex2p-port: getting into the game from the port's functions: notices (each frame, on entering
 * a function, on loading a state), reading and writing its memory, and the menu's options.
 * Fulfilled by sfex_options.cpp, sfex_kernel_dispatch.c, sfex_memory.c and sfex_host.cpp. */
#ifndef SFEX_GAME_H
#define SFEX_GAME_H
#include <stddef.h>
#include <stdint.h>
#include "sfex_cpu.h"
#ifdef __cplusplus
extern "C" {
#endif

/* --- notices --- */
typedef void (*PSXModVBlankCallback)(void);
typedef void (*PSXModActivationCallback)(void);
typedef void (*PSXModFunctionEntryCallback)(CPUState* cpu,
                                            uint32_t address);
int psx_mod_register_activation_plugin(const char* id,
                                       PSXModActivationCallback callback);
int psx_mod_register_session_reset_plugin(const char* id,
                                          PSXModActivationCallback callback);
int psx_mod_register_vblank_plugin(const char* id,
                                   PSXModVBlankCallback callback);
/* The same, for what does not touch the game: it is not repeated when re-simulating (sfex_rollback.h). */
int psx_mod_register_host_vblank_plugin(const char* id,
                                        PSXModVBlankCallback callback);
int psx_mod_register_savestate_plugin(const char* id,
                                      PSXModActivationCallback callback);
int psx_mod_register_function_entry_plugin(
    const char* id, uint32_t address, PSXModFunctionEntryCallback callback);
int psx_mod_register_instruction_plugin(const char* id, uint32_t address,
                                         uint32_t expected, PSXModFunctionEntryCallback callback);
int psx_mod_finish_function(CPUState* cpu);
typedef int (*PSXModFunctionReplacement)(CPUState* cpu, uint32_t address);
int psx_mod_set_function_replacement(uint32_t address, PSXModFunctionReplacement callback);
int psx_mod_game_started(void);
typedef int (*PSXModOptionChangedCallback)(const char* option_id, const char* value);
int psx_mod_register_option_changed_plugin(const char* id,
                                           PSXModOptionChangedCallback callback);
void psx_mod_set_closing_callback(void (*callback)(void));
typedef struct ModFunctionEntryContext {
    uint32_t depth;
    uint32_t replacement_depth;
    const void *plugin;
    CPUState *cpu;
    int finished;
} ModFunctionEntryContext;
void mod_runtime_function_entry_context_save(ModFunctionEntryContext *out);
void mod_runtime_function_entry_context_restore(const ModFunctionEntryContext *in);

/* --- the game's memory and files --- */
int psx_mod_read_disc_file(const char* path, void* buffer, uint32_t capacity,
                           uint32_t* size);
int psx_mod_disc_file_extent(const char* path, uint32_t* lba, uint32_t* size);
uint8_t psx_mod_read_byte(uint32_t address);
void psx_mod_write_byte(uint32_t address, uint8_t value);
uint16_t psx_mod_read_half(uint32_t address);
void psx_mod_write_half(uint32_t address, uint16_t value);
uint32_t psx_mod_read_word(uint32_t address);
void psx_mod_write_word(uint32_t address, uint32_t value);
void psx_mod_write_code_word(uint32_t address, uint32_t value);
uint32_t psx_mod_call_guest(CPUState* cpu, uint32_t function,
                            uint32_t return_address, uint32_t a0, uint32_t a1,
                            uint32_t a2, uint32_t a3);
int psx_mod_dma_write_ram(uint32_t address, const void* data, uint32_t bytes,
                          int lba);
int psx_mod_host_write_ram(uint32_t address, const void* data, uint32_t bytes);

/* --- options ---- */
int psx_mod_option_value(const char* package_id, const char* feature_id,
                         const char* option_id, char* out, uint32_t out_size);
int psx_mod_current_option_value(const char* option_id,
                                 char* out, uint32_t out_size);
int psx_mod_set_option_live(const char* package_id, const char* feature_id,
                            const char* option_id, const char* value);
int psx_mod_option_live_capable(const char* package_id, const char* feature_id);
int psx_mod_save_selection(void);
int psx_mod_feature_enable(const char* package_id, const char* feature_id, int enabled);
int psx_mod_feature_active(const char* package_id, const char* feature_id);
int psx_mod_feature_set_option(const char* package_id, const char* feature_id,
                               const char* option_id, const char* value);
int psx_mod_current_resource_path(const char* resource_id, char* out, uint32_t out_size);

/* --- the window --- */
int psx_mod_set_bezel_artwork(const char* path);
int psx_mod_set_window_aspect(int num, int den);
/* With the window already open: that shape (if not in full screen), with or without art at the sides. */
void sfex_window_shape_now(int num, int den, int side_art);
int psx_mod_set_present_shift_y(int rows);
int psx_mod_set_reveal_top_rows(int top_a, int top_b, int height, int rows);
int psx_mod_set_whole_page_rects(int on);
int psx_mod_set_picture_aspect(int num, int den);
int psx_mod_set_osd_in_game(int on);
int psx_mod_set_osd_in_band(int on);

/* --- network: comes with GekkoNet (docs/NETPLAY_GEKKONET.md) --- */
int psx_netplay_active(void);

#ifdef __cplusplus
}
#endif
#endif
