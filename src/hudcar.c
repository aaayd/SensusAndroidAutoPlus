/* hudcar.c - the car's side of the head-up display: its DIMManager.exe, looked at; the queue into it; the requests it is given.
 *
 * DIMManager draws the turn signs of the car's own navigation, on the head-up display and in the driver display's place for
 * them. The car's HMI asks it over a piece of shared memory (a "FunctionDB queue": number 14 in an IHU 3.2) and three named objects: a lock for those
 * who write, an event that wakes DIMManager, and an event on which DIMManager waits until the caller has seen that the request
 * is done. The state word says where a request is:
 *     0 nobody   1 written, to be read   2 DIMManager reads it   4 DIMManager has done it and waits to be let go
 * That, and the requests, are from elliotnash's sensus-hud-research (MIT), which showed arrows on the head-up display of a 2019
 * XC60 from outside. All of this file was tried with a test program (HUDTest) in a 2021 V60 (IHU 3.2, head-up display 5, the 12.3-inch driver
 * display): 863 requests in three runs, all taken within 6 to 23 ms; see docs/HUD-OUTSIDE.md for what was seen.
 *
 * What it takes care of:
 *  - nothing is sent before DIMManager is known to be one of the two builds that hud/helper.c knows, an IHU 3.2's and an IHU
 *    3.0's, told apart as pull request 56 does it (hudcar_check, build_of). The requests were read from the 3.2's and tried
 *    with it alone: no request has been sent to a 3.0's from outside by anybody yet. The log says which file it is;
 *  - which queue is DIMManager's is looked up in the unit's own list of programs, and must be the one its build was asked over
 *    in a car (listed_at): in an IHU 3.0 queue 14 is another program's (pull request 61);
 *  - it writes only into DIMManager's own queue (one that was there before, with the sizes it has), with the lock held, and
 *    only when nobody else's request is in it;
 *  - DIMManager is always let go again: if that step were left out, its main thread would wait for good, and the driver
 *    display would stand still until the unit restarts. A request that a run of the app left behind in that state, because
 *    it ended in those milliseconds, is let go by the next one (hudq_left_behind);
 *  - a request that DIMManager does not take within a second is taken back, and the queue is as it was.
 * Nothing is written to the log while a request is under way. */
#include "hudout.h"
#include "hudwire.h"

_Static_assert(sizeof CAPTURED_DRAW / 4 == HUD_DRAW_WORDS, "the request to draw has 363 words");

/* ================= the car, looked at ================= */

typedef struct { DWORD size, usage, id, heap, module, threads, parent; LONG priority; DWORD flags; wchar_t exe[260]; DWORD base, key; } process_entry;

#define KNOWN_STAMP 0x60F0631Fu                        /* an IHU 3.2's DIMManager, built 2021-07-15 */
#define KNOWN_CODE  0x82D70u                           /* bytes of code */
#define KNOWN_SUM   0x6B0DACABu                        /* their CRC-32 */

static u32 crc32_more(u32 crc, const u8 *p, u32 n)
{
  static u32 table[256];
  if (!table[1]) for (u32 i = 0; i < 256; i++) { u32 v = i; for (int k = 0; k < 8; k++) v = v & 1 ? v >> 1 ^ 0xEDB88320u : v >> 1; table[i] = v; }
  crc = ~crc;
  while (n--) crc = crc >> 8 ^ table[(crc ^ *p++) & 255];
  return ~crc;
}

static int alike(const wchar_t *a, const char *b)
{
  for (; *a && *b; a++, b++) if ((*a | 32) != (*b | 32)) return 0;
  return !*a && !*b;
}

static int narrow(char *to, int cap, const wchar_t *w)  /* for the log */
{
  int n = 0;
  for (; w[n] && n < cap - 1; n++) to[n] = w[n] > 31 && w[n] < 127 ? (char)w[n] : '?';
  to[n] = 0;
  return n;
}

/* The file DIMManager was started from, for the log only: its date, and whether its code is that of the build all of this was
 * tried with in a car. It decides nothing (build_of does): so a report from another car says which build it was */
