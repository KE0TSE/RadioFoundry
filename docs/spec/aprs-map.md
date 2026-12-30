<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->

# APRS map

`CONFIG_APRS_MAP` (needs `APRS_RX`; which radios build it by default: [feature-matrix.md](../feature-matrix.md)). Code: `core/ui/ui_aprs_map.c`, the radio core's
tracking in `core/radio/radio_sm.c` (`aprs_listen`), the side key function in `core/input/keyassign.h`.

The stations heard ([aprs.md](aprs.md) 4.3) drawn where they are around our position: a radar, north up, with no
street map behind it. The idea follows the HK6B firmware's APRS Map, which adds an offline street map; this
map draws no roads and stores nothing in the data flash.

## 1. What it shows

- Two rings around the center: the outer one at the zoom's radius, the inner one at half of it. The line under the
  map gives the outer ring's radius in kilometers and miles ("Ring 20 km / 12 mi") and, on the right, the stations
  drawn out of those heard ("3/5": two have no position).
- Us: a red dot with a white rim and a cross, at the center until the view is panned.
- Each station with a position: a magenta dot with its callsign. A position older than 30 minutes is drawn dim. A
  station beyond the outer ring is a hollow dot on the ring, without its callsign, in its direction.
- The second line: the focused station's callsign, distance and direction ("W1ABC-9 3.2 km NE"); without one, the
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
distance and direction ("APRS W1ABC-9 3.2 km NE").
