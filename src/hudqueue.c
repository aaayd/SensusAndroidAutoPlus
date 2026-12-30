/* hudqueue.c - the next turn for the head-up display, given to the car's DIMManager.exe the way the car's own HMI gives it: over the queue in named
 * memory on which DIMManager takes calls. Nothing of ours runs inside DIMManager.
 *
 * All that is known of the queue and of the messages was found out by Elliot Nash with an IHU 3.2, and driven there: sensus-hud-research (MIT) and the
 * branch feat/hud of the fork of this app (GPL 3.0), see THIRD-PARTY.md. The two messages below are from there; what is shown when is from hud.c.
 *
 * A picture is asked for under a number (GUIDE), and the car draws it within half a second or so, unseen and without a word. A frame of texts (AREA)
 * that names this number shows it; naming one that is not drawn yet takes the whole guidance off the display for a moment. So a new arrow gets a number
 * of its own, always a higher one, the last frame stays until the new picture has had time, and only then, and not in the same moment, the old
 * picture is dropped. What is shown stays until something else comes: if this app ends without a word, too. A mark on the disk (hud.shown) tells
 * the next run to take it away.
 *
 * The one danger: having taken a call, DIMManager waits, for as long as it takes, to be told that its answer was seen. That is always said. */
#include "unit.h"
#include "../hud/wire.h"
#include "hudqueue.h"
#include "hudmem.h"
#include "hudpic.h"
#include "words.h"

enum { AT_WRITTEN = 2, AT_READ, AT_SYNC, AT_DATA, QUEUE_SIZE = 0x10410 };      /* words of the queue. sync: 0 nobody calls, 1 a call is there, 2 it is being read, 4 it was carried out */
enum { DRAWN = 3500, SETTLED = 400, DROP = 1000, AGAIN = 700 };       /* ms: until a picture is surely drawn, until the one before it is dropped, and until a frame is sent once more */
#define NO_PICTURE 0xFFFFFFFFu
static volatile u32 *queue;
static HANDLE turn_of_callers, seen, wake;
static int deaf;                                       /* calls in a row that DIMManager did not take */
static u32 calls, slowest, slow_now;

/* A run of the app that ends between a call and its answer leaves DIMManager waiting, and nobody else can call it then, the car's own HMI neither: the driver
 * display stands still. So a call that has been answered and is not taken back for two seconds is taken back here. The car's own take some ms */
enum { LEFT_BEHIND = 2000 };
static void release(volatile u32 *q)
{
  u32 began = GetTickCount(), n = q[AT_WRITTEN], first = q[AT_DATA];
  for (;;) {
    if (__atomic_load_n(&q[AT_SYNC], __ATOMIC_ACQUIRE) != 4 || q[AT_WRITTEN] != n || q[AT_DATA] != first) return;      /* none, or somebody's who is there */
    if (GetTickCount() - began >= LEFT_BEHIND) break;
    Sleep(5);
  }
  DWORD r = WaitForSingleObject(turn_of_callers, 2000);
  if (r != 0 && r != 0x80 /* its last owner has died with it */) { LOGE("[hud] a call was left behind, and somebody keeps the queue: it is left as it is"); return; }
  int still = q[AT_SYNC] == 4 && q[AT_WRITTEN] == n && q[AT_DATA] == first;
  if (still) { __atomic_store_n(&q[AT_SYNC], 0, __ATOMIC_SEQ_CST); SetEvent(seen); }
  ReleaseMutex(turn_of_callers);
  if (still) LOGE("[hud] a call (%x) was left behind, and DIMManager waited for its end: it is told so now", first);
}

