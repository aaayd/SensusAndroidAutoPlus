/* hudout.c - the next turn on the windscreen's head-up display, and beside it in the driver display's own place for the turns of
 * the car's navigation, asked for from outside. This is the second way to the same displays: hud.c with hud/helper.c puts a
 * file into the car's DIMManager.exe, and is what "Head-up display" switches on as it comes. With hud_way = 1 (the button
 * beside that switch) this file does it and hud.c does nothing; never both: each asks the settings, and this one also waits
 * while the helper of this run has something on the displays (hud_shows). Its marks, its log lines ([hudout]) and its names
 * are its own.
 *
 * The car's DIMManager.exe draws both displays. Here it is asked as the car's own HMI asks it (hudcar.c, which says where that
 * is from); no code is put into it. What is here: what the phone says about the next turn (session.c's ui_state), in the
 * car's numbers; when to ask for what; and when to leave the car alone.
 *
 * How a sign comes and goes, each step seen in a car with a test program for it (docs/HUD-OUTSIDE.md):
 *  - a new sign is drawn under a new number, and shown when the car says that it is drawn: a request of one word, 0x00008000,
 *    passes through DIMManager's queue then, 0.6 s later as a rule. Until then the sign before it stays, with its words:
 *    there is no gap. If the car has not said so in four seconds, the sign is asked for anyway;
 *  - that word also comes for other reasons, once a minute. So a sign is asked for again whenever the word comes, whenever
 *    the words change (how far it is), and every three seconds: asking again for what is shown does not flicker;
 *  - the sign before the last one is forgotten, as the car has room for twenty;
 *  - words alone need no drawing: they are shown at once.
 *
 * What a drive showed (a V60 of 2021, IHU 3.2):
 *  - shown all the time, the car's line lies over the live map for the whole drive. So a turn is shown only when it is near:
 *    hud_ahead seconds before it by the phone's own reckoning, or the metres of that at 50 km/h (near_enough). Its sign is drawn as soon as the phone names it and kept, so
 *    that it is there at once when its time comes; until then nothing of ours is on either display;
 *  - the car's word also comes when dim.c gives the driver display a picture, which it does at every turn: 21 ms after
 *    a sign was asked for, when the sign takes 0.2 s at least. The sign is asked for then and not shown yet, and the true
 *    word can be hidden by the next request of somebody: so a new sign is asked for a few times more in its first seconds;
 *  - when the phone has found another way it names "the start of a route" for a second or two, without a distance (it
 *    writes 0, and its own screen shows none): the turn before stays for that moment, and a 0 is not written;
 *  - inside a roundabout the phone names its exit without an angle: the ring that stands, stays.
 *
 * When the car is left alone:
 *  - a car without a head-up display, and a DIMManager that is neither of the two builds that the helper's way knows (told
 *    apart as pull request 56 does it), or one that the unit's list of programs does not have at the queue its build was asked
 *    over: nothing is ever sent (hudcar_check);
 *  - three requests one after the other that DIMManager does not take: nothing more in this run, and not in the next ones
 *    before the setting is chosen anew;
 *  - a run that ended within the first minute after its first request (hudout.try), whatever ended it: the same.
 * A turn that a run left on the displays, because the app ended without the unit, is taken away by the next run (hudout.shown). */
#include "unit.h"
#include "round.h"
#include "hudout.h"

#define ROUTE_BASE 0xB3BBu                             /* the signs are kept under numbers from here on, as in every try in a car */
#define ROUTE_MOST 0x4000u                             /* and no more than this many in a run */
#define DRAWN_WORD 0x00008000u                         /* the request of one word that passes through the queue when a sign is drawn */
enum { SETTLE = 150,                                   /* ms a new sign has to stand: its lanes and its exit come a moment after it */
       DRAWN_MOST = 4000,                              /* ms to wait for the car's word */
       WORDS_APART = 250,                              /* ms between two requests for words: four a second were tried */
       AGAIN = 3000,                                   /* ms after which what is shown is asked for once more */
       PAUSE = 3000,                                   /* ms the turn stays when the phone stops guiding: it does so for a moment many times in a drive */
       AGAIN_MOST = 15000,                             /* and for this long when it has said that it guides again and not yet which turn (pull request 50) */
       QUICK = 2400, QUICK_EVERY = 400,                /* ms after a sign was first asked for in which it is asked for again, and how often: the car's word may have been for another picture */
       UNKNOWN = 600,                                  /* ms a turn has to be without a distance before that counts as near: a new turn comes a moment before its distance */
       ROOM = 18, PART = 2500,                         /* letters that fit a line of either display before it is cut with dots (seen at 18 to 20); ms for each part of a longer one */
       FAILS = 3, TRY_MS = 60000 };

