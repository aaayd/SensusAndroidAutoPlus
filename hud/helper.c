/* helper.c - AAProdigyHud.dll, which runs inside the car's DIMManager.exe and shows the next turn on the head-up display and in the driver display.
 *
 * There is no way to the head-up display from outside: IPILib and QtVictoriaIF know nothing of it. The car's own navigation has its signs
 * drawn by DIMManager.exe, which the car's HMI asks for it over a queue that has room for one caller only. So src/hud.c has DIMManager load
 * this file, and here the same three functions are called that the HMI's requests end in: draw a sign, show an area, forget a route. That
 * was found out by the OpenIHU project, where it ran in a car with an IHU 3.2. This is written anew after what was read out of
 * DIMManager.exe, for the 3.2 and for the 3.0, where it has not run yet.
 *
 * A mistake in here ends the driver display, so:
 *  - nothing is touched unless DIMManager's whole code is, to the last byte, one of the two that were read (their sums are below);
 *  - the car's functions are called on DIMManager's own thread for such things, by an event as its other parts send them, never from ours;
 *  - what is handed over is made, given and taken down within one such event, as the car's own handler does it: the car copies it;
 *  - a fault in there is caught (on_fault), and after one nothing more is done but to take away what is shown;
 *  - if the app is gone without a word, what is shown is taken away after three seconds.
 * The file stays loaded until the unit restarts: it cannot be known when the car's threads have left it. Then it only waits. */
#include "wire.h"
#include "../ihu/thread.h"

int guarded(u32 *slot, void (*fn)(void *), void *arg);
void guarded_back(void);

typedef struct {
  u32 stamp, code_size, code_sum;                      /* of the file's header; how long its code is, from 0x11000, and the CRC-32 of that */
  u32 service, data, window_table, handler_table;      /* where the two objects are kept; what the objects of the way to the event thread begin with */
  u32 draw, area, forget, connected, find, read;
  u32 pictures, queue;                                 /* where the data's object has the one that keeps the drawn signs, and the list of those to be drawn */
  u32 make[5], drop[5], make_head, make_items, drop_items;     /* sign, pictures, road, exit, lanes */
  u32 bool_at, int_at, string_at, set_string, event_make, event_post;      /* the program's slots for these of other libraries */
} program;
static const program programs[2] = {
  { 0x60F0631F, 0x82D70, 0x6B0DACAB, 0x165244, 0x165724, 0x96864, 0x94B2C, 0x160B8, 0x15E1C, 0x16128, 0x23754, 0x37E28, 0x3804C, 0x90, 0x94,    /* an IHU 3.2 */
    { 0x1C3E4, 0x1CEC8, 0x1D230, 0x1DB40, 0x1E120 }, { 0x16ADC, 0x16BD8, 0x16CD8, 0x16E38, 0x16F38 }, 0x1A8E0, 0x1AAD8, 0x166E8,
    0xBD0D4, 0xBD0DC, 0xBD0E4, 0xBD12C, 0xBD45C, 0xBD470 },
  { 0x5D6FEC01, 0x7FE48, 0xA3A0A4D4, 0x160A4C, 0x160F2C, 0x9395C, 0x91B6C, 0x15C4C, 0x159B0, 0x15CBC, 0x23044, 0x34EC4, 0x350E8, 0x8C, 0x90,    /* an IHU 3.0 */
    { 0x1BF88, 0x1CA6C, 0x1CDD4, 0x1D6E4, 0x1DCC4 }, { 0x16670, 0x1676C, 0x1686C, 0x169CC, 0x16ACC }, 0x1A484, 0x1A67C, 0x1627C,
    0xB90D4, 0xB90DC, 0xB90E4, 0xB912C, 0xB944C, 0xB9460 },
};
#define ROUTE (-2147483647)                            /* the number of our route; the car's own are positive */
#define W(a) (*(volatile u32 *)(size_t)(a))
#define CALL(type, a) ((type)(size_t)(a))              /* the car's functions are ARM code, at even addresses */

static const program *car;
static hud_share *share;
static hud_turn now;                                   /* what the app wants; written only while no event is on its way */
static int want;

