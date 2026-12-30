/* hud.c - the next turn on the windscreen's head-up display, and beside it in the driver display as the car's own navigation shows it there.
 *
 * On an IHU 3.2 it is given to the car's DIMManager.exe over its own queue: hudqueue.c. The way for a 3.0, or with hud_library = 1, is a file inside
 * DIMManager.exe: hud/helper.c, which says how. In a 3.2 car DIMManager loaded that file and never called its entry. Here is all that comes before: the setting, which is
 * off as it comes; whether the car has a head-up display at all; having DIMManager load the helper, the first time that a phone guides; and
 * then what is to be seen, in the car's own numbers, in a piece of memory that both see. A car without a head-up display is only asked for
 * it, and nothing else happens.
 *
 * As with guide.c, nothing here can be tried on a PC. So a mark is kept from before the helper is loaded until something has been on the
 * displays for a few seconds (hud.try): after a run that ended in between, and after a fault in the helper or an end of DIMManager, all of
 * this is left alone until the setting is chosen anew. */
#include "unit.h"
#include "round.h"
#include "hudpic.h"
#include "../hud/wire.h"
#include "hudqueue.h"
#include "hudmem.h"

static volatile int hold, closing, state;                     /* state 0: not begun, 1: the thread runs, 2: it has given up in this run */
static hud_share *share;
static hud_picture *picture;                          /* 0: there is no memory for it, and the car's arrow stays */

static void marker(wchar_t *w) { wsprintfW(w, L"%shud.try", g_data); }
/* What is in it says how far the last run came, if it ended without a word (see hud_check). It is there for the first minute: one restart of the unit came 11 seconds
 * after the start of the app, one 13 seconds after the car had set off */
enum { MARK_NONE, MARK_BEGUN, MARK_ONCE, MARK_TWICE, CAREFUL = 8000, PROVEN = 60000 };
static int ended_once;
static volatile int queue_mark;                        /* over the queue: the mark is there */
static void mark(int on)
{
  wchar_t w[320];
  marker(w);
  if (!on) { DeleteFileW(w); return; }
  log_flush();
  HANDLE f = CreateFileW(w, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | 0x80000000u, 0);      /* written through, as in guide.c */
  char c = (char)('0' + on);
  DWORD n;
  if (f != INVALID_HANDLE_VALUE) { WriteFile(f, &c, 1, &n, 0); FlushFileBuffers(f); CloseHandle(f); }
}
static volatile int mending;
static DWORD mend(void *unused) { (void)unused; hudq_open(); __atomic_store_n(&mending, 0, __ATOMIC_RELEASE); return 0; }
void hud_check(void)                                   /* at the start, as guide_check */
{
  wchar_t w[320];
  if (hudq_left()) {                                   /* also if the setting is off by now, or it is left alone: DIMManager may still wait for the end of our last call */
    mending = 1;
    if (!thread_start("head-up display's queue", mend, 0, 0, 252)) mending = 0;
  }
  marker(w);
  if (!ihu_file_exists(w)) return;
  HANDLE f = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
  char c = 0;
  DWORD n = 0;
  if (f != INVALID_HANDLE_VALUE) { ReadFile(f, &c, 1, &n, 0); CloseHandle(f); }
  if (n == 1 && c == '0' + MARK_ONCE) { ended_once = 1; LOG("[hud] the last run ended without a word in its first minute with the head-up display: once more, and it is left alone"); return; }
  hold = 1;
  LOGE("[hud] the last run ended badly with the head-up display: it is left alone until the setting is chosen anew");
}
void hud_dare(void) { if (hold || ended_once) { if (!queue_mark) mark(0); hold = ended_once = 0; } }

/* ---- a turn in the car's numbers: what DIMManager's own tables make of them is an arrow of the car's. 0: there is no arrow, only words ---- */
static int hud_sign(hud_turn *t, int sign, int angle)
{
  int right = 0;
  t->symbol = 1; t->direction = t->keep_left = 0; t->link = 19; t->plot = 1; t->route = 0;
  switch (sign) {
  case AA_SIGN_STRAIGHT: break;
  case AA_SIGN_SLIGHT_LEFT: t->direction = 7; break;
  case AA_SIGN_SLIGHT_RIGHT: t->direction = 1; break;
  case AA_SIGN_LEFT: t->direction = 6; break;
  case AA_SIGN_RIGHT: t->direction = 2; break;
  case AA_SIGN_SHARP_LEFT: t->direction = 5; break;
  case AA_SIGN_SHARP_RIGHT: t->direction = 3; break;
  case AA_SIGN_U_RIGHT: right = 1; /* fall through */
  case AA_SIGN_U_LEFT: t->symbol = 2; t->keep_left = right; return 1;
  case AA_SIGN_FORK_LEFT: t->symbol = 4; t->plot = 20; t->direction = 7; break;
  case AA_SIGN_FORK_RIGHT: t->symbol = 4; t->plot = 20; t->direction = 1; break;
  case AA_SIGN_FERRY: t->symbol = 256; break;
  case AA_SIGN_THERE: t->symbol = 64; t->link = 1; break;
  case AA_SIGN_ROUND_LEFT: case AA_SIGN_ROUND_RIGHT: {
    int b = round_bearing(sign == AA_SIGN_ROUND_LEFT, angle);      /* clockwise from straight on */
    if (b < 0) return 0;
    t->symbol = 16; t->plot = 12; t->keep_left = sign == AA_SIGN_ROUND_LEFT;
    t->direction = (2 * b + 45) / 90 % 8; t->route = (b + 15) / 30 % 12;
    return 1; }
  default: return 0;                                   /* the phone does not say which: a wrong arrow is worse than none */
  }
  t->route = t->direction * 2;
  return 1;
}

