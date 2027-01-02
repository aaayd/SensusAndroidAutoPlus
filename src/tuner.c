/* tuner.c - the stations of the car's radio, beside Android Auto: a bar above the phone's picture with the station's name and two buttons, a page with the stations, and the buttons on the wheel.
 * station_bar: 0, as it comes: the radio is never asked for anything and nothing is read. 1: the bar is always there while the radio plays, 2: for SHOWN ms after a change, 3: never, but the wheel works.
 *
 * While this app is on the screen the unit does not change the station by the wheel: seen in a V60 with an IHU 3.2, where the radio kept playing. In full screen the radio is asked for the next one
 * and says no, with FM and with DAB (always as of list 5, way 1 or 2). That refusal is what the buttons go by here. It comes only once the unit's own page of the radio was open since the unit
 * started: why is not known. In the small view the radio is not asked at all. What does work is what that page asks for: this station, by its number.
 *   function 0x60005 of the program RADIO: of which list (2: all of FM, 5: what was saved of DAB, 1: when a page of the radio opens, of either band), the station's number, 0. The answer is the number of the job
 *   RADIO tells the menu then: CurrentStationUpdated "3,<band>,<station>,0" and ChangeStationFin "3,<job>,<1: done, 0: refused>,<station>", with band 2 FM and 3 DAB
 * Which stations there are, and in which order: once in a run, some seconds after the radio began to play beside this app, the radio is asked, word for word as that page asks it (see read_lists).
 * When the page opens it has them all told as well, and station.c reads along. They are kept in a file of their own (stations.kept), with which of them the user has saved.
 *
 * How to put a question into such a queue is from elliotnash/sensus-hud-research (MIT). If the program ends in the middle of the very first change, a mark stays (tuner.try) and it is left
 * alone until the setting is chosen anew; the same for the lists (tuner.list), which then are only read along. */
#include "unit.h"
#include "../ihu/thread.h"

enum { FM, DAB, BANDS };                               /* the car's number less 2 */
#define MOST 160
#define ASIDE 15                                       /* ms: stations told within so many of each other belong to one reading of the list */
#define LAST 300                                       /* ms after the last press the radio is asked, as on the unit's own page: who presses three times hears one station */
#define PATIENCE 5000                                  /* for the radio's word that it is done: 0.4 s with FM, 2 s with DAB */
#define SHOWN 20000                                    /* with station_bar = 2 the bar is there so long after a change, and when the radio's turn comes */
#define SAID 4000                                      /* so long the bar says that it did not work */

typedef struct { u32 id, khz; int place; u8 missed; char name[52]; u8 code[3]; } station;      /* code: its own in the air, PI with FM and SId with DAB; 0: not known yet. place: among the ones that the user has saved (favourites), -1: it is none */
static struct { u32 magic; u32 now[BANDS]; int count[BANDS], proved; station at[BANDS][MOST]; } s;      /* as it is in the file. now: what plays. proved: the radio has done it once */
#define MAGIC 0x32415453u
enum { BY_ITSELF, WHOLE_BAND, FAVOURITES };            /* station_list: what the buttons go by. 0: by the favourites of the band that plays if there are two, else by all of it */

static station gathered[MOST];                         /* one reading of the FM list, see reading_ends */
static int gathered_n, gathered_band;
static void reading_ends(void);
static lock lk;
static int lk_made, loaded;
static volatile int dirty;                             /* 1: a name, which can wait; 2: what plays; 3: which stations there are. */
static u32 dirty_at, saved_at;
static volatile u32 told_at;                           /* when a station was last told */
static HANDLE go;
static volatile int begun, hold, failed, hidden[BANDS];      /* failed: in a row */
static volatile int reading, lists_due, no_lists;      /* the lists are being read here; they are to be; they are not to be, or have been */
#define SETTLED 6000                                   /* ms that the car's radio has played beside this app before its lists are asked for */
static volatile u32 wish, wish_band, wish_at, failed_at, show_at;
static volatile u32 job, fin_job, fin_done;            /* ours; the one that the radio spoke of last, and 1: done, 2: refused */