static hud_trace trace = { HUD_TRACE_A, HUD_TRACE_B, HUD_HELPER, 0, 0, 0, 0, 0 };
static void step(u32 n) { trace.step = n; if (share) share->step = n; }

int ihu_main(void) { return 0; }                       /* for crt0.c, which is in here for memcpy */

/* ---- faults ---- */
static u32 slots[2];                                   /* the stack at the beginning of what is guarded: on our thread, on the car's */
static LONG on_fault(void **info)
{
  if (!info || !info[0] || !info[1]) return 0;
  const DWORD *r = info[0];                            /* EXCEPTION_RECORD */
  DWORD *c = info[1];                                  /* CONTEXT: flags, r0 to r12, sp, lr, pc, psr */
  if (r[1] & 0x66u || (r[0] != 0x80000002u && (r[0] & 0xFFFF0000u) != 0xC0000000u) || r[0] == 0xC0000027u || r[0] == 0xC0000029u) return 0;     /* only what the processor stopped at: no unwinding, and no C++ exception, which the car's code catches itself */
  for (int i = 0; i < 2; i++) {
    u32 sp = slots[i];
    if (!sp || c[14] > sp || sp - c[14] > 0x10000) continue;      /* another thread's, and none of our business */
    if (!share->fault) { share->fault_at = c[16]; share->fault = r[0]; }
    c[1] = 1; c[5] = (u32)(size_t)&slots[i]; c[14] = sp;
    c[16] = (u32)(size_t)guarded_back & ~1u;
    c[17] = (c[17] & ~0x0600FC00u) | 0x20u;            /* Thumb, in the middle of no IT block */
    return -1;                                         /* EXCEPTION_CONTINUE_EXECUTION */
  }
  return 0;
}

/* ---- is it the program that was read ---- */
static u32 sum_of(const u8 *p, u32 n)
{
  static u32 table[256];
  if (!table[1]) for (u32 i = 0; i < 256; i++) { u32 v = i; for (int k = 0; k < 8; k++) v = v & 1 ? v >> 1 ^ 0xEDB88320u : v >> 1; table[i] = v; }
  u32 s = 0xFFFFFFFFu;
  while (n--) s = s >> 8 ^ table[(s ^ *p++) & 255];
  return ~s;
}

static void look(void *unused)
{
  static wchar_t path[260];
  static const wchar_t name[] = L"dimmanager.exe";
  (void)unused;
  int n = (int)GetModuleFileNameW(0, path, 260), m = (int)(sizeof name / sizeof *name) - 1;
  share->why = WHY_PROGRAM;
  if (n < m || n >= 260) return;
  for (int i = 0; i < m; i++) if ((path[n - m + i] | 32) != name[i]) return;      /* "." is 0x2E, which has that bit */
  u32 pe = W(0x1003C);
  if ((W(0x10000) & 0xFFFF) != 0x5A4D || pe > 0x800 || pe & 3 || W(0x10000 + pe) != 0x4550) return;
  for (int i = 0; i < 2 && !car; i++) if (W(0x10000 + pe + 8) == programs[i].stamp) car = &programs[i];
  if (!car) return;
  share->why = WHY_CODE;
  if (sum_of((const u8 *)0x11000, car->code_size) != car->code_sum) { car = 0; return; }
  share->why = WHY_IMPORTS;
  if (!W(car->bool_at) || !W(car->int_at) || !W(car->string_at) || !W(car->set_string) || !W(car->event_make) || !W(car->event_post)) { car = 0; return; }
  share->why = WHY_NOTHING;
}

/* DIMManager's window, whose events run on the thread that does all of this for the car as well; 0: not made yet, or no more */
static u32 handler;
static void find_handler(void *unused)
{
  (void)unused;
  handler = 0;
  u32 service = W(car->service), window, h;
  if (!service || service & 3) return;
  window = W(service + 48);
  if (!window || window & 3 || W(window) != car->window_table) return;
  h = W(window + 4);
  if (!h || h & 3 || W(h) != car->handler_table || !W(h + 444)) return;
  handler = h;
}

