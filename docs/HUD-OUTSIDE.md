# The head-up display, asked from outside

There are two ways to the windscreen's head-up display and to the driver display's own place for the turns of the car's navigation.
Both are switched on by **Settings > Driver display > Head-up display** (`hud_guidance = 1`), and the button that appears beside the
switch says which one is used:

- **Helper** (`hud_way = 0`, as it comes): a library of ours inside the car's `DIMManager.exe`, see [DETAILS.md](DETAILS.md#the-head-up-display)
  (`src/hud.c`, `hud/helper.c`). Nothing of it is changed by what is described here.
- **Queue** (`hud_way = 1`): this document. DIMManager is asked from outside, over the queue by which the car's own HMI asks it, as
  [sensus-hud-research](https://github.com/elliotnash/sensus-hud-research) found. No code is put into the car's program
  (`src/hudout.c`, `src/hudcar.c`).

Never both: each asks the two settings before it does anything, a change takes effect at once, and the one that is left takes its
turn away by itself. The way from outside also waits while the helper of this run still has something on the displays. Their marks
(`hud.try` and `hudout.try`), their log lines (`[hud]` and `[hudout]`) and their names in the code are apart. Both ways take the same two DIMManagers, see
"When the car is left alone".

## Where the turn comes from

Nothing is read off the map. Android Auto has a channel of its own for navigation, and `core/aa.c` (`on_navigation`) reads it: whether
the phone guides, the kind of the next turn and its side, the road, the distance, the lanes, and for a roundabout the number and the
angle of the exit. `src/session.c` keeps that (`ui_state`), and `src/hudout.c` turns it into the car's numbers.

| The phone says | The car draws |
|---|---|
| straight on, slight / normal / sharp left and right | its arrow for it (symbol 1, direction 0 to 7) |
| U-turn | its U-turn (symbol 2) |
| fork left, right | its fork (symbol 4) |
| roundabout with the exit's angle | its ring with the way out at one of twelve places (symbol 16) |
| roundabout without an angle (Waze), merge, anything not named | no sign: the words alone. A wrong arrow is worse than none |
| ferry, destination | its ferry (256), its flag (64) |
| lanes | the car's lane arrows, on the driver display; see `hud_lanes` below |

The words: the driver display writes the distance and the road as one line beside its sign, and "Roundabout, exit 2" or "Merge" above
it. The head-up display has one line, which gets the distance and the road. A line holds about 18 letters before the car ends it in
dots, so a longer road is shown in parts of whole words, 2.5 s each, with the distance in front of each.

When the phone stops guiding for a moment, as it does many times in a drive, the turn stays for three seconds, and for up to
fifteen when the phone says that it guides again before it names the turn (as pull request 50 has it).

## When a turn is shown

Shown all the time, the car's line for the turn lies over the lower part of the live map for the whole drive. So a turn is shown
only when it is near: **10 seconds** before it as it comes. The phone sends no sign of its own for when a turn is to be shown,
only the metres and the seconds to it, once a second. The turn is shown when the phone's seconds are down to the setting, or the metres down to what a car covers in that time at 50 km/h (140 m for 10 s), whichever comes
first: on a fast road the seconds say it first, in town and in a queue the metres, where the phone still said 10 to 13 s at 20 m
from a turn. The button beside the switch steps through 10, 20, 30 and 60 seconds and "Always" (`hud_seconds`, 0 for always).

- Until then nothing of ours is on either display. The sign is drawn as soon as the phone names the turn and kept, so that it is
  there at once when its time comes.
- What is shown stays until its turn is passed, also when the phone's seconds go up again while the car waits at a light (up to
  twice the setting and ten more, or the metres of that).
- No distance at all, as at the start of a route: shown, as the phone shows it.
- With the live map on, the phone is told that the car's line covers its lower 132 rows, so it keeps the car's place above them
  (from pull request 50; at the next connection, not with a map of a size of one's own).

What a drive showed besides (see below), and what is done about it:

- When the phone has found another way it names "the start of a route" for a second or two, with a distance of 0 that its own
  screen does not show. The turn before stays for that moment, no arrow straight on is drawn for it, and a 0 is never written.
- Inside a roundabout the phone names its exit without an angle. The ring that stands, stays.
- The car's word that a sign is drawn also comes when Android Auto+ itself gives the driver display a picture (`src/dim.c`, at every
  turn): 21 ms after a sign was asked for, when drawing takes 0.2 s at least. The sign is then asked for too soon, which the car
  leaves out, and the true word can be hidden by the next request of somebody. So a new sign is asked for again every 0.4 s in its
  first 2.4 s.