static void file_note(const wchar_t *path, hud_car *c)
{
  static u8 piece[4096], head[0x400];
  char name[200];
  DWORD got = 0;
  u32 n = 0, pe = 0, code_from = 0, code_sum = 0, code_left = 0;
  int dated = 0;
  narrow(name, sizeof name, path);
  HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
  if (h == INVALID_HANDLE_VALUE) { LOG("[hudout] DIMManager's file %s cannot be read, error %u", name, (u32)GetLastError()); return; }
  while (ReadFile(h, piece, sizeof piece, &got, 0) && got) {
    if (!n) {                                          /* the beginning: the header, and where the code lies in the file */
      memset(head, 0, sizeof head);
      memcpy(head, piece, got < sizeof head ? got : sizeof head);
      memcpy(&pe, head + 0x3C, 4);
      if (got >= sizeof head && head[0] == 'M' && head[1] == 'Z' && pe <= 0x300 && !(pe & 3) && !memcmp(head + pe, "PE\0\0", 4)) {
        u32 stamp, first, at_memory, raw_size;
        u16 optional;
        memcpy(&stamp, head + pe + 8, 4); memcpy(&optional, head + pe + 20, 2);
        first = pe + 24 + optional;                    /* the first part of the program: the code */
        c->stamp = stamp;
        if (first + 40 <= sizeof head) {
          memcpy(&at_memory, head + first + 12, 4); memcpy(&raw_size, head + first + 16, 4); memcpy(&code_from, head + first + 20, 4);
          if (stamp == KNOWN_STAMP && at_memory == 0x1000 && raw_size >= KNOWN_CODE) { dated = 1; code_left = KNOWN_CODE; }
        }
      }
      if (!dated) break;
    }
    if (code_left && n + got > code_from) {            /* the part of this piece that is code */
      u32 a = n < code_from ? code_from - n : 0, k = got - a;
      if (k > code_left) k = code_left;
      code_sum = crc32_more(code_sum, piece + a, k);
      code_left -= k;
    }
    n += got;
    if (dated && !code_left) break;
  }
  CloseHandle(h);
  c->code_sum = code_sum;
  if (dated && !code_left && code_sum == KNOWN_SUM) LOG("[hudout] DIMManager's file is %s, date %08x, code %08x: the build that this was tried with in a car", name, c->stamp, code_sum);
  else LOG("[hudout] DIMManager's file is %s, date %08x: not the build that this was tried with in a car (2021-07-15, date %08x)", name, c->stamp, KNOWN_STAMP);
}

/* ---- which DIMManager it is, as pull request 56 tells it (identify_car in its src/hud.c) ----
 * Each of the two builds that hud/helper.c knows keeps one object ("service") at a fixed place, that one keeps its window at
 * +0x30, and the window begins with the build's own table of functions. These three words are read out of DIMManager's memory
 * from outside, and whose table it is, is the build. The places are those of hud/helper.c. Nothing is written. */
static const struct { const char *name; u32 service, window_table; int queue; } builds[2] = {
  { "an IHU 3.2's, of 2021-07-15", 0x165244, 0x96864, 14 }, { "an IHU 3.0's, of 2019-09-04", 0x160A4C, 0x9395C, 13 } };
/* queue: the number of the queue over which that build takes its requests, which is also the upper half of each request's first
 * word. 14 was seen in three cars with an IHU 3.2 (sensus-hud-research, pull request 50, and the V60 of docs/HUD-OUTSIDE.md). 13 is
 * what pull request 61 reports from a car with an IHU 3.0, where 14 is the queue of a program for vehicle data, and a request
 * written there made the unit say "Failed to send vehicle data" and start again. So the number is never taken for granted: the
 * unit's own list has to have DIMManager at it (listed_at below), or nothing is sent. */
enum { WINDOW_AT = 0x30 };
typedef BOOL (*read_fn)(HANDLE, const void *, void *, DWORD, DWORD *);

static int word_at(read_fn rd, HANDLE process, u32 at, u32 *v)
{
  DWORD got = 0;
  *v = 0;
  return rd(process, (const void *)(size_t)at, v, 4, &got) && got == 4;
}

