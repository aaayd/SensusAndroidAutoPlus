/* station.c - reads along what the unit's menu asks the car's radio, what it answers and what it tells the menu, for tuner.c. The unit's programs call each other through shared memory: each has a
 * queue for what it is asked, with a list of whose they are, and there is one more for what they tell the unit's menu, HMIManager. The last one that was said stays there until the next. So they
 * are looked at a thousand times a second, but only with station_bar, and while the car's own sound plays. Nothing is ever written here, and no other program's queue is opened.
 *
 * That the unit's queues can be opened to be read is from Michael Schlatter Tao's pull request 61; how a question, its answer and what is told to the menu are laid out, and that they stay, is from
 * SensusCarPlay by klusekP (src/wheel.h, src/tiles.h). Both GPL-3.0; the code is our own.
 *   UI_FUNCDB_SHAREDINFO_MEMORY, behind its size: +80 how many programs, +88 + 128 * i the name of number i
 *   UI_FUNCDB_QUEUE_FUNCTION_ii, behind its size: +0 room, +4 written, +8 read, +c state (0 free, 1 asked, 4 answered), +10 the function, with the program's number in its upper half, and its
 *     values. An answer has the first of its values there instead
 *   UI_FUNCDB_QUEUE_EVENT, the same, but from +10 on what is told, one after the other: the program's name and the event's, each its length and 16-bit letters filled up to four bytes; 0; what
 *     follows: 0 nothing, 1 a number, 3 a text */
#include "unit.h"
#include "../ihu/thread.h"

#define PLACES 40
#define BYTES 0x10410u                                 /* each queue */
#define KEPT 128                                       /* so many words of a question or an answer are looked at */
#define HEAD 64                                        /* of what is told to the menu, to see that it is new */

static const volatile u32 *queue, *events, *list;
static volatile int number = -1, begun;
static volatile u32 wanted;                            /* when the car's own sound was last seen to play */

int station_radio(void) { return number; }             /* the number of the radio's queue, -1: not known */

static const volatile u32 *memory(const wchar_t *w, u32 bytes)      /* 0 if nobody has made it. Behind its size */
{
  HANDLE h = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, 4 /* PAGE_READWRITE, as it was made */, 0, bytes, w);
  DWORD e = GetLastError();
  if (!h) return 0;
  const volatile u32 *p = e == 183 /* it was there already */ ? MapViewOfFile(h, 4 /* only to be read */, 0, 0, 0) : 0;
  if (!p) CloseHandle(h);
  return p ? p + 1 : 0;
}

static void attach(void)                               /* the list may grow for some time after the unit's start */
{
  if (!list && !(list = memory(L"UI_FUNCDB_SHAREDINFO_MEMORY", 0x100))) return;
  int n = (int)list[0x80 / 4], most = ((int)list[-1] - 0x88) / 128;
  if (n > most) n = most;
  for (int i = 0; i < n && i < PLACES && number < 0; i++) {
    static const char name[] = "RADIO";
    const volatile WORD *w = (const volatile WORD *)list + (0x88 + 128 * i) / 2;
    int k = 0;
    while (name[k] && w[k] == (WORD)name[k]) k++;
    if (!name[k] && !w[k]) { number = i; LOG("[station] the car's radio is program %d of %d", i, n); }
  }
  if (number >= 0 && !queue) { wchar_t w[48]; wsprintfW(w, L"UI_FUNCDB_QUEUE_FUNCTION_%02d", number); queue = memory(w, BYTES); }
  if (!events) events = memory(L"UI_FUNCDB_QUEUE_EVENT", 0x100);
}

static void look(void)                                 /* what the radio is asked and answers */
{
  static u32 m[KEPT], was_word, was_state, asked;
  u32 state = queue[3], n = queue[1] / 4, word = (queue[4] * 31 ^ queue[5]) * 31 ^ queue[6];
  if (word == was_word && state == was_state) return;
  if (!n || n > KEPT) n = KEPT;
  for (u32 k = 0; k < n; k++) m[k] = queue[4 + k];     /* first of all: the next one may follow within a millisecond */
  for (u32 k = 0; k < n; k++) if (m[k] != queue[4 + k]) return;      /* it did: again at once */
  int asks = state ? state == 1 || state == 2 : m[0] >> 16 != 0, fresh = word != was_word || (asks && state && !was_state);
  was_word = word; was_state = state;
  if (!asks) { tuner_heard(asked, m, n); return; }
  if (fresh && m[0] >> 16) { asked = m[0]; tuner_asked(asked); }
}