static HANDLE theirs(HANDLE h) { if (h && GetLastError() != 183 /* ERROR_ALREADY_EXISTS */) { CloseHandle(h); h = 0; } return h; }
int hudq_open(void)
{
  static HANDLE map;
  if (queue) return 1;
  if (!map) map = theirs(CreateFileMappingW(INVALID_HANDLE_VALUE, 0, 4 /* PAGE_READWRITE */, 0, QUEUE_SIZE, L"UI_FUNCDB_QUEUE_FUNCTION_14"));
  if (map && !turn_of_callers) turn_of_callers = theirs(CreateMutexW(0, 0, L"UI_FUNCDB_QUEUE_SYNC_FUNCTION_14"));
  if (map && !seen) seen = theirs(CreateEventW(0, 0, 0, L"UI_FUNCDB_SERVER_FUNCWAIT_14"));
  if (map && !wake) wake = theirs(CreateEventW(0, 0, 0, L"EVHANDLER_EVNAME_DIMMANAGER.EXE"));
  if (!map || !turn_of_callers || !seen || !wake) { LOG("[hud] DIMManager's queue is not there (memory %d, mutex %d, events %d %d): nothing is shown", map != 0, turn_of_callers != 0, seen != 0, wake != 0); return 0; }
  volatile u32 *q = MapViewOfFile(map, 6 /* read and write */, 0, 0, 0);
  if (!q) { LOGE("[hud] DIMManager's queue cannot be read, error %u", GetLastError()); return 0; }
  LOG("[hud] DIMManager's queue: size %x, room %x, sync %u", q[0], q[1], q[AT_SYNC]);
  if (q[0] != QUEUE_SIZE || q[1] != QUEUE_SIZE - 16) { LOG("[hud] that is not the queue that is known: nothing is shown"); return 0; }
  release(q);
  queue = q;
  return 1;
}

static int hold(void) { DWORD r = WaitForSingleObject(turn_of_callers, 2000); return r == 0 || r == 0x80 /* its last owner has died with it */; }
static void set_sync(int from, u32 to)                 /* from: only out of this state, -1: out of any */
{
  int held = hold();
  if (from < 0 || queue[AT_SYNC] == (u32)from) queue[AT_SYNC] = to;
  if (held) ReleaseMutex(turn_of_callers);
}

static int call(const u32 *w, u32 n)                   /* 1: carried out; 0: not taken, and the queue is as it was */
{
  u32 began = GetTickCount(), reading = 0, s;
  int told = 0;
  if (n * 4 > QUEUE_SIZE - 32 || !hold()) return 0;
  if (queue[AT_SYNC]) { ReleaseMutex(turn_of_callers); return 0; }      /* the car's own HMI is calling */
  for (u32 i = 0; i < n; i++) queue[AT_DATA + i] = w[i];
  queue[AT_WRITTEN] = n * 4; queue[AT_READ] = 0;
  __atomic_store_n(&queue[AT_SYNC], 1, __ATOMIC_SEQ_CST);
  SetEvent(wake);
  ReleaseMutex(turn_of_callers);
  for (;;) {
    u32 now = GetTickCount(), ms = now - began;
    s = __atomic_load_n(&queue[AT_SYNC], __ATOMIC_ACQUIRE);
    if (!s) break;
    if (s == 1 && ms > 1000) { set_sync(1, 0); if (__atomic_load_n(&queue[AT_SYNC], __ATOMIC_ACQUIRE) == 0) { deaf++; LOGE("[hud] DIMManager does not take a call"); return 0; } }
    if (s == 2 && !reading) reading = now ? now : 1;
    if (!told && (s == 4 || (s == 2 && now - reading > 1000))) { set_sync(s == 4 ? 4 : -1, 0); SetEvent(seen); told = 1; if (s == 2) LOGE("[hud] DIMManager is long about a call"); }
    else if (told && ms > 5000) { set_sync(-1, 0); SetEvent(seen); break; }
    Sleep(5);
  }
  s = GetTickCount() - began;
  if (s > slowest) slowest = s;
  if (s > slow_now) slow_now = s;
  calls++; deaf = 0;
  return 1;
}