static int build_of(read_fn rd, HANDLE process, int *readable)      /* 0 or 1 of builds, -1: neither; readable: its memory could be read at all */
{
  *readable = 0;
  for (int i = 0; i < 2; i++) {
    u32 service, window, table;
    if (!word_at(rd, process, builds[i].service, &service)) continue;
    *readable = 1;
    if (!service || service & 3) continue;
    if (!word_at(rd, process, service + WINDOW_AT, &window) || !window || window & 3) continue;
    if (!word_at(rd, process, window, &table)) continue;
    if (table == builds[i].window_table) return i;
  }
  return -1;
}

static int listed_at(void);
static int queue_no = -1;                              /* the number of DIMManager's queue, once the unit's list has confirmed it */

static int kinds(hud_car *c)                           /* what the car's settings say, as DIMManager asks them */
{
  static u32 room[64];                                 /* an APS_SystemSetting has 108 bytes */
  HANDLE as = dll_load("AppSettingLib.dll");
  void *(*make)(void *) = dll_function(as, "??0APS_SystemSetting@@QAA@XZ");
  unsigned char (*ask)(void *) = dll_function(as, "?GetHeadUpDisplay@APS_SharedMemoryCarConfigGetter@@QAAEXZ");
  unsigned char (*ask_dim)(void *) = dll_function(as, "?GetCombinedInstrument@APS_SharedMemoryCarConfigGetter@@QAAEXZ");
  void (*drop)(void *) = dll_function(as, "??1APS_SystemSetting@@UAA@XZ");
  if (!make || !ask || !ask_dim || !drop) return 0;
  make(room);
  c->hud = ask(room) & 0xFF; c->dim = ask_dim(room) & 0xFF;
  drop(room);
  return 1;
}

int hudcar_check(hud_car *c)
{
  static process_entry p;
  static wchar_t where[260];
  memset(c, 0, sizeof *c);
  if (!kinds(c)) { LOG("[hudout] the car's settings cannot be asked for a head-up display: nothing is touched"); return HUD_CAR_NO_DISPLAY; }
  LOG("[hudout] the car says head-up display %d, driver display %d%s", c->hud, c->dim, c->hud == 2 || c->hud == 4 || c->hud == 5 ? "" : ": it has no head-up display, and nothing is touched");
  if (c->hud != 2 && c->hud != 4 && c->hud != 5) return HUD_CAR_NO_DISPLAY;

  HANDLE th = dll_load("toolhelp.dll"), core = dll_load("coredll.dll");
  HANDLE (*snapshot)(DWORD, DWORD) = dll_function(th, "CreateToolhelp32Snapshot");
  BOOL (*done)(HANDLE) = dll_function(th, "CloseToolhelp32Snapshot");
  BOOL (*first)(HANDLE, void *) = dll_function(th, "Process32First"), (*next)(HANDLE, void *) = dll_function(th, "Process32Next");
  HANDLE (*open)(DWORD, BOOL, DWORD) = dll_function(core, "OpenProcess");
  read_fn rd = dll_function(core, "ReadProcessMemory");
  static int noted;
  u32 id = 0, many = 0, all = 0;
  if (!snapshot || !done || !first || !next || !open || !rd) return HUD_CAR_NOT_RUNNING;
  HANDLE h = snapshot(2 | 0x40000000 /* the programs, without their heaps */, 0);
  if (!h || h == INVALID_HANDLE_VALUE) { LOG("[hudout] no list of programs, error %u", (u32)GetLastError()); return HUD_CAR_NOT_RUNNING; }
  p.size = sizeof p;
  if (first(h, &p)) do { if (alike(p.exe, "DIMManager.exe")) { id = p.id; many++; } p.size = sizeof p; } while (next(h, &p) && ++all < 200);
  done(h);
  if (many != 1) { LOG("[hudout] DIMManager.exe runs %u times: nothing can be shown", many); return HUD_CAR_NOT_RUNNING; }
  HANDLE process = open(0x0410 /* to ask about it and to read from it */, 0, id);
  int readable = 0, wide = 0, b = process ? build_of(rd, process, &readable) : -1;
  u32 e = (u32)GetLastError();
  if (!readable) {                                     /* pull request 56 opens it for everything, and reads it so in a car: the same then */
    if (process) CloseHandle(process);
    process = open(0x1F0FFF, 0, id); wide = 1;
    b = process ? build_of(rd, process, &readable) : -1;
    e = (u32)GetLastError();
  }
  where[0] = 0;
  if (process && !noted && GetModuleFileNameW(process, where, 259) && where[0]) { noted = 1; file_note(where, c); }
  if (process) CloseHandle(process);
  if (b < 0) {
    if (!readable) LOG("[hudout] DIMManager's memory cannot be read (error %u), so it is not known which build it is: it is left alone", e);
    else LOG("[hudout] DIMManager is neither of the two builds that are known, by its window: it is left alone");
    return HUD_CAR_OTHER_BUILD;
  }
  c->build = b;
  LOG("[hudout] the car's DIMManager is %s, by its window%s", builds[b].name, wide ? " (read after opening it as the helper's way does)" : "");
  int at = listed_at();
  if (at != builds[b].queue) {
    if (at == -1) LOG("[hudout] the unit's list of programs cannot be read, so it is not known which queue is DIMManager's: nothing is sent");
    else if (at >= 0) LOG("[hudout] the unit's list has DIMManager at %d, and this build was only ever asked over queue %d: nothing is sent", at, builds[b].queue);
    return HUD_CAR_OTHER_BUILD;
  }
  if (queue_no != at) hudq_close();
  queue_no = at;
  LOG("[hudout] the unit's list has DIMManager at %d: that is its queue", at);
  if (!hudq_open()) return HUD_CAR_NO_QUEUE;
  return HUD_CAR_OK;
}

