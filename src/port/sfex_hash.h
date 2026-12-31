/* sfex2p-port: SHA-256 and CRC-32 (sfex_hash.c). */
#ifndef SFEX_HASH_H
#define SFEX_HASH_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct { uint32_t h[8]; uint64_t bytes; size_t used; uint8_t block[64]; } psx_sha256_ctx;
void psx_sha256_init(psx_sha256_ctx* c);
void psx_sha256_update(psx_sha256_ctx* c, const uint8_t* data, size_t len);
void psx_sha256_final(psx_sha256_ctx* c, uint8_t out[32]);
void psx_sha256_compute(const uint8_t* data, size_t len, uint8_t out[32]);
uint32_t crc32_compute(const uint8_t* data, size_t len);
uint32_t crc32_update(uint32_t crc, const uint8_t* data, size_t len);

#ifdef __cplusplus
}
#endif
#endif
