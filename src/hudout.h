/* hudout.h - what hudout.c (what is to be shown) and hudcar.c (the car: its DIMManager.exe, the queue into it, the requests) share. */
#pragma once
#include "unit.h"

/* ---- the car, looked at only ---- */
enum { HUD_CAR_OK = 0, HUD_CAR_NO_DISPLAY = 1, HUD_CAR_NOT_RUNNING = 2, HUD_CAR_OTHER_BUILD = 3, HUD_CAR_NO_QUEUE = 4 };
typedef struct { int hud, dim, build; u32 stamp, code_sum; } hud_car;      /* the car's numbers for its head-up display (2, 4 and 5 are ones) and its driver display (1: 8 inches, 2: 12.3); which DIMManager: 0 an IHU 3.2's, 1 an IHU 3.0's; its file's date and sum, for the log */
int hudcar_check(hud_car *c);                          /* one of HUD_CAR_...; with HUD_CAR_OK the queue is open. Changes nothing in the car */

/* ---- the queue into DIMManager ---- */
enum { Q_NOTHING = 0, Q_OK = 1, Q_BUSY = 3, Q_NOT_TAKEN = 4, Q_NO_LOCK = 5, Q_NOT_THERE = 6, Q_BAD_LENGTH = 7 };
typedef struct { int total, forced; u32 last; } q_trace;      /* ms from the write until the queue was free again; 1: DIMManager was let go without having said that it was done; the state word at the end */
int hudq_open(void);                                   /* 1: the queue, its lock and both events are DIMManager's own, and open. Writes nothing */
void hudq_close(void);
int hudq_peek(u32 *four);                              /* bytes written, bytes read, the state, the request's first word: as they are now, without the lock; changes nothing */
int hudq_left_behind(void);                            /* 1: somebody's request had been done and never let go, and DIMManager has been let go now */
int hudq_send(const u32 *words, u32 n, q_trace *t);    /* one request; Q_OK: DIMManager took it */
const char *hudq_word(int outcome);

/* ---- the requests, as words ---- */
#define HUD_DRAW_WORDS 363u
#define HUD_MOST_WORDS (6u + 6u * 16u + 16u * 92u + 5u)
enum { HUDOUT_LANES = 8 };                                /* more than the car's own HMI gives a place to are not shown */
typedef struct {                                       /* a sign in the car's numbers; all 0: there is none, only words */
  u32 arrow;                                           /* 1: there is a sign */
  u32 symbol, route, keep_left, direction, link, plot; /* words 70, 72, 74, 76, 77 and 78 of the request to draw it */
  u32 lanes;                                           /* how many lanes are drawn beside it, 0: none */
  u8 open[HUDOUT_LANES], take[HUDOUT_LANES], best[HUDOUT_LANES];/* of each lane the arrows on it, the one to follow, and whether it is one to be in */
} hud_arrow;
/* "draw this sign and keep it under this number"; says which pictures of lanes it asked for, 0: none. lanes_up 0: the lanes are for the driver
 * display alone, and the head-up display keeps its line of words; 1: there too, where they take the place of that line */
u32 hudq_draw(u32 *out, const hud_arrow *a, u32 route, const hud_car *c, int lanes_up, int *dim_lanes, int *hud_lanes);
/* "show this": the driver display's three lines and the head-up display's one, in UTF-8; with arrow the sign kept under the number, and its lanes */
u32 hudq_show(u32 *out, u32 route, int arrow, int dim_lanes, int hud_lanes, const char *label, const char *distance, const char *road, const char *line);
u32 hudq_away(u32 *out);                               /* "show nothing of the route" */
u32 hudq_forget(u32 *out, u32 route);                  /* "forget the signs of every route up to this number" */