/* The lanes, see AA_EV_LANES. None at all if one of them is not understood, or if there may be more than came */
static int read_lanes(hud_turn *t, const char *s)      /* 0: not lanes that the car can draw */
{
  static const u8 bit[10] = { 0, 1, 128, 2, 64, 4, 32, 8, 16, 16 };      /* of LaneShape: straight on, slight left and right, left, right, sharp left, right, back to the left, to the right */
  int n = 0, back = 0;
  if (!*s) return 0;
  for (; ; s++) {
    if (!*s || *s == ' ') {
      if (!t->open[n] || t->take[n] & (t->take[n] - 1)) return 0;      /* no arrow, or two to follow */
      n++;
      if (!*s) break;
      if (n >= HUD_LANES - 1) return 0;
      continue;
    }
    int follow = *s >= 'A', shape = follow ? *s - 'A' : *s - '0';
    if (shape < 1 || shape > 9) return 0;
    t->open[n] |= bit[shape];
    if (follow) { t->take[n] |= bit[shape]; t->best[n] = 1; }
    if (shape >= 8) back |= shape - 7;
  }
  if (back == 3) return 0;
  t->lanes_left = back == 2;
  t->lanes = n;
  return 1;
}

static void no_lanes(hud_turn *t)
{
  t->lanes = t->lanes_left = 0;
  memset(t->open, 0, sizeof t->open); memset(t->take, 0, sizeof t->take); memset(t->best, 0, sizeof t->best);
}

static void hud_lanes(hud_turn *t, const char *s)
{
  no_lanes(t);
  if (!read_lanes(t, s)) no_lanes(t);
}

static void wide(wchar_t *to, int cap, const char *s)
{
  static wchar_t w[400];
  int n = MultiByteToWideChar(65001, 0, s, -1, w, 400), i = 0;
  if (n > 0) for (; w[i] && i < cap - 1; i++) to[i] = w[i];
  for (; i < cap; i++) to[i] = 0;
}

static void turn_of(hud_turn *t, const ui_state *u)
{
  static hud_turn was;
  static u32 number;
  static char s[400];
  memset(t, 0, sizeof *t);
  t->active = g_set.hud_guidance && !closing && u->stage == AA_RUNNING && u->guiding;
  if (!t->active) return;
  t->arrow = hud_sign(t, u->sign, u->exit_angle);
  if (u->sign == AA_SIGN_THERE) t->direction = u->guiding == 2 ? 7 : u->guiding == 3 ? 1 : 0;      /* hudqueue.c: the side of the end */
  if (!t->arrow) t->symbol = t->direction = t->keep_left = t->link = t->plot = t->route = 0;
  hud_lanes(t, t->arrow ? u->lanes : "");
  t->turn = number;
  const char *word = u->sign == AA_SIGN_ROUND_LEFT || u->sign == AA_SIGN_ROUND_RIGHT ? "Roundabout" : u->sign == AA_SIGN_MERGE ? "Merge" : "";
  if (word[0] && u->exit > 0) fmt(s, sizeof s, "%s, exit %d", word, u->exit); else fmt(s, sizeof s, "%s", word);
  wide(t->label, 32, s);
  wide(t->far, 32, u->distance);
  wide(t->road, 64, u->turn);
  int o = (int)strlen(s);
  fmt(s + o, (int)sizeof s - o, "%s%s%s%s", o && u->distance[0] ? " " : "", u->distance, (o || u->distance[0]) && u->turn[0] ? " " : "", u->turn);
  wide(t->line, 128, s);
  if (!number || memcmp(&t->arrow, &was.arrow, offsetof(hud_turn, label) - offsetof(hud_turn, arrow))) { number++; t->turn = number; memcpy(&was, t, sizeof was); }
}

/* The phone stops guiding for a moment many times in a drive, also when it is asked for another way or its map is touched. The turn stays for that long:
 * without it the car takes its whole guidance off the displays and puts it on again. If the phone says that it goes on, until it names the next turn. */
#define PAUSE 3000
#define PAUSE_MOST 15000
static void over_a_pause(ui_state *u, u32 now)
{
  static ui_state last;
  static u32 since;                                    /* 0: it guides */
  if (!g_set.hud_guidance || closing || u->stage != AA_RUNNING) { last.guiding = 0; since = 0; return; }
  if (u->guiding) { memcpy(&last, u, sizeof last); since = 0; return; }
  if (!last.guiding) return;
  if (!since) since = now ? now : 1;
  if (now - since >= (u32)(u->again ? PAUSE_MOST : PAUSE)) { last.guiding = 0; return; }
  if (u->distance[0]) { memcpy(last.distance, u->distance, sizeof last.distance); last.metres = u->metres; last.seconds = u->seconds; }
  memcpy(u, &last, sizeof last);
}

