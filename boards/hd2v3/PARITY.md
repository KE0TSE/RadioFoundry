<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 MM ComTech -->

# HD2 V3 and DM-32UV, feature by feature

The aim is the DM-32UV build's features, settings and tools on the HD2. Compared: the switches of `make BOARD=dm32` with this
branch's defaults, and of the APRS transmit trial (`HD2_TX=on CONFIG_GPS=y CONFIG_APRS=y HD2_APRS_TX=on`). List both with
`make BOARD=... print-vars VARS=FEATURE_DEFS`. Nothing new here has run on the radio.

"HD2 now" is the trial image. Other HD2 images leave out transmitting, dual watch, the debug link, satellites and zone sharing
as before.

## Already the same

59 of the DM-32UV's 93 switches are on in both, among them: FM and DMR both ways, private calls, call alert, radio check, texts
(ETSI, short data, TMS), basic privacy and AES, talker alias, CTCSS and DCS, zone and VFO scan, **dual watch**, the Command
Center, contacts, zone and channel editing, key assignment, beeps and signaling tones, GPS with its screens, APRS
both ways, trunking receive, P25, NXDN and YSF receive (owner verified), the ID database, codeplug over the cable, crash log and support info.

Settings, Tools and the menus are one shared table, so names, order and defaults are the same. A row whose feature is missing
is shown dimmed, or left out in Tools, and the tools keep their numbers.

| Default that differs | DM-32UV | HD2 | Why |
|---|---|---|---|
| Power levels | 0.5, 1, 2.5, 5 and 8 (VHF 9) W, start at 1 W | 0.5W, Low, Mid, High, start at Low | The factory table has four levels |
| Power trim, Settings > Advanced | VHF and UHF, -30 to +40 % of the drive | The same rows and codeplug key, held to the 52 % drive ceiling | Same feature. Not yet tried on the radio |
| APRS power | The radio's current level | 0.5W | The transmit trial, first on a dummy load |
| Dual watch | 150 ms a side, looks at the other side during the delay | 400 ms, stays through the delay | Spec 7.18 |
| Keys | SK1 Monitor, SK2 A/B, P1 and P2 | SK1 Monitor, SK2 A/B. Top: press Power level, hold Monitor toggle | The HD2 has a Top key and no P1 or P2. The owner chose its default |
| Text size | Large and smoothed | Small | The panel is 160 x 128 |

The HD2 also has three things that this branch's DM-32UV build leaves off: tactical themes, the RSSI graph and the APRS map.
MM Mesh is enabled on the full HD2 build. Paging stays off.

## Turned on in the trial with this change

| Item | Note |
|---|---|
| Dual watch, Command Center | Spec 7.18. Pauses while the APRS map tracks |
| Zone sharing | Goes out only when the user sends it, through the same gate as a text. A received zone waits for the user |
| Debug link | On the programming cable, for the same computer tools. The chip's register, memory and pin **writes** are not in the image, and an injected PTT keys nothing: voice needs the real key. What a tool sends as the user (a text, an APRS packet) passes the board's checks |
| Bluetooth headset | Not on the DM-32UV build. Receive sound, beeps and alerts to a headset, and its microphone with Headset mic, both off by default (README "Bluetooth headset"). Not tried on the radio |
| ID database room | 21.4 MB, spec 6.1. More than the DM-32UV's 16 MB chip holds |
| FM transmit tones and DTMF | 1750 Hz burst (key or channel), roger beep and end tones, digits while PTT is held. Only within a voice transmission that PTT keyed. Roger beep starts off. README "Tones in FM voice". Not tried on the radio |
| Freq trim | Settings > Advanced. Moves every synthesizer frequency, receive and transmit, FM, DMR and packets. Not tried on the radio |
| Spectrum scope | Tools. Receive only, silent, in every HD2 image. The DM-32UV build leaves it off. Not tried on the radio |
| Speaker mute | Weather standby and Mute APRS audio close the amplifiers alone: the decoders go on, beeps and digital voice play. Not tried on the radio |
| Speaker EQ, Mic EQ, Receive sensitivity | For the digital voice modes. Not tried on the radio |
| MDC-1200 | Off on the DM-32UV build. Our ID within a PTT voice transmission, at the press, the release or both, others' IDs as a toast and on the caller line. Nothing is sent until the codeplug has an ID and a mode ([mdc1200.md](../../docs/spec/mdc1200.md)). Not tried on the radio |
| Frequency search | Tools. Not on the DM-32UV build. By sweeping, CTCSS by trying each tone, no DCS ([radio-features.md](../../docs/spec/radio-features.md) 2.4). Not with `HD2_OPT_NET`. Not tried on the radio |
| FM broadcast radio | 76 to 108 MHz: type the frequency in the VFO, or store a channel. Never transmits. Not with `HD2_OPT_NET`. Not tried on the radio |
| DCS turn-off tail | 0.3 s of 134.4 Hz after PTT, 0.4 s at most. Not tried on the radio |
| Receiver sleep in Battery saver | FM channels only, off until the user turns it on. Not while APRS, weather alerts or MDC-1200 listen. Not tried on the radio |
| DMR start tone | Heard before the first burst, on the speaker or headset, as on radios with `CAP_BEEP_NOT_ON_AIR`. It was silent until December 31. Not tried on the radio |
| NOAA weather alerts | Alarm tone and SAME headers on the weather channels. Not tried on the radio |
| Satellite | The orbit data comes over the debug link. 12 KB in blank data flash at 0x21A000 |
| Fast codeplug transfer, task table | Come with the debug link |

