/* sfex2p-port: estados guardados (sfex_state.c). Se piden desde cualquier parte y se hacen en el
 * proximo punto en que el juego se puede cortar. */
#ifndef SFEX_STATE_H
#define SFEX_STATE_H
#include <stddef.h>
#include <stdint.h>

#include "sfex_cpu.h"
#ifdef __cplusplus
extern "C" {
#endif

/* --- ranuras: las 12 del visor (F7) y la rapida (F5) --- */
#define SAVESTATE_SLOTS 12
#define SAVESTATE_QUICK_SLOT SAVESTATE_SLOTS
#define SAVESTATE_THUMB_W 128
#define SAVESTATE_THUMB_H 96
void savestate_configure(const char* dir, uint32_t bios_checksum, uint32_t entry_pc,
                         const char* bios_token, uint32_t openbios_wordsum);
const char* savestate_root_dir(void);
int savestate_slot_path(int slot, char* out, size_t cap);
int savestate_slot_exists(int slot);
int savestate_slot_mtime(int slot, int64_t* out_time);
int savestate_read_thumb(int slot, uint32_t* out_argb,
                         int out_w, int out_h);
int savestate_request_save(int slot);
int savestate_request_load(int slot);
int savestate_request_load_blob_quiet(const void* data, size_t size);
int savestate_request_anchor(void);
int savestate_take_anchor(uint8_t** data, size_t* size, uint8_t* cards, uint32_t* mask);
int savestate_pending(void);
extern int g_psx_savestate_pending;           /* sfex_irq.c: hay algo que hacer */
typedef struct PSXSavestateStatus {
    uint32_t generation;
    int pending, last_ok, last_load, last_slot;
} PSXSavestateStatus;
int savestate_take_load_completed(void);
int savestate_take_load_failed(void);
void psx_frontend_on_savestate_loaded(void);
void psx_frontend_on_savestate_notify(int is_load, int slot, int ok);
void psx_frontend_on_savestate_refused(int is_load, int slot, const char *reason);
void savestate_poll(CPUState* cpu, uint32_t resume_pc);

/* --- el estado en memoria: bloques con numero, en este orden --- */
#define BOOT_STATE_MAGIC   0x50535842u
enum {
    BS_SEC_CPU_EXEC   = 0x17,
    BS_SEC_SCHED      = 0x18,
    BS_SEC_MEMCTRL    = 0x1A,
    BS_SEC_IRQ_TIMING = 0x1F,
    BS_SEC_MOD_HOST = 0x16,
    BS_SEC_GAME_START = 0x12,
    BS_SEC_MODMEM = 0x11,
    BS_SEC_CPU    = 0x01,
    BS_SEC_RAM    = 0x02,
    BS_SEC_SPAD   = 0x03,
    BS_SEC_IRQ    = 0x04,
    BS_SEC_TIMER  = 0x05,
    BS_SEC_CLOCK  = 0x06,
    BS_SEC_GPU    = 0x07,
    BS_SEC_VRAM   = 0x08,
    BS_SEC_SPU    = 0x09,
    BS_SEC_SPURAM = 0x0A,
    BS_SEC_CDROM  = 0x0B,
    BS_SEC_DMA    = 0x0C,
    BS_SEC_SIO    = 0x0D,
    BS_SEC_DIRTY  = 0x0E,
    BS_SEC_MDEC   = 0x0F,
    BS_SEC_SPUCD  = 0x15,
    BS_SEC_CPUTIM = 0x14,
    BS_SEC_GCS    = 0x13,
    BS_SEC_ICACHE = 0x10,
};
int boot_state_capture_raw(const CPUState* cpu, uint32_t bios_checksum,
                            uint32_t entry_pc, uint8_t** data,
                            size_t* capacity, size_t* out_len);
typedef int (*BootStateResumeAccept)(uint32_t pc);
int boot_state_load_buffer_checked(const uint8_t* file, size_t file_len,
                                   uint32_t bios_checksum, uint32_t entry_pc, CPUState* cpu, BootStateResumeAccept accept);

/* Un estado sin la memoria del juego, la de video ni la de sonido (sfex_rollback.c). */
int  sfex_state_rest_save(const CPUState* cpu, uint8_t** data, size_t* cap, size_t* len);
int  sfex_state_rest_load(const uint8_t* data, size_t len, CPUState* cpu);
void sfex_state_rest_diff(const uint8_t* a, size_t a_len, const uint8_t* b, size_t b_len, char* out, size_t room);

/* Trabajo en el punto donde se guarda o se carga (sfex_rollback.c). */
typedef struct {
    int  (*due)(void);
    void (*poll)(CPUState* cpu, uint32_t pc, int (*can_resume)(uint32_t));
} SfexStateProbe;
extern const SfexStateProbe* g_sfex_state_probe;
void sfex_state_wake(void);              /* hay algo que hacer ahi */

#ifdef __cplusplus
}
#endif
#endif
