/* sfex2p-port: archivos y musica sin simular el lector de CD (sfex_cd.c). */
#ifndef SFEX_CD_H
#define SFEX_CD_H

#define SFEX_CD_FILE 0x801E4D50u   /* CdlFILE del juego */

void sfex_cd_activate(void);
int  sfex_cd_native(void);         /* 0 solo al ver una repeticion anterior */
void sfex_cd_mark(void);

#endif
