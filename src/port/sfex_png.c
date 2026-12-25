/* sfex2p-port: una imagen de 24 bits en un archivo .png. */
#include "sfex_png.h"

#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (24 - 8 * i)); }
static int chunk(FILE* f, const char* type, const uint8_t* data, uint32_t len)
{
    uint8_t head[8], tail[4];
    put32(head, len);
    memcpy(head + 4, type, 4);
    uint32_t crc = (uint32_t)crc32(0, head + 4, 4);
    if (len) crc = (uint32_t)crc32(crc, data, len);
    put32(tail, crc);
    return fwrite(head, 8, 1, f) == 1 && (!len || fwrite(data, len, 1, f) == 1) && fwrite(tail, 4, 1, f) == 1;
}
int png_write_rgb(FILE* f, const uint8_t* rgb, uint32_t w, uint32_t h)
{
    const size_t row = (size_t)w * 3u, size = (row + 1u) * h;
    uLongf packed = compressBound((uLong)size);
    uint8_t* const raw = malloc(size), * const z = malloc(packed);
    uint8_t info[13] = { [8] = 8, [9] = 2 };             /* 8 bits por color, RGB */
    int ok = raw && z;
    for (uint32_t y = 0; ok && y < h; y++) {
        raw[y * (row + 1u)] = 0;                         /* fila sin filtro */
        memcpy(raw + y * (row + 1u) + 1u, rgb + y * row, row);
    }
    put32(info, w);
    put32(info + 4, h);
    ok = ok && compress2(z, &packed, raw, (uLong)size, 1) == Z_OK && fwrite("\x89PNG\r\n\x1a\n", 8, 1, f) == 1 &&
         chunk(f, "IHDR", info, 13) && chunk(f, "IDAT", z, (uint32_t)packed) && chunk(f, "IEND", NULL, 0);
    free(raw);
    free(z);
    return ok;
}
