/* sfex2p-port: recording and playing back games (sfex_record.c): the .psxrpl file, the session and what
 * it asks of the program (replay_host_*, in sfex_host.cpp). The menu is sfex_replay.c. */
#ifndef SFEX_RECORD_H
#define SFEX_RECORD_H
#include <stddef.h>
#include <stdint.h>
#include "sfex_cpu.h"
#ifdef __cplusplus
extern "C" {
#endif

/* --- the file --- */
#define REPLAY_FILE_HEADER_BYTES 28u
#define REPLAY_FILE_RECORD_BYTES 12u
#define REPLAY_FILE_TEXT 128u
#define REPLAY_FILE_MAX_FRAMES 1000000u
#define REPLAY_FILE_RAM_PAGES (PSX_MAIN_RAM_BYTES / 4096u)
#define REPLAY_TAG_SKIPPABLE   0x80000000u
#define REPLAY_TAG_BUILD       0x80000101u
#define REPLAY_TAG_DISC_SERIAL 0x80000102u
#define REPLAY_TAG_DISC_DIGEST 0x80000103u
#define REPLAY_TAG_BIOS_STEM   0x80000104u
#define REPLAY_TAG_BOOT_MODE   0x80000105u
#define REPLAY_TAG_MARKER      0x80000110u
#define REPLAY_TAG_CHECKPOINT  0x80000111u
#define REPLAY_TAG_ANCHOR      0x00000301u
#define REPLAY_TAG_SETTINGS    0x00000302u
#define REPLAY_TAG_DIGESTS     0x00000303u
#define REPLAY_TAG_POWER_ON    0x00000306u
#define REPLAY_TAG_CARDS       0x00000307u
#define REPLAY_TAG_PRODUCT     0x80000308u
#define REPLAY_TAG_P2_INPUT    0x8000030Bu
#define REPLAY_FILE_SETTINGS_MAX 4096u
#define REPLAY_FILE_CARD_BYTES (128u * 1024u)
#define REPLAY_DISC_DIGEST_CONTENT 4u
#define REPLAY_MARKER_END      3u
#define REPLAY_FILE_CHECKPOINT_BYTES (4u + 4u + 8u + 32u + 8u * REPLAY_FILE_RAM_PAGES)
typedef struct {
    char build[REPLAY_FILE_TEXT];
    char disc_serial[REPLAY_FILE_TEXT];
    char bios_stem[REPLAY_FILE_TEXT];
    char boot_mode[REPLAY_FILE_TEXT];
    uint32_t disc_digest_kind;
    uint8_t disc_digest[32];
} ReplayIdentity;
typedef struct {
    uint32_t frame;
    uint64_t cycle;
    uint8_t ram_sha256[32];
    uint64_t pages[REPLAY_FILE_RAM_PAGES];
} ReplayCheckpoint;
typedef struct {
    uint16_t buttons;
    uint8_t axes_ly_lx_ry_rx[4];
} ReplayWord;
static inline uint32_t replay_file_card_count(uint32_t mask)
{
    return (mask & 1u) + ((mask >> 1) & 1u);
}

/* What is in a .psxrpl, for the online play test. NULL or what is wrong with it. */
typedef struct {
    uint32_t frames, mask;
    uint16_t *p1, *p2;
    uint8_t *state, *cards;
    size_t state_len;
    uint8_t end_sha256[32];
    uint64_t end_cycle;
} ReplayInputs;
const char* replay_file_inputs(const char* path, ReplayInputs* out);

/* --- what it was recorded against --- */
void replay_identity_set_product(const char *disc_serial, const char *disc_path, const char *bios_path);
int replay_identity_current(ReplayIdentity *id, int call_hle, int boot_skip, char *why, size_t why_size);
typedef int (*ReplayContentHasher)(const char *path, uint8_t out[32]);
void replay_identity_set_content_hasher(ReplayContentHasher fn);
int replay_sio_input_contract(uint64_t *profile, char *why, size_t cap);
uint32_t netplay_core_digest(const CPUState* cpu);
uint32_t netplay_av_digest(void);
uint32_t netplay_aux_digest(void);
uint32_t netplay_baseline_ext_digest(void);

/* --- the session --- */
typedef enum {
    REPLAY_IDLE = 0,
    REPLAY_ARMING,
    REPLAY_RECORDING,
    REPLAY_LOADING,
    REPLAY_PLAYING
} ReplayState;
typedef enum {
    REPLAY_RESULT_NONE = 0,
    REPLAY_RESULT_IN_SYNC,
    REPLAY_RESULT_OUT_OF_SYNC,
    REPLAY_RESULT_TAKEN_OVER,
    REPLAY_RESULT_FAILED
} ReplayResult;
ReplayState replay_session_state(void);
ReplayResult replay_session_last_result(void);
int replay_session_play_file(const char *path);
int replay_session_record_to(const char *path);
void replay_session_stop_record(void);
void replay_session_checkpoint_at_boundary(void);
void replay_session_set_two_players(int on);
int replay_session_two_players(void);
void replay_session_note_p2(uint16_t buttons, const uint8_t sticks[4]);
int replay_session_p2(uint16_t *buttons, uint8_t sticks[4]);
void replay_session_set_takeover(int on);
int replay_session_take_seat(int side);
int replay_session_seat(void);
uint32_t replay_session_position(void);         /* frames of the tape already delivered */
uint32_t replay_session_frames(void);
void replay_session_go_to(uint32_t at);
void replay_session_amend_boundary(uint16_t p1, const uint8_t p1_sticks[4], uint16_t p2,
                                   const uint8_t p2_sticks[4]);
int replay_session_owns_p1(void);
/* Every how many frames it is compared, and which parts: the processor, picture and sound, controls, the rest. */
#define REPLAY_DIGEST_INTERVAL 60u
enum { REPLAY_DIGEST_CORE = 1, REPLAY_DIGEST_AV = 2, REPLAY_DIGEST_AUX = 4, REPLAY_DIGEST_EXT = 8 };
int replay_session_first_divergence(uint32_t *frame, unsigned *parts);
void replay_session_shutdown(void);
void replay_session_on_state_restore(void);

/* --- what the program does --- */
void replay_host_osd(const char *text, int ms);
int replay_host_identity(ReplayIdentity *id, char *why, size_t cap);
int replay_host_load_anchor(const void *data, size_t size);
int replay_host_take_load_result(void);
void replay_host_settings_apply(const char *settings, char *differs, size_t cap);
void replay_host_settings_restore(void);
int replay_host_cards_install(const uint8_t *images, uint32_t mask);
void replay_host_cards_restore(void);
int replay_host_can_record(char *why, size_t cap);
int replay_host_recording_input_contract(uint64_t *profile, char *why, size_t cap);
int replay_host_request_anchor(void);
int replay_host_take_anchor(uint8_t **data, size_t *size, uint8_t *cards, uint32_t *mask);
void replay_host_settings_capture(char *out, size_t cap);
const uint8_t *replay_host_ram(void);
uint64_t replay_host_cycle(void);
int replay_host_state_digest(uint32_t out[4]);
typedef struct ReplayFrontendConfig {
    const char *play_path, *verdict_path, *record_path;
    int record_boot, exit_at_end, fast_play;
    int64_t record_at, record_frames;
    int record_boot_anchor;
} ReplayFrontendConfig;
void replay_frontend_reset(void);
void replay_frontend_shutdown(void);
int replay_frontend_configured(void);
void replay_frontend_configure(const ReplayFrontendConfig *config);
int replay_frontend_prepare(uint16_t live, const uint8_t sticks[4], uint16_t *buttons, uint8_t out_sticks[4]);
void replay_frontend_observe(uint16_t buttons, const uint8_t sticks[4]);
int replay_recording_requested(void);
int replay_host_fast_forward(void);
void replay_host_set_fast_forward(int enabled);
void replay_host_exit(int status, const char *origin);

#ifdef __cplusplus
}
#endif
#endif