/* ================= the queue ================= */

#define OFF_WRITTEN 0x08u                              /* bytes of the request */
#define OFF_READ    0x0Cu
#define OFF_STATE   0x10u
#define OFF_DATA    0x14u                              /* the request: its first word says what is asked */
#define MAP_BYTES   0x10410u
#define MOST_BYTES  0x10400u
#define ALREADY_THERE 183u                             /* ERROR_ALREADY_EXISTS */

static const wchar_t WAKE[]  = L"EVHANDLER_EVNAME_DIMMANAGER.EXE";

/* The unit keeps a list of the programs that take calls: UI_FUNCDB_SHAREDINFO_MEMORY, which src/wheel.c reads for the voice button
 * (its size first; then at +0x80 how many there are, and from +0x88 on 128 bytes for each with its name first). A program's place
 * in it is the number of its queue. DIMManager.exe is in it as "DIMMANAGER" (sensus-hud-research); the last one counts, should it
 * have been started again. Only read. -1: there is no such list, -2: DIMManager is not in it, and the log says who is. */
static int listed_at(void)
{
  static const char name[] = "DIMMANAGER";
  static int said;
  char t[400] = "";
  int at = -1, o = 0;
  SetLastError(0);
  HANDLE h = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE, 0, 0x100, L"UI_FUNCDB_SHAREDINFO_MEMORY");
  if (!h) return -1;
  const volatile u32 *p = GetLastError() == ALREADY_THERE ? MapViewOfFile(h, 4 /* FILE_MAP_READ */, 0, 0, 0) : 0;
  if (p && p[0] >= 0x88 + 128) {
    u32 room = (p[0] - 0x88) / 128, n = p[1 + 0x80 / 4];
    if (room > 40) room = 40;
    if (n > room) n = room;
    at = -2;
    for (int i = (int)n - 1; i >= 0 && at < 0; i--) {
      const volatile WORD *w = (const volatile WORD *)(p + 1) + (0x88 + 128 * i) / 2;
      u32 k = 0;
      while (k < sizeof name && (w[k] == (WORD)name[k] || (name[k] && w[k] == (WORD)(name[k] | 32)))) k++;
      if (k == sizeof name) at = i;
    }
    if (at < 0 && !said++) {
      for (u32 i = 0; i < n && o < 370; i++) {
        const volatile WORD *w = (const volatile WORD *)(p + 1) + (0x88 + 128 * i) / 2;
        if (o) t[o++] = ' ';
        for (int k = 0; k < 24 && w[k] && o < 395; k++) t[o++] = w[k] > 32 && w[k] < 127 ? (char)w[k] : '?';
      }
      t[o] = 0;
      LOG("[hudout] DIMManager is not in the unit's list of %u programs, so it is not known which queue is its own: nothing is sent. The list: %s", n, t);
    }
  }
  if (p) UnmapViewOfFile((void *)p);
  CloseHandle(h);
  return at;
}