/* ---- the messages: what is not 0 in them ---- */
typedef struct { u16 at, n; u32 v; } run;
enum { GUIDE_WORDS = 363, CROSS = 67, NUMBER, SYMBOL = 70, CONNECT, ROUTE, KEEP_LEFT = 74, DIRECTION = 76, IMAGE_LANES = 87, LANES_X = 260 /* the driver display's, then the head-up display's */, LANES = 292, LANE_OPEN = 297, LANE_TAKE = 313, LANE_BEST = 329, LANES_LEFT = 345, CLEAR_WORDS = 123 };
static const run guide_runs[] = {
  { 0, 1, 0x000E000D }, { 1, 1, 1 }, { 2, 1, 3 }, { 3, 1, 1 }, { 4, 1, 7 }, { 5, 1, 10 }, { 51, 3, 1 }, { 67, 1, 1 }, { 69, 1, 0xFFFFFFFF }, { 73, 1, 1 }, { 77, 1, 19 }, { 78, 1, 1 }, { 79, 1, 0xFFFFFFFF }, { 82, 1, 15 }, { 83, 1, 19 },
  { 84, 1, 1 }, { 85, 1, 2 }, { 86, 1, 6 }, { 87, 1, 12 }, { 134, 2, 1 },
  { 150, 1, 1 }, { 151, 1, 5 }, { 167, 1, 1 }, { 183, 1, 0x7FFFFFFF }, { 184, 9, 255 }, { 194, 2, 0x7FFF }, { 196, 1, 0xFFFFFFFF }, { 197, 1, 0x7FFFFFFF }, { 198, 6, 255 }, { 204, 1, 0x7FFFFFFF }, { 205, 6, 255 },
  { 213, 1, 1 }, { 214, 1, 5 }, { 230, 1, 1 }, { 259, 1, 1 }, { 260, 1, 288 }, { 261, 1, 85 }, { 276, 1, 1 },
};
static const run clear_runs[] = {                      /* an AREA without any items, which takes the guidance off */
  { 0, 1, 0x000E0004 }, { 1, 1, 1 }, { 3, 1, 1 }, { 5, 5, 1 }, { 22, 3, 1 }, { 29, 1, 1 }, { 41, 7, 1 }, { 54, 10, 1 }, { 118, 2, 0xFFFFFFFF }, { 121, 1, 0xFFFFFFFF },
};
static void lay(u32 *w, u32 words, const run *r, u32 n)
{
  memset(w, 0, words * 4);
  for (u32 i = 0; i < n; i++) for (u32 k = 0; k < r[i].n; k++) w[r[i].at + k] = r[i].v;
}

/* Only arrows that were seen on a display: turns in steps of 22.5 degrees, and the roundabout with its exit. The rest is as near as these come. 0: words only */
typedef struct { u32 symbol, route, direction, keep_left, lanes, lanes_left; u8 open[HUD_LANES], take[HUD_LANES], best[HUD_LANES]; u32 look; } arrow;      /* look: 0 the car's own picture, else ours, see look_of */
static int arrow_of(arrow *a, const hud_turn *t, int metres)
{
  memset(a, 0, sizeof *a);
  if (t->arrow && t->symbol == 64) {                   /* no more turns up to the end: straight on, and close to it the side it is on. In a car the last 1.9 km were without an arrow */
    a->symbol = 1;
    if (metres >= 0 && metres <= 60 && t->direction) { a->direction = (u32)t->direction; a->route = a->direction * 2; }
    return 1;
  }
  if (!t->arrow || t->symbol == 256) return 0;      /* the end, a ferry */
  a->symbol = 1; a->direction = (u32)t->direction;
  if (t->symbol == 2) a->direction = t->keep_left ? 3 : 5;      /* back: as a sharp turn. That sign of the car's was not seen yet */
  a->route = a->direction * 2;
  if (t->symbol == 16) { a->symbol = 16; a->keep_left = (u32)t->keep_left; a->route = (u32)t->route; }      /* here in steps of 30 degrees, not of 22.5: Dennisd80 saw both in a car, and for an exit to the left 9 was right and 12 straight on */
  a->lanes = (u32)t->lanes; a->lanes_left = (u32)t->lanes_left;
  memcpy(a->open, t->open, sizeof a->open); memcpy(a->take, t->take, sizeof a->take); memcpy(a->best, t->best, sizeof a->best);
  return 1;
}

/* The picture of the lanes on the head-up display, and where they are put, are others with each kind of it, as in hud/helper.c. Seen in a car: three lanes with kind 5 (Dennisd80) */
static int kind_of_car;
void hudq_kind(int k) { kind_of_car = k; }
static u32 lane_picture(void) { return kind_of_car == 4 ? 12 : 9; }
static int draw(const arrow *a, u32 number)
{
  static u32 w[GUIDE_WORDS];
  lay(w, GUIDE_WORDS, guide_runs, sizeof guide_runs / sizeof *guide_runs);
  w[NUMBER] = number; w[SYMBOL] = a->symbol; w[ROUTE] = a->route; w[KEEP_LEFT] = a->keep_left; w[DIRECTION] = a->direction;
  if (a->symbol == 16) { w[73] = 0; w[78] = 12; }
  w[LANES] = a->lanes; w[LANES_LEFT] = a->lanes_left;
  if (a->lanes) { u32 n = a->lanes > 8 ? 8 : a->lanes; w[IMAGE_LANES] = lane_picture(); w[LANES_X] = 378 - 30 * n; w[LANES_X + 1] = (kind_of_car == 4 ? 17u : 12u) * (8 - n); }
  for (u32 i = 0; i < a->lanes && i < HUD_LANES; i++) { w[LANE_OPEN + i] = a->open[i]; w[LANE_TAKE + i] = a->take[i]; w[LANE_BEST + i] = a->best[i]; }
  return call(w, GUIDE_WORDS);
}

