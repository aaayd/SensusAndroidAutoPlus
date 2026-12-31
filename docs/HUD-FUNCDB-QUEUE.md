# Zero-DLL FunctionDB Queue Head-Up Display (`src/hudq.c`)

This document describes the Zero-DLL FunctionDB Queue head-up display backend (`src/hudq.c` and `src/arrows.c`), which sits cleanly beside the existing `DIMManager.exe` DLL helper (`src/hud.c` + `hud/`).

Much of the underlying `DIMManager.exe` FunctionDB RPC and `TbT` message format knowledge comes from Elliot Nash's (`elliotnash` / `sensus-oss`) [sensus-hud-research](https://github.com/elliotnash/sensus-hud-research) (MIT) and [SensusAndroidAutoPlus `feat/hud`](https://github.com/elliotnash/SensusAndroidAutoPlus/tree/feat/hud) (GPL 3.0).

---

## 1. Why a Zero-DLL Queue Backend Exists

On **Volvo SPA IHU 3.0 (`Sensus 4.2.13`, `GetHeadUpDisplay = 2`)**:
- Hardcoding FunctionDB **slot 14** (`ebid 0x0e`) targets a vehicle-data/telematics service instead of `DIMManager.exe`, causing Sensus's *"Failed to send vehicle data"* alert and unit crashes/reboots.
- `DIMManager.exe` actually lives on **slot 13 (`ebid 0x0d`)** on that build.
- Because slot indices can vary across Sensus versions, `src/hudq.c` **never hardcodes a slot number** and **never loads any DLL into `DIMManager.exe`**.

---

## 2. Coexistence With the Existing Helper (`src/hud.c`)

With **Settings → Driver display → Head-up display** turned on (`hud_guidance = 1`), an **Options** button appears on that row and opens a dedicated overlay page (`hudPage`) leaving the existing `driverRows` and `advancedRows` layouts untouched.

| `hud_way` | Label | Backend | Default |
|---:|---|---|---|
| `0` | `Helper` | `src/hud.c` + `hud/helper.c` (existing behavior, unchanged) | **Yes** |
| `1` | `Queue` | `src/hudq.c` + `src/arrows.c` (live Android Auto turn-by-turn) | No |
| `2` | `Q-Test` | `src/hudq.c` (parked RIGHT/LEFT test, no phone needed; never persists across reboots) | No |

Only one backend acts at a time (`src/hud.c` checks `hud_way == 0`, `src/hudq.c` checks `hud_way == 1 || hud_way == 2`). `hud.try` remains owned exclusively by `src/hud.c`.

---

## 3. Three-Step Read-Only Discovery & Verification Pipeline

Before sending any `TbT` frame, `q_open()` runs:

1. **Pass A — Passive read-only queue scan:** Inspects `UI_FUNCDB_QUEUE_FUNCTION_00..39` (preferring read-only mapping) for `DIMManager` UTF-16 signatures (`[DIM-C]`, `TbTArea`, `SoundArea`, `NAVI_Full`, `HUDStt`, `DimSize`).
2. **Pass B — `UICommonLib.dll` server registry scan:** Scans known/discovered shared-memory registry maps read-only for `EVHANDLER_EVNAME_DIMMANAGER.EXE` to find the authoritative `reg_slot`.
3. **Pass C — Read-only 0-arg getter verification:** Calls `Get_HUDStatus` (`0x0009`), `Get_DIMScreenSize` (`0x000A`), and `IsDIMConnected` (`0x000C`) on the candidate slot (`reg_slot` preferred, else unique `passive_slot`). `Get_HUDStatus` must return a 4-byte response matching the car's `GetHeadUpDisplay` setting before `q_ready` becomes `1`.

### Transport Safety Rules
- **Never reset `OFF_SYNC` while `syncWord == 2`:** `syncWord == 2` indicates `DIMManager.exe` is actively executing inside `DoAction`. Only `1` (pending wake) or `4` (completed response) are ever restored.
- **Session-latched 2-miss cut-off:** If `DIMManager.exe` misses two consecutive replies (no wake or timeout), `q_tripped` latches to `1` and all Queue HUD traffic stops for the rest of the session so the head unit is not hammered if `DIMManager` stalls.
- **Crash-handler release:** `hudq_crash_release()` (called from `on_crash()` in `src/log.c`) clears `OFF_SYNC` only if `q_in_inject` is set and `syncWord` is `1` or `4`.
- **No USB writes:** This implementation leaves USB sticks strictly read-only.

---

## 4. Pre-Drawn Common Arrow State Machine (`src/arrows.c`)

`DIMManager.exe` stores up to 20 rendered `TbT` pictures keyed by `(route, cross)`, draws them asynchronously on a slow thread, and silently drops frames referencing pictures that are not yet ready or when all 20 slots are full.