/* ---- what is handed over ---- */
static u32 sign[40], images[40], road[40], leave[40], lanes[40], head[8], items[40];
static void ints(u32 *o, int at, int n, int first, int others)
{
  int *(*at_int)(void *, int) = CALL(int *(*)(void *, int), W(car->int_at));
  for (int i = 0; i < n; i++) *at_int((void *)(size_t)o[at], i) = i ? others : first;
}
static void set_int(u32 *o, int at, int i, int v) { *CALL(int *(*)(void *, int), W(car->int_at))((void *)(size_t)o[at], i) = v; }
static void set_bool(u32 *o, int at, int i, int v) { *CALL(u8 *(*)(void *, int), W(car->bool_at))((void *)(size_t)o[at], i) = v != 0; }
static void bools(u32 *o, int at) { for (int i = 0; i < 16; i++) set_bool(o, at, i, 0); }
static void set_text(void *string, const wchar_t *t) { CALL(void *(*)(void *, const wchar_t *), W(car->set_string))(string, t); }
static void set_byte(u32 *o, int at, int v) { ((u8 *)o)[at] = (u8)v; }

/* Which pictures there are of a sign: 1 the driver display's large arrow, 7 its small one, 10 the head-up display's; 4 or 6 the lanes on the one, 9 or 12 on the other */
typedef struct { u32 cross; int dim_lanes, hud_lanes; hud_turn of; u32 at, ours; } drawn;      /* ours: which picture of ours is in the place of its arrow on the head-up display, 0: the car's own */
static drawn cur, next;                                /* the one on the displays, and the one that is being drawn */
static u32 cross = 0x40000000, waiting;                /* the number of the last sign: they only grow. How many were drawn and never shown */

static void ask_to_draw(int hud_kind, int dim)
{
  static const wchar_t none[] = L"";
  u32 *const all[5] = { sign, images, road, leave, lanes };
  hud_turn *t = &next.of;
  for (int i = 0; i < 5; i++) { memset(all[i], 0, sizeof sign); CALL(void *(*)(void *), car->make[i])(all[i]); }
  sign[1] = 3;
  ints(sign, 2, 16, 1, 0); set_int(sign, 2, 1, 7); set_int(sign, 2, 2, 10);
  ints(sign, 3, 16, 0, 0); ints(sign, 4, 16, 0, 0);
  ints(sign, 5, 16, 1, 0); set_int(sign, 5, 1, 1); set_int(sign, 5, 2, 1);
  sign[6] = next.cross; sign[7] = (u32)ROUTE; sign[8] = (u32)-1; sign[9] = (u32)t->symbol; sign[10] = 0; sign[11] = (u32)t->route; sign[12] = 0;
  set_byte(sign, 52, t->keep_left); set_byte(sign, 53, 0);
  sign[14] = (u32)t->direction; sign[15] = (u32)t->link; sign[16] = (u32)t->plot; sign[17] = (u32)-1; sign[18] = 0; sign[19] = 0; sign[20] = 15; sign[21] = 19;

  images[1] = 0; ints(images, 2, 16, 0, 0); bools(images, 3); bools(images, 4); bools(images, 5);

  ints(road, 1, 16, 5, 0); ints(road, 2, 16, 1, 0); road[3] = 0x7FFFFFFF; ints(road, 4, 6, 255, 255);      /* no number of a road, no number of an exit */
  road[5] = road[6] = road[7] = 255; set_text(&road[8], none); road[10] = road[11] = 32767; road[12] = (u32)-1; road[13] = 0x7FFFFFFF;
  ints(road, 14, 6, 255, 255); road[15] = 0x7FFFFFFF; ints(road, 16, 6, 255, 255); set_byte(road, 68, 0); set_byte(road, 69, 0);
  ints(leave, 1, 16, 5, 0); ints(leave, 2, 16, 1, 0); leave[3] = 0; ints(leave, 4, 6, 0, 0); set_text(&leave[5], none); for (int i = 7; i < 12; i++) leave[i] = 0;

  ints(lanes, 1, 16, 385, 0); ints(lanes, 2, 16, 1, 0); for (int i = 3; i < 8; i++) lanes[i] = 0;
  ints(lanes, 8, 16, 0, 0); ints(lanes, 9, 16, 0, 0); bools(lanes, 10); bools(lanes, 11); set_byte(lanes, 48, 0);
  if (next.dim_lanes) {
    int n = t->lanes > 8 ? 8 : t->lanes;               /* where the car's own HMI has them put, with nothing beside them */
    images[1] = 2;
    set_int(images, 2, 0, next.dim_lanes); set_bool(images, 5, 0, 1); set_int(images, 2, 1, next.hud_lanes); set_bool(images, 5, 1, 1);
    set_int(lanes, 1, 0, (dim == 1 ? 252 : 378) - 30 * n); set_int(lanes, 2, 0, dim == 1 ? 46 : 1);
    set_int(lanes, 1, 1, (hud_kind == 4 ? 17 : 12) * (8 - n)); set_int(lanes, 2, 1, 0);
    lanes[3] = (u32)t->lanes; set_byte(lanes, 48, t->lanes_left);
    for (int i = 0; i < t->lanes; i++) { set_int(lanes, 8, i, t->open[i]); set_int(lanes, 9, i, t->take[i]); set_bool(lanes, 10, i, t->best[i]); }
  }
  CALL(int (*)(void *, void *, void *, void *, void *, int), car->draw)(sign, images, road, leave, lanes, 0);
  for (int i = 4; i >= 0; i--) CALL(void (*)(void *), car->drop[i])(all[i]);
}

