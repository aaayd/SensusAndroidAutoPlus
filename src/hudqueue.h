/* hudqueue.h - see hudqueue.c. All on the thread of hud.c, but hudq_shown */
#pragma once
int hudq_open(void);                                   /* 0: DIMManager's queue is not there, or another one. A call that an earlier run left behind is ended; that takes two seconds */
void hudq_kind(int kind);                              /* before the first hudq_round: the head-up display, as the car says: 2, 4 or 5 */
int hudq_left(void);                                   /* 1: an earlier run ended without a word, while something of ours was shown */
int hudq_round(const hud_turn *t, int metres, int seconds, u32 now);            /* metres -2: no route, only the words in `line`. Five times a second. 1: it is on the displays, 0: not (yet), -1: DIMManager takes no calls, and nothing more is to be done */
typedef struct { u32 id; int at, until; char row[2][52]; } hud_screen;      /* words of a song for the place of the arrow: a number of its own, not 0, from when to when, in ms of the song, and the one or two rows */
void hudq_screens(const hud_screen *all, int n, int place, const wchar_t *beside);      /* before each hudq_round with metres -2; all: 0 none. They are kept by the caller. While one is there, `beside` (128 signs) is in the line for words, and not `line` */
int hudq_ours(void);                                   /* 1: a picture of ours was put into DIMManager in this run */
int hudq_shown(void);
void hudq_tour(int what);                              /* for the pictures of the tour: 0 none, 1 the test picture, 2 to 4 ours, with the traffic flowing, slow, very slow */
