/* sfex2p-port: files and music without simulating the CD reader (sfex_cd.c). */
#ifndef SFEX_CD_H
#define SFEX_CD_H

#define SFEX_CD_FILE 0x801E4D50u   /* the game's CdlFILE */

void sfex_cd_activate(void);
void sfex_cd_mark(void);

#endif