## What was seen in a car

A 2021 V60, IHU 3.2 (DIMManager of 2021-07-15), head-up display of kind 5, 12.3-inch driver display.

Standing, with a test program that does nothing but send these requests and ask the driver what is to be seen (HUDTest, three
rounds, 863 requests, all taken, each handed over in 6 to 23 ms; it is not in this repository):

- all the signs of the table above, the twelve exits of the ring each at its place;
- after "draw this sign" the car puts a request of one word, `00008000`, through the queue when the sign is drawn: after 0.26 to
  1.7 s, 0.64 s as a rule, and no later with the processor kept busy. A sign that is shown then is there;
- a sign that is asked for before it is drawn is not shown, and what stood before stays. So a change of signs has no gap;
- asking again for what is shown, with other words, does not flicker, also four times a second;
- lanes with the pictures of this car's displays (kinds 6 and 9): on both displays; the head-up display then shows no words;
- ß ä ö ü é ñ å are written right. ø and the Turkish letters were not seen: the test's line was cut before them;
- the same word `00008000` also follows a request of somebody else that comes once a minute. So `hudout.c` asks for the sign again
  whenever the word comes, whenever the words change, and every three seconds.

Driving, with this code in a build of Android Auto+ 3.6.0, Google Maps guiding, the phone reconnected three times on purpose:
24 signs in four routes, every request taken, the slowest in 72 ms, no error. The driver called it "mostly smooth". That drive
showed the turn all the time; what it brought up is in "When a turn is shown" above.

**Not tried in a car:** what was changed after that drive (showing a turn only when it is near, asking again for a new sign, the
start of a route, the ring inside a roundabout, the covered rows of the live map), which has run in the emulator only; this code
on top of 3.8; the change from one way to the other. **Not tried by anybody:** the car's own navigation guiding at the same time,
which uses the same places; lanes other than three; an 8-inch driver display; head-up displays of kinds 2 and 4; right-hand
drive; **an IHU 3.0: its DIMManager is taken, as the helper's way takes it, but no request has ever been sent to one from outside**,
and the requests were read from an IHU 3.2's; a 3.2 whose DIMManager file is another than the one above.

## When the car is left alone

- Nothing is sent unless DIMManager is one of the two builds that the helper's way knows, an IHU 3.2's (2021-07-15) and an IHU
  3.0's (2019-09-04). They are told apart as [pull request 56](https://github.com/aaayd/SensusAndroidAutoPlus/pull/56) does it:
  three words are read out of DIMManager's memory from outside (its service object at the build's fixed place, the window of that
  at +0x30, and the table of functions the window begins with: `165244` and `96864` for the 3.2, `160A4C` and `9395C` for the
  3.0). It is opened only to ask and to read; if nothing can be read so, it is opened as the helper's way opens it. At the car's
  start it is looked at three times, ten seconds apart, before it is given up as unknown. Nothing is written into it.
- The file DIMManager was started from is read for the log alone: its date, and whether its code is that of the one build this
  was tried with in a car (header date `60f0631f`, CRC-32 of the code `6b0dacab`). So a report from another car says what it was.
- Which queue is DIMManager's is never taken for granted. The unit keeps a list of the programs that take calls
  (`UI_FUNCDB_SHAREDINFO_MEMORY`, which `src/wheel.c` already reads for the voice button), and a program's place in it is the
  number of its queue. DIMManager must be in that list, at the number its build was asked over in a car: 14 for the IHU 3.2's,
  13 for the IHU 3.0's. The 13 is the report of [pull request 61](https://github.com/aaayd/SensusAndroidAutoPlus/pull/61) from a
  car with an IHU 3.0, where queue 14 belongs to a program for vehicle data, and a request written there made the unit say
  "Failed to send vehicle data" and start again. The number is also the upper half of each request's first word. Not in the
  list, no list, or another number: nothing is sent, and the log says what the list has.
- The queue must be the car's own, with the sizes it has, and is written only with its lock held and nobody else's request in it.
- The queue's lock is always given back, also when its last owner ended while holding it.
- DIMManager is always let go after a request. A request that somebody left behind done and not let go (a program that ended in
  those milliseconds) is let go at the start, after two seconds: else the driver display stands still until the unit restarts.
