/* hudmem.c - the pictures that the car's DIMManager.exe has drawn for the head-up display, seen from outside, and one of ours in the place of one.
 *
 * DIMManager sends its arrow to the display as a PNG file. From when it is drawn until it is sent, and as long as it is not dropped, that file lies in
 * DIMManager's memory, in a table under the number it was asked for (hudqueue.c). The display takes no picture that is given in any other way: that was
 * tried in a car by Elliot Nash (sensus-hud-research), who also wrote down how the table is laid out. Where it is, is known from hud/helper.c.
 *
 * Reading does nothing to DIMManager. Writing could end the driver display, so it is only done
 *  - if DIMManager's whole code is, to the last byte, that of the IHU 3.2 that was read;
 *  - into a file that was found under our own number, with its beginning, its end and its neighbours as they have to be, looked at once more just before;
 *  - never past the end of that file, and only while hudqueue.c keeps everybody from calling DIMManager, so that nothing is dropped meanwhile;
 *  - before the number is shown for the first time, so that no half of it is sent.
 * It is read back, and if it is not what was written the car's own is put back. */
#include "hudmem.h"
#include "png.h"

enum { CODE = 0x11000, CODE_SIZE = 0x82D70, PAGE = 4096, PAGES = (CODE_SIZE + PAGE - 1) / PAGE, TRIES = 20, DATA = 0x165724, PICTURES = 0x90, TABLE_WORDS = 880, NEAR_BY = 40, MOST = 0xC000 };
#define CODE_SUM 0x6B0DACABu
static HANDLE process;
static BOOL (*get)(HANDLE, const void *, void *, DWORD, DWORD *), (*set)(HANDLE, void *, const void *, DWORD, DWORD *);

static int from(u32 at, void *to, u32 n)
{
  DWORD got = 0;
  return at >= 0x10000 && at < 0x80000000u - n && get(process, (const void *)(size_t)at, to, n, &got) && got == n;
}
static int into(u32 at, const void *p, u32 n) { DWORD put = 0; return set(process, (void *)(size_t)at, p, n, &put) && put == n; }
static u32 word(u32 at) { u32 v = 0; return !(at & 3) && from(at, &v, 4) ? v : 0; }

/* DIMManager's code, page by page. The unit loads a page when it is needed, so one may be missing now and be there later: what has been read is kept, as a
 * running program's code does not change. The header of the file is not looked at, as the unit does not keep it in a program's memory (seen in a car). */
static u8 *copy;
static u8 have[PAGES];
static int code_missing(void)
{
  int missing = 0;
  for (u32 k = 0; k < PAGES; k++) {
    u32 at = k * PAGE, n = CODE_SIZE - at < PAGE ? CODE_SIZE - at : PAGE;
    if (!have[k]) have[k] = (u8)from(CODE + at, copy + at, n);
    missing += !have[k];
  }
  return missing;
}
static u32 code_sum(void)
{
  u32 s = 0xFFFFFFFFu;
  for (u32 i = 0; i < CODE_SIZE; i++) { s ^= copy[i]; for (int k = 0; k < 8; k++) s = s & 1 ? s >> 1 ^ 0xEDB88320u : s >> 1; }
  return ~s;
}
static void give_up(void) { if (process) CloseHandle(process); process = 0; if (copy) ihu_free(copy); copy = 0; }

static int tried, known;
int hudm_never(void) { return tried && !known && !process; }
int hudm_open(void)
{
  static u32 last;
  if (known || (tried && !process)) return known;
  if (tried && GetTickCount() - last < 3000) return 0;
  if (!tried++) {
    u32 id = car_process_id("DIMManager.exe");
    HANDLE core = dll_load("coredll.dll");
    HANDLE (*open)(DWORD, BOOL, DWORD) = dll_function(core, "OpenProcess");
    get = dll_function(core, "ReadProcessMemory"); set = dll_function(core, "WriteProcessMemory");
    if (!id || !open || !get || !set) { LOG("[hud] DIMManager's pictures cannot be looked at (%d %d %d %d)", id != 0, open != 0, get != 0, set != 0); return 0; }
    process = open(0x1F0FFF /* PROCESS_ALL_ACCESS */, 0, id);
    if (!process) { LOG("[hud] DIMManager's pictures cannot be looked at, error %u", GetLastError()); return 0; }
    copy = ihu_alloc(CODE_SIZE);
    if (!copy) { LOG("[hud] no memory to look through DIMManager"); give_up(); return 0; }
  }
  u32 began = last = GetTickCount();
  int missing = code_missing();
  if (missing) {
    DWORD e = GetLastError();
    u32 data = word(DATA);
    if (tried == 1 || tried > TRIES) LOG("[hud] DIMManager's code: %d of %d parts cannot be read, error %u; its data %x, its pictures %x%s", missing, PAGES, e, data, data ? word(data + PICTURES) : 0, tried > TRIES ? ": nothing is shown" : "");
    if (tried++ > TRIES) give_up();
    return 0;
  }
  u32 sum = code_sum();
  known = sum == CODE_SUM;
  LOG("[hud] DIMManager's code: %x, looked through in %u ms%s", sum, GetTickCount() - began, known ? "" : ": not the one that is known, nothing is shown");
  if (known) { ihu_free(copy); copy = 0; } else give_up();
  return known;
}