/* ---- what is kept ---- */
static void file_name(wchar_t *w, const wchar_t *what) { wsprintfW(w, L"%s%s", g_data, what); }
static int saved_ones(int b) { int n = 0; for (int k = 0; k < s.count[b]; k++) n += s.at[b][k].place >= 0; return n; }
static void mark_as(const wchar_t *what, int on)
{
  wchar_t w[320];
  file_name(w, what);
  if (!on) { DeleteFileW(w); return; }
  log_flush();
  HANDLE f = CreateFileW(w, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | 0x80000000u, 0);      /* written through, as in guide.c */
  if (f != INVALID_HANDLE_VALUE) { FlushFileBuffers(f); CloseHandle(f); }
}
static void mark(int on) { mark_as(L"tuner.try", on); }
void tuner_load(void)                                  /* once, in the thread that reads along */
{
  wchar_t w[320];
  DWORD n = 0;
  if (loaded) return;
  lock_init(&lk);
  file_name(w, L"tuner.try");
  hold = ihu_file_exists(w);
  if (hold) LOGE("[tuner] the last run ended while the radio was asked for a station: that is left alone until the setting is chosen anew");
  file_name(w, L"tuner.list");
  no_lists = ihu_file_exists(w);
  if (no_lists) LOGE("[tuner] the last run ended while the radio was asked for its lists: they are only read along until the setting is chosen anew");
  file_name(w, L"stations.kept");
  u8 *b = ihu_file_exists(w) ? ihu_read_file(w, &n) : 0;
  if (b && n == sizeof s && ((u32 *)b)[0] == MAGIC) {
    memcpy(&s, b, sizeof s);
    for (int i = 0; i < BANDS; i++) {
      if (s.count[i] < 0 || s.count[i] > MOST) s.count[i] = 0;
      for (int k = 0; k < s.count[i]; k++) s.at[i][k].name[sizeof s.at[i][k].name - 1] = 0;
    }
  }
  if (b) ihu_free(b);
  s.magic = MAGIC;
  LOG("[tuner] stations known: %d of FM, %d saved ones among them; %d of DAB, %d saved ones among them", s.count[FM], saved_ones(FM), s.count[DAB], saved_ones(DAB));
  __atomic_store_n(&lk_made, 1, __ATOMIC_RELEASE);
  loaded = 1;
}
void tuner_keep(void)                                  /* from the thread that reads along, now and then */
{
  static u8 copy[sizeof s];                            /* the pages ask for the station all the time, and are not to wait for the file */
  wchar_t w[320];
  DWORD n;
  u32 now = GetTickCount();
  if (loaded && gathered_n && !reading && now - told_at > 100) { lock_in(&lk); reading_ends(); lock_out(&lk); }
  if (!loaded || !dirty || now - dirty_at < (dirty > 2 ? 300u : 3000u) || (dirty < 2 && saved_at && now - saved_at < 60000)) return;
  file_name(w, L"stations.kept");
  HANDLE f = CreateFileW(w, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
  dirty_at = now;
  if (f == INVALID_HANDLE_VALUE) return;               /* again in three seconds */
  lock_in(&lk); dirty = 0; memcpy(copy, &s, sizeof s); lock_out(&lk);
  WriteFile(f, copy, sizeof copy, &n, 0);
  CloseHandle(f);
  saved_at = now | 1;
}
static volatile int told_news;
static void changed(int how) { __atomic_add_fetch(&told_news, 1, __ATOMIC_RELEASE); if (how > dirty) dirty = how; dirty_at = GetTickCount(); }

/* ---- a station as the radio tells it ---- */
static u32 text(const u32 *m, u32 n, u32 at, char *to, int cap)      /* its length and 16-bit letters, filled up to four bytes. What comes after it, 0: this is no text */
{
  u32 len = at && at < n ? m[at] : 99, next = at + 1 + (len + 1) / 2;
  int o = 0;
  if (to) to[0] = 0;
  if (!at || len > 64 || next > n) return 0;
  for (u32 i = 0; i < len; i++) {
    u32 c = m[at + 1 + i / 2] >> (i & 1) * 16 & 0xFFFF;
    if (c < 32) return 0;
    if (!to || o + 4 > cap) continue;
    if (c < 0x80) to[o++] = (char)c;
    else if (c < 0x800) { to[o++] = (char)(0xC0 | c >> 6); to[o++] = (char)(0x80 | (c & 63)); }
    else { to[o++] = (char)(0xE0 | c >> 12); to[o++] = (char)(0x80 | (c >> 6 & 63)); to[o++] = (char)(0x80 | (c & 63)); }
    to[o] = 0;
  }
  return next;
}
static u32 number(const char *t) { u32 v = 0; if (!*t) return 0; for (; *t; t++) { if (*t < '0' || *t > '9') return 0; v = v * 10 + (u32)(*t - '0'); } return v; }

enum { NONE, PLAYS, LISTED, SAVED };
/* Number, -1, band, its code in the air as a decimal number, its name; then, of one that plays, its long name; a word, three texts; of one in a list: 2, or 1 if the user has saved it, two words, when that was,
 * another number and its place among those (0, 1, 2, 3 were the four on a photograph of that page, from the top); its frequency; and more */
static int read_station(const u32 *m, u32 n, station *o, int *band)
{
  char hz[16] = "";
  if (n < 16 || !m[0] || m[0] > 0xFFFF || m[1] != 0xFFFFFFFFu || (m[2] != 2 && m[2] != 3)) return NONE;
  memset(o, 0, sizeof *o);
  o->id = m[0]; *band = (int)m[2] - 2;
  u32 name = text(m, n, text(m, n, 3, hz, sizeof hz), o->name, sizeof o->name), code = number(hz);
  if (!name) return NONE;
  o->code[0] = (u8)code; o->code[1] = (u8)(code >> 8); o->code[2] = (u8)(code >> 16);
  for (int i = (int)strlen(o->name); i > 0 && o->name[i - 1] == ' '; i--) o->name[i - 1] = 0;
  u32 at = text(m, n, text(m, n, text(m, n, name + 1, 0, 0), 0, 0), 0, 0), day = at && at + 3 < n && (m[at] == 1 || m[at] == 2) ? text(m, n, at + 3, 0, 0) : 0;
  if (day && day + 2 < n && text(m, n, day + 2, hz, sizeof hz) && (o->khz = number(hz)) > 0) { int is = m[at] == 1 && m[day + 1] < 1000; o->place = is ? (int)m[day + 1] : -1; return is ? SAVED : LISTED; }
  at = text(m, n, name, 0, 0);
  at = at ? text(m, n, text(m, n, text(m, n, at + 1, 0, 0), 0, 0), 0, 0) : 0;
  return text(m, n, at, hz, sizeof hz) && (o->khz = number(hz)) > 0 ? PLAYS : NONE;
}

static int find(int b, u32 id) { for (int i = 0; i < s.count[b]; i++) if (s.at[b][i].id == id) return i; return -1; }
static void take_out(int b, int i) { s.count[b]--; memmove(&s.at[b][i], &s.at[b][i + 1], (size_t)(s.count[b] - i) * sizeof(station)); }
static void put_in(int b, int i, const station *o) { memmove(&s.at[b][i + 1], &s.at[b][i], (size_t)(s.count[b] - i) * sizeof(station)); s.at[b][i] = *o; s.count[b]++; }

/* The list of a band is told in its order, but this program may have missed some of it, and it may be told only in part. So each reading is gathered first, and when it is over its stations are put into
 * the order that it had: a new one behind the one before it, those at its beginning before the first one that is known, and one that was in the wrong place behind the one it came after */
static void place_at(int b, int i, const station *o) { if (s.count[b] < MOST) { put_in(b, i, o); changed(3); } }
static void reading_ends(void)
{
  int b = gathered_band, n = gathered_n, first = 0, at = -1, from, to;
  gathered_n = 0;
  if (!n) return;
  for (from = 0; from < n && gathered[from].place >= 0; from++) { }
  if (from == n && s.count[b] && (n > 1 || find(b, gathered[0].id) >= 0)) {      /* nothing but saved ones: that was the page with the favourites, whose order is another one */
    for (int k = 0; k < n; k++) if (find(b, gathered[k].id) < 0) place_at(b, s.count[b], &gathered[k]);
    return;
  }
  while (first < n && find(b, gathered[first].id) < 0) first++;
  from = first < n ? find(b, gathered[first].id) : s.count[b];
  for (int k = 0; k < first; k++) place_at(b, from + k, &gathered[k]);
  from = at = find(b, gathered[0].id);
  if (at < 0) return;                                  /* there is no room */
  for (int k = first ? first : 1; k < n; k++) {
    int i = find(b, gathered[k].id);
    if (k == first) at = i > 0 ? i - 1 : 0;
    if (i < 0) { place_at(b, at + 1, &gathered[k]); i = find(b, gathered[k].id); if (i < 0) break; }
    else if (i < at) { station x = s.at[b][i]; take_out(b, i); put_in(b, i = at, &x); changed(3); }
    at = i;
  }
  from = find(b, gathered[0].id); to = at;
  for (int i = to; i >= from && n >= 6; i--) {         /* who was between the first and the last one and was left out four times is not there any more */
    station *x = &s.at[b][i];
    int k = 0;
    while (k < n && gathered[k].id != x->id) k++;
    if (k < n) x->missed = 0;
    else if (++x->missed >= 4) { LOG("[tuner] station %u is not in the list any more", x->id); take_out(b, i); changed(3); }
  }
}
static void named(station *x, const station *o)
{
  x->khz = o->khz;
  if (o->name[0] && !str_eq(x->name, o->name)) { memcpy(x->name, o->name, sizeof x->name); changed(1); }
  if (memcmp(x->code, o->code, 3) && (o->code[0] | o->code[1] | o->code[2])) { memcpy(x->code, o->code, 3); changed(1); }
}
static void favourite(int b, const station *o)         /* or it is none any more */
{
  for (int i = 0; i < s.count[b]; i++) {
    station *x = &s.at[b][i];
    int is = x->id == o->id ? o->place : o->place >= 0 && x->place == o->place ? -1 : x->place;      /* another one had its place */
    if (is != x->place) { x->place = is; changed(3); }
  }
}
static void listed(int b, const station *o)
{
  int i = find(b, o->id);
  favourite(b, o);
  if (i >= 0) named(&s.at[b][i], o);
  if (gathered_n && gathered_band != b) reading_ends();      /* the favourites may be of both bands */
  gathered_band = b;
  if (gathered_n && gathered[gathered_n - 1].id == o->id) return;      /* still the same one */
  for (i = 0; i < gathered_n; i++) if (gathered[i].id == o->id) {      /* it begins again, or the first of them was the one that plays, told before the list: without that one it is right either way */
    memmove(gathered, gathered + 1, (size_t)--gathered_n * sizeof *gathered);
    reading_ends();
  }
  if (gathered_n < MOST) gathered[gathered_n++] = *o;
}

int tuner_reading(void) { return told_at && GetTickCount() - told_at < 25; }      /* stations come, one every two ms */
void tuner_asked(u32 f) { if (gathered_n && !reading && f != 0x60033) { lock_in(&lk); reading_ends(); lock_out(&lk); } }      /* the radio is asked something else than for one station after the other */
void tuner_heard(u32 f, const u32 *m, u32 n)           /* an answer of the radio, and what it was asked as far as that was seen; from the thread that reads along */
{
  station o;
  int b, what = read_station(m, n, &o, &b);
  u32 now = GetTickCount();
  if (!what || reading) return;                        /* our own questions: read_lists has the answers */
  lock_in(&lk);
  if (what != PLAYS && (f != 0x6002D /* the one that plays, told before the list */ || (b == DAB && o.place >= 0 && find(b, o.id) < 0))) { if (now - told_at > ASIDE) reading_ends(); listed(b, &o); told_at = now | 1; }
  else if (what != PLAYS) favourite(b, &o);
  else if (what == PLAYS) {
    int i = find(b, o.id);
    if (i >= 0) named(&s.at[b][i], &o);
  }
  lock_out(&lk);
}

static int step(int way, const char *who);
void tuner_told(const char *what, const char *t, u32 list, u32 way)      /* what the radio tells the unit's menu. And what stands where it was asked last, behind the answer: that of a button on the wheel is of which list, and which way */
{
  u32 v[4] = { 0, 0, 0, 0 };
  int k = 0;
  for (; *t && k < 4; t++) { if (*t >= '0' && *t <= '9') v[k] = v[k] * 10 + (u32)(*t - '0'); else if (*t == ',') k++; else return; }
  if (str_eq(what, "CurrentStationUpdated")) {
    if ((v[1] != 2 && v[1] != 3) || !v[2]) return;
    lock_in(&lk);
    if (s.now[v[1] - 2] != v[2]) { s.now[v[1] - 2] = v[2]; changed(2); }
    lock_out(&lk);
  } else if (str_eq(what, "ChangeStationFin")) {
    fin_done = v[2] ? 1 : 2; fin_job = v[1];
    if (v[2] || v[1] == job || list < 2 || list > 5 || way > 16 /* a station's number: that was no button */ || !radio_front() || !g_set.station_bar) return;
    int on = way == 2 ? 1 : -1;                        /* 2: the next one, 1: the one before */
    LOG("[tuner] the radio was asked for another station and refused, list %u, way %u: %s is taken from our own list", list, way, on > 0 ? "the next one" : "the one before");
    step(on, "the wheel");
  }
}

/* ---- the question ---- */
#define AT(off) (*(volatile u32 *)(queue + (off)))
enum { WRITTEN = 8, READ = 12, STATE = 16, WORDS = 20, ROOM = 0x10410 };      /* state: 0 free, 1 asked, 2 being read, 4 answered */
static volatile u8 *queue;
static HANDLE turn_, answered, wake;

static int reach(void)                                 /* 1: the radio's queue is there, and what wakes it */
{
  wchar_t w[64];
  int i = station_radio();
  if (queue) return 1;
  if (i < 0) { LOGE("[tuner] the unit has no program RADIO"); return 0; }
  wake = CreateEventW(0, 0, 0, L"EVHANDLER_EVNAME_RADIO.EXE");
  int is = GetLastError() == 183;                      /* the radio has made it, or nobody listens to it */
  if (!wake || !is) { LOGE("[tuner] what wakes the radio is not there"); if (wake) CloseHandle(wake); wake = 0; return 0; }
  wsprintfW(w, L"UI_FUNCDB_QUEUE_FUNCTION_%02d", i);
  HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, 4, 0, ROOM, w);
  is = GetLastError() == 183;
  volatile u8 *p = map && is ? MapViewOfFile(map, 0xF001F, 0, 0, ROOM) : 0;
  wsprintfW(w, L"UI_FUNCDB_QUEUE_SYNC_FUNCTION_%02d", i); turn_ = p ? CreateMutexW(0, 0, w) : 0;
  wsprintfW(w, L"UI_FUNCDB_SERVER_FUNCWAIT_%02d", i); answered = turn_ ? CreateEventW(0, 0, 0, w) : 0;
  if (!answered) {
    LOGE("[tuner] the radio's queue cannot be had, error %u", GetLastError());
    if (turn_) CloseHandle(turn_);
    if (p) UnmapViewOfFile((void *)p);
    if (map) CloseHandle(map);
    CloseHandle(wake); wake = turn_ = 0;
    return 0;
  }
  queue = p;
  LOG("[tuner] the radio's queue is number %d", i);
  return 1;
}
static int mine(void) { DWORD k = WaitForSingleObject(turn_, 1000); return k == 0 || k == 0x80; }
static void free_if(int a, int b) { if (mine()) { if (AT(STATE) == (u32)a || AT(STATE) == (u32)b) AT(STATE) = 0; ReleaseMutex(turn_); } }

