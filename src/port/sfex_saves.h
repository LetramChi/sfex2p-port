/* sfex2p-port: el progreso en archivos propios (sfex_saves.cpp). */
#ifndef SFEX_SAVES_H
#define SFEX_SAVES_H

#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* progress.mcs -> progress.mcs.bak, como se leyo o escribio por ultima vez. */
int sfex_saves_backup(void);
/* Datos (sin la entrada de directorio) del respaldo; 0 = no hay o no sirve. */
int sfex_saves_read_backup(uint8_t* data, uint32_t size);
/* Saves que viven fuera de la tarjeta (sfex_director.c): el juego los abre por
 * nombre y el port responde. direct(1) antes de armar la tarjeta. */
void sfex_saves_direct(int on);
void sfex_saves_open(const char* dir, const char* old1, const char* old2);   /* arma las ranuras */
int sfex_saves_bound(void);                    /* las ranuras son las del jugador */
/* slot: 0 o 1, la ranura del juego ("bu00:" / "bu10:"). */
int sfex_saves_is_direct(int slot, const char* id);
uint32_t sfex_saves_size(int slot, const char* id); /* bytes de datos; 0 = no existe */
const uint8_t* sfex_saves_data(int slot, const char* id);
int sfex_saves_create(int slot, const char* id, uint32_t blocks);
int sfex_saves_write(int slot, const char* id, uint32_t at, const uint8_t* data, uint32_t bytes);

/* --- las dos tarjetas, como las lee y escribe el juego: 1024 sectores de 128 bytes --- */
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

/* Aviso de la carga ("Save data imported"...), "" si no hay. */
const char* sfex_saves_note(void);

#ifdef __cplusplus
}
#endif
#endif