static u32 ask(u32 what) { return (u32)queue_no << 16 | what; }      /* a request's first word: whose it is, and what is asked */

static volatile u8 *base;
static HANDLE map, lock_h, let_go, wake;

static u32 ld(u32 at) { return *(volatile u32 *)(base + at); }
static void st(u32 at, u32 v) { *(volatile u32 *)(base + at) = v; }

void hudq_close(void)
{
  if (base) UnmapViewOfFile((void *)base);
  if (map) CloseHandle(map);
  if (lock_h) CloseHandle(lock_h);
  if (let_go) CloseHandle(let_go);
  if (wake) CloseHandle(wake);
  base = 0; map = lock_h = let_go = wake = 0;
}

/* All four must have been there already: ones that this call made itself would be ours alone, and DIMManager would never look
 * at them. Such a one is closed again at once, which takes it away. */
int hudq_open(void)
{
  u32 e;
  wchar_t QUEUE[40], LOCK[40], LET_GO[40];
  if (base) return 1;
  if (queue_no < 0 || queue_no > 39) return 0;         /* not before the unit's list has said which one it is */
  wsprintfW(QUEUE, L"UI_FUNCDB_QUEUE_FUNCTION_%02d", queue_no);
  wsprintfW(LOCK, L"UI_FUNCDB_QUEUE_SYNC_FUNCTION_%02d", queue_no);
  wsprintfW(LET_GO, L"UI_FUNCDB_SERVER_FUNCWAIT_%02d", queue_no);
  map = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE, 0, MAP_BYTES, QUEUE);
  e = GetLastError();
  if (!map || e != ALREADY_THERE) { LOG("[hudout] DIMManager's queue is not there (error %u)", e); hudq_close(); return 0; }
  wake = CreateEventW(0, 0, 0, WAKE);
  e = GetLastError();
  if (!wake || e != ALREADY_THERE) { LOG("[hudout] the event that wakes DIMManager is not there (error %u)", e); hudq_close(); return 0; }
  lock_h = CreateMutexW(0, 0, LOCK);
  e = GetLastError();
  if (!lock_h || e != ALREADY_THERE) { LOG("[hudout] the queue's lock is not there (error %u)", e); hudq_close(); return 0; }
  let_go = CreateEventW(0, 0, 0, LET_GO);
  e = GetLastError();
  if (!let_go || e != ALREADY_THERE) { LOG("[hudout] the event that lets DIMManager go is not there (error %u)", e); hudq_close(); return 0; }
  base = (volatile u8 *)MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, MAP_BYTES);
  if (!base) { LOG("[hudout] DIMManager's queue cannot be looked into, error %u", (u32)GetLastError()); hudq_close(); return 0; }
  if (ld(0) != MAP_BYTES || ld(4) != MOST_BYTES) { LOG("[hudout] DIMManager's queue is not as it is known: sizes %x and %x", ld(0), ld(4)); hudq_close(); return 0; }
  return 1;
}

int hudq_peek(u32 *four)
{
  if (!base) return 0;
  four[0] = ld(OFF_WRITTEN); four[1] = ld(OFF_READ); four[2] = ld(OFF_STATE); four[3] = ld(OFF_DATA);
  return 1;
}

const char *hudq_word(int o)
{
  return o == Q_OK ? "taken" : o == Q_BUSY ? "not written: another request was in the queue" : o == Q_NOT_TAKEN ? "written, but DIMManager did not take it: taken back" :
         o == Q_NO_LOCK ? "not written: the queue's lock was not free" : o == Q_NOT_THERE ? "not written: the queue is not open" : o == Q_BAD_LENGTH ? "not written: a wrong length" : "nothing done";
}