- Three requests one after the other that are not taken: nothing more, until the setting is switched off and on.
- A run that ends within a minute of its first request, whatever ended it, leaves a mark (`data\hudout.try`): the next runs send
  nothing until the setting is switched off and on. The page says so below the switch.
- A turn left on the displays by a run that ended without the unit is taken away by the next run (`data\hudout.shown`).
- When the phone stops guiding, the app closes or the phone is unplugged, the turn is taken away and the signs are forgotten.

## In settings.txt

| Line | |
|---|---|
| `hud_guidance = 1` | the switch on the page, for both ways |
| `hud_way = 1` | from outside, as described here; 0, as it comes: the helper. The button beside the switch |
| `hud_seconds = 10` | how many seconds before a turn it is shown, 0 to 120; 0: all the time. The second button beside the switch |
| `hud_lanes = 1` | the lanes on the head-up display too, as with the car's own navigation. They take the place of its line of words there, so the distance is no longer to be read on the windscreen. 0 as it comes: the lanes are on the driver display alone |
| `hud_text_parts = 0` | a road that is too long is not shown in parts: the car ends it in dots |

## The log

Every line begins with `[hudout]`: what the car is (`the car says head-up display 5, driver display 2`, `the car's DIMManager is the
known one`), each sign with its numbers and after how many ms the car said that it was drawn, every request that was not taken or
took more than 100 ms, requests of others that were seen in the queue, and at the end of each guidance how many signs and requests
there were and the slowest one.

No road, no name of a place and nothing else of the route is written into it.

## Tests

`python tests/emulate.py 160` plays a route as it was driven through the app in the project's emulator, with a stand-in for
DIMManager's end of the queue (`class Fdb` in `tests/emulate.py`, after the idea of pull request 50) that does what the car was seen to
do: it draws a sign in 0.6 s and says its word then, leaves out a request for a sign that is not drawn, and counts a sign that is
forgotten while it is shown. 161: all the time, the pauses, a request left behind, a DIMManager that takes none, the setting on
the page. 162: a car without a head-up display, and another build of DIMManager. 163: both ways in one run, the helper's as it
comes, then from outside and back, and never both at it. 164: an IHU 3.0's DIMManager is taken, and one whose memory is read
only when it is opened as the helper's way opens it. 165: an IHU 3.0 with DIMManager at 13 and another program's queue at 14,
which stays as it was, and an IHU 3.2 whose list has DIMManager elsewhere. 166: DIMManager not in the list, and no list. `tests/run.py` runs them with the others, `tests/page.py` has the buttons,
and `tests/core_test.py` what the phone says about the distance.

## Files

`src/hudout.c` what is shown and when; `src/hudcar.c` the car: the check, the queue, the requests; `src/hudwire.h` two requests as
they were captured in a car, which the others are made from; `src/hudout.h`.

## Whose work this builds on

- The queue into DIMManager, its lock and events, and the layout of the requests: [sensus-hud-research](https://github.com/elliotnash/sensus-hud-research)
  (elliotnash, MIT), where they were found and first driven with. `src/hudwire.h` is two of its captured requests.
- The car's numbers for the signs, the twelve places of a roundabout's exit, the reading of the phone's lanes and where the lanes
  go for each kind of display: Android Auto+ 3.8.0 (aaayd), `src/hud.c` and `hud/helper.c`.
- [Pull request 50](https://github.com/aaayd/SensusAndroidAutoPlus/pull/50) (donaldchi), which first put the queue's way into this
  app: showing a long road in parts with the distance in front, holding the turn over the phone's pauses (3 s, and 15 s when it
  says that it guides again), the mark for a turn left on the displays, giving up after three requests that are not taken, telling
  the phone about the covered rows of the live map, and a stand-in for DIMManager in the emulator. Its review by samazak: letting
  go a request that somebody left behind, and checking DIMManager's build before anything is sent.
- [Pull request 56](https://github.com/aaayd/SensusAndroidAutoPlus/pull/56) (elliotnash), the other way made to start: how the
  two builds of DIMManager are told apart from outside is taken from it, so that both ways take the same cars. Nothing here
  touches what it changes but three lines of `src/hud.c` that ask the settings.
- [Pull request 61](https://github.com/aaayd/SensusAndroidAutoPlus/pull/61) (SchMic2333834): that DIMManager's queue is not 14
  in every unit, and that it is 13 in an IHU 3.0. Because of it the queue's number is looked up before anything is sent.