/* 1: the radio has taken it, and `got` words of its answer are in `out`, 0 if another one has written there already. 0: another one is asking, soon again. -1: it does not answer */
static int put(const u32 *m, int n, u32 *out, int cap, int *got)
{
  int r = -1, met = 0;
  *got = 0;
  if (!mine()) return 0;
  if (AT(STATE) != 0) { ReleaseMutex(turn_); return 0; }
  for (int i = 0; i < n; i++) AT(WORDS + 4 * i) = m[i];
  AT(WRITTEN) = (u32)n * 4; AT(READ) = 0;
  __sync_synchronize();
  AT(STATE) = 1;
  SetEvent(wake);
  ReleaseMutex(turn_);
  for (u32 t = GetTickCount(); GetTickCount() - t < 3000; Sleep(1)) {
    u32 k = AT(STATE);
    if (k == 4) {                                      /* the radio waits for this before it goes on */
      int w = (int)(AT(WRITTEN) / 4);
      for (*got = w < 1 ? 1 : w < cap ? w : cap, w = 0; w < *got; w++) out[w] = AT(WORDS + 4 * w);
      free_if(4, 4); SetEvent(answered); r = 1; break;
    }
    if (k == 2) met = 1;
    if (k == 0 && met) { r = 1; break; }
    if (k == 1 && GetTickCount() - t > 1000) break;    /* nobody has woken up */
  }
  if (r < 0) { int reads = AT(STATE) == 2; free_if(1, 2); if (reads) SetEvent(answered); }      /* left standing, the unit's own next question would fail */
  return r;
}
static int ask(u32 list, u32 id)                       /* for a station; `job` is then the number of that job */
{
  const u32 m[4] = { 0x60005, list, id, 0 };
  u32 a[1];
  int n, r = put(m, 4, a, 1, &n);
  if (r > 0 && n) job = a[0];
  return r;
}

