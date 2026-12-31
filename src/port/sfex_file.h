/* sfex2p-port: writing a whole file or nothing (sfex_file.c). */
#ifndef SFEX_FILE_H
#define SFEX_FILE_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
/* path in UTF-8. 1 = it was written. If something fails, the previous file is still intact. */
int sfex_write_file(const char* path, const void* data, size_t size);
#ifdef __cplusplus
}
#endif
#endif
