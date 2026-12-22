/* sfex2p-port: el progreso en archivos propios (sfex_saves.cpp). */
#ifndef SFEX_SAVES_H
#define SFEX_SAVES_H

#include <stdint.h>

/* progress.mcs -> progress.mcs.bak, como se leyo o escribio por ultima vez. */
int sfex_saves_backup(void);
/* Datos (sin la entrada de directorio) del respaldo; 0 = no hay o no sirve. */
int sfex_saves_read_backup(uint8_t* data, uint32_t size);
/* Aviso de la carga ("Save data imported"...), "" si no hay. */
const char* sfex_saves_note(void);

#endif
