/* hudpic.c - pictures of our own for the head-up display, in the place of the car's arrow: an arrow with how far it is, and a test picture, to find out in a car
 * whether it is shown at all, how large its place is and which colours can be told apart there. See hud_picture in unit.h. */
#include "hudpic.h"
#include "round.h"

static void box(u32 *px, int w, int h, int x0, int y0, int x1, int y1, u32 c)
{
  for (int y = y0 < 0 ? 0 : y0; y < y1 && y < h; y++) for (int x = x0 < 0 ? 0 : x0; x < x1 && x < w; x++) px[y * w + x] = c;
}

u32 hud_test_picture(u8 *out, u32 cap, u32 *px, int w, int h)
{
  static const u32 colour[6] = { 0xFFFFFFFF, 0xFFFF3030, 0xFFFFD000, 0xFF30FF60, 0xFF30D0FF, 0xFF4060FF };      /* white, red, yellow, green, cyan, blue */
  int thick = h / 24 + 1, long_x = w / 6, long_y = h / 6, bar = h / 10 + 1;
  for (int plain = 0; plain < 2; plain++) {            /* the second time with less in it, for a place with little room */
    memset(px, 0, (size_t)w * (size_t)h * 4);
    for (int k = 0; k < 4; k++) {                      /* the corners: is all of it to be seen? */
      int right = k & 1, low = k >> 1;
      box(px, w, h, right ? w - long_x : 0, low ? h - thick : 0, right ? w : long_x, low ? h : thick, 0xFF30D0FF);
      box(px, w, h, right ? w - thick : 0, low ? h - long_y : 0, right ? w : thick, low ? h : long_y, 0xFF30D0FF);
    }
    if (!plain) for (int i = 0; i < 6; i++) box(px, w, h, w * (i + 1) / 8 + 1, h / 4, w * (i + 2) / 8 - 1, h / 2, colour[i]);
    box(px, w, h, w / 8, h * 3 / 4 - bar / 2, w * 7 / 8, h * 3 / 4 + bar / 2 + 1, 0xFF406070);      /* a bar that is filled to 60% */
    box(px, w, h, w / 8, h * 3 / 4 - bar / 2, w / 8 + w * 3 / 4 * 6 / 10, h * 3 / 4 + bar / 2 + 1, 0xFF30FFC0);
    u32 n = png_write(out, cap, px, w, h);
    if (n) return n;
  }
  return 0;
}

enum { ROAD = 0x5C6C7C };                               /* the other roads of a junction: to be told from the way to take, and not to be taken for it */
u32 hud_arrow_picture(u8 *out, u32 cap, u32 *px, u8 *map, int w, int h, int kind, int cw, int bearing, int parts, int traffic, int arms)
{
  /* How far it is stands at the right, as with lanes the place is only 53 points high, and all of that is for the arrow. It must not be taken for a road of the
   * junction: so it is well away from it, white, and a ladder of short steps, of which those that are behind us are only thin lines. */
  int bar = parts < 0 ? 0 : h / 7 + 3, gap = h / 6 + 14, side = h, step = h / 8, thick = step * 6 / 10 + 1, foot = (h - step * 8 + step - thick) / 2;
  if (gap > (w - h) / 2 - bar) gap = (w - h) / 2 - bar;
  if (gap < bar / 2 + 1) gap = bar / 2 + 1;
  if (side > w - (bar ? 2 * (bar + gap) : 0)) side = w - (bar ? 2 * (bar + gap) : 0);
  if (side < 8) return 0;
  u32 ink = traffic == 2 ? 0xFF4030 : traffic ? 0xFFC020 : 0x40F0E0;
  u8 *road = kind == 16 || !arms ? 0 : map + w * h;
  if (kind == 16) round_icon(map, side, cw, bearing); else if (road) junction_icon(map, road, side, arms, bearing / 45); else turn_icon(map, side, bearing);
  for (int steps = 255; steps; steps = steps == 255 ? 3 : steps == 3 ? 1 : 0) {      /* fewer shades at the edges make a smaller file */
    memset(px, 0, (size_t)w * (size_t)h * 4);
    int left = (w - side) / 2;
    for (int y = 0; y < side; y++) for (int x = 0; x < side; x++) {
      u32 a = (u32)((map[y * side + x] * steps + 127) / 255 * 255 / steps);
      if (a) px[y * w + left + x] = a << 24 | ink;
      u32 r = road ? (u32)((road[y * side + x] * steps + 127) / 255 * 255 / steps) : 0;
      if (r > a) px[y * w + left + x] = !a ? r << 24 | ROAD : r << 24 | ((ink >> 16 & 255) * a + (ROAD >> 16 & 255) * (255 - a)) / 255 << 16 | ((ink >> 8 & 255) * a + (ROAD >> 8 & 255) * (255 - a)) / 255 << 8 | ((ink & 255) * a + (ROAD & 255) * (255 - a)) / 255;
    }
    if (bar) for (int i = 0; i < 8; i++) {
      int x = left + side + gap, low = h - foot - step * i, thin = i < parts ? 0 : (thick - 1) / 2;
      box(px, w, h, x, low - thick + thin, x + bar, low - thin, i < parts ? 0xFFFFFFFF : 0xFF506070);
    }
    u32 n = png_write(out, cap, px, w, h);
    if (n) return n;
  }
  return 0;
}

u32 hud_words_picture(u8 *out, u32 cap, u32 *px, int w, int h, const u8 *const row[2], int rw, int rh, u8 *work)
{
  int rows = row[1] ? 2 : 1, from[2] = { 0, 0 }, wide[2] = { 0, 0 }, any = 0;
  if (h < rows * rh) return 0;
  for (int r = 0; r < rows; r++) {                     /* where there is ink */
    int a = rw, b = 0;
    for (int y = 0; y < rh; y++) for (int x = 0; x < rw; x++) if (row[r][y * rw + x] > 24) { if (x < a) a = x; if (x >= b) b = x + 1; }
    if (b > a) { from[r] = a; wide[r] = b - a; any = 1; }
  }
  if (!any) return 0;
  for (int steps = 7; steps; steps = steps == 7 ? 3 : steps - 1) {      /* fewer shades at the edges make a smaller file */
    memset(px, 0, (size_t)w * (size_t)h * 4);
    for (int r = 0; r < rows; r++) {
      int shown = wide[r] < w ? wide[r] : w, left = (w - shown) / 2, top = (h - rows * rh) / 2 + r * rh;
      for (int y = 0; y < rh; y++) for (int x = 0; x < shown; x++) {
        int a = x * wide[r] / shown, b = (x + 1) * wide[r] / shown, sum = 0;
        for (int k = a; k < b; k++) sum += row[r][y * rw + from[r] + k];
        u32 v = (u32)(((sum / (b - a)) * steps + 127) / 255 * 255 / steps);
        if (v) px[(top + y) * w + left + x] = v << 24 | 0xFFFFFF;
      }
    }
    u32 n = png_write_letters(out, cap, px, w, h, work);
    if (n) return n;
  }
  return 0;
}
