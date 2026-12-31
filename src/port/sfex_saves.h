/* sfex2p-port: the progress in files of our own (sfex_saves.cpp). */
#ifndef SFEX_SAVES_H
#define SFEX_SAVES_H

#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* progress.mcs -> progress.mcs.bak, as it was last read or written. */
int sfex_saves_backup(void);
/* Data (without the directory entry) of the backup; 0 = there is none or it is no good. */
int sfex_saves_read_backup(uint8_t* data, uint32_t size);
/* Saves that live outside the card (sfex_director.c): the game opens them by
 * name and the port answers. direct(1) before building the card. */
void sfex_saves_direct(int on);
void sfex_saves_open(const char* dir, const char* old1, const char* old2);   /* builds the slots */
int sfex_saves_bound(void);                    /* the slots are the player's */
/* slot: 0 or 1, the game's slot ("bu00:" / "bu10:"). */
int sfex_saves_is_direct(int slot, const char* id);
uint32_t sfex_saves_size(int slot, const char* id); /* bytes of data; 0 = does not exist */
const uint8_t* sfex_saves_data(int slot, const char* id);
int sfex_saves_create(int slot, const char* id, uint32_t blocks);
int sfex_saves_write(int slot, const char* id, uint32_t at, const uint8_t* data, uint32_t bytes);

/* --- the two cards, as the game reads and writes them: 1024 sectors of 128 bytes --- */
#define MEMCARD_SIZE         (128 * 1024)
#define MEMCARD_SECTORS      1024
int memcard_last_flush_result(int card);
void memcard_flush_sector(int card);
void memcard_service(void);
int memcard_read_sector(int card, int sector, uint8_t* buf);
int memcard_write_sector(int card, int sector, const uint8_t* buf);
void memcard_flush(int card);
void memcard_flush_all(void);
int memcard_is_present(int card);
int memcard_export_raw(int card, uint8_t *dst);
int memcard_replay_begin(const uint8_t *images, uint32_t mask);
void memcard_replay_end(void);

/* Message of the load ("Save data imported"...), "" if there is none. */
const char* sfex_saves_note(void);

#ifdef __cplusplus
}
#endif
#endif
