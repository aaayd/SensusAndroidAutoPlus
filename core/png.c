/* png.c - writes small pictures as PNG files, with 8 bits each of red, green, blue and alpha.
 *
 * Made for drawings: large areas of one colour, and rows that are like the one above. Each row but the first is kept as the difference to
 * that one (filter "up"), and only repetitions one byte, one point and one row back are looked for. The codes are deflate's fixed ones. */
#include "png.h"

typedef struct { u8 *out; u32 cap, n, bits, held, a, b; const u32 *px; int w, row; } writer;

static void byte(writer *s, u32 v) { if (s->n < s->cap) s->out[s->n] = (u8)v; s->n++; }
static void word(writer *s, u32 v) { byte(s, v >> 24); byte(s, v >> 16); byte(s, v >> 8); byte(s, v); }
static void put_bits(writer *s, u32 v, int n) { s->bits |= v << s->held; s->held += (u32)n; while (s->held >= 8) { byte(s, s->bits); s->bits >>= 8; s->held -= 8; } }
static void put_code(writer *s, u32 v, int n) { u32 r = 0; for (int i = 0; i < n; i++) r |= (v >> i & 1) << (n - 1 - i); put_bits(s, r, n); }      /* codes go in from their highest bit */
static void symbol(writer *s, int v)
{
  if (v < 144) put_code(s, 0x30u + (u32)v, 8);
  else if (v < 256) put_code(s, 0x190u + (u32)v - 144, 9);
  else if (v < 280) put_code(s, (u32)v - 256, 7);
  else put_code(s, 0xC0u + (u32)v - 280, 8);
}
static void length(writer *s, int n)                   /* 3 to 258 */
{
  int extra = 0, base = n - 3;
  if (n == 258) { symbol(s, 285); return; }
  if (base >= 8) { while (base >> (extra + 3)) extra++; }
  symbol(s, base < 8 ? 257 + base : 257 + 4 * extra + (base >> extra));
  if (extra) put_bits(s, (u32)base & ((1u << extra) - 1), extra);
}
static void distance(writer *s, int d)
{
  int v = d - 1, extra = 0;
  if (v >= 4) while (v >> (extra + 2)) extra++;
  put_code(s, (u32)(v < 4 ? v : 2 * extra + (v >> extra)), 5);
  if (extra) put_bits(s, (u32)v & ((1u << extra) - 1), extra);
}

static u32 part(u32 v, int i) { return i == 3 ? v >> 24 : v >> (16 - 8 * i) & 255; }      /* red, green, blue, alpha */
static u32 at(const writer *s, int i)                  /* the bytes that are packed: of each row its filter, then the points */
{
  int y = i / s->row, x = i % s->row - 1;
  if (x < 0) return y ? 2 : 0;
  const u32 *p = s->px + (size_t)y * (size_t)s->w + x / 4;
  return y ? (part(*p, x & 3) - part(p[-s->w], x & 3)) & 255 : part(*p, x & 3);
}

static u32 crc_of(const u8 *p, u32 n)
{
  u32 s = 0xFFFFFFFFu;
  while (n--) { s ^= *p++; for (int k = 0; k < 8; k++) s = s & 1 ? s >> 1 ^ 0xEDB88320u : s >> 1; }
  return ~s;
}
static void seal(writer *s, u32 from) { u32 v = s->n <= s->cap ? crc_of(s->out + from, s->n - from) : 0; word(s, v); }      /* over the name and what is in it */

static u32 begin(writer *s, int w, int h)              /* up to where the packed bytes begin; where the length of their part goes */
{
  static const u8 head[8] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };
  for (int i = 0; i < 8; i++) byte(s, head[i]);
  word(s, 13); word(s, 0x49484452); word(s, (u32)w); word(s, (u32)h); byte(s, 8); byte(s, 6); byte(s, 0); byte(s, 0); byte(s, 0); seal(s, 12);
  u32 where = s->n;
  word(s, 0); word(s, 0x49444154);
  byte(s, 0x78); byte(s, 0x01);
  put_bits(s, 1, 1); put_bits(s, 1, 2);                /* one block, the last, with the fixed codes */
  return where;
}
static u32 finish(writer *s, u32 where)
{
  symbol(s, 256);
  if (s->held) put_bits(s, 0, 8 - (int)s->held);
  word(s, s->b << 16 | s->a);
  if (s->n > s->cap) return 0;
  u32 n = s->n - where - 8;
  s->out[where] = (u8)(n >> 24); s->out[where + 1] = (u8)(n >> 16); s->out[where + 2] = (u8)(n >> 8); s->out[where + 3] = (u8)n;
  seal(s, where + 4);
  u32 end = s->n;
  word(s, 0); word(s, 0x49454E44); seal(s, end + 4);
  return s->n <= s->cap ? s->n : 0;
}

