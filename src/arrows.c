/* arrows.c - see arrows.h */
#include "arrows.h"
#include "../core/util.h"

/* the arrow of the HUD in steps of 22.5 degrees, the one of the driver display in steps of 45 */
static const unsigned char dirs[ARROWS][2] = { { 0, 0 }, { 2, 1 }, { 4, 2 }, { 6, 3 }, { 10, 5 }, { 12, 6 }, { 14, 7 } };
enum { NOTHING, WORDS, STORED, EXACT };

static struct { unsigned key, next, at; int fresh; } kept[ARROWS];  /* key: its route number, 0 not there. next: the one that is being drawn. at: when it was asked for. fresh: newly drawn, not yet shown */
static unsigned next_key = ARROW_STORE + 1, drawn_at, tried_at;
static int drawing = -1, todo, cleaned, was_phone, was_ahead;
static unsigned old_key[ARROWS + 8];                    /* arrows that were drawn anew since, and still take their place in DIMManager */
static int retired;

static unsigned route = 0xB3BBu, cross;                 /* of the pictures that are not stored ones */
static struct { int asked, ready; unsigned cross, at, tried; arrow_look look; } ex;
static int ex_out;                                      /* how many of those DIMManager may hold beside the one that is shown */

static struct { int what, i; unsigned cross; } shown;
static char s_dist[64], s_road[176];
static int s_style;
static unsigned sent_at, n_out, settle_at;
static int settle_left;

static struct { int sign, side, angle, dist_m, has_arrow; char road[176], lanes[64]; } step, fresh;
static int step_known, fresh_known, ending;
static unsigned fresh_at, end_at, lack_at;
static int lacking;
static arrow_look target, own_look;                    /* own_look: of the picture that is shown, if it is not a stored one */
static int target_has_arrow;

static void say(const arrow_out *o, int detail, const char *f, ...)
{
  char t[400];
  va_list ap;
  va_start(ap, f);
  fmt_v(t, sizeof t, f, ap);
  va_end(ap);
  o->say(detail, t);
}

static int same_look(const arrow_look *a, const arrow_look *b)
{
  return a->sym == b->sym && a->rdir == b->rdir && a->cdir == b->cdir && a->cdsp == b->cdsp && a->kl == b->kl && str_eq(a->lanes, b->lanes);
}

int arrows_nearest(const arrow_look *l)
{
  static const unsigned char near[16] = { 0, 1, 1, 2, 2, 2, 3, 3, 4, 4, 4, 5, 5, 5, 6, 6 };
  if ((l->rdir & 15) == 8 && !l->kl) return 4;           /* all the way round, traffic on the right: as a turn back to the left */
  if ((l->rdir & 15) == 8) return 3;
  return near[l->rdir & 15];
}

static int is_stored(const arrow_look *l)
{
  int i = arrows_nearest(l);
  return l->sym == 1 && !l->cdir && !l->kl && !l->lanes[0] && dirs[i][0] == l->rdir && dirs[i][1] == l->cdsp;
}

int arrows_active(void) { return shown.what == NOTHING ? 0 : shown.what == WORDS ? 1 : 2; }
int arrows_kept(void) { int n = 0; for (int i = 0; i < ARROWS; i++) n += kept[i].key != 0; return n; }
int arrows_drawing(void) { return drawing >= 0; }

static unsigned lowest(void)                            /* of the route numbers that are still wanted, 0 none */
{
  unsigned m = 0;
  for (int i = 0; i < ARROWS; i++) {
    if (kept[i].key && (!m || kept[i].key < m)) m = kept[i].key;
    if (kept[i].next && (!m || kept[i].next < m)) m = kept[i].next;
  }
  return m;
}

/* frees what is no longer used. All with a lower number go, those of the route too: so never while one of them is shown or being drawn */
static int freeable(void)
{
  unsigned m = lowest();
  int n = ex_out;
  if (shown.what == EXACT || ex.asked) return 0;
  for (int i = 0; i < retired; i++) n += !m || old_key[i] < m;
  return n;
}
static void tidy(const arrow_out *o)
{
  unsigned m = lowest(), to = m ? m - 1 : route;
  int n = freeable(), k = 0;
  if (!n || !o->forget(to)) return;
  for (int i = 0; i < retired; i++) if (old_key[i] > to) old_key[k++] = old_key[i];
  retired = k; ex_out = 0; ex.ready = 0;
  say(o, 0, "freed %d pictures, all up to route %u", n, to);
}

static int held(void) { return arrows_kept() + (drawing >= 0) + retired + ex_out + (shown.what == EXACT); }