/* ---- our own picture in the place of the car's arrow ---- */
static int ours, ours_bad;                             /* bad: not tried any more in this run */
int hudq_ours(void) { return ours; }
/* The phone does not say how the traffic is, but in how many seconds the next turn is reached, and it reckons with the traffic: so how fast, on average. In a
 * city without any trouble that was 18 to 27 km/h. Short ways say nothing, a single light is most of them. A guess, and it stays for some seconds */
static u32 traffic(int metres, int seconds, u32 now)   /* 0 it flows, or not known, 1 slow, 2 very slow */
{
  static u32 is, may, since;
  if (metres < 0 || seconds <= 0) return is = may = 0;
  if (metres < 200) return is;
  u32 kmh = (u32)metres * 36 / ((u32)seconds * 10), k = kmh < 8 ? 2 : kmh < 14 ? 1 : 0;
  if (k != may) { may = k; since = now; }
  if (k != is && now - since >= 5000) is = k;
  return is;
}
enum { LOOK_TEST = 128 };
static int tour;
static u8 file[HUD_PICTURE_MOST];
void hudq_tour(int what) { tour = what; }
static int arms_of(const arrow *a)                     /* the roads that the lanes before it lead into, and the one to take. The phone tells of no others, so without lanes, or if they all go one way, none are drawn */
{
  int out = (int)a->route / 2, arms = 0;
  if (a->symbol != 1 || out > 7 || out == 4) return 0;
  for (u32 i = 0; i < a->lanes && i < HUD_LANES; i++) arms |= a->open[i];
  arms &= ~16;                                         /* back: not a road of its own */
  return arms & ~(1 << out) ? arms | 1 << out : 0;
}
static u32 look_of(int metres, int seconds, u32 now)   /* 1: no bar. 2 to 10: 0 to 8 parts of the bar, for the last 400 m. And 32 times the traffic */
{
  static u32 was;
  static int told;
  u32 jam = tour ? (u32)(tour > 2 ? tour - 2 : 0) : traffic(metres, seconds, now);
  if (jam != was && !tour && told < 40) { told++; LOG("[hud] the traffic, as it seems: %s, %d m in %d s", jam == 2 ? "very slow" : jam ? "slow" : "it flows", metres, seconds); }
  if (!tour) was = jam;
  jam *= 32;
  if (!g_set.hud_picture || ours_bad) return 0;
  if (tour == 1) return LOOK_TEST;
  if (metres < 0 || metres > 400) return 1 + jam;
  return 2 + (u32)(metres + 49) / 50 + jam;
}
static void put_ours(const arrow *a, u32 picture, const hud_place *p)
{
  static int told;
  int w = (int)p->w, h = (int)p->h, parts = (int)(a->look & 31) - 2;
  if (w < 8 || h < 8 || w > 1024 || h > 1024 || p->size > sizeof file) { LOG("[hud] the car's picture is of an unknown kind, and stays"); ours_bad = 1; return; }
  u32 *px = ihu_alloc((u32)(w * h) * 6), n;
  if (!px) return;
  u32 began = GetTickCount();
  n = a->look == LOOK_TEST ? hud_test_picture(file, p->size, px, w, h) : hud_arrow_picture(file, p->size, px, (u8 *)(px + w * h), w, h, (int)a->symbol, (int)a->keep_left, (int)a->route * (a->symbol == 16 ? 60 : 45) / 2, parts, (int)(a->look >> 5), arms_of(a));
  ihu_free(px);
  if (told < 60) { told++; LOG("[hud] our own picture: %dx%d, %u of %u bytes, made in %u ms; roads %x, bar %d, traffic %u", w, h, n, p->size, GetTickCount() - began, (u32)arms_of(a), parts, a->look >> 5 & 3); }
  if (!n) return;                                      /* it does not fit: the car's arrow */
  int r = -1;
  if (hold()) { if (!queue[AT_SYNC]) r = hudm_lay(picture, p, file, n); ReleaseMutex(turn_of_callers); }
  if (r > 0) { if (!ours) LOG("[hud] our own picture is in place"); ours = 1; }
  if (!r) { LOGE("[hud] our own picture cannot be put there: the car's arrow from now on"); ours_bad = 1; }
}