/* The lock is also ours when its last owner ended while it held it (WAIT_ABANDONED, 0x80): taken for a failure, it would never be
 * given back, and the car's own HMI could not ask DIMManager for anything any more. As pull request 50 has it. */
static int take_lock(void) { DWORD r = WaitForSingleObject(lock_h, 2000); return r == WAIT_OBJECT_0 || r == 0x80; }

static void free_queue(int only_if, u32 state)         /* only_if: only when the state word is still `state` */
{
  if (!take_lock()) return;
  if (only_if ? ld(OFF_STATE) == state : ld(OFF_STATE) != 0) st(OFF_STATE, 0);
  ReleaseMutex(lock_h);
}

/* A caller that lives lets DIMManager go within milliseconds. The same request, done and not let go for two seconds, is one
 * whose caller has ended: DIMManager's main thread waits, and with it the driver display. It is let go as its caller would
 * have done it. */
int hudq_left_behind(void)
{
  u32 was[4], now[4], began = GetTickCount();
  if (!hudq_peek(was) || was[2] != 4) return 0;
  while (GetTickCount() - began < 2000) {
    Sleep(50);
    hudq_peek(now);
    if (now[2] != 4 || now[0] != was[0] || now[3] != was[3]) return 0;
  }
  free_queue(1, 4);
  SetEvent(let_go);
  LOG("[hudout] a request (%08x) had been done and never let go, as after a program that ended in that moment: DIMManager is let go", was[3]);
  return 1;
}

int hudq_send(const u32 *words, u32 n, q_trace *t)
{
  u32 bytes = n * 4, s, began;
  int let = 0, first_read = -1;
  memset(t, 0, sizeof *t);
  t->total = -1;
  if (!base) return Q_NOT_THERE;
  if (!n || bytes > MOST_BYTES) return Q_BAD_LENGTH;
  if (!take_lock()) return Q_NO_LOCK;
  s = ld(OFF_STATE);
  t->last = s;
  if (s != 0) { ReleaseMutex(lock_h); return Q_BUSY; }

  for (u32 i = 0; i < n; i++) st(OFF_DATA + i * 4, words[i]);
  st(OFF_WRITTEN, bytes);
  st(OFF_READ, 0);
  st(OFF_STATE, 1);
  SetEvent(wake);
  ReleaseMutex(lock_h);
  began = GetTickCount();

  for (int i = 0; i < 1000; i++) {                     /* five seconds at most */
    s = ld(OFF_STATE);
    t->last = s; t->total = (int)(GetTickCount() - began);
    if (s == 0) return Q_OK;
    if (s == 4 && !let) {                              /* done: the queue is free again, and DIMManager is let go */
      free_queue(1, 4);
      SetEvent(let_go);
      let = 1;
    } else if (s == 2) {
      if (first_read < 0) first_read = i;
      else if (i - first_read > 200 && !let) {         /* it has been reading for a second: let go all the same, so that it cannot wait for good */
        free_queue(0, 0);
        SetEvent(let_go);
        let = 1; t->forced = 1;
      }
    } else if (s == 1 && i >= 200) {                   /* nobody woke up in a second: the request is taken back */
      free_queue(1, 1);
      t->last = ld(OFF_STATE);
      return Q_NOT_TAKEN;
    }
    Sleep(5);
  }
  free_queue(0, 0);
  t->last = ld(OFF_STATE);
  t->total = (int)(GetTickCount() - began);
  return let ? Q_OK : Q_NOT_TAKEN;
}