/* the ten places: 0 to 2 the driver display's lines, 3 its large arrow, 4 its lanes, 5 its small arrow, 7 the head-up display's line, 8 its arrow, 9 its lanes */
enum { MAIN = 1, SMALL = 2, DIM_LANES = 4, HUD_LANES_TOO = 8 };
static int show(const drawn *d, int have, int dim)      /* d 0 or have without MAIN: only the words; have -1: everything is taken away. 1: it is on its way */
{
  static const u8 size[8] = { 4, 4, 16, 0, 0, 0, 0, 16 };
  int away = have < 0, picture = !away && d && have & MAIN;
  if (!picture) have = 0;
  memset(head, 0, sizeof head); memset(items, 0, sizeof items);
  CALL(void *(*)(void *), car->make_head)(head); CALL(void *(*)(void *), car->make_items)(items);
  head[1] = away ? 0 : have & DIM_LANES && dim == 1 ? 2 : 1; head[2] = 1; head[3] = 10;
  for (int i = 0; i < 16; i++) {
    int in = i < 10, kind = i < 3 || i == 7;           /* a line of words */
    if (picture) kind = kind ? 1 : i == 3 ? 32 + 1 : i == 8 ? 32 + 10 : i == 5 && have & SMALL ? 32 + 7 : i == 4 && have & DIM_LANES ? 32 + d->dim_lanes : i == 9 && have & HUD_LANES_TOO ? 32 + d->hud_lanes : 0;
    set_int(items, 1, i, in ? i + 1 : 0);
    set_int(items, 2, i, kind);
    set_int(items, 3, i, in && i >= 3);
    set_int(items, 4, i, in);
    set_int(items, 5, i, 0);
    set_int(items, 6, i, away || i > 7 ? 0 : size[i]);
    set_text(CALL(void *(*)(void *, int), W(car->string_at))((void *)(size_t)items[7], i), away ? L"" : i == 0 ? now.label : i == 1 ? now.far : i == 2 ? now.road : i == 7 ? now.line : L"");
  }
  items[8] = picture ? (u32)ROUTE : (u32)-1; items[9] = picture ? d->cross : (u32)-1;
  items[10] = away ? 0 : (u32)-1; items[11] = 0; set_byte(items, 48, picture);
  int ok = CALL(int (*)(void *, void *), car->area)(head, items) == 1;
  CALL(void (*)(void *), car->drop_items)(items);
  return ok;
}