## Hotspot, repeater and the build options

| Item | Switch | Note |
|---|---|---|
| Hotspot, single-frequency repeater | On in the published profile. `CONFIG_HOTSPOT=n`, `CONFIG_SFR=n` | README "Hotspot and repeater" |
| ARS, LRRP answers, positions in calls | `HD2_OPT_ARS=on` | ARS needs a server, LRRP replies start off here (the DM-32UV starts on), positions follow their setting |
| Emergency alarm and hot mic | `HD2_OPT_EMERGENCY=on` | Only once the user starts an emergency |
| Trunking registration, calls, services | `HD2_OPT_TRUNK=on` | On a trunked channel, unless the system is set to listen only |
| PPP, IP gateway, KISS, rigctl, APRS-IS, mDNS, APRS iGate | `HD2_OPT_NET=on` | rigctl's PTT keys nothing. No frequency search and no broadcast FM. With trunking on too, no mDNS, rigctl, MDC-1200 or RSSI graph |

Every combination builds. Nothing here has run on the radio.

## Missing

| Item | DM-32UV | HD2 now | What is needed |
|---|---|---|---|
| Large, smoothed fonts | on | off | Hardware can't: the panel is too small |
| Synthesizer lock watch | on | off | Hardware can't, as far as known: no lock reading found on the RF chip |
| AM air band receive | on | off | Hardware can't, as far as known: the RF chip has FM modes only, and stock has no AM |
| Voice prompts | not in this core | not in this core | Left out at the owner's wish |
| Receive past the bands | on | off | Bench: where the synthesizer and receiver still work |
| CTCSS turn-off tail | on | off | The core has no setting for its phase, and which phase the far radio wants isn't known. DCS has its tail |
| Conventional P25, NXDN and YSF voice transmit | on | on | Owner confirmed. Four voice levels, standard timeout. Higher levels await measurement |
| YSF Rooms | on | outside voice scope | No separate key-up permission |
| D-STAR DV | off | on | Owner confirmed, receive and transmit. Four voice levels, standard timeout |
| MM Mesh | off | on | Owner confirmed. Dedicated simplex group texts, client and one-hop relay roles, legacy Hub/Spoke |
| Split hotspot | on | off | Code and bench: two radios, one with a continuous base-station outbound that this board's per-burst guard doesn't cover |
| CW ID of the hotspot and repeater | on | refused | Code: it keys FM without PTT. Its setting starts off |
| Remote monitor | not in this core | not in this core | The core has no answer to a remote monitor request, and no setting or screen for one |
| Web page with live control, TFTP, SNMP | on | off, with HD2_OPT_NET too | Flash: 38, 9 and 6 KB |
| Debug link register writes | on | not in the image | Left out on purpose: they could reach the transmitter's pins |
| Update from the running firmware (RAM stub) | on | off | Left out on purpose until recovery with this board's loader is proven: it writes the program flash |
| PTT from a Bluetooth headset | off | off | Hardware can't, as far as known: no pin for it was found |
| Voice activated transmit | off | off | Same as the DM-32UV build |