/* The song on the head-up display, which has one line for words. Some players put the line that is just sung into the title: that comes as a new title. What is shown
 * goes to the head-up display only, the driver display has a place of its own for it */
static int song(const ui_state *u) { return g_set.hud_song && !closing && u->stage == AA_RUNNING && u->title[0]; }
/* Time for something else than the turn: it is far away, or the car has not set off yet ("Head east", in 0 m) */
static int quiet(const ui_state *u) { return u->metres > 300 || (!u->metres && u->sign == AA_SIGN_STRAIGHT); }

/* The display has room for about 16 letters or 8 signs of Japanese and ends the rest in dots (seen in a car). So what is longer comes in parts, one after the other */
enum { ROOM = 16, PART = 2500 };
static int broad(wchar_t c) { return (u16)c < 0x1100 || ((u16)c >= 0xFF61 && (u16)c <= 0xFF9F) ? 1 : 2; }
static int part_of(const wchar_t *s, int room, int want, wchar_t *to, int cap)      /* how many parts there are; the one that is wanted goes to `to` */
{
  int count = 0;
  to[0] = 0;
  for (;;) {
    while (*s == ' ' || (count && *s == '/' && s[1] == ' ')) s++;
    if (!*s) return count;
    int n = 0, w = 0, space = 0, slash = 0;
    while (s[n] && w + broad(s[n]) <= room) {
      if (n && s[n] == ' ') { if (s[n + 1] == '/' && s[n + 2] == ' ') slash = n; else if (w * 3 >= room) space = n; }
      w += broad(s[n++]);
      if (s[n - 1] == '-' && w * 3 >= room) space = n;      /* behind a hyphen too */
    }
    if (s[n] && s[n] != ' ') n = slash ? slash : space ? space : n ? n : 1;
    else if (s[n] && slash && !(s[n + 1] == '/' && s[n + 2] == ' ')) n = slash;      /* rather a whole thing than half of the next */
    if (n > 1 && (s[n] & 0xFC00) == 0xDC00 && (s[n - 1] & 0xFC00) == 0xD800) n--;      /* not through the middle of a sign */
    if (count++ == want) { int o = 0; for (; o < n && o < cap - 1; o++) to[o] = s[o]; to[o] = 0; }
    s += n;
  }
}

