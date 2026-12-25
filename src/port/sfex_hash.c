/* sfex2p-port: las dos sumas que usa el port. SHA-256 (FIPS 180-4) para reconocer el
 * disco y las repeticiones, y CRC-32 (la de zip) para comprobar datos en memoria. */
#include <string.h>

#include "crc32.h"
#include "psx_sha256.h"

/* --- SHA-256 ------------------------------------------------------------------------- */
static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};
static uint32_t ror(uint32_t x, int n) { return x >> n | x << (32 - n); }

static void blocks(uint32_t h[8], const uint8_t* p, size_t count)
{
    for (; count; count--, p += 64) {
        uint32_t w[64], v[8];
        for (int i = 0; i < 16; i++)
            w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
        for (int i = 16; i < 64; i++) {
            const uint32_t a = w[i - 15], b = w[i - 2];
            w[i] = w[i - 16] + (ror(a, 7) ^ ror(a, 18) ^ a >> 3) + w[i - 7] + (ror(b, 17) ^ ror(b, 19) ^ b >> 10);
        }
        memcpy(v, h, sizeof v);
        /* En vez de correr las ocho letras un lugar por vuelta, corre el indice. */
        for (int j = 0; j < 64; j += 8)
        for (int i = 0; i < 8; i++) {
#define V(n) v[((n) - i) & 7]
            const uint32_t a = V(0), e = V(4);
            const uint32_t t = V(7) + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + (V(6) ^ (e & (V(5) ^ V(6)))) + K[j + i] + w[j + i];
            V(3) += t;
            V(7) = t + (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & V(1)) | (V(2) & (a | V(1))));
#undef V
        }
        for (int i = 0; i < 8; i++) h[i] += v[i];
    }
}

void psx_sha256_init(psx_sha256_ctx* c)
{
    static const uint32_t start[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                       0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    memset(c, 0, sizeof *c);
    memcpy(c->h, start, sizeof start);
}
void psx_sha256_update(psx_sha256_ctx* c, const uint8_t* data, size_t len)
{
    if (!len) return;
    c->bytes += len;
    if (c->used) {
        const size_t n = len < 64 - c->used ? len : 64 - c->used;
        memcpy(c->block + c->used, data, n);
        c->used += n;
        data += n;
        len -= n;
        if (c->used < 64) return;
        blocks(c->h, c->block, 1);
        c->used = 0;
    }
    blocks(c->h, data, len / 64);
    c->used = len % 64;
    if (c->used) memcpy(c->block, data + len - c->used, c->used);
}
void psx_sha256_final(psx_sha256_ctx* c, uint8_t out[32])
{
    uint8_t end[128] = { 0 };
    const size_t size = c->used < 56 ? 64 : 128;
    memcpy(end, c->block, c->used);
    end[c->used] = 0x80;
    for (int i = 0; i < 8; i++) end[size - 1 - (size_t)i] = (uint8_t)(c->bytes * 8 >> (i * 8));
    blocks(c->h, end, size / 64);
    for (int i = 0; i < 32; i++) out[i] = (uint8_t)(c->h[i / 4] >> (24 - i % 4 * 8));
}
void psx_sha256_compute(const uint8_t* data, size_t len, uint8_t out[32])
{
    psx_sha256_ctx c;
    psx_sha256_init(&c);
    psx_sha256_update(&c, data, len);
    psx_sha256_final(&c, out);
}
/* El nombre con que la llama el lector de discos. */
void image_sha256_compute(const uint8_t* data, size_t len, uint8_t out[32]) { psx_sha256_compute(data, len, out); }

/* --- CRC-32 -------------------------------------------------------------------------- */
/* Ocho bytes por vuelta: se comprueba memoria del juego mientras se juega. */
static uint32_t s_crc[8][256];
__attribute__((constructor)) static void crc_tables(void)
{
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int i = 0; i < 8; i++) c = c >> 1 ^ (c & 1u ? 0xEDB88320u : 0u);
        s_crc[0][n] = c;
    }
    for (int k = 1; k < 8; k++)
        for (uint32_t n = 0; n < 256; n++) s_crc[k][n] = s_crc[k - 1][n] >> 8 ^ s_crc[0][s_crc[k - 1][n] & 255u];
}
uint32_t crc32_update(uint32_t crc, const uint8_t* p, size_t len)
{
    for (; len >= 8; len -= 8, p += 8)
        crc = s_crc[7][p[0] ^ (crc & 255u)] ^ s_crc[6][p[1] ^ (crc >> 8 & 255u)] ^ s_crc[5][p[2] ^ (crc >> 16 & 255u)]
            ^ s_crc[4][p[3] ^ crc >> 24] ^ s_crc[3][p[4]] ^ s_crc[2][p[5]] ^ s_crc[1][p[6]] ^ s_crc[0][p[7]];
    while (len--) crc = s_crc[0][(crc ^ *p++) & 255u] ^ crc >> 8;
    return crc;
}
uint32_t crc32_compute(const uint8_t* p, size_t len) { return ~crc32_update(~0u, p, len); }