/* ---- the event: all of this on the car's thread ---- */
static u32 length_of(const drawn *d, u32 keeper, int kind)      /* of a picture, 0: not there (yet) */
{
  u32 n = 0;
  int table = d->cross ? CALL(int (*)(void *, int, int), car->find)((void *)(size_t)keeper, ROUTE, (int)d->cross) : -1;
  if (table < 0) return 0;
  const u8 *p = CALL(const u8 *(*)(void *, int, int, int, u32 *), car->read)((void *)(size_t)keeper, table, kind, 0, &n);
  return p && n >= 8 && n < 0x60000 && p[0] == 0x89 && p[1] == 'P' && p[2] == 'N' && p[3] == 'G' ? n : 0;
}
static int have_of(const drawn *d, u32 keeper)         /* What there is of it. The message to the display has room for 0x64000 bytes: what does not fit is left out, the least first */
{
  u32 a = length_of(d, keeper, 1), h = length_of(d, keeper, 10), all = a + h + 4096, n;
  if (!a || !h || all >= 0x64000) return 0;
  int have = MAIN;
  if ((n = length_of(d, keeper, 7)) && all + n < 0x64000) { have |= SMALL; all += n; }
  if (d->hud_lanes && (n = length_of(d, keeper, d->hud_lanes)) && all + n < 0x64000) { have |= HUD_LANES_TOO; all += n; }
  if (d->dim_lanes && (n = length_of(d, keeper, d->dim_lanes)) && all + n < 0x64000) have |= DIM_LANES;
  return have;
}

/* ---- a picture of our own. The car sends its arrow to the display as a PNG file, and between its drawing and its sending it lies in DIMManager's
 * memory. There ours is laid over it, never larger than what it covers, on the thread that sends it. So the display gets what it always gets. ---- */
static hud_picture *pictures;                          /* shared with the app */
static struct { u32 seq, w, h, size; u8 file[HUD_PICTURE_MOST]; } own;      /* as the app wrote it; changed only while no event is on its way */

static const u8 *file_of(const drawn *d, u32 keeper, int kind, u32 *n)
{
  int table = CALL(int (*)(void *, int, int), car->find)((void *)(size_t)keeper, ROUTE, (int)d->cross);
  *n = 0;
  return table < 0 ? 0 : CALL(const u8 *(*)(void *, int, int, int, u32 *), car->read)((void *)(size_t)keeper, table, kind, 0, n);
}
static void measure(int which, const u8 *p, u32 n)
{
  if (!p || n < 33) return;
  share->place[which][1] = (u32)p[16] << 24 | (u32)p[17] << 16 | (u32)p[18] << 8 | p[19]; share->place[which][2] = (u32)p[20] << 24 | (u32)p[21] << 16 | (u32)p[22] << 8 | p[23];
  share->place[which][3] = (u32)p[24] << 8 | p[25]; share->place[which][0] = n;
}
static int lay_over(drawn *d, u32 keeper, int have)    /* 1: another picture is there than before */
{
  u32 n;
  const u8 *p;
  if (d->ours == own.seq && own.size) return 0;
  if (have & HUD_LANES_TOO) { p = file_of(d, keeper, d->hud_lanes, &n); measure(1, p, n); }
  p = file_of(d, keeper, 10, &n);                      /* have_of has seen that it is a PNG file */
  if (!p) return 0;
  if (!d->ours) measure(0, p, n);
  if (!own.size) return 0;
  if (own.w != share->place[0][1] || own.h != share->place[0][2]) { share->put = HUD_PUT_OTHER_SIZE; return 0; }
  if (own.size > n) { share->put = HUD_PUT_LARGE; return 0; }
  memcpy((void *)(size_t)p, own.file, own.size);
  memset((void *)(size_t)(p + own.size), 0, n - own.size);      /* behind the file's end */
  p = file_of(d, keeper, 10, &n);
  share->put = p && n >= own.size && !memcmp(p, own.file, own.size) ? HUD_PUT_THERE : HUD_PUT_LOST;
  d->ours = own.seq;
  return 1;
}
static void take_picture(void)
{
  if (!pictures) return;
  u32 a = __atomic_load_n(&pictures->seq, __ATOMIC_ACQUIRE);
  if (a & 1 || a == own.seq) return;
  u32 size = pictures->size;
  own.size = 0;                                        /* none until it is known to be whole */
  if (size > HUD_PICTURE_MOST) size = 0;
  memcpy(own.file, pictures->file, size);
  own.w = pictures->w; own.h = pictures->h;
  __atomic_thread_fence(__ATOMIC_ACQUIRE);
  if (__atomic_load_n(&pictures->seq, __ATOMIC_RELAXED) != a) return;      /* the next time */
  own.seq = a; own.size = size;
}