static void send(const arrow_out *o, const arrow_in *in, const char *why, const char *dist, const char *road)
{
  unsigned gap = sent_at ? in->now - sent_at : 0;
  int rv;
  int detail = str_eq(why, "again") || str_eq(why, "settle");
  if (dist != s_dist) fmt(s_dist, sizeof s_dist, "%s", dist);
  if (road != s_road) fmt(s_road, sizeof s_road, "%s", road);
  s_style = in->style;
  sent_at = in->now ? in->now : 1;
  n_out++;
  if (shown.what == STORED) rv = o->show(s_dist, s_road, kept[shown.i].key, 1);
  else if (shown.what == EXACT) rv = o->show(s_dist, s_road, route, shown.cross);
  else rv = o->words(s_dist, s_road, route);
  if (shown.what == STORED) say(o, detail, "out %u %s: arrow %d, picture %u/1, \"%s\", %u ms after the last, rv=%d", n_out, why, shown.i, kept[shown.i].key, s_dist, gap, rv);
  else if (shown.what == EXACT) say(o, detail, "out %u %s: own picture %u/%u, \"%s\", %u ms after the last, rv=%d", n_out, why, route, shown.cross, s_dist, gap, rv);
  else say(o, detail, "out %u %s: words only, \"%s\", %u ms after the last, rv=%d", n_out, why, s_dist, gap, rv);
}

/* draws a stored arrow anew, into a place of its own. One at a time: the next only when this one is taken to be there */
static void store(const arrow_out *o, const arrow_in *in, int i)
{
  arrow_look l;
  if (in->now - tried_at < ARROW_RETRY) return;
  tried_at = in->now;
  if (!cleaned) { if (!o->forget(ARROW_STORE + 0xFFFFu)) return; cleaned = 1; }      /* what an earlier run of the app, ended without a word, may have left */
  if (freeable() >= 5 || held() + 1 > ARROW_ROOM) tidy(o);
  if (held() + 1 > ARROW_ROOM) return;
  l.sym = 1; l.rdir = dirs[i][0]; l.cdir = 0; l.cdsp = dirs[i][1]; l.kl = 0; l.lanes[0] = 0;
  if (!o->draw(&l, next_key, 1)) { say(o, 0, "arrow %d could not be asked for", i); return; }
  say(o, 0, "arrow %d is drawn as picture %u/1%s", i, next_key, kept[i].key ? ", the old one stays till then" : "");
  kept[i].next = next_key++; drawing = i; drawn_at = in->now;
  todo &= ~(1 << i);
}

static void background(const arrow_out *o, const arrow_in *in, int wanted)
{
  if (!in->ahead) { was_ahead = was_phone = 0; return; }
  if (!was_ahead || (in->phone && !was_phone)) {
    int miss = 0;
    for (int i = 0; i < ARROWS; i++) if (!kept[i].key) miss |= (1 << i);
    if (miss) { todo |= miss; say(o, 0, "the %d common arrows are drawn ahead", ARROWS); }
    was_ahead = 1;
  }
  was_phone = in->phone;
  if (drawing >= 0) return;
  if (wanted >= 0 && !kept[wanted].key) { store(o, in, wanted); return; }
  if (ex.asked) return;                                 /* what the driver waits for goes first */
  if (!todo) return;
  int pick = wanted >= 0 && ((todo >> wanted) & 1) ? wanted : -1;
  for (int i = 0; pick < 0 && i < ARROWS; i++) if ((todo >> i) & 1) pick = i;
  for (int i = 0; pick != wanted && i < ARROWS; i++) if (((todo >> i) & 1) && kept[i].key < kept[pick].key) pick = i;
  store(o, in, pick);
}

static void finished(const arrow_in *in)
{
  if (drawing >= 0 && in->now - drawn_at >= in->wait) {
    int i = drawing;
    if (kept[i].key && retired < (int)(sizeof old_key / sizeof *old_key)) old_key[retired++] = kept[i].key;
    kept[i].key = kept[i].next; kept[i].next = 0; kept[i].at = drawn_at; kept[i].fresh = 1;
    drawing = -1;
  }
  if (ex.asked && in->now - ex.at >= in->wait) { ex.asked = 0; ex.ready = 1; }
}

static void ask_exact(const arrow_out *o, const arrow_in *in, const arrow_look *l)
{
  if (in->now - ex.tried < ARROW_RETRY) return;
  ex.tried = in->now;
  if (held() + 1 > ARROW_ROOM) tidy(o);
  if (held() + 1 > ARROW_ROOM) return;
  if (!o->draw(l, route, ++cross)) { say(o, 0, "a picture could not be asked for"); return; }
  say(o, 0, "guide route=%u cross=%u", route, cross);
  ex.asked = 1; ex.ready = 0; ex.cross = cross; ex.at = in->now; ex.look = *l;
  ex_out++;
}

