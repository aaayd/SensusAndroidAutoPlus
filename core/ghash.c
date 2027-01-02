/* ghash.c - the integrity check of each encrypted record (GHASH of AES-GCM), with tables: a byte at a time. BearSSL's own takes the same time whatever the
 * key is, and was over half the work of decrypting on a 32-bit ARM. Nobody can time it here, as with the AES (tls.c).
 * One thread at a time: whoever calls holds the session's lock. */
#include "tls.h"

typedef struct { u8 h[16]; int there; u32 m[256][4]; } table;
static u32 be(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

static void once(u32 v[4])                             /* times x: the bits go to the right, the first is the highest */
{
  u32 out = v[3] & 1;
  v[3] = v[3] >> 1 | v[2] << 31; v[2] = v[2] >> 1 | v[1] << 31; v[1] = v[1] >> 1 | v[0] << 31; v[0] = v[0] >> 1 ^ (out ? 0xE1000000u : 0);
}
static void fill(table *t, const u8 *h)
{
  u32 v[4] = { be(h), be(h + 4), be(h + 8), be(h + 12) };
  t->there = 0;
  memset(t->m[0], 0, sizeof t->m[0]);
  for (int i = 128; i; i >>= 1) { for (int k = 0; k < 4; k++) t->m[i][k] = v[k]; once(v); }
  for (int i = 2; i < 256; i <<= 1) for (int j = 1; j < i; j++) for (int k = 0; k < 4; k++) t->m[i + j][k] = t->m[i][k] ^ t->m[j][k];
  memcpy(t->h, h, 16); t->there = 1;
}

void ghash_tables(void *y, const void *h, const void *data, size_t n)
{
  static table both[2];                                /* a key for what comes, one for what goes */
  static u32 left[256];                                /* what the eight bits that fall out come back as */
  static int next;
  const u8 *p = data;
  u8 *to = y, last[16];
  table *t = both;
  if (!left[1]) for (u32 i = 1; i < 256; i++) { u32 v[4] = { 0, 0, 0, i }; for (int k = 0; k < 8; k++) once(v); left[i] = v[0]; }
  if (!both[0].there || memcmp(both[0].h, h, 16)) {
    t = both + 1;
    if (!both[1].there || memcmp(both[1].h, h, 16)) { t = both + next; next ^= 1; fill(t, h); }
  }
  u32 a = be(to), b = be(to + 4), c = be(to + 8), d = be(to + 12);
  while (n) {
    if (n < 16) { memset(last, 0, 16); memcpy(last, p, n); p = last; n = 16; }
    u32 w[4] = { a ^ be(p), b ^ be(p + 4), c ^ be(p + 8), d ^ be(p + 12) };
    const u32 *m = t->m[w[3] & 255];
    a = m[0]; b = m[1]; c = m[2]; d = m[3];
#define STEP(at) { u32 r = left[d & 255]; m = t->m[(at) & 255]; d = (d >> 8 | c << 24) ^ m[3]; c = (c >> 8 | b << 24) ^ m[2]; b = (b >> 8 | a << 24) ^ m[1]; a = a >> 8 ^ r ^ m[0]; }
    STEP(w[3] >> 8) STEP(w[3] >> 16) STEP(w[3] >> 24)
    for (int i = 2; i >= 0; i--) { u32 x = w[i]; STEP(x) STEP(x >> 8) STEP(x >> 16) STEP(x >> 24) }
#undef STEP
    p += 16; n -= 16;
  }
  u32 z[4] = { a, b, c, d };
  for (int i = 0; i < 16; i++) to[i] = (u8)(z[i >> 2] >> (24 - 8 * (i & 3)));
}