#define HOLD 1500                                      /* so long the last arrow stays, with its own words, while the next one is being drawn */
static u32 hold_at;                                    /* since when it is held, 0: it is not */
static u32 asked, sent_at, lost_signs;                 /* the turn that was given to be drawn; when something was shown last */
static int sent, sent_have, clearing;
static u32 idle_at;                                    /* the display could not be told anything: when that was */
static hud_turn said;                                  /* the words that are shown */

static int same_arrow(const hud_turn *a, const hud_turn *b) { return a->arrow && b->arrow && a->symbol == b->symbol && a->direction == b->direction && a->keep_left == b->keep_left && a->link == b->link && a->plot == b->plot && a->route == b->route; }
static int same_words(const hud_turn *a, const hud_turn *b) { return !memcmp(a->label, b->label, sizeof a->label) && !memcmp(a->far, b->far, sizeof a->far) && !memcmp(a->road, b->road, sizeof a->road) && !memcmp(a->line, b->line, sizeof a->line); }

static void work(void *unused)
{
  (void)unused;
  u32 data = W(car->data);
  idle_at = GetTickCount() | 1;
  if (!data || data & 3) return;
  u32 state = W(data + 52), keeper = W(data + car->pictures), queue = W(data + car->queue), t = GetTickCount();
  if (!state || !keeper || !queue || CALL(int (*)(void *), car->connected)((void *)(size_t)state) != 1) return;      /* the display is not awake */
  int hud = (int)W(state + 200), dim = (int)W(state + 196);
  share->hud = (u32)hud; share->dim = (u32)dim;
  if (!want) {
    if (sent && !show(0, -1, dim)) return;             /* again with the next event */
    if (sent || waiting) CALL(int (*)(int), car->forget)(ROUTE);
    sent = sent_have = 0; asked = waiting = lost_signs = hold_at = 0; cur.cross = next.cross = 0; share->shown = 0;
    return;
  }
  if (hud != 2 && hud != 4 && hud != 5) return;        /* DIMManager knows of no head-up display */
  idle_at = 0;
  if (asked && now.turn != asked) lost_signs = 0;
  if (cur.cross && cur.ours && !own.size) cur.cross = asked = 0;    /* the car's own arrow again: it has to be drawn anew */
  if (now.turn != asked) {                             /* another sign. The one that is shown stays, without its lanes, if it is the same arrow. Another arrow stays as it is, with the words that belong to it, until the next one is there */
    if (!cur.cross || same_arrow(&cur.of, &now)) hold_at = 0;
    else if (!now.arrow || waiting >= 16) cur.cross = hold_at = 0;
    else if (!hold_at) hold_at = t ? t : 1;
    cur.dim_lanes = cur.hud_lanes = 0;
    next.cross = 0;
    u32 from = W(queue + 128), to = W(queue + 132), room = W(queue + 136);
    int fits = room >= 2 && room <= 128 && from < room && to < room && (to + room - from) % room < room - 1 && !W(state + 236);
    if (!now.arrow || waiting >= 16 || cross >= 0x7FFFFFF0) asked = now.turn;      /* words only. The car keeps 20 signs: some are left to its own navigation */
    else if (fits) {
      memcpy(&next.of, &now, sizeof now);
      next.cross = ++cross; next.at = t; next.dim_lanes = next.hud_lanes = 0; next.ours = 0;
      if (now.lanes > 0 && now.lanes <= HUD_LANES && (dim == 1 || dim == 2)) { next.dim_lanes = dim == 1 ? 4 : 6; next.hud_lanes = hud == 4 ? 12 : 9; }
      ask_to_draw(hud, dim);
      waiting++; asked = now.turn; share->pictures++;
    }
  }
  int other = !sent || !same_words(&said, &now), have = 0;
  if (next.cross && (have = have_of(&next, keeper)) & MAIN) { memcpy(&cur, &next, sizeof cur); next.cross = 0; hold_at = 0; }
  if (hold_at) {
    if (cur.cross && sent && t - hold_at < HOLD) return;
    cur.cross = hold_at = 0;                           /* it takes too long: the words alone */
  }
  if (cur.cross) {
    have = have_of(&cur, keeper);
    if (!(have & MAIN)) {                              /* the car has dropped it: once more, a few times */
      cur.cross = 0; have = 0;
      if (!next.cross && lost_signs < 3) { lost_signs++; asked = 0; }
    }
  } else have = 0;
  if (have & MAIN && lay_over(&cur, keeper, have)) other = 1;
  if (!other && have == sent_have && t - sent_at < 2000) return;
  sent = 1;                                            /* before the call: it is to be taken away also if something goes wrong in it */
  if (!show(cur.cross ? &cur : 0, have, dim)) return;
  memcpy(&said, &now, sizeof now); sent_at = t; sent_have = have; share->areas++; share->shown = have & MAIN ? 2 : 1;
  if (have & MAIN) waiting = next.cross != 0;          /* with a sign that is shown the car forgets those before it */
}
static void clear_only(void *unused)                   /* after a fault: one call, with nothing that is not needed for it */
{
  (void)unused;
  u32 data = W(car->data), state = data ? W(data + 52) : 0;
  if (state) show(0, -1, (int)W(state + 196));
}

