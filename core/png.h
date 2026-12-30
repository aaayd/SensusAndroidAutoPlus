/* png.h - writes small pictures as PNG files. */
#pragma once
#include "util.h"
/* px: w * h points, 0xAARRGGBB, not premultiplied. The size of the file, or 0 if it has no room in `cap` */
u32 png_write(u8 *out, u32 cap, const u32 *px, int w, int h);
/* The same for writing, which has few large areas: rows as they are, and repetitions looked for in all of the last 32 KB. A fraction of the size then.
 * work: PNG_WORK(w, h) bytes, at a multiple of 4 */
#define PNG_WORK(w, h) ((32768 + 4096) * 4 + (4 * (w) + 1) * (h))
u32 png_write_letters(u8 *out, u32 cap, const u32 *px, int w, int h, u8 *work);
/* what a PNG file says of itself: 1, and its size and depth * 256 + colour type; 0: it is none */
int png_size(const u8 *p, u32 n, u32 *w, u32 *h, u32 *kind);
