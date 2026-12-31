/* sfex2p-port: writing and reading numbers in a save state, always from the least to the most
 * significant. With buf NULL, PstW only counts how much it would take. */
#ifndef SFEX_WIRE_H
#define SFEX_WIRE_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct PstW {
    uint8_t *p;
    uint8_t *end;
    size_t   written;
} PstW;
typedef struct PstR {
    const uint8_t *p;
    const uint8_t *end;
} PstR;
static inline void pst_w_init(PstW *w, uint8_t *buf, size_t cap) {
    w->p = buf;
    w->end = buf ? buf + cap : NULL;
    w->written = 0;
}
static inline void pst_r_init(PstR *r, const uint8_t *buf, size_t len) {
    r->p = buf;
    r->end = buf + len;
}
static inline int pst_w_bytes(PstW *w, const void *src, size_t n) {
    if (!w) return 0;
    if (w->p) {
        if (!w->end || (size_t)(w->end - w->p) < n) return 0;
        if (n && src) memcpy(w->p, src, n);
        w->p += n;
    }
    w->written += n;
    return 1;
}
static inline int pst_r_bytes(PstR *r, void *dst, size_t n) {
    if (!r || !r->p || (size_t)(r->end - r->p) < n) return 0;
    if (n && dst) memcpy(dst, r->p, n);
    r->p += n;
    return 1;
}
static inline int pst_w_u8(PstW *w, uint8_t v) { return pst_w_bytes(w, &v, 1); }
static inline int pst_r_u8(PstR *r, uint8_t *v) { return pst_r_bytes(r, v, 1); }
static inline int pst_w_u16(PstW *w, uint16_t v) {
    uint8_t b[2] = { (uint8_t)v, (uint8_t)(v >> 8) };
    return pst_w_bytes(w, b, 2);
}
static inline int pst_r_u16(PstR *r, uint16_t *v) {
    uint8_t b[2];
    if (!pst_r_bytes(r, b, 2)) return 0;
    if (v) *v = (uint16_t)b[0] | ((uint16_t)b[1] << 8);
    return 1;
}
static inline int pst_w_u32(PstW *w, uint32_t v) {
    uint8_t b[4] = {
        (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)
    };
    return pst_w_bytes(w, b, 4);
}
static inline int pst_r_u32(PstR *r, uint32_t *v) {
    uint8_t b[4];
    if (!pst_r_bytes(r, b, 4)) return 0;
    if (v)
        *v = (uint32_t)b[0] | ((uint32_t)b[1] << 8) |
             ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
    return 1;
}
static inline int pst_w_i16(PstW *w, int16_t v) { return pst_w_u16(w, (uint16_t)v); }
static inline int pst_r_i16(PstR *r, int16_t *v) {
    uint16_t u;
    if (!pst_r_u16(r, &u)) return 0;
    if (v) *v = (int16_t)u;
    return 1;
}
static inline int pst_w_i32(PstW *w, int32_t v) { return pst_w_u32(w, (uint32_t)v); }
static inline int pst_r_i32(PstR *r, int32_t *v) {
    uint32_t u;
    if (!pst_r_u32(r, &u)) return 0;
    if (v) *v = (int32_t)u;
    return 1;
}

#ifdef __cplusplus
}
#endif
#endif