/* An event of the car's kind: what it begins with, and of its functions the first two are ours. One at a time. */
static u32 event[8], event_calls[9], events_lost;
static volatile int on_way, ran, proven;               /* proven: the first one, which did nothing, came to the right place */
static void *event_end(u32 *e, u32 flags)
{
  (void)flags;                                         /* the memory is ours, and stays */
  if (!ran) events_lost++;
  __atomic_store_n(&on_way, 0, __ATOMIC_RELEASE);
  return e;
}
static void event_run(u32 *e, u32 to)
{
  (void)e;
  ran = 1;
  if (to != handler) { events_lost++; return; }
  if (!proven) { proven = 1; return; }
  if (clearing) { guarded(&slots[1], clear_only, 0); clearing = 2; share->shown = 0; return; }
  if (!guarded(&slots[1], work, 0)) return;
  clearing = 1;
}
static void post(void *unused)
{
  (void)unused;
  CALL(void (*)(u32 *, long), W(car->event_make))(event, 0);
  memcpy(event_calls, (const void *)(size_t)event[0], sizeof event_calls);
  event_calls[0] = (u32)(size_t)event_end; event_calls[1] = (u32)(size_t)event_run;
  event[0] = (u32)(size_t)event_calls;
  CALL(void (*)(u32, u32 *), W(car->event_post))(handler, event);      /* it is the car's from here on, also if it cannot be queued */
}

/* ---- our thread ---- */
static void take(hud_turn *to)                         /* as the app wrote it; if it is just writing, the next time */
{
  static hud_turn t;
  u32 a = __atomic_load_n(&share->seq, __ATOMIC_ACQUIRE);
  if (a & 1) return;
  memcpy(&t, &share->turn, sizeof t);
  __atomic_thread_fence(__ATOMIC_ACQUIRE);
  if (__atomic_load_n(&share->seq, __ATOMIC_RELAXED) != a) return;
  t.label[31] = t.far[31] = t.road[63] = t.line[127] = 0;
  memcpy(to, &t, sizeof t);
}