u32 png_write(u8 *out, u32 cap, const u32 *px, int w, int h)
{
  writer s = { out, cap, 0, 0, 0, 1, 0, px, w, 4 * w + 1 };
  if (w < 1 || h < 1 || w > 4096 || h > 4096) return 0;
  int all = s.row * h, back[3] = { 1, 4, s.row };
  u32 where = begin(&s, w, h);
  for (int i = 0; i < all && s.n < cap; ) {
    int best = 0, from = 0, step;
    for (int k = 0; k < 3; k++) {
      int n = 0;
      if (back[k] > i) break;
      while (n < 258 && i + n < all && at(&s, i + n) == at(&s, i + n - back[k])) n++;
      if (n > best) { best = n; from = back[k]; }
    }
    if (best >= 4) { length(&s, best); distance(&s, from); step = best; } else { symbol(&s, (int)at(&s, i)); step = 1; }
    for (; step; step--, i++) { s.a = (s.a + at(&s, i)) % 65521; s.b = (s.b + s.a) % 65521; }
  }
  return finish(&s, where);
}

u32 png_write_letters(u8 *out, u32 cap, const u32 *px, int w, int h, u8 *work)
{
  enum { WINDOW = 32768, HEADS = 4096, LOOKS = 48 };
  writer s = { out, cap, 0, 0, 0, 1, 0, px, w, 4 * w + 1 };
  if (w < 1 || h < 1 || w > 1024 || h > 1024) return 0;
  int all = s.row * h, *before = (int *)(void *)work, *last = before + WINDOW;      /* where the same four bytes, or others with their hash, were before: + 1, 0 never */
  u8 *raw = (u8 *)(last + HEADS);
  memset(last, 0, HEADS * sizeof *last);
  for (int y = 0, o = 0; y < h; y++) { raw[o++] = 0; for (int x = 0; x < 4 * w; x++) raw[o++] = (u8)part(px[y * w + x / 4], x & 3); }
  u32 where = begin(&s, w, h);
  for (int i = 0; i < all && s.n < cap; ) {
    int best = 0, from = 0, step;
#define HASH(p) (((u32)(p)[0] | (u32)(p)[1] << 8 | (u32)(p)[2] << 16 | (u32)(p)[3] << 24) * 0x9E3779B1u >> 20)
    if (i + 4 <= all) for (int k = last[HASH(raw + i)] - 1, looks = LOOKS; k >= 0 && i - k < WINDOW && looks && best < 258; looks--) {
      int n = 0;
      while (n < 258 && i + n < all && raw[k + n] == raw[i + n]) n++;
      if (n > best) { best = n; from = i - k; }
      int older = before[k & (WINDOW - 1)] - 1;
      if (older >= k) break;                           /* its place was taken by a later one */
      k = older;
    }
    if (best >= 4) { length(&s, best); distance(&s, from); step = best; } else { symbol(&s, raw[i]); step = 1; }
    for (; step; step--, i++) {
      if (i + 4 <= all) { int *l = &last[HASH(raw + i)]; before[i & (WINDOW - 1)] = *l; *l = i + 1; }
      s.a = (s.a + raw[i]) % 65521; s.b = (s.b + s.a) % 65521;
    }
#undef HASH
  }
  return finish(&s, where);
}

int png_size(const u8 *p, u32 n, u32 *w, u32 *h, u32 *kind)
{
  if (!p || n < 33 || p[0] != 0x89 || p[1] != 'P' || p[2] != 'N' || p[3] != 'G' || p[12] != 'I' || p[13] != 'H' || p[14] != 'D' || p[15] != 'R') return 0;
  *w = (u32)p[16] << 24 | (u32)p[17] << 16 | (u32)p[18] << 8 | p[19];
  *h = (u32)p[20] << 24 | (u32)p[21] << 16 | (u32)p[22] << 8 | p[23];
  *kind = (u32)p[24] << 8 | p[25];
  return 1;
}