/* ---- the lists ---- */
/* As the page of the radio asks for them, seen in full in a V60 with an IHU 3.2:
 *   6002e                          0 or 1, whatever that says
 *   6002d, *, which, band, order   which, band, order, 1. All of FM: 1 2 5, all of DAB: 1 3 6, what the user has saved: 2 9 0
 *   6002f                          how many
 *   60031, from, n, *, 20 words    their numbers, in 20 words, and 1. n: at most 20, and no more than there are
 *   60033, number, *, a station    the station, see read_station, and 1
 * * is where the one who asks wants to have it, in its own memory, which the radio cannot reach: nothing is done with it. The station in the question is just the one that was asked for before */
#define ANSWER 128
static int say(const u32 *m, int n, u32 *a)            /* so many words of an answer, 0: none */
{
  int got = 0, r = 0;
  for (int i = 0; i < 20 && !r; i++) if (!(r = put(m, n, a, ANSWER, &got))) Sleep(10);
  return r > 0 ? got : 0;
}
static int read_list(u32 which, u32 band, u32 order)   /* how many, -1: it did not go, -2: a button was pressed meanwhile */
{
  static u32 a[ANSWER];
  static const u32 one[51] = { 0xbf, 0xffffffff, 3, 5, 0x330033, 0x330037, 0x200034, 3, 0x6b0053, 0x79, 0, 0, 4, 0x410044, 0x2b0042, 4, 0x410044, 0x2b0042, 2, 0, 0, 0, 0xffffffff, 0xffffffff, 6,
    0x320032, 0x330030, 0x320035, 0, 0, 0xffff, 1, 0, 0, 1, 0, 0, 1, 2, 1, 0, 9, 0x6f0050, 0x5f0070, 0x75004d, 0x690073, 0x63, 0xa, 0, 0, 2 };
  static u32 id[MOST];
  const u32 here = (u32)(size_t)a;
  u32 m[54] = { 0x6002E };
  int n, had = 0;
  if (say(m, 1, a) < 1) return -1;
                                                       /* 0 or 1. The unit's own page goes on with either, and the radio tells its lists */
  m[0] = 0x6002D; m[1] = here; m[2] = which; m[3] = band; m[4] = order;
  if (say(m, 5, a) < 4 || a[0] != which || a[1] != band || a[2] != order || a[3] != 1) return -1;
  m[0] = 0x6002F;
  if (say(m, 1, a) < 1 || a[0] > 1000) return -1;
  n = a[0] < MOST ? (int)a[0] : MOST;
  for (int i = 0; i < n; i += 20) {
    memset(m, 0, sizeof m);
    m[0] = 0x60031; m[1] = (u32)i; m[2] = (u32)(n - i < 20 ? n - i : 20); m[3] = here;
    if (say(m, 24, a) < 21 || a[20] != 1) return -1;
    for (int k = 0; k < (int)m[2]; k++) id[i + k] = a[k];
  }
  for (int i = 0; i < n; i++) {
    station o;
    int b, w;
    if (wish) return -2;
    m[0] = 0x60033; m[1] = id[i]; m[2] = here; memcpy(m + 3, one, sizeof one);
    w = say(m, 54, a);
    if (!w) return -1;
    if (read_station(a, (u32)w, &o, &b) < LISTED || o.id != id[i]) continue;
    lock_in(&lk); listed(b, &o); lock_out(&lk);
    had++;
  }
  lock_in(&lk);
  reading_ends();
  for (int b = 0; b < BANDS && had == (int)n; b++) for (int i = s.count[b] - 1; i >= 0; i--) {      /* who is not in it */
    station *x = &s.at[b][i];
    int k = 0;
    while (k < n && id[k] != x->id) k++;
    if (k < n) continue;
    if (which == 2) { if (x->place >= 0) { x->place = -1; changed(3); } }
    else if (b == (int)band - 2 && n >= 3 && x->place < 0 && x->id != s.now[b]) { take_out(b, i); changed(3); }
  }
  lock_out(&lk);
  return had;
}
static void read_lists(void)                           /* last the one of the band that plays, so that this is the one that the radio is left with, as its page does */
{
  static int tries;
  int fm_plays = radio_source() == 0x11, n[3] = { -1, -1, -1 };
  u32 t = GetTickCount();
  lists_due = 0;
  if (!reach()) { no_lists = 1; return; }
  mark_as(L"tuner.list", 1);
  reading = 1;
  lock_in(&lk); reading_ends(); lock_out(&lk);
  n[0] = read_list(2, 9, 0);
  for (int k = 0; k < 2 && n[0] >= 0 && (!k || n[1] >= 0); k++) n[1 + k] = (k != 0) == fm_plays ? read_list(1, 2, 5) : read_list(1, 3, 6);
  lock_in(&lk); reading_ends(); lock_out(&lk);
  reading = 0;
  mark_as(L"tuner.list", 0);
  int again = (n[0] == -2 || n[1] == -2 || n[2] == -2) && ++tries < 5;      /* a button goes first */
  if (!again) no_lists = 1;
  LOG("[tuner] the radio was asked for its lists: favourites %d, the other band %d, the one that plays %d (-1: no answer, -2: a button was pressed), in %u ms%s; known now: %d of FM, %d of DAB, saved ones %d and %d", n[0], n[1], n[2], GetTickCount() - t, again ? ", again later" : "",
      s.count[FM], s.count[DAB], saved_ones(FM), saved_ones(DAB));
}

