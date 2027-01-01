<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->

# APRS map

`CONFIG_APRS_MAP` (needs `APRS_RX`; which radios build it by default: [feature-matrix.md](../feature-matrix.md)). Code: `core/ui/ui_aprs_map.c`, the radio core's
tracking in `core/radio/radio_sm.c` (`aprs_listen`), the side key function in `core/input/keyassign.h`.

The stations heard ([aprs.md](aprs.md) 4.3) drawn where they are around our position: a radar, north up. With a street
map in the data flash (section 6) its roads are drawn under the stations. The street map is N2UGS's: its format and the
reader come from the N2UGS firmware, <https://github.com/einsteine77/n2ugs-cps>.

## 1. What it shows

- Two rings around the center: the outer one at the zoom's radius, the inner one at half of it. The line under the
  map gives the outer ring's radius in kilometers and miles ("Ring 20 km / 12 mi") and, on the right, the stations
  drawn out of those heard ("3/5": two have no position).
- Us: a red dot with a white rim and a cross, at the center until the view is panned.
- Each station with a position: a magenta dot with its callsign. A position older than 30 minutes is drawn dim. A
  station beyond the outer ring is a hollow dot on the ring, without its callsign, in its direction.
- The second line: the focused station's callsign, distance and direction ("W1ABC-9 3.2 mi NE"); without one, the
  APRS frequency while tracking, or "On this channel".
- For four seconds after opening, a box with the keys.
- Our position is the one the beacons use (`position_now`: GPS, else the fixed position). Without one nothing can be
  placed: "No position yet" and where to get one.
- A panel too small for the radar (128x64) shows the two lines only.

## 2. Opening it

- APRS > APRS map (the row after Mute APRS audio, so the rows above keep their digits), Find "APRS map", or a key set to
  the function APRS map (`KEYFN_APRS_MAP` 23, `ACT_APRS_MAP`; Settings > Keys).
- It first asks how: **1 APRS tracking** (section 4) or **2 My position** (the radio stays on the channel or VFO, so
  only what is heard there is added). Up / Down and OK pick too.
- It opens zoomed to the smallest radius that shows every station with a position (10 km when there is none).

## 3. Keys

| Key | Does |
| --- | --- |
| SK1, 3 | zoom in (radii 250 m, 500 m, 1, 2, 5, 10, 20, 50, 100, 200, 500 km; nothing past either end) |
| SK2, 1 | zoom out |
| 2 4 6 8, the arrows | pan a quarter of the radius north, west, east, south |
| 5 | back to us |
| OK | focus the next station, nearest first; past the farthest, none |
| long OK | the focused station's page (Stations heard's) |
| 0 | between tracking and my position |
| Back | close; tracking ends |
| PTT | talks on the channel (section 4) |

While the map is on top, the first two side keys send 3 and 1 whatever they are assigned to
(`ui_svc_side_keys_zoom`, a key map built in `ui_svc_storage.c`); they get their functions back when it closes or
another screen covers it.

## 4. Tracking

`radio_req_aprs_listen(hz, bw)`, `RREQ_APRS_LISTEN`: `view.ch` becomes the
APRS frequency (the region's or the custom one, `aprs_cfg_freq`) as an FM receive only channel without tones, at 25 kHz
or 12.5 kHz as the APRS configuration's `narrow` says, and `view.aprs_listen` is set. The APRS receive path then runs
([aprs.md](aprs.md) 5.3) when APRS receive is on; the map says "APRS receive is off" when it isn't.

- 0 Hz puts the channel or VFO back. So does PTT (it talks on the channel), and any request that retunes (a channel,
  zone or VFO change, a scan, dual watch). The map asks again 1.5 s after the radio stopped listening while it is not
  transmitting, so tracking comes back after PTT.
- Dual watch is paused (`view.dual_paused`), not ended: its two channels would share the receiver with the APRS
  frequency, and a side's turn is shorter than a packet. It stops on the selected channel and goes on by itself, with
  the same pair and selection, when the listening ends, PTT included. The UI says "Dual watch paused: APRS" and then
  "Dual watch on"; the map's frequency line ends in "(A/B paused)". A zone or band scan ends for good.
- `persist()` never saves it: the settings keep the channel or VFO underneath.
- What it replaced is kept in plain RAM (`aprs_back` in `radio_sm.c`), not in `radio_sm_t`.

## 5. Notices

While the map is on top, each packet heard (`aprs_view_t.rx_frames`) gives a toast with the station heard last and its
distance and direction ("APRS W1ABC-9 3.2 mi NE").

## 6. The street map

`core/aprs/aprs_map.c` reads it, `ui_svc_map_read` (`core/ui/ui_svc_aprs.c`) gives it the bytes. The Codeplug Editor builds it
from OpenStreetMap data and writes it (site `static/js/codeplug/aprsmap.js`). The radio only reads it, 64 bytes at a time:
it is never in RAM.

**Where.** The last 2 MiB of the open-firmware flash image (`openfw_end` - `APRS_MAP_MAX`). A radio whose image is shorter than
twice that has none. The ID database grows up from below: the editor refuses a map its database reaches into, and a
database that would reach into a map. Firmware that reads one lists `STREET_MAP` in its features.

**Finding it.** On opening the map and after each codeplug write (`codeplug_serial`) the header is read and checked. Roads are
drawn at once, and the checksum is read meanwhile, 8 KB a tick. One that fails says so and leaves the radar.

**Drawing.** The view keeps the ring and its zoom steps, over the whole width. At 110 m a pixel and more level 0 is
drawn, from 33 m level 1, below that level 2. Stations go where they are on the map, not by distance and bearing. Without
a position of our own the map's middle is shown. The key box names OpenStreetMap, whose license asks for the credit.

**Format `N2MP`, version 1, little endian.** A 256-byte header, then each level's index and data.

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | magic `N2MP` |
| 4 | 1 | version, 1 |
| 5 | 1 | levels, 3 |
| 6 | 2 | header size, 256 |
| 8 | 4 | size of the whole map |
| 12 | 4 | CRC-32 (IEEE) of byte 256 to the end |
| 16 | 24 | name, NUL padded |
| 40 | 4 + 4 | south-west corner, latitude and longitude x 1e7 |
| 48 | 4 + 4 | meters per 1e-7 degree of longitude and latitude, x 2^32 |
| 56 | 4 + 4 | width and height in meters |
| 64 + 16k | 16 | level k: cell size in m (u16), unit shift (u8), cells across (u16 at +4) and up (u16 at +6), index (u32 at +8), data (u32 at +12) |

A level is a grid of square cells. Its index holds one offset more than it has cells, so cell c is the bytes from index[c]
to index[c + 1] of the level's data. A cell is a list of lines: class (u8), points (u8), the first point (two i16, units of
2^shift m from the cell's corner), then each next one as two i8, or 0x80 and two i16 for a longer step.

| Level | Cell | Unit | Holds |
|---|---|---|---|
| 0 | 16384 m | 16 m | motorway, trunk, primary, river, water |
| 1 | 4096 m | 4 m | those, secondary, tertiary, rail |
| 2 | 1024 m | 1 m | everything |

Classes: 0 motorway, 1 trunk, 2 primary, 3 secondary, 4 tertiary, 5 street, 6 minor, 7 rail, 8 river, 9 stream, 10 water,
11 park. Tests: `aprsMapTest`, and the APRS map flows of `uiFlowTest`.