/* ================= the requests =================
 *
 *   0x000E000D "draw this sign"   The car draws one of its own turn signs and keeps the pictures under two numbers, the number
 *                                 of a route and the number of a turn on it (always 1 here). When they are drawn, a request
 *                                 of one word, 0x00008000, passes through the queue: 0.26 to 1.7 s later, 0.64 s as a rule.
 *   0x000E0004 "show this"        Ten places: three lines of words on the driver display, its large sign, its lanes, its small
 *                                 sign, one unused, the head-up display's line of words, its sign, its lanes. A place with a
 *                                 sign names the two numbers. The car shows the request only if that sign has been drawn:
 *                                 else it leaves everything as it is. What is shown stays until something else is.
 *   0x000E000F "forget"           The car drops the signs of every route up to a number. It has room for twenty.
 *
 * A sign without lanes is asked for exactly as the captured request was: with the two pictures of lanes of the car it is from
 * (kinds 6 and 12) for no lanes at all, which is what every car so far was given. With lanes the pictures are those of this
 * car's displays, and stand where the car's own HMI puts them (read out of DIMManager by Android Auto+ 3.8.0, hud/helper.c):
 * tried with three lanes on a 12.3-inch driver display and a head-up display of kind 5. There the head-up display showed the
 * lanes below the sign and no line of words any more. Asked for the picture of the other kind of head-up display (12 for a 5),
 * it showed no lanes and kept its words, and the driver display had its lanes all the same: that is how the lanes are kept
 * off the head-up display, which is how it comes (hud_lanes in settings.txt). */

enum { D_TURN = 67, D_ROUTE = 68, D_SYMBOL = 70, D_CONNECT = 71, D_ROUTE_DIR = 72, D_KEEP_LEFT = 74, D_DIRECTION = 76, D_LINK = 77, D_PLOT = 78,
       D_PICTURES = 85, D_PICTURE_KINDS = 86, D_PICTURE_USED = 134, D_LANES_X = 260, D_LANES_Y = 276, D_LANES = 292, D_LANES_OPEN = 297, D_LANES_TAKE = 313, D_LANES_BEST = 329 };

u32 hudq_draw(u32 *g, const hud_arrow *a, u32 route, const hud_car *c, int lanes_up, int *dim_lanes, int *hud_lanes)
{
  memcpy(g, CAPTURED_DRAW, sizeof CAPTURED_DRAW);
  g[0] = ask(0x000D);
  g[D_TURN] = 1; g[D_ROUTE] = route;
  g[D_SYMBOL] = a->symbol; g[D_CONNECT] = 0; g[D_ROUTE_DIR] = a->route; g[D_KEEP_LEFT] = a->keep_left;
  g[D_DIRECTION] = a->direction; g[D_LINK] = a->link; g[D_PLOT] = a->plot;
  g[D_LANES] = 0;
  for (int i = 0; i < 48; i++) g[D_LANES_OPEN + i] = 0;
  *dim_lanes = *hud_lanes = 0;
  if (a->lanes > 0 && a->lanes <= HUDOUT_LANES && (c->dim == 1 || c->dim == 2)) {
    u32 n = a->lanes;
    *dim_lanes = c->dim == 1 ? 4 : 6; *hud_lanes = (c->hud == 4) == (lanes_up != 0) ? 12 : 9;      /* not there: the picture of the other kind of head-up display, which this one does not show */
    g[D_PICTURES] = 2; g[D_PICTURE_KINDS] = (u32)*dim_lanes; g[D_PICTURE_KINDS + 1] = (u32)*hud_lanes; g[D_PICTURE_USED] = g[D_PICTURE_USED + 1] = 1;
    g[D_LANES_X] = (c->dim == 1 ? 252u : 378u) - 30u * n; g[D_LANES_X + 1] = (*hud_lanes == 12 ? 17u : 12u) * (8u - n);
    g[D_LANES_Y] = c->dim == 1 ? 46 : 1; g[D_LANES_Y + 1] = 0;
    g[D_LANES] = n;
    for (u32 i = 0; i < n; i++) { g[D_LANES_OPEN + i] = a->open[i]; g[D_LANES_TAKE + i] = a->take[i]; g[D_LANES_BEST + i] = a->best[i]; }
  }
  return HUD_DRAW_WORDS;
}

