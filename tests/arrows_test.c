/* The arrows of the head-up display (src/arrows.c) against a stand-in for DIMManager.exe that has the rules listed in src/arrows.h.
 *   python -m ziglang cc -I core -I src -Wall -Wextra tests/arrows_test.c src/arrows.c core/util.c -o build/arrows_test.exe && build/arrows_test.exe */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "arrows.h"

static struct { unsigned route, cross; int used, ready, look; } slot[20];
static struct { unsigned route, cross, due; int live, look; } job[32];
static unsigned now, took = 1800, disp_at;
static int disp = -2, dropped_full, refused, blank, frames, clears, draws, most, verbose, wrong, switches, words_mid, deny;
static char disp_dist[64], line_last[400];
static int bad, good;

static int code(const arrow_look *l) { return (int)(l->sym * 1000 + l->rdir) + (l->lanes[0] ? 100000 : 0); }
static void sim(void)
{
  for (int k = 0; k < 32; k++) if (job[k].live && now >= job[k].due) {
    int at = -1, n = 0;
    job[k].live = 0;
    for (int i = 0; i < 20; i++) if (slot[i].used && slot[i].route == job[k].route && slot[i].cross == job[k].cross) at = i;
    for (int i = 0; at < 0 && i < 20; i++) if (!slot[i].used) at = i;
    if (at < 0) { dropped_full++; continue; }
    slot[at].used = slot[at].ready = 1; slot[at].route = job[k].route; slot[at].cross = job[k].cross; slot[at].look = job[k].look;
    for (int i = 0; i < 20; i++) n += slot[i].used;
    if (n > most) most = n;
  }
}
static int draw(const arrow_look *l, unsigned r, unsigned c)
{
  if (deny) return 0;
  draws++;
  for (int k = 0; k < 32; k++) if (!job[k].live) { job[k].live = 1; job[k].route = r; job[k].cross = c; job[k].due = now + took; job[k].look = code(l); return 1; }
  return 1;
}
static void put(int look, const char *d) { if (disp != look) switches++; disp = look; disp_at = now; snprintf(disp_dist, sizeof disp_dist, "%s", d); }
static int show(const char *d, const char *road, unsigned r, unsigned c)
{
  (void)road; frames++; sim();
  for (int i = 0; i < 20; i++) if (slot[i].used && slot[i].route == r && slot[i].cross == c) {
    put(slot[i].look, d);
    for (int j = 0; j < 20; j++) if (slot[j].used && slot[j].route <= r && slot[j].cross < c) slot[j].used = 0;
    return 1;
  }
  refused++;
  return 1;
}
static int words(const char *d, const char *road, unsigned r) { (void)road; (void)r; frames++; put(-1, d); return 1; }
static int clear(void) { clears++; disp = -2; return 1; }
static int forget(unsigned r)
{
  for (int i = 0; i < 20; i++) if (slot[i].used && slot[i].route <= r) slot[i].used = 0;
  for (int k = 0; k < 32; k++) if (job[k].live && job[k].route <= r) job[k].live = 0;
  return 1;
}
static void say(int d, const char *l) { (void)d; snprintf(line_last, sizeof line_last, "%s", l); if (verbose) printf("%8.3f %s\n", now / 1000.0, l); }
static const arrow_out OUT = { draw, show, words, clear, forget, say };

static arrow_in in;
static void step(int sign, unsigned sym, unsigned rdir, unsigned cdsp, int dist_m, const char *dist, const char *road)
{
  in.sign = sign; in.straight = sign == 1; in.has_arrow = 1; in.look.sym = sym; in.look.rdir = rdir; in.look.cdsp = cdsp; in.look.kl = 0; in.dist_m = dist_m; in.dist = dist; in.road = road; in.guiding = 1;
}
static void run(unsigned ms) { for (unsigned t = 0; t < ms; t += 200) { now += 200; sim(); in.now = now; arrows_tick(&OUT, &in); } }
static void fresh(int ahead)
{
  now += 5000; in.guiding = 0; in.now = now; arrows_drop(&OUT);
  memset(slot, 0, sizeof slot); memset(job, 0, sizeof job); memset(&in, 0, sizeof in);
  in.wait = 2400; in.ahead = ahead; in.dist = in.road = ""; in.dist_m = -1; took = 1800;
  dropped_full = refused = clears = draws = most = switches = frames = 0;
}
static void check(const char *what, int ok) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (ok) good++; else bad++; }
static int used(void) { int n = 0; for (int i = 0; i < 20; i++) n += slot[i].used; return n; }

