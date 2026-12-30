/* wire.h - the piece of memory that the app (src/hud.c) and its helper in the car's DIMManager.exe (hud/helper.c) share. */
#pragma once
#include <ihu/ihu.h>
#include "util.h"

#define HUD_HELPER 3                                   /* raised with every change of the helper or of this file: a helper stays in DIMManager until the unit restarts, and another one is not put beside it */
#define HUD_SHARE L"AAProdigy_hud"
enum { HUD_MAGIC = 0x48554431, HUD_SHARE_SIZE = 4096, HUD_LANES = 12, HUD_PICTURE_MOST = 0xC000 };

/* the helper's state */
enum { HUD_NONE, HUD_LOOKING, HUD_READY, HUD_REFUSED, HUD_FAULT };
/* why it refused */
enum { WHY_NOTHING, WHY_PROGRAM, WHY_CODE, WHY_IMPORTS, WHY_NO_NET, WHY_OBJECTS, WHY_LOST };

/* What is to be seen. `turn` is another number whenever the picture is another one; the words may change under the same number. */
typedef struct {
  u32 active, turn;
  int arrow;                                           /* 0: no picture, only the words */
  int symbol, direction, keep_left, link, plot, route; /* the car's own numbers for a sign, see hud_sign in src/hud.c */
  int lanes, lanes_left;                               /* how many; 1: a turn back among them goes to the right, where one drives on the left */
  u8 open[HUD_LANES], take[HUD_LANES], best[HUD_LANES];/* of each lane the arrows on it, the one to follow, and whether it is one to be in */
  wchar_t label[32], far[32], road[64], line[128];     /* the first three for the driver display, the last for the head-up display */
} hud_turn;

typedef struct {
  u32 magic, helper;                                   /* these two stay where they are in every version */
  /* the helper's */
  volatile u32 beat, state, why, hud, dim, fault, fault_at, areas, pictures, shown;     /* shown: 1 words, 2 the picture too */
  /* the app's */
  volatile u32 app_beat, seq;                          /* seq is odd while `turn` is being written */
  hud_turn turn;
  /* the helper's: of the car's own pictures on the head-up display, the arrow and the lanes, how large the file is, its size in points and its depth * 256 + colour type */
  volatile u32 place[2][4];
  volatile u32 put;                                    /* what became of our picture: HUD_PUT_... */
  volatile u32 step;                                   /* how far the helper has come: HUD_STEP_... */
} hud_share;
/* A picture of ours for the place of the car's arrow on the head-up display. Memory of its own, so that the other stays as it is for a helper of an earlier version */
#define HUD_PICTURE_SHARE L"AAProdigy_hud_picture"
enum { HUD_PUT_NONE, HUD_PUT_THERE, HUD_PUT_LARGE, HUD_PUT_OTHER_SIZE, HUD_PUT_LOST };      /* it is in place; its file is larger than the car's; the car's has other measures; the car did not keep it */
typedef struct {
  volatile u32 seq;                                    /* odd while the rest is being written */
  u32 w, h, size;                                      /* size 0: none, the car's arrow is to be there */
  u8 file[HUD_PICTURE_MOST];
} hud_picture;
/* How far the helper came, in its own data: the app looks for it from outside if nothing is heard. In a car (3.8.3, an IHU 3.2) DIMManager was said to
 * have loaded it, and not a single sign of it came. And an event of this name, made by its entry: whether that was called can be seen without its data */
#define HUD_ENTERED L"AAProdigy_hud_entered_3"
enum { HUD_STEP_NONE, HUD_STEP_ENTERED, HUD_STEP_THREAD_MADE, HUD_STEP_THREAD_RUNS, HUD_STEP_STAYS, HUD_STEP_MEMORY, HUD_STEP_OURS, HUD_STEP_NET, HUD_STEP_KNOWN, HUD_STEP_ROUND };
enum { HUD_TRACE_A = 0x54445548, HUD_TRACE_B = 0x45434152 };
typedef struct { volatile u32 a, b, helper, calls, reason, step, error, magic; } hud_trace;      /* calls: of the entry, for whatever reason; magic: what was found in the shared memory */
typedef char hud_share_fits[sizeof(hud_share) <= HUD_SHARE_SIZE ? 1 : -1];