`src/arrows.c` handles this cleanly (covered by 61 host unit tests in `tests/arrows_test.c`):
- **Pre-warmed common arrows (`hud_preload = 1`):** Draws the 7 common arrows (straight, slight/normal/sharp left and right) one at a time under high route numbers (`0xF0000+`, crossing `1`) so normal route frames do not evict them. Turns switch arrow and text together immediately.
- **Closest-arrow fallback:** For roundabouts and lane arrows that need a bespoke picture, shows the closest pre-drawn arrow (never blank) while the exact picture renders.
- **20-slot budget & reaper:** Keeps at most `18` pictures in flight/stored (`ARROW_ROOM`) and reclaims stale dynamic/retired slots with `DimTbTDeleteRoutePicture` (`0x000F`) before requesting new ones. Never calls `DeleteAllPicture` (`0x000E`).
- **Settle burst & quiet refresh:** Pre-warmed stored arrows send once on switch and stay quiet until a 30 s keep-alive (`ARROW_REFRESH`). Newly rendered pictures send up to 3 settle resends spaced 1 s apart (`ARROW_SETTLE_MAX` / `ARROW_SETTLE_GAP`), then go quiet.
- **Recalculation guard:** Holds transient `"0 m, straight on"` steps for up to 2 s (`ARROW_HOLD`) and missing-distance steps for 400 ms (`ARROW_NO_DIST`) before displaying them.
- **Distance-gated visibility (`hud_dist_mode`):** Shows turns `Always` (`0`), within `1 km` (`1`), within `500 m` (`2`), or `Never` (`3`), with `+100 m` release hysteresis (`ARROW_HYST`) and a `3 s` grace period (`ARROW_GRACE`) to avoid GPS flicker.

---

## 5. Turn Formatting, Merges, Lanes, and DIM Integration

- **Directional merges:** Encoded in `AA_EV_TURN`'s `b` field (bit `0`: guiding, bits `1..2`: `0` unspecified, `1` left, `2` right) to stay binary-compatible with `enum aa_sign`. Merge left maps to slight left, merge right to slight right, and generic merge to straight up.
- **Smart 20-codepoint HUD text (`hud_short_text = 1`):** Compacts distance (`"1,7 km"` → `"1,7km"`), strips `"vers "`/`"toward(s) "` and trailing `" / ..."`, shortens `Autoroute`/`Sortie`/`Exit`/`Saint(e)-`, drops street-type prefixes only when over 20 UTF-8 codepoints, and prefers route/exit tokens over trailing municipal street names.
- **Optional lane guidance (`hud_lanes = 0`):** Populates `TbTPic_LaneInfo` (words `292..361`) while preserving `ThreeImagesArea` (words `85..149`). Defaults off because IHU 3.0 (`GetHeadUpDisplay = 2`) has no HUD lane bar.
- **Sensus DIM nav card (`dim_tbt_mode = 1`):** `HUD only` zeroes DIM items `1..6` while keeping HUD text (`itemID 8`) and pictographs (`itemID 9/10`); `No text` clears DIM text fields; `Show` keeps the stock DIM card.
- **Turn by turn `None` (`map_card = 2`):** Uses protocol 4.3 to suppress Android Auto's live-map turn card without drawing AA+'s own card, avoiding duplicate cards when using the HUD.
- **Static HUD map margin (`hud_map_margin = 1`, `hud_map_bottom = 136`):** Raises the live DIM map's bottom inset (in points of 480) while Queue HUD is enabled so the lower bar does not clip map UI.

---

## 6. Settings Reference (`settings.txt`)

| Key | Range | Default | Description |
|---|---:|---:|---|
| `hud_guidance` | `0..1` | `0` | Master Head-up display toggle |
| `hud_way` | `0..2` | `0` | `0` Helper (`hud.c`), `1` Queue (`hudq.c`), `2` Q-Test (never persists) |
| `hud_preload` | `0..1` | `1` | Pre-draw 7 common arrows ahead |
| `hud_dist_mode` | `0..3` | `0` | Turn visibility: `0` Always, `1` ≤1 km, `2` ≤500 m, `3` Never |
| `hud_lanes` | `0..1` | `0` | Send `TbTPic_LaneInfo` lane guidance |
| `hud_short_text` | `0..1` | `1` | Smart 20-codepoint street compaction for `itemID 8` |
| `hud_switch_ms` | `1000..4000` | `2400` | Wait time (ms) after `DimTbTCreatePicture` before switching |
| `dim_tbt_mode` | `0..2` | `1` | Sensus DIM nav card: `0` Show, `1` HUD only, `2` No text |
| `hud_map_margin` | `0..1` | `1` | Static bottom map inset while Queue HUD is enabled |
| `hud_map_bottom` | `0..240` | `136` | Bottom map inset in points of 480 |
| `map_card` | `0..2` | `1` | Live-map Turn by turn: `0` Ours, `1` App's, `2` None |
