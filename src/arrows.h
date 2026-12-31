/* arrows.h - which arrow the head-up display shows and when it is drawn, apart from how DIMManager.exe is spoken to (hudq.c).
 * What is known of DIMManager.exe (read, not documented): it keeps 20 pictures, each under a route and a crossing number.
 *  - a picture is drawn by a slow thread; a frame that names one not drawn yet is dropped whole, and nobody is told;
 *  - a frame that is shown frees the pictures with the same or a lower route AND a lower crossing number;
 *  - "delete route" frees every picture with the same or a lower route number;
 *  - with all 20 taken a new picture is dropped, and nobody is told.
 * So the seven common arrows lie under high route numbers with crossing 1, where nothing of a route frees them. */
#pragma once
#define ARROWS 7
#define ARROW_STORE       0xF0000u                      /* the first route number of the stored arrows, each drawing has the next */
#define ARROW_ROOM        18                            /* of the 20 pictures, so many are ours at most */
#define ARROW_REFRESH     30000u                        /* what is shown is sent again after this time without a change */
#define ARROW_SETTLE_GAP  1000u                         /* resend spacing after switching to a freshly drawn picture */
#define ARROW_SETTLE_MAX  3                             /* up to 3 resends over ~3 s after switching to a freshly drawn picture, then quiet */
#define ARROW_HOLD        2000u                         /* "0 m, straight on" of a new route or a recalculated one: not shown unless it stays for so long */
#define ARROW_NO_DIST     400u                          /* a new step whose distance has not come yet */
#define ARROW_GRACE       3000u                         /* the route has ended, unless it goes on within this */
#define ARROW_RETRY       400u
#define ARROW_TEXT        6000u                         /* no picture for so long: the words alone, rather than those of the last turn */
#define ARROW_HYST        100                           /* m: release hysteresis above dist_limit so GPS jitter does not flicker */

typedef struct { unsigned sym, rdir, cdir, cdsp, kl; char lanes[64]; } arrow_look;
typedef struct {                                        /* each: 1 if DIMManager took it over */
  int (*draw)(const arrow_look *l, unsigned route, unsigned cross);
  int (*show)(const char *dist, const char *road, unsigned route, unsigned cross);
  int (*words)(const char *dist, const char *road, unsigned route);
  int (*clear)(void);
  int (*forget)(unsigned route);
  void (*say)(int detail, const char *line);
} arrow_out;
typedef struct {
  unsigned now, wait;                                   /* wait: how long after asking for it a picture is taken to be drawn */
  int ahead, phone, guiding, has_arrow;                 /* phone: one is connected; has_arrow: 0 for ferry/unknown -> words only */
  int sign, side, angle, dist_m, straight, style;       /* straight: the sign is "straight on". style: another number when the words are written another way */
  int dist_limit;                                       /* 0: always show; >0: only when dist_m <= dist_limit (hysteresis +ARROW_HYST); <0: never show */
  arrow_look look;
  const char *dist, *road;
} arrow_in;

void arrows_tick(const arrow_out *o, const arrow_in *in);
void arrows_drop(const arrow_out *o);                   /* nothing shown and nothing kept any more */
int arrows_active(void);                                /* 0 no route, 1 words only, 2 with an arrow */
int arrows_kept(void);                                  /* stored arrows that are ready */
int arrows_drawing(void);                               /* 1 if a background stored-arrow draw is in flight */
int arrows_nearest(const arrow_look *l);                /* the stored arrow for it, or the closest one */
