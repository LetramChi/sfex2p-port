/* sfex2p-port: escribir un archivo entero o nada (sfex_file.c). */
#ifndef SFEX_FILE_H
#define SFEX_FILE_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
/* path en UTF-8. 1 = quedo escrito. Si algo falla, el archivo anterior sigue intacto. */
int sfex_write_file(const char* path, const void* data, size_t size);
#ifdef __cplusplus
}
#endif
#endif