static volatile int hold, closing, state, status;      /* state 0: not begun, 1: the thread runs, 2: it has ended */

static int wanted(void) { return g_set.hud_guidance && g_set.hud_way == 1; }      /* with hud_way 0 it is hud.c's */
int hudout_status(void) { return !wanted() ? HUDOUT_OFF : hold ? HUDOUT_HELD : status; }

/* ---- the two marks ---- */
static const wchar_t TRY[] = L"hudout.try", SHOWN[] = L"hudout.shown";
static void mark(const wchar_t *name, int on)          /* with the time since the unit started in it */
{
  wchar_t w[320];
  DWORD put, tick = GetTickCount();
  wsprintfW(w, L"%s%s", g_data, name);
  if (!on) { DeleteFileW(w); return; }
  HANDLE f = CreateFileW(w, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | 0x80000000u, 0);      /* written through, as in guide.c */
  if (f != INVALID_HANDLE_VALUE) { WriteFile(f, &tick, 4, &put, 0); FlushFileBuffers(f); CloseHandle(f); }
}
static int marked(const wchar_t *name, u32 *tick)
{
  wchar_t w[320];
  DWORD n = 0;
  wsprintfW(w, L"%s%s", g_data, name);
  if (!ihu_file_exists(w)) return 0;
  u8 *t = ihu_read_file(w, &n);
  *tick = 0;
  if (t && n >= 4) memcpy(tick, t, 4);
  if (t) ihu_free(t);
  return 1;
}