typedef struct { u32 picture; int hidden, words, lanes; wchar_t next[32], far[32], road[64], line[128]; } frame;      /* picture: its number, 0 none. hidden: it is named, for the frame to stay the same, and not shown on the windscreen words: it is a picture of words, and not for the driver display */
static u32 *text(u32 *w, const wchar_t *s)
{
  u32 n = (u32)ihu_wcslen(s);
  *w++ = n;
  for (u32 i = 0; i < n; i += 2) *w++ = (u16)s[i] | (i + 1 < n ? (u32)(u16)s[i + 1] << 16 : 0);
  return w;
}
static int show(const frame *f)
{
  const u8 kind[10] = { 1, 1, 1, 0x21, 0x26, 0x27, 0, 1, 0x2A, (u8)(0x20 + (f->lanes ? lane_picture() : 12)) };      /* 1 words; 0x20 and more a part of the picture */
  static u32 area[6 + 6 * 16 + 16 + 256 + 5];
  const wchar_t *const words[10] = { f->next, f->far, f->road, L"", L"", L"", L"", f->line, L"", L"" };      /* the first three for the driver display, the last for the windscreen */
  u32 *w = area;
  memset(area, 0, sizeof area);
  w[0] = 0x000E0004; w[1] = w[2] = w[3] = 1; w[4] = 10; w[5] = 1; w += 6;
  for (u32 i = 0; i < 10; i++) {
    w[i] = i + 1; w[16 + i] = kind[i] == 1 || (f->picture && !(f->words && i < 6)) ? kind[i] : 0; w[32 + i] = i > 2; w[48 + i] = 1; w[80 + i] = (u32)ihu_wcslen(words[i]);
  }
  w += 96;
  for (u32 i = 0; i < 16; i++) w = text(w, i < 10 ? words[i] : L"");
  *w++ = f->picture ? f->picture : 1; *w++ = f->picture ? 1 : NO_PICTURE; *w++ = 0xFFFFFFFF; *w++ = f->picture && f->hidden ? 2 : 0; *w++ = 1;
  return call(area, (u32)(w - area));
}
static int clear(void) { static u32 w[CLEAR_WORDS]; lay(w, CLEAR_WORDS, clear_runs, sizeof clear_runs / sizeof *clear_runs); return call(w, CLEAR_WORDS); }
static int drop(u32 upto) { u32 w[2] = { 0x000E000F, upto }; return call(w, 2); }