static DWORD stay(void *unused)
{
  static wchar_t me[260];
  static HANDLE module;
  (void)unused;
  step(HUD_STEP_THREAD_RUNS);
  if (GetModuleFileNameW(ihu_instance, me, 260)) module = LoadLibraryW(me);      /* whatever becomes of the app: this stays loaded */
  if (module) step(HUD_STEP_STAYS); else trace.error = GetLastError();
  HANDLE core = LoadLibraryW(L"coredll.dll"), map = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, 4 /* PAGE_READWRITE */, 0, HUD_SHARE_SIZE, HUD_SHARE);
  void *(*net)(DWORD, void *) = core ? GetProcAddressW(core, L"AddVectoredExceptionHandler") : 0;
  hud_share *seen = map ? MapViewOfFile(map, 6 /* read and write */, 0, 0, 0) : 0;
  if (!seen) trace.error = GetLastError();
  else {
    trace.magic = seen->magic;
    if (module) trace.step = HUD_STEP_MEMORY;
    if (seen->magic == HUD_MAGIC && seen->helper == HUD_HELPER) { share = seen; share->step = trace.step; }
  }
  if (!module || !share || share->magic != HUD_MAGIC || share->helper != HUD_HELPER) return 0;      /* nobody of ours has asked for it */
  step(HUD_STEP_OURS);
  HANDLE of = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, 4, 0, sizeof(hud_picture), HUD_PICTURE_SHARE);
  pictures = of ? MapViewOfFile(of, 6, 0, 0, 0) : 0;   /* without it there is the car's arrow */
  share->state = HUD_LOOKING;
  if (!net || !net(1, (void *)on_fault)) { share->why = WHY_NO_NET; share->state = HUD_REFUSED; return 0; }
  step(HUD_STEP_NET);
  if (guarded(&slots[0], look, 0)) car = 0;
  if (!car) { share->state = share->fault ? HUD_FAULT : HUD_REFUSED; return 0; }

  step(HUD_STEP_KNOWN);
  u32 app = 0, heard = GetTickCount() - 10000, no_handler = 0;
  for (;;) {
    int quick = want && (next.cross ? GetTickCount() - next.at < 10000 : now.turn != asked);      /* a sign is being drawn. After ten seconds it is only looked for with the words */
    Sleep(quick ? 100 : 200);
    if (trace.step != HUD_STEP_ROUND) step(HUD_STEP_ROUND);
    __atomic_store_n(&share->beat, share->beat + 1, __ATOMIC_RELEASE);
    u32 t = GetTickCount(), a = share->app_beat;
    if (a != app) { app = a; heard = t; }
    if (share->fault) share->state = HUD_FAULT;
    else if (events_lost > 5) { share->why = WHY_LOST; share->state = HUD_REFUSED; }
    if (__atomic_load_n(&on_way, __ATOMIC_ACQUIRE)) continue;
    if (share->state >= HUD_REFUSED && clearing != 1) continue;
    if (proven && share->state == HUD_LOOKING) share->state = HUD_READY;
    if (proven) {
      take(&now); take_picture();
      want = now.active && t - heard < 3000;
      if (!want && !sent && !waiting && !clearing) continue;       /* nothing to do: DIMManager is left in peace */
      if (want && idle_at && t - idle_at < 1000) continue;         /* the display was asleep a moment ago */
      if (want && !clearing && !quick && sent && same_words(&said, &now) && t - sent_at < 2000 && (sent_have || !cur.cross)) continue;
    }
    if (guarded(&slots[0], find_handler, 0)) continue;
    if (!handler) { if (!sent && !proven && ++no_handler > 100) { share->why = WHY_OBJECTS; share->state = HUD_REFUSED; } continue; }
    ran = 0; __atomic_store_n(&on_way, 1, __ATOMIC_RELEASE);
    if (guarded(&slots[0], post, 0)) events_lost = 6;      /* on_way stays: whose the event is now is not known */
  }
}

int hud_entry(HINSTANCE module, DWORD reason, void *reserved)      /* DllMain, under the loader's lock: only a thread is begun */
{
  (void)reserved;
  trace.calls++; trace.reason = reason;
  if (reason != 1) return 1;
  trace.step = HUD_STEP_ENTERED;
  ihu_instance = module;
  CreateEventW(0, 1, 0, HUD_ENTERED);                  /* kept: only that it is there counts */
  HANDLE th = ihu_thread(0x10000, stay, 0, 0x10000 /* STACK_SIZE_PARAM_IS_A_RESERVATION */, 0);
  if (!th) { trace.error = GetLastError(); return 0; }
  if (trace.step == HUD_STEP_ENTERED) trace.step = HUD_STEP_THREAD_MADE;      /* it may be further already */
  CloseHandle(th);
  return 1;
}