/* ---- what the station says of itself: the song mostly, FM's radio text or that of DAB ---- */
/* 60014, number, *, eight times 0: that is eight empty texts to be filled in. The answer: the texts, and 1. Only the first was ever seen to hold something. Asked when TextInfoUpdated is told, as the
 * unit's own page does, and now and then, as the same word twice is not seen here; only while the page with the radio is on the screen */
static char said[200];                                 /* under lk */
static u32 said_of;
static volatile u32 text_due, text_at;
static void read_text(void)
{
  static u32 a[ANSWER + 1];
  char w[sizeof said];
  int b = radio_source() == 0x11 ? FM : DAB, n;
  u32 m[11] = { 0x60014, s.now[b], (u32)(size_t)a };
  text_due = 0; text_at = GetTickCount();
  if (!m[1] || !reach()) return;
  n = say(m, 11, a + 1);
  if (n < 9 || a[n] != 1 || !text(a, (u32)n + 1, 1, w, sizeof w)) w[0] = 0;
  for (int i = (int)strlen(w); i > 0 && w[i - 1] == ' '; i--) w[i - 1] = 0;
  lock_in(&lk); said_of = m[1]; memcpy(said, w, sizeof said); lock_out(&lk);
}
void tuner_text_new(void) { text_due = 1; }            /* from the thread that reads along */

