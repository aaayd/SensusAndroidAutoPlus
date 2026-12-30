/* hudqueue.h - see hudqueue.c. All on the thread of hud.c, but hudq_shown */
#pragma once
int hudq_open(void);                                   /* 0: DIMManager's queue is not there, or another one */
int hudq_round(const hud_turn *t, int metres, int seconds, u32 now);            /* metres -2: no route, only the words in `line`. Five times a second. 1: it is on the displays, 0: not (yet), -1: DIMManager takes no calls, and nothing more is to be done */
int hudq_ours(void);                                   /* 1: a picture of ours was put into DIMManager in this run */
int hudq_shown(void);
void hudq_tour(int what);                              /* for the pictures of the tour: 0 none, 1 the test picture, 2 to 4 ours, with the traffic flowing, slow, very slow */