/* hud_song = 3: the words of the song two rows at a time, for the place of the arrow. All of a song's at once, as each has to be made before it is sung */
enum { SCREENS = 1200, SHORT = 3500 };                 /* SHORT: ms. A row that is there for less than that comes together with the next one */
static hud_screen *screen;
static wchar_t beside[128];                            /* what is in the line for words while the words of the song are at the arrow: the title and who plays it, and the time of day if that is wanted */
static int screens;
static u32 screens_of, screens_new;                    /* the song they are of, and the one whose lines come in */
static void narrow(char *to, const wchar_t *s)         /* at most ROOM wide: that fits a row */
{
  int o = 0;
  while (*s && o < 48) {
    u32 c = (u16)*s++;
    if (c >= 0xD800 && c < 0xDC00 && (*s & 0xFC00) == 0xDC00) c = 0x10000 + ((c - 0xD800) << 10) + ((u16)*s++ - 0xDC00);
    if (c < 0x80) to[o++] = (char)c;
    else if (c < 0x800) { to[o++] = (char)(0xC0 | c >> 6); to[o++] = (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { to[o++] = (char)(0xE0 | c >> 12); to[o++] = (char)(0x80 | (c >> 6 & 63)); to[o++] = (char)(0x80 | (c & 63)); }
    else { to[o++] = (char)(0xF0 | c >> 18); to[o++] = (char)(0x80 | (c >> 12 & 63)); to[o++] = (char)(0x80 | (c >> 6 & 63)); to[o++] = (char)(0x80 | (c & 63)); }
  }
  to[o] = 0;
}
static void take_line(int at, int lasts, const char *s)
{
  static wchar_t body[256], row[20];
  if (screens_of != screens_new) { screens_of = screens_new; screens = 0; }
  wide(body, 256, s);
  int rows = part_of(body, ROOM, 0, row, 20), n = (rows + 1) / 2;
  hud_screen *last = screens ? screen + screens - 1 : 0;
  if (rows == 1 && last && !last->row[1][0] && last->until == at && last->until - last->at < SHORT) { narrow(last->row[1], row); last->until = at + lasts; return; }
  for (int i = 0; i < n && screens < SCREENS; i++) {
    hud_screen *to = screen + screens++;
    memset(to, 0, sizeof *to);
    to->id = screens_of * 2048 + (u32)screens; to->at = at + lasts * i / n; to->until = at + lasts * (i + 1) / n;
    for (int r = 0; r < 2 && 2 * i + r < rows; r++) { part_of(body, ROOM, 2 * i + r, row, 20); narrow(to->row[r], row); }
  }
}
static void tell_screens(const ui_state *u, int alone)
{
  hudq_screens(0, 0, 0, beside);
  if (!alone || g_set.hud_song != 3 || !u->playing || !session_stands()) return;      /* while the car drives they are in the line for words */
  if (!screen && !(screen = ihu_alloc(SCREENS * sizeof *screen))) return;
  if (!lyrics_all(u, &screens_new, take_line)) return;
  if (screens_of != screens_new) { screens_of = screens_new; screens = 0; }      /* a song without any */
  hudq_screens(screen, screens, u->place + LYRICS_EARLY, beside);
}

/* How long one has driven. The car says only whether it drives; ten minutes without it are a rest */
static u32 driven(u32 now)                             /* in minutes */
{
  static u32 since, last;
  if (session_restricted()) { last = now ? now : 1; if (!since) since = last; }
  else if (since && now - last >= 600000) since = 0;
  return since ? (now - since) / 60000 : 0;
}

/* The one line for words on the head-up display: the turn, and far from it by turns when the end is reached, the song, and the time of day */
static int words(hud_turn *t, const ui_state *u, u32 minutes, u32 now)      /* 1: there is no route, only these words */
{
  enum { TURN, END, SONG, CLOCK, KINDS };
  static char was[170], s[400];
  static wchar_t body[KINDS][256], road[256], part[128], sung[256];
  static u32 played, since;
  static int at, news, guided;                                 /* news: the song is there because its title is new, also nearer to the turn */
  int route = t->active, far = route && quiet(u), there[KINDS] = { route, 0, 0, 0 }, fresh = 0;
  char left[40] = "";
  memset(body, 0, sizeof body);
  if (route) {
    int o = (int)ihu_wcslen(t->label);
    memcpy(body[TURN], t->label, (size_t)o * sizeof(wchar_t));
    if (o) body[TURN][o++] = ' ';
    wide(body[TURN] + o, 256 - o, u->turn);
  }
  if (far && g_set.hud_arrival && (u->arrival[0] || u->to_end)) {
    if (u->to_end) ui_minutes(left, sizeof left, u->to_end);
    fmt(s, sizeof s, "%s%s%s%s%s", u->arrival, u->arrival[0] && left[0] ? " / " : "", left, u->left[0] ? " / " : "", u->left);
    wide(body[END], 256, s); there[END] = 1;
  }
  if (!song(u)) { was[0] = 0; played = 0; }
  else {
    if (u->playing) played = now ? now : 1;
    if (played && now - played <= 4000) {              /* a pause between two songs is none */
      if (!str_eq(was, u->title)) { memcpy(was, u->title, sizeof was); fresh = 1; }
      there[SONG] = !route || far || (u->metres > 150 && (fresh || (news && at == SONG && now - since < 6000)));
      fmt(s, sizeof s, "%s%s%s", u->title, u->artist[0] ? " / " : "", u->artist);
      wide(body[SONG], 256, s);
    }
  }
  if (g_set.hud_clock && (far || there[SONG])) {
    WORD c[8] = { 0 };                                 /* a SYSTEMTIME */
    GetLocalTime(c);
    int o = fmt(s, sizeof s, "%d:%02d", c[4], c[5]);
    if (minutes >= 120) fmt(s + o, (int)sizeof s - o, " / %u h %u min / without a break", minutes / 60, minutes % 60);
    wide(body[CLOCK], 256, s); there[CLOCK] = 1;
  }
  if (!route && !there[SONG]) { at = TURN; guided = 0; return 0; }
  int into, lasts, words_there = 0;
  if (!route && g_set.hud_song >= 2 && u->playing && lyrics_line(u, s, sizeof s, &into, &lasts)) {      /* what is sung, in parts that share the line's time */
    enum { LEAST = 1000, MOST = 4000 };                /* for one part: to be read, and not to wait with the next */
    wide(sung, 256, s);
    int parts = part_of(sung, ROOM, 0, part, 128), ms = parts ? lasts / parts : 0, k = into / (ms < LEAST ? LEAST : ms > MOST ? MOST : ms);
    if (parts) {
      part_of(sung, ROOM, k < parts ? k : parts - 1, part, 128);
      memset(t->line, 0, sizeof t->line);
      for (int i = 0; part[i] && i < 127; i++) t->line[i] = part[i];
      if (g_set.hud_song == 2) { at = SONG; since = now; news = 0; t->active = 1; return 1; }
      words_there = 1;                                 /* and the title goes on below, for beside them */
    }
  }
  if (route && !guided) { at = TURN; since = now; news = 0; }      /* a route begins: first its turn, whatever was there */
  guided = route;
  if (fresh && there[SONG]) { at = SONG; since = now; news = 1; }
  if (at != SONG || now - since >= 6000) news = 0;
  if (at == TURN && memcmp(road, body[TURN], sizeof road)) { memcpy(road, body[TURN], sizeof road); since = now; }
  for (;;) {                                           /* twice at most: a kind that has just begun stays */
    wide(part, 40, at == TURN ? u->distance : at == SONG ? "\xE2\x99\xAA" : "");
    int o = (int)ihu_wcslen(part), room = ROOM;
    for (int i = 0; i < o; i++) room -= broad(part[i]);
    if (o && body[at][0]) part[o++] = ' ', room--;
    if (room < 6) room = 6;
    u32 ms = now - since;
    int parts = there[at] ? part_of(body[at], room, 0, part + o, 128 - o) : 0;
    if (there[at] && ms < (u32)(parts > 2 ? parts : 2) * PART) { if (parts > 1) part_of(body[at], room, (int)(ms / PART) % parts, part + o, 128 - o); break; }
    do at = (at + 1) % KINDS; while (!there[at]);
    since = now;
  }
  memset(beside, 0, sizeof beside);
  for (int i = 0; part[i] && i < 127; i++) beside[i] = part[i];
  if (!words_there) memcpy(t->line, beside, sizeof t->line);
  if (route) return 0;
  t->active = 1;
  return 1;
}

/* "Test": every kind of picture of ours, one after the other, with a word that it is a test. Only while the car stands: as it drives off, or at the end, it is "Ours" */
static int touring(ui_state *u, u32 now)               /* 1: u is now a turn that is none */
{
  static const struct { int sign, exit, angle, metres, seconds, look; const char *lanes, *far; } stop[] = {
    { AA_SIGN_STRAIGHT, 0, 0, 900, 90, 1, "", "900 m" }, { AA_SIGN_RIGHT, 0, 0, 380, 40, 2, "", "380 m" }, { AA_SIGN_LEFT, 0, 0, 180, 20, 2, "E E1 15", "180 m" }, { AA_SIGN_STRAIGHT, 0, 0, 90, 10, 2, "4B B 5", "90 m" },
    { AA_SIGN_ROUND_LEFT, 2, 270, 290, 30, 2, "", "290 m" }, { AA_SIGN_SLIGHT_LEFT, 0, 0, 900, 90, 2, "C 1 1", "900 m" }, { AA_SIGN_RIGHT, 0, 0, 900, 300, 3, "", "900 m" }, { AA_SIGN_RIGHT, 0, 0, 900, 900, 4, "", "900 m" } };
  enum { STOPS = sizeof stop / sizeof *stop };
  static u32 began;
  if (g_set.hud_picture != 2 || !g_set.hud_guidance || closing || u->stage != AA_RUNNING) { began = 0; hudq_tour(0); return 0; }
  if (!began) began = now ? now : 1;
  u32 k = (now - began) / 7000;
  if (k >= STOPS || !session_stands()) { LOG("[hud] the pictures of ours have been shown: %u of %u", k < STOPS ? k : STOPS, STOPS); g_set.hud_picture = 1; settings_save(); settings_taken++; began = 0; hudq_tour(0); return 0; }
  u->sign = stop[k].sign; u->exit = stop[k].exit; u->exit_angle = stop[k].angle; u->metres = stop[k].metres; u->seconds = stop[k].seconds; u->guiding = 1; u->again = 0;
  fmt(u->lanes, sizeof u->lanes, "%s", stop[k].lanes); fmt(u->distance, sizeof u->distance, "%s", stop[k].far); fmt(u->turn, sizeof u->turn, "Test %d/%d", (int)k + 1, STOPS);
  hudq_tour(stop[k].look);
  return 1;
}

/* our own picture in the place of the car's arrow, once the car has drawn one and its measures are known */
static void tell_picture(void)
{
  static u32 w, h, room, put, tried;                   /* tried: for a file of this size none could be made */
  u32 pw = share->place[0][1], ph = share->place[0][2], pn = share->place[0][0];
  static u32 lanes_n;
  if (share->place[1][0] != lanes_n) { lanes_n = share->place[1][0]; LOG("[hud] the car's lanes on the head-up display: %ux%u, kind %x, %u bytes", share->place[1][1], share->place[1][2], share->place[1][3], lanes_n); }
  if (pn && (pw != w || ph != h || pn != room)) LOG("[hud] the car's arrow on the head-up display: %ux%u, kind %x, %u bytes", pw, ph, share->place[0][3], pn);
  if (share->put != put) {
    static const char *const what[] = { "none", "is in place", "is larger than the car's", "has other measures than the car's", "was not kept" };
    put = share->put; LOG("[hud] our own picture %s", what[put < 5 ? put : 0]);
  }
  if (!picture) return;
  int wanted = g_set.hud_picture && pn && pw && ph && pw <= 1024 && ph <= 1024;
  if (!wanted) {
    if (picture->size) { u32 q = picture->seq | 1; __atomic_store_n(&picture->seq, q, __ATOMIC_SEQ_CST); picture->size = 0; __atomic_store_n(&picture->seq, q + 1, __ATOMIC_RELEASE); }
    w = pw; h = ph; room = pn; tried = 0;
    return;
  }
  if (picture->size && pw == w && ph == h && pn >= picture->size) { room = pn; return; }
  if (!picture->size && pw == w && ph == h && tried && pn <= tried) { room = pn; return; }
  u32 *px = ihu_alloc(pw * ph * 4), q = picture->seq | 1;
  if (!px) return;
  __atomic_store_n(&picture->seq, q, __ATOMIC_SEQ_CST);
  picture->w = w = pw; picture->h = h = ph; room = pn;
  picture->size = hud_test_picture(picture->file, pn < HUD_PICTURE_MOST ? pn : HUD_PICTURE_MOST, px, (int)pw, (int)ph);
  LOG("[hud] a test picture of ours: %ux%u, %u bytes%s", pw, ph, picture->size, picture->size ? "" : ", it cannot be made small enough");
  tried = picture->size ? 0 : pn;
  __atomic_store_n(&picture->seq, q + 1, __ATOMIC_RELEASE);
  ihu_free(px);
}

static void tell(const hud_turn *t)
{
  static hud_turn told;
  if (memcmp(&told, t, sizeof told)) {
    u32 q = share->seq | 1;
    __atomic_store_n(&share->seq, q, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    memcpy(&share->turn, t, sizeof *t);
    __atomic_store_n(&share->seq, q + 1, __ATOMIC_RELEASE);
    memcpy(&told, t, sizeof told);
  }
  __atomic_store_n(&share->app_beat, share->app_beat + 1, __ATOMIC_RELEASE);
}

/* ---- the car ---- */
static int fitted(void)                                /* what the car's settings say, as DIMManager asks them: 2, 4 and 5 are head-up displays, 0 none, or not known yet */
{
  static u32 room[64];                                 /* an APS_SystemSetting has 108 bytes */
  static void *(*make)(void *);
  static unsigned char (*ask)(void *);
  static void (*drop)(void *);
  static int looked;
  if (!looked) {
    looked = 1;
    HANDLE as = dll_load("AppSettingLib.dll");
    make = dll_function(as, "??0APS_SystemSetting@@QAA@XZ");
    ask = dll_function(as, "?GetHeadUpDisplay@APS_SharedMemoryCarConfigGetter@@QAAEXZ");
    drop = dll_function(as, "??1APS_SystemSetting@@UAA@XZ");
  }
  if (!make || !ask || !drop) return 0;
  make(room); int k = ask(room) & 0xFF; drop(room);
  return k;
}

static int alive(void)                                 /* 1: a helper runs in DIMManager */
{
  u32 b = share->beat;
  if (!b) return 0;
  for (int i = 0; i < 10; i++) { Sleep(200); if (share->beat != b) return 1; }
  return 0;
}

/* Nothing is heard of the helper: what can be seen of it from outside. It is only read */
static u32 manager;                                    /* DIMManager's number when it was asked */
static void look_for_it(void)
{
  static const char *const steps[] = { "none", "its entry", "its thread was made", "its thread runs", "it stays loaded", "it has memory", "it is the app's memory", "faults are caught", "the program is known", "its rounds" };
  static u8 part[4096];
  char name[32];
  u32 id = car_process_id("DIMManager.exe"), base = 0, size = 0, got = 0, unread = 0;
  LOG("[hud] looked for it: DIMManager %s (%x), in the memory: helper %u, step %u, state %u, beat %u", !id ? "is not found" : id == manager ? "runs on" : "is another one now", id, share->helper, share->step, share->state, share->beat);
  HANDLE entered = CreateEventW(0, 1, 0, HUD_ENTERED);
  DWORD e = GetLastError();
  LOG("[hud] looked for it: its entry %s", !entered ? "is not known about" : e == 183 /* ERROR_ALREADY_EXISTS */ ? "was called" : "was never called");
  if (entered) CloseHandle(entered);
  if (!id) return;
  fmt(name, sizeof name, "AAProdigyHud%d.dll", HUD_HELPER);
  int there = car_module(id, name, &base, &size);
  LOG("[hud] looked for it: DIMManager %s, at %x, %x bytes", there > 0 ? "has the file" : there ? "does not say what it has loaded" : "does not have the file", base, size);
  if (there <= 0 || size > 0x100000) return;
  HANDLE core = dll_load("coredll.dll");
  BOOL (*read)(HANDLE, const void *, void *, DWORD, DWORD *) = dll_function(core, "ReadProcessMemory");
  HANDLE (*open)(DWORD, BOOL, DWORD) = dll_function(core, "OpenProcess");
  HANDLE process = read && open ? open(0x1F0FFF, 0, id) : 0;
  if (!process) { LOG("[hud] looked for it: its data cannot be read, error %u", GetLastError()); return; }
  for (u32 at = 0; at < size && !got; at += sizeof part) {
    DWORD n = 0;
    if (!read(process, (const void *)(size_t)(base + at), part, sizeof part, &n) || n != sizeof part) { unread++; continue; }
    for (u32 i = 0; i + sizeof(hud_trace) <= sizeof part && !got; i += 4) {
      hud_trace t;
      memcpy(&t, part + i, sizeof t);
      if (t.a != HUD_TRACE_A || t.b != HUD_TRACE_B) continue;
      got = 1;
      LOG("[hud] looked for it: helper %u, its entry was called %u times, the last reason %u; came to step %u (%s), error %u, found %x in the memory", t.helper, t.calls, t.reason, t.step, t.step < sizeof steps / sizeof *steps ? steps[t.step] : "?", t.error, t.magic);
    }
  }
  if (!got) LOG("[hud] looked for it: its data is not found, %u parts could not be read", unread);
  CloseHandle(process);
}

static int load_it(void)
{
  static const wchar_t helper[] = L"\\Temp\\AAProdigyHud%d.dll";
  wchar_t from[320], to[64];
  DWORD n = 0, m = 0, put = 0;
  HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, 4 /* PAGE_READWRITE */, 0, HUD_SHARE_SIZE, HUD_SHARE);
  share = map ? MapViewOfFile(map, 6 /* read and write */, 0, 0, 0) : 0;
  if (!share) { LOGE("[hud] no memory to share, error %u", GetLastError()); return 0; }
  HANDLE of = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, 4, 0, sizeof(hud_picture), HUD_PICTURE_SHARE);
  picture = of ? MapViewOfFile(of, 6, 0, 0, 0) : 0;
  if (share->magic == HUD_MAGIC && alive()) {          /* from an earlier run of the app */
    if (share->helper != HUD_HELPER) { LOGE("[hud] the helper of another version (%u) is in the car's DIMManager until the unit restarts: nothing is shown before that", share->helper); return 0; }
    LOG("[hud] the helper is there already, state %u", share->state);
    return 1;
  }
  u32 id = car_process_id("DIMManager.exe");
  if (!id) { LOG("[hud] the car's DIMManager is not found: nothing is shown"); return 0; }
  HANDLE core = dll_load("coredll.dll");
  HANDLE (*load)(HANDLE, const wchar_t *) = dll_function(core, "CeLoadLibraryInProcess");
  HANDLE (*open)(DWORD, BOOL, DWORD) = dll_function(core, "OpenProcess");
  if (!load || !open) return 0;
  /* into memory: a file on the disk that DIMManager holds would be in the way of the app's next update */
  wsprintfW(from, L"%sAAProdigyHud.dll", g_app);
  wsprintfW(to, helper, HUD_HELPER);
  u8 *a = ihu_read_file(from, &n), *b = ihu_file_exists(to) ? ihu_read_file(to, &m) : 0;
  int there = a && b && n == m && !memcmp(a, b, n);
  if (a && !there) {
    HANDLE f = CreateFileW(to, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (f != INVALID_HANDLE_VALUE) { there = WriteFile(f, a, n, &put, 0) && put == n; CloseHandle(f); }
  }
  if (a) ihu_free(a);
  if (b) ihu_free(b);
  if (!there) { LOGE("[hud] the helper cannot be put into \\Temp, error %u", GetLastError()); return 0; }
  memset(share, 0, sizeof *share);
  share->helper = HUD_HELPER;
  __atomic_store_n(&share->magic, HUD_MAGIC, __ATOMIC_RELEASE);
  HANDLE process = open(0x1F0FFF /* PROCESS_ALL_ACCESS */, 0, id);
  if (!process) { LOGE("[hud] DIMManager cannot be opened, error %u", GetLastError()); return 0; }
  LOG("[hud] DIMManager (%x) is asked to load the helper", id);
  mark(1);
  manager = id;
  u32 began = GetTickCount();
  HANDLE module = load(process, to);
  DWORD e = GetLastError();
  LOG("[hud] it answers %x after %u ms, error %u", (u32)(size_t)module, GetTickCount() - began, module ? 0 : e);
  CloseHandle(process);
  if (!module) { LOGE("[hud] DIMManager does not load it, error %u", e); mark(0); return 0; }
  return 1;
}

static void leave(int badly)                           /* badly: not again before the setting is chosen anew */
{
  static hud_turn none;
  if (share) tell(&none);
  mark(badly);
  if (badly) hold = 1;
  __atomic_store_n(&state, 2, __ATOMIC_RELEASE);
}

/* over DIMManager's queue. 0: this run is over */
static int over_the_queue(const hud_turn *t, int metres, int seconds, u32 now)
{
  static u32 since;
  static int started, there;
  if (!started) {
    if (!there && !hudq_open()) { leave(0); return 0; }
    there = 1;
    if (!hudm_open()) {                                /* the messages are those of one DIMManager: another one is sent none */
      if (!hudm_never()) return 1;                     /* a part of it is not in the memory yet */
      LOG("[hud] so the head-up display stays as it is"); leave(0); return 0;
    }
    started = 1; mark(MARK_BEGUN); queue_mark = MARK_BEGUN;
  }
  int r = hudq_round(t, metres, seconds, now);
  if (r < 0) { queue_mark = 0; LOGE("[hud] DIMManager takes no calls: nothing more is tried"); if (hudq_ours() && g_set.hud_song == 3) { g_set.hud_song = 2; settings_save(); settings_taken++; LOGE("[hud] words were in the place of the arrow: from now on they are in the line for words"); } if (hudq_ours() && g_set.hud_picture) { g_set.hud_picture = 0; settings_save(); settings_taken++; LOGE("[hud] our own pictures were there: from now on it is the car's arrow again"); } leave(1); return 0; }
  if (r > 0 && !since) since = now ? now : 1;
  if (queue_mark == MARK_BEGUN && since && now - since > CAREFUL && !closing) { queue_mark = ended_once ? MARK_TWICE : MARK_ONCE; mark(queue_mark); }      /* the arrow was there too, and all goes on */
  if (queue_mark && since && now - since > PROVEN) { mark(MARK_NONE); queue_mark = ended_once = 0; }
  return 1;
}

static DWORD hud_thread(void *unused)
{
  static const char *const whys[] = { "?", "that is another DIMManager than the two that were read", "its code is not what was read", "the car's libraries are not all there", "a fault could not be caught", "its objects are not as they were read", "its events do not come through" };
  static ui_state u;
  static hud_turn t;
  int kind = -1, loaded = 0, by_queue = 0;
  u32 before = 0, steps = 0, beat = 0, still = 0, since = 0, shown = 0, good = 0;
  (void)unused;
  for (u32 i = 0; ; i++, Sleep(200)) {
    session_ui(&u);
    u32 minutes = driven(GetTickCount());
    if (!loaded) {
      if (__atomic_load_n(&mending, __ATOMIC_ACQUIRE)) continue;
      if (!g_set.hud_guidance || u.stage != AA_RUNNING || !(u.guiding || (song(&u) && u.playing && !ihu30() && !g_set.hud_library) || (g_set.hud_picture == 2 && !ihu30() && !g_set.hud_library)) || i % 10) continue;
      int k = fitted();
      if (k != kind) { kind = k; LOG("[hud] the car says head-up display %d%s", k, k == 2 || k == 4 || k == 5 ? "" : ": it has none, and nothing is touched"); }
      if (k != 2 && k != 4 && k != 5) continue;
      by_queue = !ihu30() && !g_set.hud_library;
      hudq_kind(k);
      if (!by_queue && !load_it()) { leave(0); return 0; }
      loaded = 1; since = GetTickCount(); beat = by_queue ? 0 : share->beat;
    }
    u32 now = GetTickCount();
    over_a_pause(&u, now);
    int test = by_queue && touring(&u, now), alone = 0;
    turn_of(&t, &u);
    if (by_queue) { if (!test) alone = words(&t, &u, minutes, now); tell_screens(&u, alone); if (!over_the_queue(&t, alone ? -2 : u.metres, u.seconds, now)) return 0; continue; }
    tell(&t);
    tell_picture();
    u32 s = share->state;
    if (share->step != steps) { steps = share->step; LOG("[hud] the helper is at step %u of %u", steps, HUD_STEP_ROUND); }
    if (s != before) {
      before = s;
      if (s == HUD_READY) LOG("[hud] the helper works, on DIMManager's own thread");
    }
    if (s == HUD_REFUSED) { LOG("[hud] the helper leaves it alone: %s", whys[share->why < sizeof whys / sizeof *whys ? share->why : 0]); leave(0); return 0; }
    if (s == HUD_FAULT) { LOGE("[hud] a fault in the helper, caught: %x at %x. It does nothing more", share->fault, share->fault_at); leave(1); return 0; }
    if (share->beat != beat) { beat = share->beat; still = 0; }
    else if (++still >= 50) { LOGE("[hud] nothing is heard of the helper for 10 s: DIMManager has ended or hangs, or the helper was never begun"); look_for_it(); leave(1); return 0; }
    if (s < HUD_READY && now - since > 30000) { LOG("[hud] DIMManager was not ready for it in 30 s"); look_for_it(); leave(0); return 0; }
    if (share->shown != shown) { shown = share->shown; LOG("[hud] on the displays: %s (kind %u, driver display %u, %u signs drawn)", shown == 2 ? "the turn with its arrow" : shown ? "the turn in words" : "nothing of ours", share->hud, share->dim, share->pictures); }
    if (shown && !good) good = now | 1;
    if (good > 1 && now - good > 5000) { good = 1; mark(0); }      /* it has been there for a while, and all goes on */
  }
}

void hud_start(void)                                   /* only if the setting asks for it */
{
  int none = 0;
  if (!g_set.hud_guidance || hold) return;
  if (!__atomic_compare_exchange_n(&state, &none, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
  if (!thread_start("head-up display", hud_thread, 0, 0, 252)) __atomic_store_n(&state, 0, __ATOMIC_RELEASE);
}

void hud_end(void)                                     /* the app closes: what is shown is taken away. Without this the helper does it by itself after three seconds */
{
  if (hudq_shown()) { closing = 1; for (int i = 0; i < 15 && hudq_shown(); i++) Sleep(100); if (!hudq_shown()) { mark(0); queue_mark = 0; } return; }
  if (queue_mark) { closing = 1; mark(0); queue_mark = 0; return; }      /* nothing is shown just now, and this is no crash */
  if (!share || share->magic != HUD_MAGIC || __atomic_load_n(&state, __ATOMIC_ACQUIRE) != 1) return;
  closing = 1;                                         /* the thread tells the helper with its next round */
  for (int i = 0; i < 6 && share->shown; i++) Sleep(100);
  if (share->state == HUD_READY) mark(0);              /* closed in the first seconds: that is no crash */
}