static DWORD tuner_thread(void *unused)
{
  (void)unused;
  for (;;) {
    WaitForSingleObject(go, 0xFFFFFFFFu);
    if (lists_due && !wish) read_lists();
    if (text_due && !wish) read_text();
    while (wish) {
      if (GetTickCount() - wish_at < LAST) { Sleep(20); continue; }
      u32 id = wish, band = wish_band, t = GetTickCount();
      int r = 0, done = 0, from = band == FM ? 0x11 : 0x19, other = radio_source() != from, saved_one = 0;      /* other: the other band plays now */
      lock_in(&lk); { int i = find((int)band, id); saved_one = i >= 0 && s.at[band][i].place >= 0; } lock_out(&lk);
      if (!s.proved) mark(1);
      fin_job = job = 0xFFFFFFFFu;
      if (!reach()) r = -1;
      for (int i = 0; i < 20 && !r; i++) if (!(r = ask(other ? 1 : band == FM ? 2 : saved_one ? 5 : 1, id))) Sleep(50);
      if (!s.proved) mark(0);                          /* the radio has it, and goes on by itself. The unit may close this app while it does */
      while (r > 0 && !(done = job != 0xFFFFFFFFu && fin_job == job ? (int)fin_done : 0) && GetTickCount() - t < PATIENCE && !(s.now[band] == id && GetTickCount() - t > 1500) && (wish == id || GetTickCount() - t < 1500)) Sleep(20);
      if (r > 0 && other && done != 2) {               /* as the unit does when the page of the other band opens: the radio first, with list 1, and then the sound */
        radio_tune(from);
        while (radio_source() != from && GetTickCount() - t < PATIENCE + 3000) Sleep(20);
        if (radio_source() != from) { done = 2; LOG("[tuner] the car does not change over to that band"); }
      }
      int good = r > 0 && done != 2 && (done == 1 || s.now[band] == id || wish != id);      /* the last: another one was chosen meanwhile, and how this one went was not waited for */
      LOG("[tuner] the radio is asked for %s station %u: %s, job %d, after %u ms", band == FM ? "FM" : "DAB", id, r <= 0 ? "it does not take the question" : done == 1 ? "done" : done == 2 ? "refused" : "no word of it", (int)job, GetTickCount() - t);
      lock_in(&lk);
      if (good) { failed = 0; if (s.now[band] != id) s.now[band] = id; if (!s.proved) s.proved = done == 1; changed(2); }
      else { failed++; failed_at = GetTickCount() | 1; }
      if (wish == id) wish = 0;
      if (failed >= 3) { wish = 0; if (failed == 3) LOGE("[tuner] three times in vain: the radio is not asked again until the setting is chosen anew, or the app is started again"); }
      lock_out(&lk);
    }
  }
}

