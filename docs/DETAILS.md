# Android Auto+ in detail

## The IHU 3.0 and 3.1
The 3.2 decodes the phone's video with `libomxr_core.dll` and the app draws the pictures itself. The 3.0 does not have that library. There the app joins two parts
of the unit itself, its H.264 decoder filter and its video renderer, and the renderer draws on the unit's video plane, under the app's window, which is left
see-through there (`src/graph30.c`). The phone is asked for 1280x720 at 30 and uses the middle 640 columns, shown as 748x840.

**Seen in a car (one S90 of 2018 with an IHU 3.0, by cable, December 2026), with this code on top of 1.2.1-beta:** the picture sharp and in full screen, the
finger where the picture is, music, back to the tile and to full screen again, a phone that was plugged in before the app was there, and
the [live map](#the-driver-display) on the driver display at the same time, also with the app closed to its tile. The app was a media app there (`Category = 1`, as in every build from 2.4.0-beta on), and so
in the car's media place. The longest look at the log was three minutes with a phone: 4849 pictures came and 4848 were drawn.
The small view does not show Android Auto on a 3.0 yet, but the page: the unit's video plane has only been tried in full screen. `portrait`, `fps` and `resolution` do
nothing there, so Resolution and FPS are not on its settings page. How even the pictures are, and how long a finger waits for its answer, is in the log under `[pace]`. While a car was driven, five to seven pictures stood inside the decoder all the time, 200 to 330 ms, as the renderer takes one in the same 33 ms in which the phone makes one. So a decoded picture is passed over now and then, one in eight at most and never the newest, until no more than one waits. What a 3.1 has inside is not known.

The app does without the leave that the car's own program asks the car for before it decodes. Instead it opens nothing while the display says that a picture of the
car's is up, while the car's decoder is at work, or after a program has ended with the decoder open. If the filters do not join, everything is let go, it is tried
again, three times at most, and then the page says so. While the car has something else on the screen (the camera, the parking sensors) they are gone, and they are made anew before the picture comes back.

**The reversing camera on an IHU 3.0.** The car tells its own Android Auto when something covers the screen: in one car, 0 came each time R was chosen, and the display changed for the
camera 0.5 to 0.7 seconds later. The app reads that word along, as it does for the [voice button](#the-voice-button), and takes its picture away at once. When the camera has gone, seen
by the display's mode, the picture comes back. The mode is still watched by itself, for a word that does not come. A word that is not followed by a change of the display holds for five
seconds at most. In the log: `[graph] the car says 0`, then `the display went to mode 6` with the time between them.

**Tested on a PC:** `tests/graph30.py` runs `graph30.c` against stand-ins for the filters and the display, and stories 101 to 114 of `tests/emulate.py` the whole app
on a 3.0. The stand-ins do what was read out of the unit's files; a car may do something else.

`src/vdp.c` is a second way for the 3.0, straight to its second processor through the drivers `VDP1:` and `CPM1:`, tested on a PC only (`tests/vdp_same.py`). It
is used only with `decoder_30 = 1` in the [settings](#settings-from-a-stick), never by itself.

Only one program at a time can use the 3.0's decoder. While Android Auto+ shows the phone, the car cannot play a film from a stick, and the other way round.

**If you try it:** Homebrew offers the app for the 3.0, 3.1 and 3.2. Parked, with the engine on. Send the [log](#logs) in an [issue](https://github.com/aaayd/SensusAndroidAutoPlus/issues), whether it works or not: the
lines with `[graph]` and `[video]` tell what the unit's filters and its display said. If the unit restarts while the decoder starts, the app leaves it alone the next time and says so.

## Wi-Fi: once, on the phone
Open Android Auto's settings, tap *Version* ten times and accept the developer mode. After that the menu at the top right has *Start head unit server*.

If the phone takes the connection but does not answer, stop its head unit server in the same menu and start it again.

**The network.** The car and the phone have to share one Wi-Fi network. The simplest way is to make a hotspot on the phone and join the car to it (the car's *Wi-Fi* settings); the phone is then the network's gateway, and the app looks for the head unit server there. The unit reaches that gateway through its connectivity module, so its own gateway in `GetAdaptersInfo` is the module, not the phone. When the module is in the way the app finds the phone by itself — it is the unit's second hop to the internet, so a short traceroute (an echo towards 8.8.8.8 that ends at the second hop) names it, and failing that it tries, one in each round of a few seconds, the addresses an Android hotspot hands out (`192.168.43.1`, then `.44.1`, `.45.1`). You should not need to set anything; but if your phone cannot be found this way, put its address in `phone_address` (see [below](#settings-from-a-stick)), which you can read by joining the phone's hotspot with a laptop and looking at its gateway (`ip route`).

**The sound.** Over Wi-Fi the phone is asked for its music as AAC instead of plain samples, which is much smaller, and the app keeps 0.6 s of it in hand (0.2 s of speech), so that a short hold-up
makes no hole. The app decodes it itself (`core/aac.c`). A phone that does not send usable AAC is asked once more, for plain samples, and `wifi_aac` goes to 0 by itself. On the cable nothing has
changed. In the log, `[sound]` lines count the holes and say how long the decoding took.

## How the phone is found on the cable
On an IHU 3.1 or 3.2 the app looks for the phone while its page is still loading, and has it switch to Android Auto as soon as the page is there. Up to 3.8.3 it gave the car's own Android Auto four seconds to do that first; in the logs of
143 starts of one car it never did, as it does not hear of the phone while this app is open. A phone that the car's own Android Auto has already is reset once, and put on the driver's list again right away, as that app empties the list. An IHU 3.0 keeps
the waits it was tried with. In the log: `[usb] found before the page is up`, `[usb] try 1`, `the phone is an accessory now, after ... ms`. If the first try fails often in your car, please send that log.

## Beside the car's own Android Auto
While Android Auto+ is open, the car's own Android Auto is kept off the phone. To use that one again, close the app and plug the phone in anew.

**On an IHU 3.1 or 3.2** its auto-launch has to be off, because the unit closes this app when the car's own one comes to the screen.

**On an IHU 3.0** the same holds for the package that everyone gets. There is a build for the 3.0 only (`python build.py car <XX> 3.0`, see `app-3.0.conf`), which
comes with a small service (`service/service.c`) that the unit starts with the car, long before the tile is opened. It is a build of its own because a
service that crashes would take the unit down at every start, and it has run in one car only. The car's
own Android Auto begins when the USB driver tells it of a phone; the service hears that in its place, as the app does while it is open. So the car's own
one never has the phone, and it asks for the screen only once it has one: its auto-launch can stay on. A phone that it got first, because it was plugged
in while the car started, is reset once, which to the car's own Android Auto is a phone being unplugged. The phone then waits until you open
Android Auto+; the app does not open by itself.

Nothing of the car is changed and no program is ended. To have the car's own Android Auto back on a 3.0, set `from_car_start = 2`
([settings from a stick](#settings-from-a-stick)) or uninstall the app. On a 3.2 that build's service does nothing.

**Seen in one car:** with auto-launch left on, a phone that was in before the service began was reset once and then came to this app, without a restart of the unit.
If the car's own Android Auto comes to the screen all the same, turn its auto-launch off and send the [log](#logs) with `view-service.log`: it says what the service did.

## The voice button
Hold the voice button on the steering wheel for about a second, and the phone's assistant listens, as with the car's own Android Auto. A short press is
still the car's own voice control. This does not work in every car yet. In the log, `[wheel]` lines say whether the button was noticed, and `[aa]` lines after it
whether the phone listened.

## The driver display
The display in front of the driver shows the song with its cover, and while the phone guides (Google Maps, Waze), the next turn in the
cover's place: its sign as the picture, and the turn in words, the distance and the road as text ("Left, 350 m"). With `protocol = 7` in `settings.txt` (see below) the phone
also tells the lanes at a junction: they are drawn below the sign (in the live map: at the right of our card), those to take in white (easy to read up to about eight; not with `driver_display_map = 2`, whose map has that place).
The lanes are an experiment. At a roundabout the exit is told as well ("Roundabout, exit 2, 350 m"), if the phone says it. When the phone does not say which turn it is, there is no arrow.
In the settings file: `driver_display` 0 nothing, 1 the song, 2 the song and the turns (as it comes);
it changes at once.

The app hands four lines and a picture to the car through the call meant for that, `RequestSetNowPlayingInfo`. The car picks what to show by the source of the
sound, so with the radio on it probably shows the radio. An **8-inch driver display** shows the text only: there the car leaves out the picture of every app. An IHU 3.0 takes the lines but no picture. In the log, lines with `[dim]` say what was given, whether the car took it, and whose sound it was.

*Settings* has a page for each display. On that of the driver display, *Map* is the turns and the live map (`driver_display = 2`, `driver_display_map = 3`), and *Music* the song: below the map, with the map kept 96 points off the gauges at each side, or, with the map off, alone in the middle (`song_alone = 1`; the phone goes on drawing its map, which is painted over). The song is on light or dark as the theme is. With both off the display is the car's. How large the live map is and how roundabouts are drawn is under *Advanced*. On an IHU 3.1 or 3.2 it is on from the start, on a 3.0 off, where it warns first that the hardware is weak for it. What was saved before stays as it was. The still map below is only in the settings file.

**The still map** (`driver_display_map` 1 or 2): a small map from the phone takes the place of the cover, as a still every 2.5 seconds. 1: only while the phone does not guide, then the turn's sign is there as before. 2: also during a route, instead of the sign; the turn stays there in words. It is no moving map:
the car shrinks every picture there to 100 x 100 points and takes them one by one. Android Auto has a second, small screen for driver displays, and the app offers the phone that
screen with the next connection after it is switched on. Its pictures are decoded on the processor (FFmpeg's decoder, `src/clusterdec.c`), so the big picture's decoder is not touched; the phone is held to 2.5 a second,
or fewer on a slow unit. Off, the phone is not told of it and nothing of it runs. If the phone draws nothing there, the cover or the sign stays. `map_dpi` in the settings file (120 to 480, usually 240)
makes things on it larger or smaller. In the log: `[map]`.

**The live map** (*Settings, Driver display, Map*, `driver_display_map = 3`): **an experiment.** A 3.0 goes another way, see below. On a 3.2 it has run for minutes in a car, but once the head unit restarted a few seconds after it began, and whether the live map was the reason is not known. Switch it off if that happens to you; the still map does not use this way. For the 12.3-inch driver display. The phone's second picture is drawn as a moving
map, 640x480, on the plane that the unit's own navigation uses for that display (`src/plane.c`; how it is reached was read in the code of a 3.2). It is decoded on the processor
(FFmpeg's decoder with its ARM code, since 2.5.0; before, a plain one that needed five times the work in the emulator) and turned into colours sixteen points at a time (`src/convert.c`). The phone sends up to 30 a second; each is
answered as soon as it is decoded, and if several wait, only the newest is drawn, so that the map does not fall behind. Every five seconds the log says how many came and were shown and how long they took (`[map] last ...`). How many a second the unit manages in the car is not known yet. Anything unexpected (another kind of display, another size, other addresses) and the small still map is shown
instead, when no route runs. If the app ends while the live map is starting, it is left alone until the switch is turned off and on. What to know:
- The map has two buffers of its own, and while it is live the display reads those instead of the navigation's (two addresses in the display's registers). The navigation goes on drawing into its own, unseen, so the two no longer
  take turns as in 2.0.0. This way has run in a car (2.4.0-beta). It writes only after it has found the car's own addresses in those registers; if the car or another program changes them, it says so in the log (`[plane]`) or gives up. On an IHU 3.0 a map that moves took 40 to 50 ms to paint, nearly all of it in writing to the display's memory. There two threads paint it, points that differ by three steps of 256 or less from what is on the display are left.
- The addresses are put back when the map ends, by the crash handler if the program crashes, and at the next start if it was killed (`data\plane.own` is the note of it). Until then a killed app leaves its last picture there.
- **It only shows if you change the driver display application to Map** in the car. The app reads that choice every two seconds (`[car] the driver display is set to view ...`) and changes its hint in the settings if it is not 2. That 2 is the map was read from the order of the car's menu and is not proven, so nothing else hangs on it: the map goes on.
- If the unit says that its driver display is the 8-inch one (`[car] the driver display is of kind ...`: 1 is the 8-inch one, 2 the 12.3-inch one; the car's own program for that display takes its size from this number), the phone is not asked for a map at all, live or still, as that display shows no picture of an app. The number is read every two seconds and believed when it was 1 twice in a row; if it changes later, the map is asked for again. Any other number leaves all as it was. Not on an IHU 3.0: nothing of this is asked there.
- When the phone draws nothing, the live map is switched off or the phone is gone, the navigation's map is back at once.
- A picture counts as drawn when 2 % of it is lit, and the live map stays until less than 1 % is, so a dark map near that mark does not close and open it. If the car sets its own addresses again, the map takes the display once more; only more than ten times in a row, each within a minute of the last, end it for the connection. A unit that does not say its display's kind is waited for once, 3 s, not at every start of the map.

**The live map on an IHU 3.0** goes another way, and has been seen in a car. Before it had memory of its own, the navigation's map flickered in. If the display's registers do not hold the car's own addresses, nothing is written there: the map then shares the car's two buffers as before (`src/clusterout.c`), the log says so (`[cluster] the map shares ...`), and the unit's graphics library is kept once as `data\graphicslib.mem`, to find out why. The picture is decoded by FFmpeg's H.264 decoder (`src/clusterdec.c`), with its ARM code,
and drawn in memory of its own, as on a 3.2 (`src/plane.c`), by a thread that everything else goes before. Up to 3.0.0 that made about 12 pictures a second in the car, 53 to 91 ms each.
Since 3.1.0 the colours are worked out sixteen points at a time here too (`src/convert.c`), the phone has its answer as soon as a picture is decoded, and what is late is not drawn. How many a second that makes in the car is not known yet:
the log says it every five seconds (`[cluster] last ...`), and how often somebody else, such as the car's navigation, drew on the same surface (`[surface] the last 300 pictures ...`). The
phone is told which part the gauges cover. The app asks it for protocol version 4.3, the lowest from which on the phone leaves its large card with the next turn out
of the map when it is told so; sign, distance and street are drawn by the app instead, small, over the upper edge (`src/strip.c`), with the end of the route at its right on two lines: the time of day, "20:05", as large as the distance, and "5.7 km · 13 min" below it; a long street is cut short for it. Beside lanes, or a distance that needs the room, it is small and on one line, or as much of it as fits. With `hud_guidance = 1` a 3.2 writes its own "Next:" over the map from row 353 or so on (on a photograph), so the phone is told that at least 132 rows are covered below, whatever `live_map_edge_bottom` says; not with *Custom*. A street in Japanese is written with the letters of `letters-ja.bin` in the app's folder (kana and the kanji of Shift JIS, from Noto Sans JP; `tools/make-letters-ja.py`); a letter that neither has is a question mark. If the phone refuses 4.3, or with
`map_card = 1`, 1.6 is asked for and the phone draws its card. **A 3.1 and a 3.2 have the same look**: the same is asked of the phone, and `src/plane.c` lays our card, with the car's own arrows from the unit's file `DIMTbT.symb` where they can be read, into the
picture as it paints it. That was tried on a PC only. If the map cannot be shown, the log says why in lines with `[cluster]` and `[surface]`, and the rest goes on without it.
**Writing that our own letters lack** (Arabic, Hebrew, Thai, Chinese ...), in a street, a distance or a song on the live map, is drawn by the unit's own Qt in Volvo's font (`src/words.c`), on the page's thread, and laid in with the next
picture of the map. A unit that cannot do that shows question marks, and the log has a line with `[words]`. It was tried on a PC only, with a real Qt 5.1.

## Day and night in Google Maps
Choose **Settings → Theme → Auto** (`night = 0`) in Android Auto+. Leave the phone's Android Auto theme on automatic if it offers that choice.
**Light** and **Dark** override the car. These choices apply to the phone's picture. The Android Auto+ settings page itself stays dark.

The app checks the [live Sensus signal](https://github.com/aaayd/SensusAndroidAutoPlus/commit/1aa1eefaf265552aacd42a66f8fc667acb4510c7) every two seconds.
The first reading counts at once. After that it follows the car's switch to night or day, also in a tunnel, once the change has lasted 10 seconds, so a bridge does not switch the theme. The stored `GetNightMode` value can stay on day after dark.
It is used until the first live reading or if the live interface is absent. A temporary unknown reading then leaves the last live state in place.

To check a transition, look in the [log](#logs) for `[car] night (signal 2, stored 0), mode 0`. This means Sensus reported night while the stored value
still said day and **Auto** was selected. Signal 1 means day and 0 means unknown. `[aa] sensor 10 wanted` means the phone subscribed.
The outgoing `sensor values (8003)` lines show `10:{1:1}` for night and `10:{1:0}` for day. If Maps stays fixed, try **Dark** and **Light** while parked,
then restore **Auto**. If the outgoing values change but the map does not, check for a forced theme on the phone.

## The car's position
With **Advanced → Position → Car** (`car_position = 1`; as it comes it is **Phone**, and the car is not asked) the phone is offered, on an IHU 3.2, the position from the car's own GPS (`QVICIFLocation`): latitude and longitude, about once a second. Whether it uses them is up to the phone. Speed, direction and
how exact the position is are not told yet. The log says that a position came (`[car] the first position has come`), never where.

## The head-up display
With **Settings → Head-up display → Next turn** (`hud_guidance = 1`; as it comes it is off, and then nothing below happens) the next turn of the phone's route is shown on the windscreen and in the driver display's own guidance:
the sign, the distance, the road and the lanes, drawn by the car. **In a car** it has been tried on an IHU 3.2 only (XC90 2022). On a PC it was tested with the car's own `DIMManager.exe` of an IHU 3.2 and of an IHU 3.0.

**On an IHU 3.2** the turn is given to the car's `DIMManager.exe` over the queue in memory on which the car's own HMI calls it; nothing of ours runs inside it. The queue, the messages and the way to change an arrow without a flash were found out and driven by Elliot Nash
([sensus-hud-research](https://github.com/elliotnash/sensus-hud-research)); it was driven with here, in an IHU 3.2 car (2026-12-30): straight on, left and right.
- The car is first asked for its head-up display. Without one nothing is touched, and neither if the queue is not there or looks different.
- The messages are those of one version of `DIMManager.exe`. So its code in memory is read first, and nothing is sent unless it is, byte for byte, the one that is known. The log says the checksum of what is there (`DIMManager's code: ...`).
- Having answered a call, `DIMManager.exe` waits without a limit to be told that the answer was seen, and nobody else can call it then. If the app is ended in just that moment, the next run finds the call: one that has been answered and not taken back for two seconds is ended, also if the setting is off by then.
- For the first minute with something on the display there is a file `hud.try` in the data folder. If the app or the unit ends without a word in the first eight seconds, the next run leaves the display alone until the setting is chosen anew; if it is later in that minute, the next run tries once more, and a second such end in a row counts as the first kind. The engine switched off in that minute, twice in a row, may look the same.
- A new arrow is drawn by the car unseen, for 3.5 seconds. Until then the last turn stays, or at the beginning the words alone. Only arrows that were seen in a car are used: a turn back is shown as a sharp turn, a fork as a slight one, the way to the end without further turns as straight on and, for the last 60 m, the side it is on; a ferry in words. The arrow is there from any distance.
- **"Arrow"** ("Car's" as it comes; ours and the test picture were seen in a parked car, and ours for turns on a short drive): with "Ours" our own arrow is there, and for the last 400 m, well away at its right, white steps that get fewer, one for each 50 m. The colour of the arrow is a guess at the traffic, amber slow and red very slow: the phone says nothing of the traffic, only in how many seconds it expects the turn, which makes a speed (under 14 and under 8 km/h; only over 200 m and more). The display takes no picture that is given to it in the open, but the car's arrow is a PNG
  file in `DIMManager.exe`'s memory before it is shown. `src/hudmem.c` finds it there under our own number and writes ours over it. That is only done if the whole program is the one that was read, never past the end of the car's file, while nobody can call `DIMManager.exe`, and it is read back.
  If that goes wrong, the car's arrow is there again. For three seconds around each such picture there is a file `hud.laid` in the data folder: if the unit restarts just then, the next run goes back to the car's arrow until "Ours" is chosen anew. "Test" is for a parked car, and only once the car has said that it stands (it speaks only when that changes, so after a new start of the app this may take until it has driven and stopped): for a minute it shows a test picture and then every kind of ours, one after the other, with "Test 1/8" as the street, also without a route. Then, or when the car drives off, it is "Ours".
- **The junction** (with "Ours"; not seen in a car yet): where the phone tells the lanes, the roads that they lead into are drawn in grey under our arrow. It tells of no other roads, so a road without a lane of its own is not there, and without lanes there is only the arrow.
- **Roundabouts and lanes:** the way out of a roundabout is given to the car in steps of 30 degrees; that and the place of the lanes on a head-up display of kind 5 are from [Dennisd80](https://github.com/aaayd/SensusAndroidAutoPlus/pull/50), who saw them in a V60. Waze gives no angle, so its roundabouts are in words.
- **"Arrival time"** (on as it comes; seen in a parked car): the time of day, the minutes left and how far it still is, as the phone reckons them, by turns with the turn, for 5 seconds or more, while the turn is more than 300 m away or the car has not set off yet.
- **Long words:** the display has room for about 16 letters, or 8 Japanese signs, and the car ends the rest in dots. So a longer street, title or time comes in parts, each for 2.5 seconds; how far it is to the turn stays in front of each.
- **"Time and breaks"** (`hud_clock`, off as it comes; not seen in a car yet): the time of day for 5 seconds, by turns with the others. After two hours without a rest of ten minutes also how long one has driven: a rest is when the car says that it stands. It is counted from the start of the app.
- **"Song"** (off as it comes; seen in a parked car): the title and who plays it, without a route all the time, on a route by turns with the others while the turn is more than 300 m away, and for a moment when the title changes. Android Auto sends no lyrics; a player that puts them into the title has them shown.
- **"Lyrics"** (`hud_song = 2`, the third choice of *Song*; seen in a parked car): without a route the line that is sung, in parts if it is long; before the first line, between verses and on a route it is the title as with "Title". The words come from [lrclib.net](https://lrclib.net), a free service without accounts. **The app sends it the title, the artist and the length of each song that plays then**, over https, and nothing else (it sees the car's internet address, as every server does); with "Off" and "Title" nothing is sent. The unit needs a way to the internet of its own (`src/lyrics.c`). Not every song is known there, and some words are a little early or late. Titles and words are not in the log.
- **"At arrow"** (`hud_song = 3`, the fourth choice of *Song*; **an experiment**, seen in a parked car; only while the car stands and has said so, see "Test"; otherwise it is as with "Lyrics"): the same words, two rows at a time, in the place of the arrow, and the title and who plays it in the line for words. The car has no place for words there, so they are a picture: `DIMManager.exe` is asked for an arrow that nobody sees, and our picture of the words is written over it in its memory, as with "Ours". That is one write for every one or two lines of a song, a lot more than for turns. Each picture takes about two seconds to make, so the next two are made while the last is on show; lines that are gone too soon for it are in the line for words as with "Lyrics". Short lines come two at a time. If the unit restarts within eight seconds of such a picture (`hud.laidwords` in the data folder), it is "Lyrics" from the next run on.
- Where the pictures can be seen in that memory, a new arrow is shown as soon as it is drawn, not after 3.5 seconds.
- If `DIMManager.exe` does not take three calls in a row, nothing more is tried until the setting is chosen anew.
- If the app ends without a word, the last turn stays on the display. The next run takes it away, and so does a restart of the unit.

**On an IHU 3.0**, or with `hud_library = 1` in the settings file, a small library of ours, `AAProdigyHud.dll`, is loaded into `DIMManager.exe`. In an IHU 3.2 car (2026-12-30) the file was loaded and its entry was never called, so nothing was shown. It is careful:
- The car is first asked for its head-up display. Without one (or with a kind that is not known) `DIMManager.exe` is not touched.
- The library is loaded only when the phone guides for the first time, and it calls the car's functions only if the program is, byte for byte, one of the two that are known. With any other software version it does nothing.
- If the app ends or falls silent, the turn is taken away after about three seconds. A fault inside the library is caught, and it then does nothing until the unit is restarted.
- If the unit or the app stops while the library is being started, the file `hud.try` stays in the data folder, and the next run leaves it alone until the setting is chosen anew.

Many phones stop guiding for a moment again and again in a drive, for another way or when their map is touched. The turn then stays, for three seconds, or until the next one if the phone goes on (at most 15). When the arrow changes, the last turn stays
whole until the car has drawn the new one, at most 1.5 seconds.

`hud_picture = 1` in the settings file is a test of the library for later, **only for a parked car**: a picture of our own (corners, six colours, a bar) in the place of the car's arrow on the head-up display. It shows no turn. The car draws its arrow as a PNG file, and ours is laid over
that in `DIMManager.exe`'s memory before it is sent, never larger than the car's. Whether the display shows it is not known. The log says how large the car's arrow is, and what became of ours.

Switching it off takes the turn away at once; the library itself stays in memory, idle, until the unit restarts. A roundabout has an arrow only when the phone gives its exit angle. While the car's own navigation guides too, both write to the same place, so use one of them; what is seen then has not been tried in a car.
In the [log](#logs) look for `[hud]`: it says whether the car has a head-up display, whether the software was recognised, and what went wrong. If nothing is heard of the library, the app looks for it from outside, only reading: whether DIMManager still runs and has the file, whether its entry was called, and how far it came (*looked for it*).

## The small view
Above the phone's picture, where the car itself takes the touches, stands the next turn while the phone guides (sign, distance, road), otherwise the song with its cover, otherwise the name of the app.

Made small, the app goes on showing Android Auto over the whole width, at the same scale as in full screen, and it takes touches there too. The two buttons at its top right open the settings
(*Open Android Auto* leads back) and make it full screen. The phone is asked to lay itself out for the smaller place; one that does not do it shows the upper part of its picture there. In the log, `[session] small view` says which. When the app is not on the screen at all, the phone stops sending pictures.

**Full screen by itself** (*Settings*, on by default): the app goes to full screen a second after it is opened. When the car starts it, the unit puts it on the home screen collapsed and may take
full screen back while it is still starting, in some cars for a minute or two; so the app asks for it during two minutes, until it stays or you touch something in the small view. Off, it opens as the car opens it.

## The certificate
A phone only talks to a car that shows a head unit certificate signed for Android Auto. Android Auto+ ships with the public one
reused from [OpenAuto Prodigy](https://github.com/mrmees/openauto-prodigy) (`assets/default-cert.pem` and `default-key.pem`). So out of the box you bring nothing, and the phone that accepted it in testing was an ordinary one.

It is shared, so Google could in principle revoke it one day. To use your own instead, put a matching `headunit.crt` and `headunit.key` on a USB stick in a
folder named `AAProdigy`; the app takes them over and they override the built-in one.

## Settings from a stick
`AAProdigy/settings.txt`, lines `name = value`; what is not in it stays as it is: `resolution` 480/720/1080, `portrait` 0/1 (1: the phone is asked for 720x1280, of which
720x824 is shown instead of 628x720; also *Portrait* under Resolution on the settings page; a phone with Android Auto 18.2 does it, no car's decoder has been tried; if it fails the app goes back to 0 by itself), `fps` 30/60, `size` 60-180, `dpi` 60-400 (instead of `size`; 0: by `size`), `wireless` 0/1, `wifi_aac` 0/1 (1: over Wi-Fi the music comes as AAC), `driver_display` 0/1/2, `driver_display_map` 0/1/2/3, `phone_address` (rarely needed: the phone's address, for a
phone the app cannot find on its own — not the network's gateway, not a usual Android hotspot one, and not reached by the traceroute), `night` 0 car/1 day/2 night (0: a change of the car's signal is told to the phone once it has lasted 10 s, so a bridge or a short tunnel does not switch the theme), `microphone` 0/1 (0: the phone gets silence; its switch, and that of `wireless`, is on the settings page only while it is off; it does not work with a unit that has none),
`take_over` 0/1/2 (0: never switch the phone over ourselves, 2: dare it once more after a take-over from the car's own Android Auto went wrong; take the stick out afterwards), `guidance_over_radio` 0/1,
`from_car_start` 0/1/2 (only the [build for the 3.0](#beside-the-cars-own-android-auto): the service that keeps the car's own Android Auto from the phone while the app is closed. 0: on an IHU 3.0 only, 1: on, 2: off),
`pictures_ahead` 1-10, `decoder_30` 0/1 (an IHU 3.0; 1: the test decoder `vdp.c`), `protocol` 1-7 (version 1.x; with the live map see above), `map_card` 0/1 (1: the phone draws the next turn into the live map itself), `card_transparency` 0-100 (percent, of our card there; also *Transparency* on the settings page), `song_alone` 0/1 (1: with `map_song`, the song without the map), `map_song` 0/1 (1: the song with its cover below the live map; also *Music* on the settings page. With the next connection the phone keeps its map above it. Until the phone names a song the map has the whole height; a song that is paused stays there. If `live_map_edge_top` and `live_map_edge_bottom` leave no room for it, it is not shown, and the log says so),
`live_map_dpi` 80-240 (how large the phone draws things on the live map, 140 unless set; smaller is smaller, with more road on the map; also *Map zoom* on the settings page, where 140 is 100%; our card with the turn keeps its size), `hud_library` 0/1 (1: the head-up display of an IHU 3.2 by the library, see [there](#the-head-up-display)), `hud_arrival` 0/1 (the arrival time on it), `hud_song` 0-3 (1: the song on it, 2: its words too, [see there](#the-head-up-display)), `hud_clock` 0/1 (the time of day on it, and how long one has driven), `hud_picture` 0-2 (whose arrow is on the head-up display of an IHU 3.2: 0 the car's, 1 ours, 2 the tour of our pictures; with `hud_library` 1 is the test picture, [see there](#the-head-up-display)), `live_map_touch` 0/1 (1: a test. The phone is told that the driver display takes fingers, and *Map zoom* has the buttons − and + that send it a pinch at once; whether a phone's map answers is not known), `map_theme` 0/1/2 (the driver display's map by day and night as the car, always light, always dark; seen to work with a Pixel 10, other phones have not been tried),
`hide_clock` 0/1, `right_hand_drive` 0/1, `bluetooth_address`, `keep_pictures` 0/1, `full_screen` 0/1, `small_layout` 0/1 (0: the phone is not asked to fit into the small view)

## Logs
`\HDD3\homebrew\logs\AAProdigy\view.log`, the folder all homebrew apps share. Nothing is written to a USB stick. The service writes a few lines per drive to
`view-service.log` in the app's own folder. No names, numbers, titles, streets, addresses or positions are in them.

For a connection that breaks off: `[link]` tells every five seconds how the cable is doing, and every second how a phone that has gone quiet looks to the car's driver; `[box]` lists the last 96
transfers before the end (time, size and first bytes, which are encrypted); `[aa] at the end` says when each kind of message was last seen; `[car] processors busy` how busy the unit is.

## Names
Up to 0.1.3 this app was called AAProdigy, and its files and folders still are. OpenAuto Prodigy itself is made for a Raspberry Pi with Qt 6; the unit has
Windows CE 7 and Qt 5.1, so its protocol and pages are written anew here.

## Building and testing
`python build.py car <XX>` makes `build/car/*.vbf`, `python build.py car <XX> 3.0` the 3.0 build in `build/car-3.0`. `python tests/run.py` runs every test (`tests/vdp_same.py` only with a ROM image of your own, see there; needs `pip install "unicorn>=2" pillow PySide6-Essentials ziglang`, and OpenSSL).

`core/` is the protocol and has nothing of the unit in it; `src/usb.c` and `src/net.c` are the two links, `video.c`, `graph30.c` (the 3.0's picture), `vdp.c` and `screen.c` the picture, `cluster.c` the map on the driver display, `sound.c` and `mic.c`
the sound, `car.c` driving and night, `wheel.c` the voice button, `shell.cpp` the window. `service/service.c` is the second program of the 3.0 build, there from the start of the car.