static u32 sum(const u32 *m, u32 n, u32 s) { for (u32 i = 0; i < n; i++) s = (s ^ m[i]) * 0x01000193u; return s; }
static u32 word_of(const u32 *m, u32 at, u32 n, char *to, u32 cap)      /* a name of letters and digits, as it is told: the words that it takes, 0: it is none */
{
  u32 len = at < n ? m[at] : 0, words = (len * 2 + 3) / 4;
  if (!len || len >= cap || at + 1 + words > n) return 0;
  for (u32 i = 0; i < len; i++) { u32 c = m[at + 1 + i / 2] >> (i & 1) * 16 & 0xFFFF; if (c <= 32 || c >= 127) return 0; to[i] = (char)c; }
  to[len] = 0;
  return 1 + words;
}
static void listen(void)                               /* what is told to the menu */
{
  static u32 before[HEAD], m[HEAD * 6], last_written, last[24];
  u32 written = events[1] / 4, n = written, old = last_written < written ? last_written : 0;
  int same = written <= last_written;
  for (u32 i = 0; i < HEAD; i++) { m[i] = events[4 + i]; if (m[i] != before[i]) { before[i] = m[i]; same = 0; } }
  last_written = written;
  if (same) return;
  if (!n || n > HEAD * 6) n = n ? HEAD * 6 : HEAD;
  for (u32 i = HEAD; i < n; i++) m[i] = events[4 + i];
  u32 at = 0;
  for (int k = 0; k < 24 && at < n; k++) {
    char who[40], what[64], say[40];
    u32 a = word_of(m, at, n, who, sizeof who), b = a ? word_of(m, at + a, n, what, sizeof what) : 0, from = at + a + b;
    if (!b || from + 2 > n || m[from]) return;
    u32 kind = m[from + 1], end = from + 2 + (kind == 1), len = 0;
    if (kind == 3) { if (end >= n) return; len = m[end]; if (len > 400) return; end += 1 + (len * 2 + 3) / 4; }
    if (end > n) end = n;
    u32 all = sum(m + at, end - at, 11);
    at = end;
    if (last[k] == all && (!written || at <= old)) continue;      /* it is still the one from before */
    last[k] = all;
    for (char *c = who; *c; c++) if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 32);
    if (!str_eq(who, "RADIO")) continue;
    if (kind == 3 && len && len < 40 && word_of(m, from + 2, n, say, sizeof say)) tuner_told(what, say, queue ? queue[5] : 0, queue ? queue[6] : 0);
    if (str_eq(what, "TextInfoUpdated")) tuner_text_new();
  }
}

static DWORD watch(void *unused)
{
  u32 at = 0, kept = 0;
  (void)unused;
  tuner_load();
  Sleep(3000);                                         /* the unit starts, or changes over */
  attach();
  for (;;) {
    u32 now = GetTickCount();
    if (now - kept > 200) { kept = now; tuner_keep(); }
    if (now - __atomic_load_n(&wanted, __ATOMIC_ACQUIRE) > 1500) { Sleep(200); continue; }
    if (now - at > 5000) { at = now; attach(); }
    if (queue) look();
    if (events) listen();
    while (queue && tuner_reading() && GetTickCount() - now < 300) { look(); if (events) listen(); Sleep(0); }      /* the list of its stations, one every two milliseconds: none is to be missed */
    Sleep(1);
  }
  return 0;
}

void station_look(void)                                /* from the thread that knows the source, again and again while it is the car's own */
{
  if (old_unit() || !g_set.station_bar) return;
  __atomic_store_n(&wanted, GetTickCount(), __ATOMIC_RELEASE);
  if (!begun) { begun = 1; thread_start("station", watch, 0, 65536, 150); }
}
