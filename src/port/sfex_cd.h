/* sfex2p-port: archivos y musica sin simular el lector de CD (sfex_cd.c). */
#ifndef SFEX_CD_H
#define SFEX_CD_H

#define SFEX_CD_FILE 0x801E4D50u   /* CdlFILE del juego */

void sfex_cd_activate(void);
void sfex_cd_mark(void);

#endif