static int is_png(u32 at, hud_place *p)                /* how long the file is, from part to part up to its end */
{
  u8 head[33];
  if (!from(at, head, sizeof head) || !png_size(head, sizeof head, &p->w, &p->h, &p->kind)) return 0;
  p->at = at;
  for (u32 o = 8, i = 0; i < 64 && o < 0x60000; i++) {
    u8 b[8];
    if (!from(at + o, b, 8)) return 0;
    u32 n = (u32)b[0] << 24 | (u32)b[1] << 16 | (u32)b[2] << 8 | b[3];
    if (n > 0x60000) return 0;
    o += n + 12;
    if (b[4] == 'I' && b[5] == 'E' && b[6] == 'N' && b[7] == 'D') { p->size = o; return n == 0; }
  }
  return 0;
}

int hudm_drawn(u32 number, hud_place *hud)
{
  static u32 t[TABLE_WORDS];
  static int said;
  hud_place p, found[8];
  int where[8], n = 0, i = 0;
  u32 data = word(DATA), keeper = data ? word(data + PICTURES) : 0;
  if (!keeper || !from(keeper, t, sizeof t)) { if (!said++) LOG("[hud] DIMManager's table of pictures cannot be read (%x, %x)", data, keeper); return -1; }
  while (i < TABLE_WORDS - NEAR_BY && (t[i] != number || t[i + 1] != 1)) i++;
  if (i == TABLE_WORDS - NEAR_BY) return 0;
  for (int k = 2; k < NEAR_BY && n < 8; k++) if (is_png(t[i + k], &p)) { found[n] = p; where[n++] = k; }
  if (!n) return 0;
  /* one after the other by their kinds: 1 and 7 the driver display's arrows, 10 the head-up display's; 6 and 12 the lanes on the two */
  int first = where[0], small = -1, arrow = -1;
  for (int k = 0; k < n; k++) { if (where[k] == first + 6) small = k; if (where[k] == first + 9) arrow = k; }
  if (small < 0 || arrow < 0) {
    if (n >= 3 && said < 3) { said++; LOG("[hud] DIMManager's pictures are not where they were expected: %d, at %d %d %d", n, where[0], where[1], where[2]); }
    return n >= 3 ? -1 : 0;
  }
  static u32 told, told_size;
  if (told < 20 && found[arrow].size != told_size) {
    told++; told_size = found[arrow].size;
    for (int k = 0; k < n; k++) LOG("[hud] picture %u, kind %d: %ux%u, %x, %u bytes", number, where[k] - first + 1, found[k].w, found[k].h, found[k].kind, found[k].size);
  }
  *hud = found[arrow];
  return 1;
}

int hudm_lay(u32 number, const hud_place *hud, const u8 *file, u32 size)
{
  static u8 was[MOST], now[MOST];
  hud_place again = *hud;
  if (!size || size > hud->size || hud->size > MOST) return 0;
  if (hudm_drawn(number, &again) != 1 || memcmp(&again, hud, sizeof again) || !from(hud->at, was, hud->size)) { LOG("[hud] the picture has moved: it is left as it is"); return 0; }
  memset(now, 0, hud->size); memcpy(now, file, size);  /* nothing of the car's file is left behind the end of ours */
  int ok = into(hud->at, now, hud->size);
  DWORD e = ok ? 0 : GetLastError();
  if (ok && from(hud->at, now, hud->size) && !memcmp(now, file, size)) return 1;
  int back = into(hud->at, was, hud->size);
  LOGE("[hud] our picture was not kept, error %u; the car's own is %s", e, back ? "back" : "NOT back");
  return 0;
}
