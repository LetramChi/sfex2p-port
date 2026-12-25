/* sfex2p-port: guardar una captura (sfex_png.c). */
#ifndef SFEX_PNG_H
#define SFEX_PNG_H
#include <stdint.h>
#include <stdio.h>
#ifdef __cplusplus
extern "C" {
#endif
int png_write_rgb(FILE* f, const uint8_t* rgb, uint32_t w, uint32_t h);     /* 0 = no se pudo */

#ifdef __cplusplus
}
#endif
#endif
