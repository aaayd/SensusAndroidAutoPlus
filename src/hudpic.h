/* hudpic.h - see hudpic.c. Nothing of the car or of Windows is in it, so that it runs on a PC as well. */
#pragma once
#include "png.h"
/* a PNG file of w x h into out; px has room for w * h points. Its size, 0: it cannot be made small enough for cap */
/* Our arrow, and under it a bar of how far it still is. kind: 1 a turn, 16 a roundabout; bearing: clockwise from straight on; parts: of 8 of the bar, -1: no
 * bar; traffic: 0 it flows, or nothing is known, 1 slow, 2 very slow: in another colour each. map has room for w * h bytes */
u32 hud_arrow_picture(u8 *out, u32 cap, u32 *px, u8 *map, int w, int h, int kind, int cw, int bearing, int parts, int traffic, int arms);      /* map: twice w x h. arms: of the junction, as in round.h, 0: not known, and only the arrow is drawn */
u32 hud_test_picture(u8 *out, u32 cap, u32 *px, int w, int h);
