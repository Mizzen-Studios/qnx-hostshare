#ifndef HS_GETATTR_LAYOUT_H
#define HS_GETATTR_LAYOUT_H
#include <stdint.h>

/* Rgetattr body, after the seven-byte 9P header. */
enum {
  HS_ATIME_SEC = 73, HS_ATIME_NS = 81,
  HS_MTIME_SEC = 89, HS_MTIME_NS = 97,
  HS_CTIME_SEC = 105, HS_CTIME_NS = 113
};

static inline uint64_t hs_attr_u64(const uint8_t *p) {
  uint64_t n = 0;
  for (unsigned i = 0; i < 8; ++i)
    n |= (uint64_t)p[i] << (8 * i);
  return n;
}

static inline int hs_attr_watchable(const uint8_t *body) {
  return (hs_attr_u64(body) & 0x240) == 0x240 &&
         hs_attr_u64(body + HS_MTIME_NS) < 1000000000;
}
#endif