static void forget_steps(void) { step_known = fresh_known = ending = lacking = 0; ex.asked = ex.ready = 0; target_has_arrow = 0; }

static void free_all(const arrow_out *o, int all)
{
  unsigned m = all ? 0 : lowest();
  o->forget(m ? m - 1 : cleaned || next_key > ARROW_STORE + 1 ? next_key - 1 : route);
  retired = ex_out = 0; cross = 0;
  if (m) return;
  for (int i = 0; i < ARROWS; i++) kept[i].key = kept[i].next = kept[i].fresh = 0;
  drawing = -1; todo = 0; was_ahead = was_phone = 0;
}

void arrows_drop(const arrow_out *o)
{
  if (shown.what != NOTHING) o->clear();
  if (shown.what != NOTHING || arrows_kept() || drawing >= 0) free_all(o, 1);
  shown.what = NOTHING;
  settle_left = 0;
  forget_steps();
}

static int fits(const char *a, const char *b, int cap)  /* the same, as far as the copy has room */
{
  int i = 0;
  while (i < cap - 1 && a[i] && a[i] == b[i]) i++;
  return i == cap - 1 || a[i] == b[i];
}

void arrows_tick(const arrow_out *o, const arrow_in *in)
{
  finished(in);
  int show_want = in->guiding;
  if (show_want && in->dist_limit < 0) {
    show_want = 0;
  } else if (show_want && in->dist_limit > 0) {
    if (shown.what == NOTHING) {
      if (in->dist_m < 0 || in->dist_m > in->dist_limit || (in->straight && in->dist_m <= 0))
        show_want = 0;
    } else {
      if (in->dist_m >= 0 && in->dist_m > in->dist_limit + ARROW_HYST)
        show_want = 0;
    }
  }
  if (!show_want) {
    if (shown.what != NOTHING) {
      if (!ending && in->dist_limit >= 0) { ending = 1; end_at = in->now; }
      else if (in->dist_limit < 0 || in->now - end_at >= ARROW_GRACE) {
        o->clear();
        shown.what = NOTHING;
        settle_left = 0;
        free_all(o, !in->ahead);
        forget_steps();
        if (!in->guiding) say(o, 0, "guidance ended, deactivated route=%u", route);
        else if (in->dist_limit < 0) say(o, 0, "HUD turns set to never, deactivated route=%u", route);
        else say(o, 0, "turn beyond %d m (%d m), deactivated route=%u", in->dist_limit, in->dist_m, route);
      }
    }
    background(o, in, -1);
    return;
  }
  ending = 0;

  if (shown.what == NOTHING) {                          /* a route begins: with the words, as the car is known to take it */
    route++; cross = 0; s_dist[0] = s_road[0] = 0; sent_at = 0; settle_left = 0; step_known = fresh_known = lacking = 0; ex.asked = ex.ready = 0; target_has_arrow = 0;
    shown.what = WORDS;
    say(o, 0, "enter route=%u, %d arrows ready", route, arrows_kept());
    send(o, in, "begin", in->dist, in->road);
    if (in->ahead) {
      for (int i = 0; i < ARROWS; i++) if (!kept[i].key) todo |= (1 << i);
    }
  }

  /* another step? One that says "0 m, straight on" is only the phone's stopgap before the real one, most of the time */
  int other = !step_known || in->sign != step.sign || in->side != step.side || in->angle != step.angle || in->has_arrow != step.has_arrow
           || !fits(step.road, in->road, sizeof step.road) || !fits(step.lanes, in->look.lanes, sizeof step.lanes)
           || (in->dist_m >= 0 && step.dist_m >= 0 && in->dist_m > step.dist_m + 50);
  int wait_for_it = 0;
  if (!other) { fresh_known = 0; if (in->dist_m >= 0) step.dist_m = in->dist_m; }
  else {
    if (!fresh_known || in->sign != fresh.sign || in->side != fresh.side || in->angle != fresh.angle || in->has_arrow != fresh.has_arrow || !fits(fresh.road, in->road, sizeof fresh.road)) {
      fresh_known = 1; fresh_at = in->now;
      fresh.sign = in->sign; fresh.side = in->side; fresh.angle = in->angle; fresh.has_arrow = in->has_arrow;
      fmt(fresh.road, sizeof fresh.road, "%s", in->road);
    }
    unsigned since = in->now - fresh_at;
    if (in->straight && in->dist_m <= 0) wait_for_it = since < ARROW_HOLD;
    else if (!in->dist[0]) wait_for_it = since < ARROW_NO_DIST;
    if (wait_for_it && since == 0) say(o, 0, "step %d \"%s\" is held back", in->sign, in->dist);
    if (!wait_for_it) {
      step_known = 1; fresh_known = 0;
      step.sign = in->sign; step.side = in->side; step.angle = in->angle; step.dist_m = in->dist_m; step.has_arrow = in->has_arrow;
      fmt(step.road, sizeof step.road, "%s", in->road); fmt(step.lanes, sizeof step.lanes, "%s", in->look.lanes);
      target = in->look;
      target_has_arrow = in->has_arrow;
      lacking = 0;
      say(o, 0, "maneuver %d (mside=%d) -> sym=%u rdir=%u cdsp=%u kl=%u exit=%d lanes=\"%s\"%s; \"%s %s\" after %u ms",
          in->sign, in->side, target.sym, target.rdir, target.cdsp, target.kl, in->angle, target.lanes,
          target_has_arrow ? "" : " [no-arrow]", in->dist, in->road, since);
    }
  }

  const char *why = 0;
  int old_words = wait_for_it, wanted = -1;
  if (step_known && !wait_for_it) {
    if (!target_has_arrow) {
      ex.asked = ex.ready = 0;
      if (shown.what != WORDS) { ex_out += (shown.what == EXACT); shown.what = WORDS; settle_left = 0; why = "no-arrow"; }
      lacking = 0;
    } else {
      int i = arrows_nearest(&target), own = !in->ahead || !is_stored(&target), have = (ex.asked || ex.ready) && same_look(&ex.look, &target);
      if (in->ahead) wanted = i;
      if (own && !have) {
        /* Switch away from an old EXACT picture to the closest ready stored arrow BEFORE ask_exact(),
         * so tidy() can reclaim stale dynamic and retired slots if DIMManager's table is near full. */
        if (in->ahead && kept[i].key && (shown.what != STORED || shown.i != i)) {
          ex_out += (shown.what == EXACT);
          shown.what = STORED; shown.i = i; why = "switch";
          if (kept[i].fresh && in->now - kept[i].at < 8000u) { settle_left = ARROW_SETTLE_MAX; settle_at = in->now; }
          else settle_left = 0;
          kept[i].fresh = 0;
        }
        ex.ready = 0;
        ask_exact(o, in, &target);
      }
      if (own && ex.ready && same_look(&ex.look, &target)) {
        if (shown.what != EXACT || shown.cross != ex.cross) {
          shown.what = EXACT; shown.cross = ex.cross; own_look = target; ex_out = 0; why = "switch";      /* those with lower crossing numbers are freed by it */
          settle_left = ARROW_SETTLE_MAX; settle_at = in->now;
          say(o, 0, "switch route=%u cross=%u", route, ex.cross);
        }
        lacking = 0;
      } else if (own && shown.what == EXACT && same_look(&own_look, &target)) {
        lacking = 0;                                    /* the same picture is already shown: stay quiet */
      } else if (in->ahead && kept[i].key) {
        if (shown.what != STORED || shown.i != i) {
          ex_out += (shown.what == EXACT);
          shown.what = STORED; shown.i = i; why = "switch";
          if (kept[i].fresh && in->now - kept[i].at < 8000u) { settle_left = ARROW_SETTLE_MAX; settle_at = in->now; }
          else settle_left = 0;
          kept[i].fresh = 0;
        }
        lacking = 0;
      } else if (shown.what != WORDS) {                 /* not drawn yet: the last turn stays as it is, arrow and words */
        if (!lacking) { lacking = 1; lack_at = in->now; }
        if (in->now - lack_at >= ARROW_TEXT) { ex_out += (shown.what == EXACT); shown.what = WORDS; settle_left = 0; why = "no picture"; } else old_words = 1;
      }
    }
  }
  if (shown.what == WORDS && !why) old_words = 0;
  if (settle_left > 0 && in->now - settle_at >= (unsigned)(ARROW_SETTLE_MAX + 1) * ARROW_SETTLE_GAP)
    settle_left = 0;
  const char *dist = old_words ? s_dist : in->dist, *road = old_words ? s_road : in->road;
  if (!why && (!fits(s_dist, dist, sizeof s_dist) || !fits(s_road, road, sizeof s_road))) why = "words";
  if (!why && s_style != in->style) why = "style";
  if (!why && settle_left > 0 && in->now - sent_at >= ARROW_SETTLE_GAP) { why = "settle"; settle_left--; }
  if (!why && in->now - sent_at >= ARROW_REFRESH) why = "again";
  if (why) send(o, in, why, dist, road);
  background(o, in, wanted);
}
