/* round.h - a roundabout drawn with its exit at the real angle, so every exit looks different and the ring turns the
 * right way. Used for the live map (strip.c) and the driver-display card (dim.c). Pure integer work, no unit calls. */
#pragma once

/* The exit bearing, in degrees clockwise from straight ahead: 0 ahead, 90 to the right, 180 back, 270 to the left.
 * cw: the ring turns clockwise, as where one drives on the left. angle: the phone's exit angle, 1 to 360.
 * -1 when the angle is not known. */
int round_bearing(int cw, int angle);

/* Draws a roundabout into a side x side map, one byte a point, 0 to 255 of the ink covered:
 * the ring, the way in from the bottom, and the exit road with an arrowhead at `bearing` (as round_bearing gives it).
 * -1: where the exit lies is not known, so the ring and the way in alone: no arrow rather than a wrong one. */
void round_icon(unsigned char *to, int side, int cw, int bearing);
/* the same for a turn: up from the bottom, and from the middle on at `bearing` */
void turn_icon(unsigned char *to, int side, int bearing);
/* a junction: into `road` the way in and its arms, bit i one that leaves at i * 45 degrees clockwise from straight ahead, and into `to` the way through it, out at arm `out` */
void junction_icon(unsigned char *to, unsigned char *road, int side, int arms, int out);
