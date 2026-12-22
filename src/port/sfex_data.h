/* sfex2p-port: los archivos del juego en data/, sin el disco (sfex_data.cpp). */
#ifndef SFEX_DATA_H
#define SFEX_DATA_H

void sfex_data_vblank(void);    /* avisa cuando la copia termino */
int  sfex_data_copy_now(const char* root, const char* image);   /* pruebas */

#endif