/* ---- what is shown when ---- */
static void left(wchar_t *w) { wsprintfW(w, L"%shud.shown", g_data); }
int hudq_left(void) { wchar_t w[320]; left(w); return ihu_file_exists(w); }
static void leave_word(int on)
{
  wchar_t w[320];
  left(w);
  if (!on) { DeleteFileW(w); return; }
  HANDLE f = CreateFileW(w, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
  if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
}
/* Around each picture that is written there is a word on the disk, for three seconds: if the unit restarts just then, the next run leaves DIMManager's memory alone */
static u32 laid_at, laid_last, laid_words;              /* laid_words: since when for words, which come one after the other; a word of its own, for eight seconds */
static void laid_name(wchar_t *w, int words) { wsprintfW(w, words ? L"%shud.laidwords" : L"%shud.laid", g_data); }
static void laid_word(int words, int on)
{
  wchar_t w[320];
  laid_name(w, words);
  if (!on) { DeleteFileW(w); return; }
  HANDLE f = CreateFileW(w, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | 0x80000000u, 0);      /* written through */
  if (f != INVALID_HANDLE_VALUE) { FlushFileBuffers(f); CloseHandle(f); }
}
static int laid_left(int words) { wchar_t w[320]; laid_name(w, words); return ihu_file_exists(w); }
static volatile int on;
static u32 number;                                     /* of the last picture asked for. They only grow, also over a new start of the app */
int hudq_shown(void) { return __atomic_load_n(&on, __ATOMIC_ACQUIRE); }

/* ---- the words of a song in the place of the arrow ----
 * An experiment. DIMManager is asked for an arrow straight on, which nobody sees: when it is drawn, a picture of two rows of words is written over it, and it is shown
 * when these are sung. From asking to there it takes about 1.8 seconds, so the next rows are made while the last ones are on show, two pictures ahead, as many lines last hardly longer than that; what is gone too soon for that is
 * left to `line`. One write for every two rows is a lot more than for the turns. */
enum { READY = 3300, LINGER = 2000, AHEAD = 2, GIVE_UP = 6000, LETTERS = 24, FOOT = 30 };      /* ms: rows that end sooner are not begun; the last rows stay while the next, already sung, are nearly there */
static const hud_screen *screens;
static const wchar_t *screens_line;
static int screens_n, screens_place;
void hudq_screens(const hud_screen *all, int n, int place, const wchar_t *beside) { screens = n > 0 ? all : 0; screens_line = beside; screens_n = n; screens_place = place; }
static struct { hud_screen s; int state; u32 at, seen_at; u32 shown, skip; int until, fails, left_over, n; struct { u32 id, number; int at, until; } ready[AHEAD]; } l;      /* the rows that are being made: 1 to be asked for, 2 being drawn. ready: n of them, in the order of the song and of their numbers. shown: whose picture is in the frame, until: when they end */
static int rows_bad;
static void rows_forget(void) { l.state = l.left_over = l.until = l.n = 0; l.shown = l.skip = 0; }

static int rows_drawn(void)                            /* by the unit's Qt: 1 both are there, 0 not yet, -1 it cannot */
{
  int done = 1;
  for (int r = 0; r < 2; r++) if (l.s.row[r][0]) {
    int k = words_ask(WORDS_HUD + r, l.s.row[r], LETTERS, FOOT, WORDS_W);
    if (k == WORDS_NEVER) return -1;
    if (k != WORDS_DONE) done = 0;
  }
  return done;
}
static int rows_put(const hud_place *p)                /* 1: in place, 0: not these, -1: never again */
{
  static u32 made;
  const char *of;
  int w = (int)p->w, h = (int)p->h;
  if (w < 60 || h < 40 || w > 1024 || h > 1024 || p->size > sizeof file) { LOG("[hud] the car's picture is of an unknown kind: no words there"); return -1; }
  const u8 *shade[2] = { words_shade(WORDS_HUD, &of), l.s.row[1][0] ? words_shade(WORDS_HUD + 1, &of) : 0 };
  u8 *room = ihu_alloc((u32)(w * h) * 4 + (u32)PNG_WORK(w, h));
  if (!room) return 0;
  u32 began = GetTickCount(), n = hud_words_picture(file, p->size, (u32 *)(void *)room, w, h, shade, WORDS_W, WORDS_H, room + w * h * 4);
  ihu_free(room);
  if (++made <= 10 || made % 25 == 0) LOG("[hud] words in the place of the arrow, picture %u: %dx%d, %u of %u bytes, made in %u ms", made, w, h, n, p->size, GetTickCount() - began);
  if (!n) return 0;
  int r = -1;
  if (hold()) { if (!queue[AT_SYNC]) r = hudm_lay(number, p, file, n); ReleaseMutex(turn_of_callers); }
  if (r > 0) ours = 1;
  if (!r) LOGE("[hud] words cannot be put there: they are in the line for words from now on");
  return r > 0 ? 1 : r ? 0 : -1;
}
static void rows_from(int k) { for (int i = k; i < l.n; i++) l.ready[i - k] = l.ready[i]; l.n -= k; }      /* those before k are done with */
static int rows_round(frame *f, u32 now)               /* 1: words of ours are to be seen, 2: and they are new, 0: not */
{
  const hud_screen *is = 0, *next = 0, *same = 0, *then = 0;
  int place = screens_place;
  if (!screens || rows_bad) { l.state = l.n = 0; return 0; }
  for (int i = 0; i < screens_n; i++) {
    const hud_screen *s = screens + i;
    int there = s->id == l.shown || s->id == l.skip;
    for (int k = 0; k < l.n; k++) there |= s->id == l.ready[k].id;
    if (place >= s->at && place < s->until) is = s;
    if (!then && s->at > place) then = s;
    if (!next && !there && s->until >= place + READY) next = s;
    if (l.state && s->id == l.s.id) same = s;
  }
  /* what is not sung any more, or is another song's, or lies after what is to be made now: the song was put back */
  while (l.n && (l.ready[0].id / 2048 != screens[0].id / 2048 || place >= l.ready[0].until)) { rows_from(1); l.left_over++; }
  while (l.n && next && next->at < l.ready[l.n - 1].at) { l.n--; l.left_over++; }
  if (l.state && (!same || place >= same->until || (same != is && next && next != same && next->at < same->at))) { l.state = 0; l.left_over++; }
  if (l.left_over >= 6) { l.state = l.n = l.left_over = 0; f->picture = 0; f->words = 0; l.shown = 0; return 0; }      /* the pictures nobody saw are dropped with it, see there */
  if (!l.state && next && l.n < AHEAD) { l.s = *next; l.state = 1; number++; }
  if (l.state) {
    int drawn = rows_drawn();
    if (drawn < 0) { rows_bad = 1; l.state = l.n = 0; LOG("[hud] the unit cannot draw words: they are in the line for words"); return 0; }
    if (l.state == 1) {
      arrow a;
      memset(&a, 0, sizeof a); a.symbol = 1;
      if (draw(&a, number)) { l.state = 2; l.at = now; l.seen_at = 0; }
    } else {
      hud_place p = { 0, 0, 0, 0, 0 };
      if (!hudm_open() || hudm_drawn(number, &p) != 1) l.seen_at = 0; else if (!l.seen_at) l.seen_at = now ? now : 1;
      if (l.seen_at && now - l.seen_at >= SETTLED && drawn) {
        if (!laid_words) laid_word(1, 1);
        laid_last = laid_words = now ? now : 1;
        int r = rows_put(&p);
        l.state = 0;
        if (r < 0) { rows_bad = 1; l.n = 0; return 0; }
        if (r) { l.ready[l.n].id = l.s.id; l.ready[l.n].number = number; l.ready[l.n].at = l.s.at; l.ready[l.n++].until = l.s.until; l.fails = 0; } else { l.skip = l.s.id; l.left_over++; }
      } else if (now - l.at > GIVE_UP) {
        l.skip = l.s.id; l.state = 0; l.left_over++;
        if (++l.fails >= 3) { rows_bad = 1; l.n = 0; LOG("[hud] the car's pictures for the words are not found: they are in the line for words"); return 0; }
      }
    }
  }
  for (int k = 0; k < l.n; k++) if (is && is->id == l.ready[k].id) {
    f->picture = l.ready[k].number; f->words = 1; f->lanes = 0; l.shown = is->id; l.until = is->until; l.left_over = 0;
    rows_from(k + 1);
    return 2;
  }
  if (!f->words || !f->picture) return 0;
  if (is && is->id == l.shown) return 1;
  if (place < l.until || place - l.until >= LINGER) return 0;
  return is ? l.state && is->id == l.s.id : then && then->at - l.until < LINGER;      /* the next is nearly there, or nobody sings for a moment */
}

int hudq_round(const hud_turn *t, int metres, int seconds, u32 now)
{
  static arrow asked, a, there;                        /* there: the one that is shown */
  static u32 seen_at;                                  /* since when the picture that is being drawn is there; 0: it is not */
  static int mere;                                     /* it is the same arrow, only our picture of it is another: the words go on */
  static frame f, sent;
  static int waits, drops, tries;                      /* waits: 1 a picture is to be asked for, 2 it is being drawn */
  static u32 at, sent_at, switched, dropto, said;
  if (!number) {
    wchar_t w[320];
    number = 0xB3BB + now / 200;                       /* no two in 200 ms: higher than any that the app has used since the unit started */
    if (laid_left(1)) {
      laid_word(1, 0);
      if (g_set.hud_song == 3) { g_set.hud_song = 2; settings_save(); settings_taken++; LOGE("[hud] the last run ended just after words were put into DIMManager in the place of the arrow: from now on they are in the line for words, until that is chosen anew"); }
    }
    if (laid_left(0)) {
      laid_word(0, 0);
      if (g_set.hud_picture) { g_set.hud_picture = 0; settings_save(); settings_taken++; LOGE("[hud] the last run ended just after a picture of ours was put into DIMManager: from now on it is the car's arrow, until \"Ours\" is chosen anew"); }
    }
    left(w);
    if (ihu_file_exists(w)) { int r = clear(); LOG("[hud] what the last run left is taken away: %d", r); if (r) leave_word(0); }
  }
  if (laid_at && now - laid_at >= 3000) { laid_word(0, 0); laid_at = 0; }
  if (laid_words && now - laid_words >= 8000) { laid_word(1, 0); laid_words = 0; }
  if (deaf >= 3) { on = 0; return -1; }
  if (!t->active) {
    if (!on) return 0;
    if (!clear() && ++tries < 25) return 0;
    if (tries < 25) { drop(number); leave_word(0); }      /* the word last: while it is there, the next run looks for a call that was left behind */
    if (laid_at) { laid_word(0, 0); laid_at = 0; }
    if (laid_words) { laid_word(1, 0); laid_words = 0; }
    rows_forget(); f.words = 0;
    LOG("[hud] on the displays: nothing of ours (%u calls, the slowest %u ms)", calls, slowest);
    on = waits = drops = tries = mere = 0; memset(&sent, 0, sizeof sent);
    return 0;
  }
  static u32 told_at, told_calls;                      /* if the unit restarts, the log says how it went with DIMManager until then */
  if (now - told_at >= 5000) { LOG("[hud] last 5 s: %u calls, the slowest %u ms; %u ms since a picture of ours", calls - told_calls, slow_now, laid_last ? now - laid_last : 0); told_at = now; told_calls = calls; slow_now = 0; }
  if (drops && now - switched >= DROP) { if (drop(dropto)) drops = 0; }
  int has = arrow_of(&a, t, metres), fresh = !on;
  if (metres != -2 && (f.words || l.state || l.n)) {          /* a route: the words go at once, and all of their pictures */
    if (f.words) f.picture = 0;
    f.words = 0; rows_forget(); dropto = number; drops = 1; switched = now;
  }
  if (has) a.look = look_of(!metres && a.symbol == 1 && !a.route ? -1 : metres, seconds, now);      /* 0 m straight on: not set off yet, and no bar */
  if (waits && !fresh) { u32 k = a.look; a.look = asked.look; if (memcmp(&a, &asked, sizeof a)) a.look = k; }      /* only the bar is another: when this one is there */
  if (fresh || memcmp(&a, &asked, sizeof a)) {
    memcpy(&asked, &a, sizeof a);
    waits = has; seen_at = 0;
    { arrow b = a; b.look = there.look; mere = has && f.picture && !f.hidden && !memcmp(&b, &there, sizeof b); }
    if (has) number++;
    if (!mere) LOG("[hud] %s %u: symbol %u, route %u, direction %u, %u lanes", has ? "arrow" : "words, no arrow after", number, a.symbol, a.route, a.direction, a.lanes);
  }
  if (waits == 1 && !fresh && draw(&asked, number)) { waits = 2; at = now; }
  if (waits == 2) {                                    /* seen to be there for a moment, or, where that cannot be seen, after a time that is surely enough */
    hud_place p = { 0, 0, 0, 0, 0 };
    int seen_there = hudm_open() ? hudm_drawn(number, &p) : -1;
    if (seen_there != 1) seen_at = 0; else if (!seen_at) seen_at = now ? now : 1;
    if ((seen_at && now - seen_at >= SETTLED) || now - at >= DRAWN) {
      if (seen_at && asked.look) { laid_word(0, 1); laid_last = laid_at = now ? now : 1; put_ours(&asked, number, &p); }
      waits = 3;
    }
  }
  if (waits == 3) {
    memcpy(&there, &asked, sizeof there);
    if (f.picture) { dropto = number - 1; drops = 1; }
    f.picture = number; f.lanes = there.lanes != 0; f.hidden = 0; switched = now; waits = 0;
  }
  if (!waits || !f.picture || f.hidden || fresh || mere) {     /* otherwise the last turn stays as it is, its words too */
    if (!has) f.hidden = 1;
    int rows = 0;
    if (metres == -2) {                                /* a song: no arrow on either display */
      u32 had = f.picture;
      if (!f.words) f.picture = 0;
      rows = fresh ? 0 : rows_round(&f, now);
      if (rows == 2 || (had && !f.picture)) { dropto = f.picture ? f.picture - 1 : number - (l.state != 0); drops = 1; switched = now; }
      f.hidden = !rows;
      memset(f.next, 0, sizeof f.next);
    }
    else memcpy(f.next, t->label[0] ? t->label : L"Next:", t->label[0] ? sizeof f.next : sizeof L"Next:");
    memcpy(f.far, t->far, sizeof f.far); memcpy(f.road, t->road, sizeof f.road); memcpy(f.line, t->line, sizeof f.line);
    if (rows) memcpy(f.line, screens_line, sizeof f.line);      /* the title and who plays it */
  }
  if (fresh) f.picture = 0;
  if (!fresh && !memcmp(&f, &sent, sizeof f) && now - sent_at < (drops ? 200 : AGAIN)) return 1;
  if (fresh) leave_word(1);
  if (show(&f)) { on = 1; sent_at = now; memcpy(&sent, &f, sizeof f); }
  else if (fresh) memset(&asked, 0xFF, sizeof asked);
  u32 kind = !on ? 0 : f.picture && !f.hidden ? 2 : 1;
  if (kind != said || calls < 3) { said = kind; LOG("[hud] on the displays: %s (%u calls, the slowest %u ms)", kind == 2 ? f.words ? "words in the place of the arrow" : "the turn with its arrow" : kind ? "the turn in words" : "nothing yet", calls, slowest); }
  return on;
}