static int utf16_from_utf8(u16 *out, int cap, const char *s)
{
  int n = 0;
  const u8 *p = (const u8 *)s;
  while (*p && n < cap - 2) {
    u32 c = *p++;
    int more = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
    if (more < 0) { c = '?'; more = 0; }
    else if (more) c &= 0x3F >> more;
    for (; more > 0 && (*p & 0xC0) == 0x80; more--) c = c << 6 | (*p++ & 0x3F);
    if (more) c = '?';
    if (c >= 0x10000) { c -= 0x10000; out[n++] = (u16)(0xD800 | c >> 10); out[n++] = (u16)(0xDC00 | (c & 0x3FF)); }
    else out[n++] = (u16)c;
  }
  out[n] = 0;
  return n;
}

/* a text as the car has it in a request: its length, then two letters (of 16 bits) to a word */
static void put_text(u32 *a, u32 *w, const u16 *s, int n)
{
  u32 half = 0;
  a[(*w)++] = (u32)n;
  for (int i = 0; i < n; i++) { if (i & 1) a[(*w)++] = half | (u32)s[i] << 16; else half = s[i]; }
  if (n & 1) a[(*w)++] = half;
}

u32 hudq_show(u32 *a, u32 route, int arrow, int dim_lanes, int hud_lanes, const char *label, const char *distance, const char *road, const char *line)
{
  static const u32 number[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };
  static const u32 centred[16] = { 0, 0, 0, 1, 1, 1, 1, 1, 1, 1 }, cut[16] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
  static const u32 KINDS_SIGN[16]  = { 1, 1, 1, 0x21, 0x26, 0x27, 0, 1, 0x2A, 0x2C };      /* as captured: the pictures of a sign that was drawn without lanes */
  static const u32 KINDS_WORDS[16] = { 1, 1, 1, 0, 0, 0, 0, 1, 0, 0 };
  static u16 wide_text[16][92];                        /* the texts are UTF-8 here, 16-bit letters there; 90 at most */
  const char *text[16] = { label, distance, road, 0, 0, 0, 0, line };
  u32 kinds[16], w = 0;
  int len[16];
  memcpy(kinds, arrow ? KINDS_SIGN : KINDS_WORDS, sizeof kinds);
  if (arrow && (dim_lanes || hud_lanes)) { kinds[4] = dim_lanes ? 0x20u + (u32)dim_lanes : 0; kinds[9] = hud_lanes ? 0x20u + (u32)hud_lanes : 0; }
  for (int i = 0; i < 16; i++) len[i] = text[i] ? utf16_from_utf8(wide_text[i], 92, text[i]) : 0;
  a[w++] = ask(0x0004);
  a[w++] = 1;                                          /* the head is there */
  a[w++] = arrow && dim_lanes == 4 ? 2 : 1;            /* 1: show; 2: as the car's HMI asks when lanes go to the 8-inch driver display */
  a[w++] = 1;
  a[w++] = 10;
  a[w++] = 1;                                          /* the places are there */
  for (int i = 0; i < 16; i++) a[w++] = number[i];
  for (int i = 0; i < 16; i++) a[w++] = kinds[i];      /* 1: words; 0x20 + the kind of a picture of the sign; 0: nothing */
  for (int i = 0; i < 16; i++) a[w++] = centred[i];
  for (int i = 0; i < 16; i++) a[w++] = cut[i];
  for (int i = 0; i < 16; i++) a[w++] = 0;
  for (int i = 0; i < 16; i++) a[w++] = (u32)len[i];
  for (int i = 0; i < 16; i++) put_text(a, &w, wide_text[i], len[i]);
  a[w++] = route;
  a[w++] = arrow ? 1u : 0xFFFFFFFFu;                   /* a turn of -1 is shown whatever has been drawn */
  a[w++] = 0xFFFFFFFFu;
  a[w++] = 0;                                          /* the head-up display shows the sign itself */
  a[w++] = 1;
  return w;
}

u32 hudq_away(u32 *a)                                  /* the captured request with "take away" and no places, as the project it is from sends it */
{
  memcpy(a, CAPTURED_AWAY, sizeof CAPTURED_AWAY);
  a[0] = ask(0x0004);
  a[2] = 0; a[4] = 0;
  return sizeof CAPTURED_AWAY / 4;
}

u32 hudq_forget(u32 *a, u32 route)
{
  a[0] = ask(0x000F);
  a[1] = route;
  return 2;
}