int main(int argc, char **argv)
{
  (void)argv; verbose = argc > 1;
  now = 100000;
  fresh(1); in.phone = 1; run(20000);
  check("connected: the seven arrows are there, nothing is shown", arrows_kept() == 7 && draws == 7 && used() == 7 && disp == -2 && !frames && !arrows_drawing());

  step(3, 1, 4, 2, 300, "300 m", "A"); run(400);
  check("a route begins with a turn: its arrow at once", disp == 1004 && !strcmp(disp_dist, "300 m"));
  run(30000);
  step(2, 1, 12, 6, 90, "90 m", "B"); run(200);
  check("the next turn: arrow and words in the same tick", disp == 1012 && !strcmp(disp_dist, "90 m"));
  int f = frames; run(25000); check("pre-warmed stored arrow: quiet for 25 s after switch", frames == f);
  run(5200); check("then one slow refresh at 30 s", frames == f + 1);
  step(2, 1, 12, 6, 80, "80 m", "B"); f = frames; run(200); check("another distance goes out once, at once", frames == f + 1 && !strcmp(disp_dist, "80 m"));

  int s = switches;
  step(1, 1, 0, 0, 0, "0 m", "C"); run(1400); check("\"0 m straight on\" is held back, the last turn stays", disp == 1012 && !strcmp(disp_dist, "80 m") && switches == s);
  step(3, 1, 4, 2, 40, "40 m", "C"); run(200); check("the real step after it: at once, one change", disp == 1004 && switches == s + 1 && !strcmp(disp_dist, "40 m"));
  step(1, 1, 0, 0, 0, "0 m", "D"); run(1800); int held = disp == 1004; run(600); check("it is shown if it stays for 2 s", held && disp == 1000);
  step(3, 1, 4, 2, -1, "", "E"); run(200); held = disp == 1000; step(3, 1, 4, 2, 70, "70 m", "E"); run(200); check("a step whose distance comes a moment later is not shown without it", held && disp == 1004 && !strcmp(disp_dist, "70 m"));

  /* Improvement A: has_arrow == 0 (ferry/unknown) -> words only, never bogus straight arrow */
  step(16, 1, 0, 0, 500, "500 m", "Ferry"); in.has_arrow = 0; run(200);
  check("has_arrow=0 switches cleanly to words only", disp == -1 && !strcmp(disp_dist, "500 m"));
  step(3, 1, 4, 2, 300, "300 m", "After Ferry"); run(200);
  check("turning after ferry restores stored arrow at once", disp == 1004 && !strcmp(disp_dist, "300 m"));

  step(14, 16, 5, 2, 200, "200 m", "R"); run(200); check("roundabout: the closest arrow at once, with its words", disp == 1004 && !strcmp(disp_dist, "200 m"));
  step(14, 16, 5, 2, 150, "150 m", "R"); run(800); check("its distance goes on meanwhile", !strcmp(disp_dist, "150 m"));
  f = frames; run(2400); check("then the exact picture", disp == 16005);
  int sf = frames - f; run(4000); int sb = frames - f - sf;
  check("exact picture: 1 switch + 3 settle resends over ~4 s", sf == 1 && sb == 3);
  f = frames; run(25000); check("exact picture: then quiet for 25 s", frames == f);
  run(170000); check("still there after 200 s, no mid-drive redraw", disp == 16005 && !refused && now - disp_at <= 31000);
  step(14, 16, 12, 6, 90, "90 m", "Q"); run(200); check("a roundabout after a roundabout: not the first one's picture", disp == 1012 && !strcmp(disp_dist, "90 m")); run(3000); check("then its own", disp == 16012);
  step(1, 1, 0, 0, 900, "900 m", "S"); run(200); check("and back to a stored one", disp == 1000);
  s = switches; f = frames; int d0 = draws; run(600000); check("ten minutes straight on: <= 25 frames, zero extra draws, room left", switches == s && frames - f <= 25 && draws == d0 && !refused && !dropped_full && most <= 18);
  printf("     at most %d pictures, %d drawn, %d frames in 10 min\n", most, draws, frames - f);

  /* Improvement B: rapid roundabout-to-roundabout under near-full table frees stale slots via tidy() before ask_exact() */
  fresh(1); in.phone = 1; run(20000);
  for (int k = 0; k < 25; k++) {
    unsigned rd = (unsigned)((k * 3 + 1) % 16);
    static char rname[16];
    snprintf(rname, sizeof rname, "Ring%d", k);
    step(14, 16, rd, rd / 2, 150, "150 m", rname);
    run(2600);
  }
  check("25 back-to-back roundabouts: tidy before ask_exact keeps room free", !dropped_full && !refused && most <= 18);

  in.guiding = 0; run(2000); check("the phone is silent for 2 s: it stays", clears == 0); in.guiding = 1; run(400);
  in.guiding = 0; run(4000); check("the route ends: cleared once, the arrows stay", clears == 1 && arrows_kept() == 7 && used() <= 8 && disp == -2);
  run(60000); step(1, 1, 0, 0, 0, "0 m", "T"); run(2600); check("a new route that stands still: words, then straight on", disp == 1000);

  /* Mid-drive background redraws are intentionally removed in EL: route restart reuses the 7 stored arrows without redrawing */
  run(60000); step(1, 1, 0, 0, 0, "0 m", "T"); run(2600); check("a new route that stands still: words, then straight on", disp == 1000);
  for (int k = 0; k < 7; k++) { static const unsigned d[7][2] = { {0,0},{2,1},{4,2},{6,3},{10,5},{12,6},{14,7} }; step(20 + k, 1, d[k][0], d[k][1], 500, "500 m", "U"); run(400); if (disp != (int)(1000 + d[k][0])) wrong++; }
  check("each of the seven shows itself", !wrong && !refused);

  /* Improvement C: immediate route start before warm-up finishes, no double-redraw within ARROW_FRESH */
  fresh(1); in.phone = 1; step(3, 1, 4, 2, 300, "300 m", "A"); run(400); check("a route at once: the words meanwhile", disp == -1 && !strcmp(disp_dist, "300 m"));
  run(3000); check("the arrow that is needed is drawn first", disp == 1004);
  step(2, 1, 12, 6, 100, "100 m", "B"); run(400); check("one that is not there yet: the last turn stays, not a wrong mix", disp == 1004 && !strcmp(disp_dist, "300 m"));
  run(18000); check("remaining common arrows finish in background, no double redraw", disp == 1012 && arrows_kept() == 7 && draws == 7);

  fresh(1); in.phone = 1; took = 5000; step(3, 1, 4, 2, 300, "300 m", "A"); run(3000); check("fresh stored arrow slower than thought: the frame is refused", refused && disp == -1); run(3000); check("and shown by settle retries once ready", disp == 1004);
  fresh(1); in.phone = 1; run(20000); took = 5000; step(14, 16, 5, 2, 200, "200 m", "R"); run(200); check("slow roundabout: closest stored arrow at once", disp == 1004); run(2600); check("slow roundabout: refused before render finishes", refused && disp == 1004); run(3000); check("slow roundabout: shown by settle retries once ready", disp == 16005);

  /* many roundabouts, lanes, all superseded: never full */
  fresh(1); in.phone = 1; run(20000);
  srand(7);
  for (int k = 0; k < 3000; k++) {
    int b = rand() % 16, ring = rand() % 3 == 0; unsigned even[7] = { 0, 2, 4, 6, 10, 12, 14 }; static char road[8]; unsigned rd = ring ? (unsigned)b : even[b % 7];
    snprintf(road, sizeof road, "R%d", k);
    step(ring ? 14 : 2 + b, ring ? 16 : 1, rd, rd / 2, 50 + k % 400, "50 m", road); snprintf(in.look.lanes, sizeof in.look.lanes, "%s", rand() % 9 ? "" : "1 F");
    run(200 + (unsigned)(rand() % 60) * 200);
    if (disp == -1) words_mid++;
    if (rand() % 40 == 0) { in.guiding = 0; run(4000); }
  }
  check("3000 steps, many before the last was drawn: never full, never blank on a route", !dropped_full && most <= 18 && words_mid < 5 && !refused);
  printf("     at most %d pictures, %d refused, %d words only\n", most, refused, words_mid);
  (void)blank;

  /* each arrow at its turn, as before */
  fresh(0); in.phone = 1; run(10000); check("not ahead: nothing is drawn before a route", !draws);
  step(3, 1, 4, 2, 300, "300 m", "A"); run(3000); check("its arrow after the wait", disp == 1004);
  step(2, 1, 12, 6, 90, "90 m", "B"); run(1000); held = disp == 1004 && !strcmp(disp_dist, "300 m"); run(2000); check("the last turn stays till the next is drawn", held && disp == 1012);
  s = draws; f = frames; run(300000); check("not ahead: no 60 s redraw loop, quiet 30 s refresh", draws == s && frames - f <= 15 && now - disp_at <= 31000 && !refused);
  in.ahead = 1; run(30000); check("switched on on the way", arrows_kept() == 7 && disp == 1012); in.ahead = 0; run(4000); check("and off", disp == 1012 && !refused);
  in.guiding = 0; run(4000); check("the route ends: nothing is kept", !used());

  /* dist_limit: 1000 m, 500 m, and Never (-1) */
  fresh(1); in.phone = 1; in.dist_limit = 1000;
  step(3, 1, 4, 2, 2000, "2.0 km", "Far"); run(20000);
  check("dist 1 km: hidden at 2 km while 7 arrows pre-warm", disp == -2 && !frames && arrows_kept() == 7 && !arrows_active());
  step(1, 1, 0, 0, 0, "0 m", "Recalc"); run(2400);
  check("dist 1 km: transient 0 m straight on while hidden stays hidden", disp == -2 && !frames && !arrows_active());
  step(3, 1, 4, 2, 1000, "1.0 km", "Near"); run(200);
  check("dist 1 km: shows immediately at 1000 m", disp == 1004 && !strcmp(disp_dist, "1.0 km") && arrows_active() == 2);
  step(3, 1, 4, 2, 1050, "1.1 km", "Jitter"); run(4000);
  check("dist 1 km: stays visible at 1050 m (hysteresis)", disp == 1004 && clears == 0);
  step(3, 1, 4, 2, 5000, "5.0 km", "NextFar"); run(2000);
  check("dist 1 km: waits grace period at 5 km", disp == 1004 && clears == 0);
  run(1600);
  check("dist 1 km: clears after grace at 5 km, keeps 7 stored arrows", disp == -2 && clears == 1 && arrows_kept() == 7 && !arrows_active());
  step(2, 1, 12, 6, 900, "900 m", "TurnL"); run(200);
  check("dist 1 km: reappears immediately at 900 m", disp == 1012 && !strcmp(disp_dist, "900 m"));

  fresh(1); in.phone = 1; run(20000); in.dist_limit = 500;
  step(3, 1, 4, 2, 800, "800 m", "Mid"); run(1000);
  check("dist 500 m: hidden at 800 m", disp == -2 && !frames);
  step(3, 1, 4, 2, 500, "500 m", "In500"); run(200);
  check("dist 500 m: shows at 500 m", disp == 1004 && !strcmp(disp_dist, "500 m"));
  step(3, 1, 4, 2, 550, "550 m", "Jit500"); run(4000);
  check("dist 500 m: stays at 550 m (hysteresis)", disp == 1004 && clears == 0);
  step(3, 1, 4, 2, 1500, "1.5 km", "Far500"); run(3600);
  check("dist 500 m: clears after grace at 1.5 km", disp == -2 && clears == 1 && arrows_kept() == 7);

  fresh(1); in.phone = 1; run(20000);
  step(3, 1, 4, 2, 300, "300 m", "Active"); run(200);
  check("never: starts active before switching", disp == 1004 && arrows_active() == 2);
  in.dist_limit = -1; run(200);
  check("never: clears immediately mid-route without grace wait", disp == -2 && clears == 1 && !arrows_active());
  fresh(1); in.phone = 1; in.ahead = 0; in.dist_limit = -1;
  step(3, 1, 4, 2, 100, "100 m", "Muted"); run(5000);
  check("never: route under never never displays or draws", disp == -2 && !frames && !draws && !arrows_active());

  fresh(1); in.phone = 1; run(20000); step(3, 1, 4, 2, 300, "300 m", "A"); run(1000); deny = 1; run(60000); deny = 0; check("DIMManager takes no orders for a while: what is stored goes on", disp == 1004 && now - disp_at <= 31000);
  arrows_drop(&OUT); check("the end: all gone", !used() && disp == -2 && !arrows_active());
  printf("%d ok, %d failed\n", good, bad);
  return bad != 0;
}
