/* hudmem.h - see hudmem.c. All on the head-up display's thread. */
#pragma once
#include "unit.h"
typedef struct { u32 at, size, w, h, kind; } hud_place;       /* the file of a picture in DIMManager's memory; kind: depth * 256 + colour type */
int hudm_open(void);                                   /* 1: this DIMManager is the one that is known, and can be read. 0: not, or not yet */
int hudm_never(void);                                  /* 1: it is another one, or it cannot be read, and that stays so in this run */
int hudm_drawn(u32 number, hud_place *hud);            /* 1: the pictures of this number are there, and which is the head-up display's; 0: not yet; -1: it cannot be said */
int hudm_lay(u32 number, const hud_place *hud, const u8 *file, u32 size);      /* 1: ours is in its place. Only while nobody can call DIMManager, and before the number is shown */