void hudout_check(void)                                   /* at the start, as guide_check */
{
  u32 tick;
  if (!marked(TRY, &tick)) return;
  hold = 1;
  LOGE("[hudout] the last run ended in its first minute with the head-up display: it is left alone until the setting is chosen anew");
}
void hudout_dare(void)                                    /* the setting is chosen anew: a try that ended badly is forgotten, and a run that gave up begins again */
{
  int ended = 2;
  if (hold) { mark(TRY, 0); hold = 0; }
  if (__atomic_compare_exchange_n(&state, &ended, 0, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) status = HUDOUT_OFF;
}

/* ---- a turn in the car's numbers. 0: there is no sign for it, only words ---- */
static int hud_sign(hud_arrow *t, int sign, int angle)
{
  int right = 0;
  t->arrow = 1; t->symbol = 1; t->direction = t->keep_left = 0; t->link = 19; t->plot = 1; t->route = 0;
  switch (sign) {
  case AA_SIGN_STRAIGHT: break;
  case AA_SIGN_SLIGHT_LEFT: t->direction = 7; break;
  case AA_SIGN_SLIGHT_RIGHT: t->direction = 1; break;
  case AA_SIGN_LEFT: t->direction = 6; break;
  case AA_SIGN_RIGHT: t->direction = 2; break;
  case AA_SIGN_SHARP_LEFT: t->direction = 5; break;
  case AA_SIGN_SHARP_RIGHT: t->direction = 3; break;
  case AA_SIGN_U_RIGHT: right = 1; /* fall through */
  case AA_SIGN_U_LEFT: t->symbol = 2; t->keep_left = (u32)right; return 1;
  case AA_SIGN_FORK_LEFT: t->symbol = 4; t->plot = 20; t->direction = 7; break;
  case AA_SIGN_FORK_RIGHT: t->symbol = 4; t->plot = 20; t->direction = 1; break;
  case AA_SIGN_FERRY: t->symbol = 256; break;
  case AA_SIGN_THERE: t->symbol = 64; t->link = 1; break;
  case AA_SIGN_ROUND_LEFT: case AA_SIGN_ROUND_RIGHT: {
    int b = round_bearing(sign == AA_SIGN_ROUND_LEFT, angle);      /* clockwise from straight on */
    if (b < 0) return 0;
    t->symbol = 16; t->plot = 12; t->keep_left = sign == AA_SIGN_ROUND_LEFT;
    t->direction = (u32)((2 * b + 45) / 90 % 8); t->route = (u32)((b + 15) / 30 % 12);      /* the car counts the exits of its ring in twelfths: seen, all twelve */
    return 1; }
  default: return 0;                                   /* the phone does not say which: a wrong arrow is worse than none */
  }
  t->route = t->direction * 2;
  return 1;
}

/* The lanes, see AA_EV_LANES. None at all if one of them is not understood, or if there are more than the car places */
static int read_lanes(hud_arrow *t, const char *s)
{
  static const u8 bit[10] = { 0, 1, 128, 2, 64, 4, 32, 8, 16, 16 };      /* of LaneShape: straight on, slight left and right, left, right, sharp left, right, back to the left, to the right */
  u32 n = 0;
  if (!*s) return 0;
  for (; ; s++) {
    if (!*s || *s == ' ') {
      if (!t->open[n] || t->take[n] & (t->take[n] - 1)) return 0;      /* no arrow, or two to follow */
      n++;
      if (!*s) break;
      if (n >= HUDOUT_LANES) return 0;
      continue;
    }
    int follow = *s >= 'A', shape = follow ? *s - 'A' : *s - '0';
    if (shape < 1 || shape > 8) return 0;              /* 9, back to the right, needs a word of the request that was never tried */
    t->open[n] |= bit[shape];
    if (follow) { t->take[n] |= bit[shape]; t->best[n] = 1; }
  }
  t->lanes = n;
  return 1;
}
static void no_lanes(hud_arrow *t) { t->lanes = 0; memset(t->open, 0, sizeof t->open); memset(t->take, 0, sizeof t->take); memset(t->best, 0, sizeof t->best); }

/* ---- the words ---- */
typedef struct { int active, sign, metres, seconds; hud_arrow a; char label[48], far[60], road[170]; } hud_want;      /* metres, seconds: to the turn, 0: the phone does not say */
typedef struct { char label[48], far[60], road[170], line[240]; } hud_texts;

static void want_of(hud_want *w, const ui_state *u)
{
  int round = u->sign == AA_SIGN_ROUND_LEFT || u->sign == AA_SIGN_ROUND_RIGHT;
  memset(w, 0, sizeof *w);
  if (!hud_sign(&w->a, u->sign, u->exit_angle)) memset(&w->a, 0, sizeof w->a);
  else if (!read_lanes(&w->a, u->lanes)) no_lanes(&w->a);
  if (round && u->exit > 0) fmt(w->label, sizeof w->label, "Roundabout, exit %d", u->exit);
  else fmt(w->label, sizeof w->label, "%s", round ? "Roundabout" : u->sign == AA_SIGN_MERGE ? "Merge" : "");
  w->sign = u->sign; w->metres = u->metres > 0 ? u->metres : 0; w->seconds = u->seconds > 0 ? u->seconds : 0;
  int nought = u->metres <= 0 && u->distance[0] == '0' && (u->distance[1] == ' ' || !u->distance[1]);      /* "0 m" and no metres: the phone knows no distance, and shows none itself */
  fmt(w->far, sizeof w->far, "%s", nought ? "" : u->distance);
  fmt(w->road, sizeof w->road, "%s", u->turn);
  w->active = w->a.arrow || w->label[0] || w->road[0];      /* a phone that guides and has not named a turn yet: nothing is shown rather than an empty place */
}

/* Is the turn near enough to be shown? By the phone's seconds to it, or by its metres, whichever says so first: in slow traffic
 * the phone still said 10 to 13 s at 20 m from a turn, and 48 s at 122 m before a light, so the seconds alone would show a turn
 * in town when it is all but passed. The metres are those of the setting's seconds at 50 km/h: on a fast road the seconds say it
 * first, in town and in a queue the metres. shown: it is shown now, and then it stays for longer, as the phone's seconds go up
 * and down while the car waits at a light. unknown_ms: for how long the phone has not said how far it is */
static int near_enough(const hud_want *w, int shown, u32 unknown_ms)
{
  int ahead = g_set.hud_ahead;
  if (ahead <= 0) return 1;
  if (shown) ahead = ahead * 2 + 10;
  if (w->seconds > 0 && w->seconds <= ahead) return 1;
  if (w->metres > 0 && w->metres <= ahead * 14) return 1;
  if (w->seconds > 0 || w->metres > 0) return 0;
  return shown || unknown_ms >= UNKNOWN;               /* no distance at all, as at the start of a route: shown, as the phone shows it */
}

static int letters(const char *s) { int n = 0; for (; *s; s++) if ((*s & 0xC0) != 0x80) n++; return n; }

/* s in parts of `room` letters at most, broken between words and after hyphens; a word that is longer stays whole, and the car
 * ends it in dots. How many parts there are; the one that is wanted goes to `to` */
static int part_of(const char *s, int room, int want, char *to, int cap)
{
  int parts = 0;
  if (cap > 0) to[0] = 0;
  for (;;) {
    while (*s == ' ') s++;
    if (!*s) break;
    const char *end = s;
    for (int n = 0; ; ) {                              /* one word more, for as long as it fits */
      const char *q = end;
      int m = n;
      while (*q == ' ') q++, m++;
      if (!*q) break;
      while (*q && *q != ' ') { int hyphen = *q == '-'; q++; while ((*q & 0xC0) == 0x80) q++; m++; if (hyphen && *q && *q != ' ') break; }
      if (end != s && m > room) break;
      end = q; n = m;
    }
    if (parts == want) { int k = 0; for (const char *q = s; q < end && k < cap - 1; q++) to[k++] = *q; if (cap > 0) to[k] = 0; }
    parts++;
    s = end;
  }
  return parts;
}

/* The driver display writes how far it is and the road as one line, and the head-up display has one line: so both get the same,
 * the distance in front, and of a road that is too long for it one part after the other */
static void texts_of(hud_texts *x, const hud_want *w, u32 ms)
{
  memset(x, 0, sizeof *x);
  int room = ROOM - letters(w->far) - (w->far[0] != 0);
  if (room < 8) room = 8;
  int parts = part_of(w->road, room, 0, x->road, sizeof x->road);
  if (parts > 1 && g_set.hud_parts) part_of(w->road, room, (int)(ms / PART) % parts, x->road, sizeof x->road);
  else if (parts > 1) fmt(x->road, sizeof x->road > 90 ? 90 : (int)sizeof x->road, "%s", w->road);      /* whole: the car cuts it. A request has room for 90 letters */
  memcpy(x->label, w->label, sizeof x->label); memcpy(x->far, w->far, sizeof x->far);
  fmt(x->line, sizeof x->line, "%s%s%s", x->far, x->far[0] && x->road[0] ? " " : "", x->road);
}

/* ---- the requests of this run ---- */
static u32 buf[HUD_MOST_WORDS];
static int fails;
static struct { u32 sent, signs, unsaid, worst, others, told; } tally;

static int send(const char *what, u32 n)               /* 1: taken */
{
  q_trace t;
  int o = Q_NOTHING;
  for (int i = 0; i < 25; i++) { o = hudq_send(buf, n, &t); if (o != Q_BUSY) break; Sleep(20); }      /* somebody else's request is in the queue: it is done in a moment */
  if (o == Q_OK) {
    fails = 0; tally.sent++;
    if ((u32)t.total > tally.worst) tally.worst = (u32)t.total;
    if (t.total > 100 || t.forced) LOG("[hudout] %s: taken, but in %d ms%s", what, t.total, t.forced ? ", and DIMManager did not say that it was done" : "");
    return 1;
  }
  fails++;
  LOGE("[hudout] %s: %s (the queue's state %u)", what, hudq_word(o), t.last);
  return 0;
}

static const char *name_of(int sign)
{
  static const char *const names[] = { "none", "straight on", "left", "right", "slight left", "slight right", "sharp left", "sharp right", "back, to the left", "back, to the right",
                                       "fork left", "fork right", "merge", "roundabout", "roundabout", "ferry", "destination" };
  return sign >= 0 && sign < (int)(sizeof names / sizeof *names) ? names[sign] : "?";
}

static void leave(int badly, int why)                  /* badly: not again before the setting is chosen anew */
{
  if (badly) { log_flush(); mark(TRY, 1); hold = 1; }
  status = why;
  hudq_close();
  __atomic_store_n(&state, 2, __ATOMIC_RELEASE);
}

static DWORD hud_thread(void *unused)
{
  static ui_state u;
  static hud_want w, held;
  static hud_texts x, said;
  static hud_car car;
  hud_arrow target, cand;                              /* the sign that is shown or on its way; one that has not stood for long enough yet */
  int on = 0, have_target = 0, have_cand = 0, arrow_on = 0, begun = 0, dared = 0, dim_lanes = 0, hud_lanes = 0, next_dim = 0, next_hud = 0, ready_dim = 0, ready_hud = 0, vis = 0, was_depart = 0, quick = 0;
  u32 cur = 0, old = 0, pending = 0, pending_at = 0, keys = 0, live_at = 0, said_at = 0, cand_at = 0, road_at = 0, begun_at = 0, first_word = 0, four[4], tick;
  u32 ready = 0, wordkey = 0, known_at = 0, depart_at = 0, shown_at = 0;      /* ready: the number of the present sign when it is drawn, shown or not; wordkey: the number its words go under */
  char road[170] = "", seen_road[170] = "";
  int seen_sign = 0;
  int forgot = 0;
#define BEGIN() do { if (!begun) { begun = 1; begun_at = GetTickCount(); log_flush(); mark(TRY, 1); } } while (0)      /* before the first request of this run */
  (void)unused;
  status = HUDOUT_LOOKING; fails = 0;
  memset(&held, 0, sizeof held); memset(&target, 0, sizeof target); memset(&cand, 0, sizeof cand);
  Sleep(3000);                                         /* not in the way of the start */

  for (int tries = 0; ; tries++) {                     /* the car, looked at only */
    if (closing || !wanted()) { status = HUDOUT_OFF; __atomic_store_n(&state, 0, __ATOMIC_RELEASE); return 0; }
    int k = hudcar_check(&car);
    if (k == HUD_CAR_OK) break;
    if (k == HUD_CAR_NO_DISPLAY) { leave(0, HUDOUT_NONE); return 0; }
    if (k == HUD_CAR_OTHER_BUILD && tries >= 2) { leave(0, HUDOUT_UNKNOWN); return 0; }      /* looked at three times: at the car's start DIMManager's window may not be there yet */
    if (tries >= 5) { LOG("[hudout] DIMManager or its queue is not there after a minute: nothing is shown in this run"); leave(0, HUDOUT_STOPPED); return 0; }
    Sleep(10000);                                      /* the car's programs may still be starting */
  }
  hudq_left_behind();
  if (marked(SHOWN, &tick)) {                          /* a run ended with a turn on the displays. If the unit has started since, that is gone with it */
    if (GetTickCount() >= tick) {
      LOG("[hudout] the last run left a turn on the displays: it is taken away");
      BEGIN();
      send("show nothing, after the last run", hudq_away(buf));
      send("forget the signs of the last run", hudq_forget(buf, ROUTE_BASE + ROUTE_MOST));
    }
    mark(SHOWN, 0);
  }
  status = HUDOUT_READY;

  for (;;) {
    Sleep(on ? 20 : 200);
    u32 now = GetTickCount();
    if (fails >= FAILS) {
      LOGE("[hudout] DIMManager did not take %d requests one after the other: nothing more is sent until the setting is chosen anew", fails);
      leave(1, HUDOUT_STOPPED);
      return 0;
    }
    if (begun && !dared && now - begun_at > TRY_MS) { dared = 1; mark(TRY, 0); }      /* it has gone well for a minute */

    session_ui(&u);
    int live = wanted() && !closing && u.stage == AA_RUNNING && !hud_shows();      /* not beside the helper: after a change of hud_way in this run it takes its turn away first */
    w.active = 0;
    if (live && u.guiding) want_of(&w, &u);
    int depart = w.active && u.kind == 1;              /* the start of a route: also what the phone names for a moment when it has found another way */
    if (depart && !was_depart) depart_at = now;
    was_depart = depart;
    if (depart && held.active && now - depart_at < PAUSE) { memcpy(&w, &held, sizeof w); live_at = now; }      /* the turn before it stays for that moment */
    else if (w.active) { memcpy(&held, &w, sizeof w); live_at = now; }
    else if (live && held.active && now - live_at < (u32)(u.again ? AGAIN_MOST : PAUSE)) memcpy(&w, &held, sizeof w);
    else { w.active = 0; held.active = 0; }

    if (!w.active) {
      if (on) {
        send("show nothing", hudq_away(buf));
        send("forget the signs", hudq_forget(buf, ROUTE_BASE + keys + 8));
        mark(SHOWN, 0);
        LOG("[hudout] the phone guides no more: %u signs and %u requests; the slowest was taken in %u ms; %u signs were asked for without the car's word; %u requests of others were seen",
            tally.signs, tally.sent, tally.worst, tally.unsaid, tally.others);
        on = 0; status = HUDOUT_READY;
      }
      if (closing) break;
      continue;
    }

    if (!on) {                                         /* the phone guides */
      if (!forgot) {                                   /* once in a run, as in every try in a car */
        BEGIN();
        if (!send("forget what an earlier run may have left", hudq_forget(buf, ROUTE_BASE + ROUTE_MOST))) continue;
        forgot = 1;
      }
      mark(SHOWN, 1);
      on = 1; have_target = have_cand = arrow_on = vis = 0; pending = old = cur = ready = wordkey = 0; said_at = 0; road[0] = 0; known_at = now;
      memset(&said, 0, sizeof said); memset(&tally, 0, sizeof tally);
      hudq_peek(four); first_word = four[3];
    }

    hudq_peek(four);
    int word = four[3] == DRAWN_WORD && four[2] == 0;   /* the car's word is the last thing that went through the queue */
    if (four[3] != first_word) {                       /* what others ask DIMManager meanwhile, as far as it is seen: for the log */
      first_word = four[3];
      if (first_word && first_word != DRAWN_WORD && first_word != buf[0] && tally.others++ < 12) LOG("[hudout] a request of somebody else in DIMManager's queue: %08x, %u bytes", first_word, four[0]);
    }
    int round = w.sign == AA_SIGN_ROUND_LEFT || w.sign == AA_SIGN_ROUND_RIGHT;
    if (round && !w.a.arrow && have_target && target.symbol == 16) memcpy(&w.a, &target, sizeof target);      /* in the ring the phone gives no angle any more: the ring that stands, stays */
    if (!str_eq(road, w.road)) { fmt(road, sizeof road, "%s", w.road); road_at = now; }
    texts_of(&x, &w, now - road_at);

    /* near enough to be shown? */
    int same = have_target && !memcmp(&w.a, &target, sizeof target);
    if (w.seconds > 0 || w.metres > 0) known_at = now;
    int stays = vis && w.sign == seen_sign && str_eq(w.road, seen_road);      /* the same turn still, whatever its lanes do */
    int near = near_enough(&w, stays, now - known_at);
    if (near != vis && g_set.hud_ahead > 0 && tally.told++ < 60) LOG("[hudout] %s: %d s and %d m to the turn", near ? "near, so it is shown" : "far, so nothing is shown", w.seconds, w.metres);
    if (near && !stays) { seen_sign = w.sign; fmt(seen_road, sizeof seen_road, "%s", w.road); }
    vis = near;
    if (!vis && cur) {                                 /* both displays are the car's and the map's until the turn is near */
      send("show nothing, the turn is far", hudq_away(buf));
      cur = old = 0; arrow_on = 0; status = HUDOUT_READY;
    }

    /* another sign: when it has stood for a moment */
    if (!same) {
      if (!have_cand || memcmp(&w.a, &cand, sizeof cand)) { memcpy(&cand, &w.a, sizeof cand); cand_at = now; have_cand = 1; }
      if (now - cand_at >= SETTLE) {
        if (keys >= ROUTE_MOST - 16) {                 /* the numbers of this run are used up: all over again */
          send("show nothing", hudq_away(buf));
          send("forget the signs", hudq_forget(buf, ROUTE_BASE + ROUTE_MOST));
          keys = 0; cur = old = pending = 0; arrow_on = 0;
        }
        u32 k = ROUTE_BASE + ++keys;
        memcpy(&target, &cand, sizeof target); have_target = 1; have_cand = 0; ready = 0; wordkey = k;
        if (!cur && keys > 1) send("forget the signs before", hudq_forget(buf, k - 1));      /* nothing is shown: none of them is needed any more */
        if (vis && (!target.arrow || !arrow_on)) {     /* no sign stands that could stay meanwhile: the words at once */
          int ok = send("show the words", hudq_show(buf, k, 0, 0, 0, x.label, x.far, x.road, x.line));
          if (ok && arrow_on) send("forget the signs before", hudq_forget(buf, k - 1));
          if (!ok) { have_target = 0; continue; }       /* once more with the next round */
          arrow_on = 0; old = 0; cur = k; memcpy(&said, &x, sizeof said); said_at = GetTickCount(); status = HUDOUT_SHOWN;
        }
        pending = 0;
        if (target.arrow) {
          if (send("draw the sign", hudq_draw(buf, &target, k, &car, g_set.hud_lanes, &next_dim, &next_hud))) {
            pending = k; pending_at = GetTickCount(); tally.signs++;
            LOG("[hudout] sign %u, %s: symbol %u, direction %u, route %u, %u lanes%s", keys, name_of(w.sign), target.symbol, target.direction, target.route, target.lanes, vis ? "" : "; kept until it is near");
          } else have_target = 0;                      /* once more with the next round */
        } else LOG("[hudout] %s: the car has no sign for it, so the words alone", name_of(w.sign));
        continue;
      }
    } else have_cand = 0;

    if (pending) {                                     /* a sign is being drawn */
      u32 waited = now - pending_at;
      if (word || waited >= DRAWN_MOST) {
        if (!word) { tally.unsaid++; LOG("[hudout] the car did not say in %u ms that the sign is drawn: it is asked for all the same", waited); }
        else LOG("[hudout] drawn after %u ms%s", waited, waited < 200 ? ", which is too soon to be this sign: the word was for another picture" : "");
        if (!vis) { ready = pending; ready_dim = next_dim; ready_hud = next_hud; pending = 0; continue; }      /* kept until the turn is near */
        if (send("show the sign", hudq_show(buf, pending, 1, next_dim, next_hud, x.label, x.far, x.road, x.line))) {
          if (arrow_on && old) send("forget the sign before the last", hudq_forget(buf, old));
          old = arrow_on ? cur : 0; cur = ready = pending; arrow_on = 1; dim_lanes = ready_dim = next_dim; hud_lanes = ready_hud = next_hud; pending = 0;
          memcpy(&said, &x, sizeof said); said_at = shown_at = GetTickCount(); quick = 1; status = HUDOUT_SHOWN;
        } else pending_at = now - DRAWN_MOST + 500;    /* once more in half a second */
        continue;
      }
      if (!vis || cur) continue;                       /* what stands, stands with its own words; and a request of ours now would hide the car's word */
      hudq_peek(four);                                 /* it has come near while its sign is being drawn: the words meanwhile, unless the word has just come */
      if (four[3] == DRAWN_WORD && four[2] == 0) continue;
    }
    if (!vis) continue;

    if (!cur) {                                        /* it is near now, and nothing is shown yet: what is there, at once */
      u32 k = ready ? ready : pending ? pending : wordkey;
      if (!k) continue;
      if (!send(ready ? "show the sign that was kept" : "show the words", hudq_show(buf, k, ready != 0, ready ? ready_dim : 0, ready ? ready_hud : 0, x.label, x.far, x.road, x.line))) continue;
      cur = k; old = 0; arrow_on = ready != 0; dim_lanes = ready ? ready_dim : 0; hud_lanes = ready ? ready_hud : 0;
      memcpy(&said, &x, sizeof said); said_at = shown_at = GetTickCount(); quick = arrow_on; status = HUDOUT_SHOWN;
      continue;
    }

    /* what is shown, with other words; and once more for safety: often in a sign's first seconds, then now and then */
    u32 since = now - said_at;
    if (quick && now - shown_at >= QUICK) quick = 0;
    if (since >= WORDS_APART && (memcmp(&x, &said, sizeof x) || since >= (u32)(quick && arrow_on ? QUICK_EVERY : AGAIN) || (word && arrow_on && !pending))) {
      send("show the words anew", hudq_show(buf, cur, arrow_on, dim_lanes, hud_lanes, x.label, x.far, x.road, x.line));
      memcpy(&said, &x, sizeof said); said_at = GetTickCount();
    }
  }
  if (begun && !dared) mark(TRY, 0);                   /* the app closes within the first minute: that is no bad end */
  hudq_close();
  status = HUDOUT_OFF;
  __atomic_store_n(&state, 2, __ATOMIC_RELEASE);
  return 0;
}

void hudout_start(void)                                   /* only if the setting asks for it; once */
{
  int none = 0;
  if (!wanted() || hold || closing) return;
  if (!__atomic_compare_exchange_n(&state, &none, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
  if (!thread_start("head-up display", hud_thread, 0, 0, 244)) __atomic_store_n(&state, 0, __ATOMIC_RELEASE);      /* more urgent than the pictures: DIMManager waits for it to be let go */
}

void hudout_end(void)                                     /* the app closes: what is shown is taken away */
{
  closing = 1;
  for (int i = 0; i < 40 && __atomic_load_n(&state, __ATOMIC_ACQUIRE) == 1 && status >= HUDOUT_READY; i++) Sleep(50);      /* before that nothing has been sent */
}