/* ---- the buttons ---- */
static int band_now(void) { int p = radio_source(); return p == 0x11 ? FM : p == 0x19 ? DAB : -1; }
static int list_now(int b)                             /* what the buttons go by. Under lk */
{
  int fm = saved_ones(FM), dab = saved_ones(DAB);
  return g_set.station_list == FAVOURITES && fm + dab > 1 ? FAVOURITES : g_set.station_list == BY_ITSELF && (b == FM ? fm : dab) > 1 ? BY_ITSELF : WHOLE_BAND;
}
/* of what the user has saved, in both bands or only in this one: the one after number i, or before it, and round again. Its band, -1: there is none */
static int favourite_from(int *i, int b, int both, int way)
{
  int at = *i >= 0 && s.at[b][*i].place >= 0 ? s.at[b][*i].place * BANDS + b : way > 0 ? -1 : 0x7FFFFFFF, next = -1, next_key = 0, end = -1, end_key = 0;
  for (int c = 0; c < BANDS; c++) for (int k = 0; k < s.count[c]; k++) {
    int key = s.at[c][k].place * BANDS + c;
    if (s.at[c][k].place < 0 || (!both && c != b)) continue;
    if ((key > at) == (way > 0) && key != at && (next < 0 || (key < next_key) == (way > 0))) { next = k * BANDS + c; next_key = key; }
    if (end < 0 || (key < end_key) == (way > 0)) { end = k * BANDS + c; end_key = key; }
  }
  if (next < 0) next = end;
  if (next < 0) return -1;
  *i = next / BANDS;
  return next % BANDS;
}
static int may(void) { return g_set.station_bar && !old_unit() && __atomic_load_n(&lk_made, __ATOMIC_ACQUIRE) && !hold && failed < 3; }
static int wanted_band(void) { int b = band_now(); return b >= 0 && wish ? (int)wish_band : b; }      /* a change from one band to the other takes a second or two */
static void want(int b, int i) { wish_band = (u32)b; wish_at = GetTickCount(); wish = s.at[b][i].id; }      /* under lk */
static int off_we_go(void)
{
  int none = 0;
  if (__atomic_compare_exchange_n(&begun, &none, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
    go = CreateEventW(0, 0, 0, 0);
    if (!go || !thread_start("tuner", tuner_thread, 0, 65536, 250)) { begun = 0; wish = 0; return 0; }
  }
  if (go) SetEvent(go);
  return 1;
}
static int step(int way, const char *who)              /* to the next station with a name, or the one before. Shown at once, asked for a moment later */
{
  if (band_now() < 0 || !may()) return 0;
  lock_in(&lk);
  int b = wanted_band(), n = s.count[b], i = find(b, wish ? wish : s.now[b]), k = 0, by = list_now(b), to = b;
  if (by != WHOLE_BAND) { to = favourite_from(&i, b, by == FAVOURITES, way); k = to < 0 ? n : 0; }
  else {
    if (i < 0) i = way > 0 ? -1 : n;
    for (; k < n; k++) { i = (i + way + n) % n; if (s.at[b][i].name[0]) break; }
  }
  if (k < n) want(to, i);
  lock_out(&lk);
  show_at = GetTickCount() | 1;
  LOG("[tuner] %s: %s%s", who, k < n ? way > 0 ? "the next station" : "the station before" : "no station is known yet", k < n && by != WHOLE_BAND ? ", of the favourites" : "");
  return k < n && off_we_go();
}
/* Another list, by hand: 1 FM, 2 DAB, 3 the favourites. Something of it plays then: what played last in that band, or its first one; the first favourite, if none of them plays. 0: the user is at it, so the bar stays */
void tuner_pick(int list)
{
  show_at = GetTickCount() | 1;
  if (!list || band_now() < 0 || !may()) return;
  lock_in(&lk);
  int b = wanted_band(), i = find(b, wish ? wish : s.now[b]), to = -1;
  if (list == 3) { if (i < 0 || s.at[b][i].place < 0) { i = -1; to = favourite_from(&i, b, 1, 1); } }
  else if (list - 1 != b) {
    to = list - 1; i = find(to, s.now[to]);
    for (int k = 0; i < 0 && k < s.count[to]; k++) if (s.at[to][k].name[0]) i = k;
    if (i < 0) to = -1;
  }
  if (to >= 0) want(to, i);
  lock_out(&lk);
  LOG("[tuner] the list is chosen: %s%s", list == 1 ? "FM" : list == 2 ? "DAB" : "the favourites", to < 0 ? "" : to != b ? ", and a station of the other band" : ", and a station of it");
  if (to >= 0) off_we_go();
}
static void line_of(char *line, int cap, u32 khz)
{
  line[0] = 0;
  if (khz % 100) fmt(line, cap, "%u.%u%u", khz / 1000, khz / 100 % 10, khz / 10 % 10); else if (khz) fmt(line, cap, "%u.%u", khz / 1000, khz / 100 % 10);
}
/* ---- the page with the radio ---- */
static void row_of(char *to, int cap, int *o, int b, const station *x)      /* band and number, name, and below it the band and the frequency */
{
  char hz[16];
  line_of(hz, sizeof hz, b == FM ? x->khz : 0);
  if (*o < cap - 100) *o += fmt(to + *o, cap - *o, "%s%d\t%s\t%s%s%s", *o ? "\n" : "", (b + 1) << 16 | (int)x->id, x->name[0] ? x->name : hz, b == FM ? "FM" : "DAB", hz[0] ? " " : "", hz);
}
int tuner_page(char *rows, int cap, int *now, char *words, int words_cap)      /* 0: the car's radio does not play; 1; 3: the radio did not follow. rows: the list that the buttons go by; now: what plays, as its row has it; words: what the station says */
{
  int b = band_now(), o = 0;
  rows[0] = words[0] = 0; *now = 0;
  if (b < 0 || !__atomic_load_n(&lk_made, __ATOMIC_ACQUIRE)) return 0;
  lock_in(&lk);
  b = wanted_band();
  u32 id = wish ? wish : s.now[b];
  int by = list_now(b);
  *now = (b + 1) << 16 | (int)id;
  if (by == WHOLE_BAND) { for (int k = 0; k < s.count[b]; k++) if (s.at[b][k].name[0]) row_of(rows, cap, &o, b, &s.at[b][k]); }
  else for (int key = -1;;) {                          /* by their place */
    int next = 0x7FFFFFFF, nb = 0, nk = 0;
    for (int c = 0; c < BANDS; c++) for (int k = 0; k < s.count[c] && (by == FAVOURITES || c == b); k++) {
      int q = s.at[c][k].place * BANDS + c;
      if (s.at[c][k].place >= 0 && q > key && q < next) { next = q; nb = c; nk = k; }
    }
    if (next == 0x7FFFFFFF) break;
    row_of(rows, cap, &o, nb, &s.at[nb][nk]); key = next;
  }
  int i = find(b, id);
  if (said_of == id && !wish && (i < 0 || !str_eq(said, s.at[b][i].name))) fmt(words, words_cap, "%s", said);
  lock_out(&lk);
  if (may() && !wish && (said_of != id || GetTickCount() - text_at > 15000)) text_due = 1;
  if (text_due && !wish && may() && GetTickCount() - text_at > 300) off_we_go();
  return failed && (failed >= 3 || GetTickCount() - failed_at < SAID) ? 3 : 1;
}
void tuner_go(int row)                                 /* this station, by a touch on its row */
{
  int b = (row >> 16) - 1, i = -1;
  if (b < 0 || b >= BANDS || band_now() < 0 || !may()) return;
  lock_in(&lk);
  i = find(b, (u32)row & 0xFFFF);
  if (i >= 0) want(b, i);
  lock_out(&lk);
  show_at = GetTickCount() | 1;
  LOG("[tuner] a station is touched%s", i < 0 ? ", which is not known any more" : "");
  if (i >= 0) off_we_go();
}
int tuner_lists(int *now)                              /* 1 FM, 2 DAB, 4 the favourites: of which something is known; now: 1, 2 or 3, what the buttons go by */
{
  int b = band_now(), has = 0;
  *now = 0;
  if (b < 0 || !__atomic_load_n(&lk_made, __ATOMIC_ACQUIRE)) return 0;
  lock_in(&lk);
  b = wanted_band();
  for (int c = 0; c < BANDS; c++) for (int k = 0; k < s.count[c]; k++) if (s.at[c][k].name[0]) has |= 1 << c;
  if (saved_ones(FM) + saved_ones(DAB) > 1) has |= 4;
  *now = list_now(b) == WHOLE_BAND ? b + 1 : 3;
  lock_out(&lk);
  return has;
}
void tuner_button(int way) { if (way) step(way > 0 ? 1 : -1, "a button"); else { int b = band_now(); if (b >= 0) hidden[b] = 1; } }      /* 0: the bar that only says what to do is sent away */
/* From the window, again and again: is it time to ask for the lists? */
static void lists_when_due(int b)
{
  static u32 since;
  static int was = -1;
  u32 now = GetTickCount();
  if (b != was) { was = b; since = now; }
  if (b < 0 || no_lists || lists_due || wish || !may() || station_radio() < 0 /* not found yet */ || !radio_front() || now - since < SETTLED || now - wish_at < 3000) return;
  lists_due = 1;
  if (!off_we_go()) no_lists = 1;
}
void tuner_dare(void) { if (hold) mark(0); if (no_lists) { mark_as(L"tuner.list", 0); no_lists = 0; } hold = failed = 0; hidden[FM] = hidden[DAB] = 0; }

int tuner_news(int *was) { int v = __atomic_load_n(&told_news, __ATOMIC_ACQUIRE); if (v == *was) return 0; *was = v; return 1; }
int tuner_code(int i, u32 *code, u32 *khz, char *name, int cap)  /* the i-th of all that are known. 0: there are no more */
{
  int r = 0;
  if (!__atomic_load_n(&lk_made, __ATOMIC_ACQUIRE)) return 0;
  lock_in(&lk);
  for (int b = 0; b < BANDS && !r; i -= s.count[b++]) if (i < s.count[b]) {
    const station *x = &s.at[b][i];
    *code = x->code[0] | (u32)x->code[1] << 8 | (u32)x->code[2] << 16;
    *khz = b == FM ? x->khz : 0;
    fmt(name, cap, "%s", x->name);
    r = 1;
  }
  lock_out(&lk);
  return r;
}


int tuner_plays(char *name, int cap, char *line, int line_cap)      /* 1: the car's radio plays this station. The frequency instead of a name that is not known */
{
  char hz[16];
  int b = wanted_band();
  name[0] = line[0] = 0;
  if (b < 0 || old_unit() || !__atomic_load_n(&lk_made, __ATOMIC_ACQUIRE)) return 0;
  lock_in(&lk);
  int i = find(b, wish ? wish : s.now[b]);
  if (i >= 0) { fmt(name, cap, "%s", s.at[b][i].name); line_of(hz, sizeof hz, b == FM ? s.at[b][i].khz : 0); }
  lock_out(&lk);
  if (i < 0) return 0;
  const char *band = b == FM ? "FM" : "DAB";
  if (!name[0]) fmt(name, cap, "%s %s", band, hz); else fmt(line, line_cap, "%s%s%s", band, hz[0] ? " " : "", hz);
  return 1;
}

/* for the bar. small: the view in which the wheel does nothing, so there the bar stays. 0: there is none. 1: a station and the buttons; 2: no stations are known yet; 3: the radio does not follow; 4: it is left alone after a bad end */
int tuner_bar(int *band, char *name, int cap, char *line, int line_cap, int small)
{
  static int before = -1;
  u32 khz = 0;
  int b = wanted_band(), named = 0;
  if (b != before) { before = b; if (b >= 0) show_at = GetTickCount() | 1; }
  line[0] = name[0] = 0; *band = b + 1;
  lists_when_due(b);
  if (b < 0 || !g_set.station_bar || g_set.station_bar == 3 || g_set.carlife || old_unit() || radio_source() == 0 || !__atomic_load_n(&lk_made, __ATOMIC_ACQUIRE)) return 0;
  lock_in(&lk);
  int i = find(b, wish ? wish : s.now[b]);
  for (int k = 0; k < s.count[b] && named < 2; k++) named += s.at[b][k].name[0] != 0;
  if (i >= 0) { fmt(name, cap, "%s", s.at[b][i].name); khz = s.at[b][i].khz; }
  lock_out(&lk);
  if (b == FM) line_of(line, line_cap, khz);
  if (hold || named < 2) return hidden[b] ? 0 : hold ? 4 : 2;
  if (g_set.station_bar == 2 && !small && (!show_at || GetTickCount() - show_at > SHOWN)) { show_at = 0; return 0; }
  return failed >= 3 || (failed && GetTickCount() - failed_at < SAID) ? 3 : 1;
}
