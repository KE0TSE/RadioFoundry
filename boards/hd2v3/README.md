<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 MM ComTech -->

# MM ComTech HD2 V3 board experiments

[Running progress log and handoff](HANDOFF.md)

This directory provides Linux host checks, CK803S objects and an offline test link.
The owner confirmed a standard US-marked Retevis HD2 GPS with upgraded firmware.
The Version screen shows **V3.2.1** and the date **2026-12-24**. The version
identifies the installed software, not the PCB revision. The board markings are recorded below.
Owner readback confirmed the extended 32-channel application. The receive-only GPS diagnostic acquired an outdoor fix on this unit. Normal builds still leave GPS off.

The [CPS V3.2.1 compatibility notes](https://github.com/KE0TSE/ailunce-hd2-cps/blob/86a852472006a85659ede3c2b7dec76b769e29d4/MASSIOS.md)
report a working 32-channel modification on one unit. A stock-based patch retains
the vendor startup and drivers, so that test does not establish that an independent
image will boot. Keep V3.1.9 and V3.2.1 image layouts separate.

The [hardware spec](../../docs/spec/hardware-hd2v3.md) supplies the pin candidates.
Section 7.9 identifies the inputs measured on the US GPS unit. Its [section 7](../../docs/spec/hardware-hd2v3.md#7-stock-v321) adds the
clock, LCD, backlight, power hold, watchdog, battery and update facts read from
stock V3.2.1. Where this file still calls one of those unknown, section 7 is newer.
The offline V3 profile uses section 7. The board has no release registry entry, flash tool or transmit path.
Never load another board's image to test these pins.

From the repository root run `make -C boards/hd2v3 test` on Linux.
The tests use anonymous process memory for the register pages. They exercise the
[reset hook](../../docs/spec/crash-log.md) and check raw inputs with the shared quadrature decoder.
They cannot verify pad multiplexing, electrical levels or RF shutdown on the board.
Use `make -C boards/hd2v3 objects` with the repository's C-SKY compiler to check the target objects.

## Full image

`make BOARD=hd2v3` from the repository root builds the complete firmware for this radio. It receives FM and DMR and has no
transmitter unless built with `HD2_TX=on`. FM and DMR receive with voice work on the owner's radio. Installing a build is a separate
decision for the owner ([HANDOFF.md](HANDOFF.md)).

| Part | State |
|---|---|
| Receive | FM, 12.5 and 25 kHz, 136-174 and 400-480 MHz, CTCSS and DCS, squelch, scan, both sound outputs |
| DMR receive | Calls, IDs, talkgroup, color code and time slot on the screen, text messages, trunking and roaming by receiving only. Voice when the owner's own codec is in its slot. **Silent** without one, and the screen says so. Encoded only with `HD2_TX=on` |
| P25, NXDN and YSF receive | Owner verified receive for all three on the shared soft modem. P25 voice and YSF VW use the firmware's own decoder; NXDN and the other YSF voice need the codec in its slot |
| Transmit | In the default build refused in `full/radio_full.c` in every mode. `BOARD_RX_ONLY` builds the shared modem glue receive only, so neither its transmit code nor a voice encoder is in the image. `locked_write` in `weather.c` also refuses the RF chip's transmit bit |
| Storage | Only 0x200000 to 0x7FFFFF of the data flash, and 0x2000000 to 0x2FFFFFF once found blank. The driver refuses a write or erase anywhere else |
| DMR ID database | 21.4 MB of room, 4.6 MB while the upper part of the data flash isn't in use |
| Cable | Codeplug programming at 115200 baud. No debug link and no RAM stub |
| Left out | GPS, broadcast FM, Bluetooth (in the APRS transmit trial, "Bluetooth headset"), the LEDs, and the DMR features that need a transmitter (in the APRS trial: "Hotspot and repeater", "Build options") |

| Memory | Used | Limit |
|---|---|---|
| Program flash | About 502,000 bytes from 0x0300D000 | 823,296 to the codec's slot, 0x030D6000 to 0x030EBFFF. Stock uses 909,708 |
| RAM | About 133,100 bytes, 40 KB of it the RTOS heap | 218,804 to the codec's window, 0x456B4 to 0x57FFF |

| Check | What it covers |
|---|---|
| `make -C boards/hd2v3 full-test` | The board files on a model of the pins, RF chip, storage chip and panel. Part of `test` |
| `make -C boards/hd2v3 image-check` | Builds the image, then checks its place, stacks, sizes, the one RF write path, and that nothing left out is in it |

### DMR voice

The build holds no codec. The install page merges the one from the owner's own backup into the slot, on the owner's machine
([spec 7.13](../../docs/spec/hardware-hd2v3.md#713-dmr-voice-codec)). The firmware checks the slot at start-up and runs the codec only if
its lengths, addresses and CRC are right. Voice and beeps share the platform's PCM stream (`full/audio_full.c`). In DMR the
amplifier opens as a call starts, or without a codec not at all. After a key, a beep or a reception the output stays open and silent for
5 s, so the next beep is heard whole. It closes then, at power off and when the RF chip stops answering. The knob
sets the loudness. An FM only build (`CONFIG_DMR=n`) keeps the beeps' own path (`full/tone_full.c`).

### DMR on the bench

These choices can be changed for a bench build ([spec 7.14](../../docs/spec/hardware-hd2v3.md#714-dmr-receive)).

| Choice | Default | Other |
|---|---|---|
| The modem's receive mode word | 0x034C9860 | `make BOARD=hd2v3 HD2_DMR_RF_MODE=0x034C9060` |
| The RF chip's DMR registers | Stock's words, which decode on the radio | `make BOARD=hd2v3 HD2_DMR_WORDS=shared` |
| The audio codec's start ([spec 7.15](../../docs/spec/hardware-hd2v3.md#715-the-socs-audio-codec-start-up)) | Stock's steps, ending at the shared 0x190. Voice played on the radio with it | `make BOARD=hd2v3 HD2_CODEC_START=full`: the same steps, then stock's blocks out of reset (0x1FC) |
| Silence before a beep from rest | 160 ms | `make BOARD=hd2v3 HD2_BEEP_LEAD_MS=N`, 20 to 200 |
| The bias on the modem's audio input, DAC channel C | 1825 | `make BOARD=hd2v3 HD2_DMR_AF_BIAS=N` |

Open **Diagnostics** with MENU, 6 (Tools), 7. `*` shows the next page, EXIT leaves. Do this on a DMR channel. The page keeps
updating. These lines are on the first page, under the keys and the signal level:

| Line | Meaning |
|---|---|
| `rf s85 n35 lost0 t128 cal ok` | The RF chip's signal and noise, how often the receiver was lost, and the modem's center: `cal ok` from the radio's own tuning data, `cal none` the default 128 |
| `af hi1216 lo-1149` | PHASE_OUT now, the audio's highest and lowest value at the modem. A few counts apart: no audio reaches the modem. Over a thousand each way: a DMR signal does |
| `swing2365 max1216 min-1149` | The widest PHASE_OUT values since the radio entered DMR |
| `mode 034C8860 rf stock bias1825` | This build's choices, and the bias read back from the DAC (0 outside DMR). The engine clears bit 12 (0x1000) while it listens for any color code |
| `DMR on+cb tk` | The modem runs. `tk` counts timeslots and climbs by 33 a second once it has sync |
| `ts`, `si` | Its timeslot and system interrupts |
| `V H T I` | Voice bursts, call headers, call ends, idle bursts |
| `C D crc u` | Control and data bursts, CRC errors, unusable bursts |
| `codec 321 frames…` | On the second page. The stock version of the codec in the slot, and the voice frames decoded: 50 a second in a call. `codec none`: no slot, or one that failed its check |
| `le ab rs` | Late entries, abnormal slots, receiver restarts |
| `cc1 ts2` | Color code and time slot of the last burst. 0 until one is heard |

### Transmit

FM, DMR, conventional P25, YSF and NXDN voice share the same power adjustment. After interpolation and whole-percent
truncation, each of the four levels receives one extra percentage point of DAC drive across
both supported transmit bands. The two rows in `full/tx_full.c` can be tuned independently.
The radio's factory table stays read-only. The adjustment is skipped below 7.2 V, with an
incomplete table, or if it would reach the next original level or exceed the respective
20%, 22%, 40% or 52% ceiling. A level label does not guarantee a measured wattage.
The separate `HD2_FM_BENCH=on` build replaces these adjustments with private FM trials
at two exact frequencies and uses factory drive elsewhere, including DMR.

**Power trim.** Settings > Advanced > Power trim VHF and Power trim UHF (codeplug key 0x8059) change the drive above by -30 to
+40 % of itself, in every mode, APRS packets and data included, from the next key-up. 0 gives exactly the drive above.

| Rule | Value |
|---|---|
| Ceiling | 52 % of the DAC, as without a trim. More is held to it, so High can stop there while the other levels still rise |
| Floor | A trim down never goes under the factory drive of 0.5W |
| Order | A level never gets more drive than the next one up. At the ceiling or the floor two can be equal |
| Below 7.2 V, or an incomplete factory table | A trim up is ignored. A trim down still counts, if the table has the 0.5W level |
| Out of range | Held to -30 or +40 % |
| `HD2_FM_BENCH=on` | No trim, and no rows in the menu |

The trim follows drive, not watts: check each step on a wattmeter with a dummy load. **Not yet run on the radio.**

`make BOARD=hd2v3 HD2_TX=on` builds the everyday firmware: everything above, with FM and DMR transmit
([spec 7.16](../../docs/spec/hardware-hd2v3.md#716-transmit-key-up-order-drive-and-power)). The default, `HD2_TX=off`, holds none of that code. `full-test` and
`image-check` take the same choice. FM and DMR voice at 0.5 W passed on the radio with earlier bench builds. **This build, its higher levels,
data and repeaters have not been keyed yet: first with a dummy load, and after the owner's word.**

| Rule | Value |
|---|---|
| Power | `0.5W`, `Low`, `Mid`, `High` from the radio's own table, 52 % of the drive's range at the very most. A level whose table values make no sense is refused with `no level`. Unset is Low |
| Stored channels | Every channel power stored while the board had one level becomes Low, once, at the first start |
| Battery | Refused under 7.0 V. Under 7.2 V, Mid and High are sent as Low. Read just before the key-up, so without load |
| Frequencies | Inside 144 to 148 and 420 to 450 MHz, the edges themselves refused |
| Voice | While PTT itself is held, after it has been up for 0.1 s. FM with the channel's bandwidth and CTCSS or DCS. DMR with its talkgroup, color code and slot, and never without a DMR ID |
| Data | DMR texts, call alerts and radio checks that the user sends. Nothing else goes without PTT |
| Length | 180 s by a hardware timer of its own (timer 4), 30 s for data, besides the menu's time-out. A DMR call may finish for 1 s after PTT. One DMR burst: 35 to 36 ms |
| Again | 0.3 s after a normal end, 3 s after a cut or a failure |
| Mic gain | The setting's middle is the radio's own gain. A step is one count on FM, 2 dB on DMR |

Each DMR burst has its own key-up and key-down (`platform/hrc7000/dmr_rfburst.h`). While a repeater is waited for, the RF chip gets its receive values
back. **Refused, since the core sends them by itself:** answers to texts, calls and radio checks (the other radio sees no delivery), the emergency
alarm and its open microphone, roaming's wake-up of a repeater, and positions in calls. `hd2_dmr` in `full/dmr_full.c` is the one gate. With only `HD2_TX=on`, P25, NXDN and YSF remain receive only.

**Conventional digital voice.** The full web profile
`HD2_TX=on CONFIG_GPS=y CONFIG_APRS=y HD2_APRS_TX=on` includes
`HD2_AIR_TX=on`. Set `HD2_AIR_TX=off` for FM/DMR/APRS transmit only.
Conventional P25 Phase 1, YSF and NXDN now honor the selected 0.5 W, Low, Mid or High
setting, including previously saved channel settings. A fresh physical PTT press is
required. The menu time-out applies and timer 4 cuts transmission at 180 seconds
including setup. The DMR burst guard remains 35 ms. Trunked P25 stays receive only.
YSF DN and NXDN need the owner's working codec slot. P25 and YSF VW use the built-in IMBE encoder.

The owner reports successful live calls with the half-watt trial. Higher output has
not been measured. For the next bench check use a rated dummy load and power meter.
Check the selected level before pressing PTT. Step through Low, Mid and High with
brief calls, allowing cooling between them. Check power, decoded audio and return
to receive. Stop if output behaves unexpectedly or the radio heats abnormally.
The timeout is a cutoff, not a recommended transmit duration.

### Hotspot and repeater

In the APRS trial image. **Not run on the radio.**

| | Starts | Ends |
|---|---|---|
| Hotspot | A host program (MMDVM, 115200 baud) talks to the radio on the programming cable | The program stops |
| Repeater (SFR) | The user picks a DMR channel or VFO with a repeater role. If it is the channel the radio was left on, it starts at power-on | Another channel, or TX inhibit |

The core arms the board once. That keys nothing: the receiver runs until the modem has something to send. Each transmission then
passes the usual checks (band, power table, battery, RF chip) and gets its own 180 s, then 3 s of rest. The 52 % ceiling and the
35 ms limit of a burst stay. PTT isn't needed and doesn't end it.

**One slot while sending in the other:** possible with this board's per-burst scheme, since the RF chip goes back to receive after
every burst. The margin is thin. The receiver goes off about 2.8 ms ahead of our burst and comes back about 2 to 3 ms after it
(spec 7.16's measured write time, five writes), against 2.5 ms of guard at each side of a slot. Bursts of the caller can be
lost at their edges. The bench has to show how many.

### Build options

Off by default, each on its own or together: `HD2_OPT_ARS=on`, `HD2_OPT_EMERGENCY=on`, `HD2_OPT_TRUNK=on`, `HD2_OPT_NET=on`, beside
`HD2_TX=on HD2_APRS_TX=on CONFIG_GPS=y CONFIG_APRS=y`. What each adds is in [PARITY.md](PARITY.md). The gate in `full/dmr_full.c` passes only the
names of what is built, and `full-test` checks both ways.

| Image | Bytes | Free flash | RAM |
|---|---|---|---|
| Published (hotspot and SFR) | 794,028 | 29,268 | 168,128 |
| + ARS | 798,720 | 24,576 | 168,392 |
| + EMERGENCY | 794,060 | 29,236 | 168,128 |
| + TRUNK | 808,076 | 15,220 | 168,632 |
| + NET, without frequency search and broadcast FM | 820,660 | 2,636 | 176,080 |
| + all four, and without MDC-1200 and the RSSI graph too | 821,688 | 1,608 | 174,160 |

### Tones in FM voice

In the APRS trial image: the 1750 Hz burst, the roger beep and end tones, and DTMF from the keypad while PTT is held. They take the
APRS packets' route (spec 7.20): the modem sends samples on its two modulation outputs at the packets' standard deviation. A
DTMF pair shares it. For a tone the RF chip's voice deviation goes to 0 and the microphone's switch opens. Both go back when it
ends. Carrier, drive, CTCSS and DCS stay as they are. **Not run on the radio.** Unproven: the modem's outputs modulating while the RF
chip holds its FM voice registers. Packets use its DMR set.

| Rule | |
|---|---|
| Keying | Never by a tone. Hold PTT, then the tone key or a digit. The satellite arm tone, which keys without PTT, stays refused |
| PTT up | Ends tone and transmission. With the roger beep on: microphone off at once, 150 ms for the beep to start, 1.2 s in all |
| Other ends | 3 minutes, RF fault, power off, a change of channel or mode: as for voice |

**Freq trim** changes what the synthesizer is set to, at the next tune or key-up. Band and transmit checks use the channel's own
frequency. **Spectrum scope** moves the receiver alone, muted, and puts the channel back.

### MDC-1200, broadcast FM, frequency search

In the APRS trial image, receive parts included. **Not run on the radio.**

- **MDC-1200** ([spec](../../docs/spec/mdc1200.md)): the web editor sets the radio's ID and when it is sent. The burst takes the tones' route
  within a PTT voice transmission, at the packets' standard level. After PTT the carrier stays for a release burst, 1.2 s in all at most.
- **Broadcast FM**: tune the VFO or a channel to 76-108 MHz. The knob is the volume. PTT is refused there.
- **Frequency search**: Tools. Key the other radio about a meter away and hold it, up to 24 s for the frequency and 35 s for a CTCSS tone.
  DCS isn't found. Bench value: `MCU_DEFS += -DHD2_SEARCH_SETTLE_MS=N`, 5 now.
- **DCS turn-off tail**: 0.3 s of carrier after PTT on a channel that sends DCS.
- **Battery saver**, off until set: the FM receiver sleeps between looks.

### D-STAR DV and MM Mesh

The full GPS/APRS image includes both options. The default receive-only and
FM/DMR-only builds do not. Both additions await HD2 hardware tests.

1. **D-STAR first.** Set the codeplug radio name to your callsign. Without a valid
   MY call the radio only receives. Use a D-STAR channel with UR set to CQCQCQ
   and empty repeater fields for direct operation. Check received callsign and
   speech. For the approved transmit check use a rated dummy load and a coupled
   monitor. Send a short voice call and check audio, header and return to receive.
   By the owner's request D-STAR uses the selected power and the standard voice
   guard, like P25, YSF and NXDN. It has not been verified on air yet. The modem
   approximates Gaussian pulse shaping. Check decoding with a known D-STAR peer.
2. **Mesh second.** For the existing three-radio setup, add the HD2 as node
   990004 on its own DMR simplex memory. Use the same clear simplex frequency,
   color code, slot and group 990099 on all nodes. Name the memory `MM KE0TSE`
   on every radio for this setup. The part after the space is the common operator
   callsign. The service accepts 144.110–147.990 or 430.010–449.990 MHz and
   rejects repeater, trunked and encrypted channels.
3. In Settings → Mesh → Role, use **Client only** on the HD2 and another
   role-based client. Use New DMR message → Current group and send up to
   60 printable ASCII characters each way. Verify the inbox on the other radio.
   Role-based MM2 supports IDs 990001–990032. It does not send end-to-end receipts.
4. **Relay only** and **Client + relay** automatically forward eligible messages
   one hop. Select a relay only for the forwarding test. Check that a repeated
   message arrives once. The original **Hub/Spoke** mode uses only 990001,
   990002 and 990003 with 990002 as the hub and has its own receipt protocol.
   Keep all participants on the same protocol.

The fourth Diagnostics page (`*` three times) shows the last attempt:

| Line | Meaning |
|---|---|
| `tx sent blocked0` | The result or the reason for a refusal, and how many of the core's own DMR transmissions were refused |
| `tx Hz … keyed` | Frequency, and transmissions since start-up |
| `Low 16.00% dac655 ok15` | Level (`held` if the battery lowered it), drive, and the usable levels as a sum: 1, 2, 4, 8 from the lowest |
| `tx ms 30= 0A=` | Length, then RF chip registers read back: 7046 or 6046 and 4380 on FM, 4046 and 4381 on DMR |
| `41= 59= 58= 3A=` | More of them, FM only |
| `mV pre 8000 FM 7510` | Battery millivolts before keying and at the first successful FM check around 250 ms. Example only. A dash pair means no loaded reading. This sample does not change drive. |
| `bursts up / late` | DMR bursts, shortest and longest time to full power in us, bursts that ended late (0 is right) |
| `lead write us` | DMR lead in tenths of a ms, one RF chip write in us, and whether the DMR levels are the radio's own. The longest `up` has to stay under the lead plus 850 us. The next transmission's lead grows if it didn't |

### Room for the ID database

The ID database runs on into 32 to 48 MiB of the data flash (spec [6.1](../../docs/spec/hardware-hd2v3.md#61-storage-map)). The first start
with such an image reads that part once to see that it is blank. The start screen stays on for some seconds longer, and turning the
radio off waits until the check is over. Later starts are as before. Everything stored so far stays where it is.

The last line on the second Diagnostics page (`*` once) says what is in use, in MiB:

| Line | Meaning |
|---|---|
| `store 2-8 + 32-48` | The whole room. `ms` behind it, on the first start only: how long the check took |
| `store 2-8, 32-48 not blank` | Something is stored there that isn't ours. It is left alone, and the room is the smaller one |
| `store 2-8, not 64M chip` | Another storage chip. The smaller room |
| `store 2-8, 32-48 failed` | A read, or the marker's write, failed. The next start tries again |

Programming tools: the fast codeplug protocol reports the area's end (0x14FF000 as an image address). The CPS protocol has no field for
it. Its raw flash reads use the core's addresses, so 8 to 16 MiB are no longer the original firmware's data.

### Diagnostics for sound

**The third page** (`*` twice) shows where codec sound stops. Press a few keys with key beeps on, or wait for a call, then take a photo.

| Line | Meaning |
|---|---|
| `clk 004= 018=`, `clk 024= rst=` | Clock registers and SYS_SOFT_RSTN |
| `aud= line=` | AUDIO_CONTROL and LINEOUT_CTRL |
| `cr 08=C0 …`, two lines | Codec registers read back. As started: 08, 09 = C0, 0B = 00, 13 = 40, 1F = B9, 25 = 8E |
| `codec steps wait0 ready` | The start, how long the codec stayed busy in ms, and whether it finished |
| `pcm start3 fail0 last ok` | The PCM stream's starts and refusals |
| `blk150 ov0 un0 mic120` | 20 ms blocks, 50 a second while it runs. Starts with `blk0`: no microphone interrupts, so the codec isn't running |
| `vo in bad fr pk` | DMR voice frames from the call, uncorrectable, played, and the loudest decoded sample |
| `beeps none stall` | Beeps started, dropped, and given up because no block came |
| `spk route loud opened` | The stream wants the speaker, has made a sound, and how often the amplifier opened for it |

`board.mk` sets `BOARD_UNLISTED := y` and there is no `board.toml`, so no release, site, flasher or CI list has the board.

## Verified cable read on the US GPS unit

With the stock radio running normally, the owner used the USB programming
cable at 115200 8N1. The HD2 RDTP handshake reply had a seven-byte body
with frame byte 20 equal to `FF`. The subsequent type 4, page 0 read returned
one page with a 16-byte body (six header bytes and ten payload bytes).
Both replies passed CRC. The successful read shows why rejecting every
nonzero handshake byte would fail on this unit.

The payload began `01 01 03 02 01`. The CPS reads bytes 2–4 as three binary
numbers, yielding **V3.2.1**, matching the display. It formats bytes 0–1
as V1.0 after subtracting one from the minor field. Do not use that estimate
to choose an HD2 generation, PCB revision or firmware package.

This verifies version access only. The CPS reads selected configuration
blocks and handles the type 31 address book separately. Save both privately
if applicable. Neither export establishes bootloader recovery, raw flash
readback or calibration coverage.

## HD2 IAP menu observed over the programming cable

On this HD2PD unit the owner captured **HD2 IAP Version 1.0.03** at
115200 baud after starting with PTT and SK1 held. This version belongs
to the bootloader. The application reports V3.2.1 separately.

| Displayed choice | Direction or action |
| --- | --- |
| 1 | Receive an image from the PC over UART into MCU flash |
| 4 | Execute the new program |

The capture repeats an invalid-number warning and the menu six times.
The warning names 1 and 2, in conflict with the displayed choices.
The optional v5 request sends six ASCII characters (`Update`) once.
A character-by-character rejection could explain the repetition. The
capture does not establish how the input parser works. Do not infer
a choice 2 from the warning or automatically select any option.

No transfer is shown. Neither displayed choice offers a flash dump or
calibration export. Menu access alone does not establish a recovery path.
There is no need to repeat the request on this unit. Keep the known
working application in place and verify normal startup after leaving IAP.

[Ailunce’s V3 update guide](https://www.ailunce.com/blog/how-to-update-firmware-on-ailunce-hd2-v3)
corroborates PTT + SK1 at power-on, then the programming cable and
RETEVIS CPS. The guide covers a normal update. It does not specify
application entry, reserved RAM, erase limits or whether a failed
application can affect subsequent entry into update mode.

## CPU startup assembly check

From the repository root, run `make -C boards/hd2v3 startup-check` with
GNU Binutils for csky-elf on PATH. To use a local installation, append
`CSKY_PREFIX="$HOME/toolchains/csky-elf/bin/csky-elf-"`. This target
assembles the shared HR_C7000 entry for CK803S and performs a relocatable
link. It checks the little-endian object format and the reset handler
at offset zero in the entry section. The stack top and main remain
unresolved by design. No HD2 load address is assigned.

This check cannot verify the bootloader handoff or RAM placement.
The separate `objects` target needs the C-SKY GCC toolchain and headers.
Neither target produces an application for the updater.

## V3.2.1 diagnostic profile

`hd2_v3_start` in v3.c is a single pre-scheduler diagnostic entry. The RAM
diagnostic calls it with interrupts masked and all functions resident.
The separate IAP simulation specifies a 72 MHz loader
clock to force PLL programming even if the loader left a locked PLL.
The IAP rate is unknown. The ROM build assumes a 24 MHz oscillator.
It runs the shared clock setup, raises PTB13, disables RF and darkens
PTA15. It rejects a mismatched 168 MHz clock before using timer delays.
Entry and the live guard check PLL bits 23–0 and divider bits 3–0.
Section 7.9 measured clock control 0xC0000000 under mask 0xC000000C.
Reset release bits 1–0 read zero. The shared setup writes all gate bits
and the board expects the measured readback 0x00FF07FF.
It applies the HD2 USB/SDIO word and leaves the second PLL alone.

PTB12 low means on. Guard checks reject an observed high lasting 510 ms
(three 170 ms intervals). A low cancels the timer. The special-screen
50 ms retry does not apply here. Failure disables RF, blanks the display and releases PTB13.
After configuring sense, the diagnostic arms the shared 4 s watchdog.
Its budget uses unsigned time since just before arming, less one tick
for rounding. Microsecond waits avoid implicit feeds.

Before LCD reset, drive PTC0 high once (function unknown), set PTC7–10
as inputs and PTC11–14 as high outputs. Park bits 9–18 of IO_DIPLEX2 in
GPIO mode so the guard can save and restore them around each transfer.

The type 0 profile uses RGB, zero offsets, 160 × 128, inversion off and
0x050505 on both LCD timing registers. It retains the shared analog and
gamma table. The first full frame precedes illumination. The 35% test
request rounds to step 4 of 10 on PWM0 with repeat 5 and period 16,800
for 5 kHz at the assumed 84 MHz. Confirm the source clock on hardware.

Startup clears IO_DIPLEX2 bits 19–21, pulses ADC control to 8 then 0
and writes 0xA20 at offset 0x28. The first valid ADC2 reading uses one
sample. Subsequent calls to `hd2_v3_battery` truncate a ten-sample mean,
multiply by 993/1024, truncate to whole 10 mV units and return mV.
Zero or saturation invalidates the batch. No trim is applied.

For a separate relocatable driver check, run these from the repository root.

```sh
git submodule update --init third_party/FreeRTOS-Kernel
make -C boards/hd2v3 v3-check
```

This compiles the platform clock, GPIO, PWM, watchdog, ADC and time
drivers with the V3 entry. Only the listed IRQ and RTOS references may
remain unresolved. The smaller layout fixture below excludes this entry.

## RAM-only panel diagnostic

With the same dependencies as v3-check, run
`make -C boards/hd2v3 ram-check`. This links the actual polling diagnostic
in a temporary directory, validates the ELF and deletes it. No upload
or flash target exists. The independent XIP layout fixture below is
excluded from this link. The shared clock setup configures the XIP
controller and cache but no flash programming driver is linked.

The ROM entry is 0x10000. The shared reset handler skips both copy loops,
zeros BSS and sets the stack pointer to 0x1C1A0. The checker requires
identical RAM load and execution addresses, contiguous sections, an
8 KiB stack inside the specified range and no section in flash.
Five corrupted layouts exercise the checker. The current link uses
30,816 load bytes, 10,560 BSS bytes and 8,192 reserved stack bytes,
49,568 bytes in all. Stack space is a reservation, unmeasured on hardware.

### Input mapping on the RAM diagnostic

Section 7.9 confirms three active-low buttons. PTB11 shows PTT,
PTB9 shows U and PTB7 shows T for the top key. They have no actions.
The front key name appears beside the raw hexadecimal mask. MULT means
multiple positions. Rows PTC11–14 and columns PTC7–10 give this order.

| Row | PTC7 | PTC8 | PTC9 | PTC10 |
| --- | --- | --- | --- | --- |
| PTC11 | 1 | 2 | 3 | * |
| PTC12 | 4 | 5 | 6 | 0 |
| PTC13 | 7 | 8 | 9 | # |
| PTC14 | MENU | UP | DOWN | EXIT |

DIAL shows net clicks since startup (sign and last three digits).
Right adds one and left subtracts one. PTB6 is A, PTB5 is B. Two
transitions complete a click at 00 or 11. ERR flags a missed transition.
Port B is sampled between 32-pixel chunks during redraws. The channel
wrap helper accepts a zero-based index, list length and relative motion.
No live channel list is loaded by this diagnostic.

With the rows high, PTC7 low indicates the lower side button. It shares
LCD DB0. A detected hold pauses redraws and L appears for about one second
after release. An already active transfer may still be affected. Holding
it at startup prevents the initial LCD transfer. Release it and restart.

The loop checks the display every 100 ms and battery every second.
Dashes indicate an invalid sample. A completed redraw or validated
idle check while DB0 is held permits feeding the watchdog. The row
settling delay is 10 microseconds.

### First RF chip ID read

After a successful start, ram_main.c calls `hd2_read_rf_id(&state)`
once before polling. Keep that call if using a reporting main.
The single ID transaction uses register 0 at address 0x71, repeated START,
high byte first. PTA7 clocks, PTA8 releases for input, half-period delay
5 microseconds. The screen starts at RF ----. RF FAIL means a busy line
or missing ACK. Only RF 1846 (confirmed on hardware) permits setup.
Other IDs stay visible without retries or tuning.

### NOAA weather sound from RAM

Use the ram-check object list. After the ID read call
`hd2_weather_start(&state)` once and `hd2_weather_poll(&state)` after each
successful V3 poll. No second bus owner. Sections 7.11 and 7.12 supply the
settings. A bench build on the radio played the station with the same output
levels and audio values. This code has only run in the host tests.
The driver uses its standard waits, split into 10 ms slices with a guarded
watchdog feed after each. After that the panel loop owns the feeds.

The only register writer rejects bit 6 of 0x30 even if the page is unknown
or 1. No receive table needs that combination. A refusal, failed transfer
or failed setup guard latches a fault and runs board_rf_safe. This lowers
PTB4 as well as PTB22 and PTB3, shuts down DAC B and switches both
amplifiers off. A failed bus cannot guarantee chip idle or mute. No retry
until restart. The link checks exclude TX tone, tail and setup helpers and
any codec, modem, microphone or beep code. PTT remains an indicator only.

**Channels.** WX1 through WX7 are positions in ascending frequency order,
starting at 162.400 MHz and ending at 162.550 MHz. The test starts on WX4,
162.475 MHz, and stays there. Each knob click moves one channel, with wrap,
and clicks between two polls all count. Each FM channel uses 25 kHz
bandwidth. PTB19 selects VHF low. PTB4 rises only after a successful tune
and drops before retuning.

**Levels and squelch.** Register 0x1B is read about 100 ms after a tune,
then about every 100 ms. SIG and NOISE are raw unsigned bytes. Dashes mean
no sample yet for that channel. After a return to a channel its old pair
shows until the next sample. The squelch opens after two samples in a row
with noise under 50 and shuts after two over 55. The screen shows SQL OPEN
or SQL SHUT, also with the sound off.

**Sound.** SOUND ON at start. One press of MENU alone toggles it. A key held
since power-on, or MENU together with another key, does nothing. Keys are
scanned with each redraw, about every 100 ms, so a very short tap can be
missed. While the lower side key pauses the redraws, MENU has no effect.

| Sound | Order |
| --- | --- |
| On, built-in speaker (PTB16 = 1) | PTB17 high (RF chip audio), 0x30 = 0x7026 (unmuted), then PTB2 high, PTB10 low |
| On, accessory (PTB16 = 0) | PTB17 high, 0x30 = 0x7026, then PTB2 low, PTB14 low |
| Off, either | PTB10 high, PTB14 high, then 0x30 = 0x70A6 (muted), then PTB17 low. PTB2 stays as it is |

PTB16 is the accessory detect input, read on every poll. If it changes while
sound is open, the open output closes first and then the other one opens.
There is no debounce. The accessory output has not been tried on a radio.

Before the chip is set up, PTB20 and PTB21 are driven low and LINEOUT_CTRL is
cleared, once. The shared driver's state writes have the mute bit clear, so
both amplifiers stay off during the whole tune and the chip is muted again at
its end. Then the six stock audio values of section 7.12 replace the shared FM
table's, on every tune. A failed write there is a fault like any other.

board_rf_safe holds both amplifiers off (PTB10 and PTB14 high) and PTB17 low too. It runs at
start, on every fault and in every stop. On a power switch-off, display
fault or low watchdog budget the order is amplifiers off, chip muted, PTB13
released. A clock fault skips the mute because the bus timing is unknown.

For the bench, start with the volume knob low. The knob works on the
amplifier itself. RX FAIL ends reception until a
restart, with the speaker off.

### RAM startup faults

After shutdown on a failed start, the RAM main attempts one ASCII hex
digit on UART0 at 115200 8N1. It gives up on a busy port. A clock fault
may prevent reception. This is separate from the earlier bench reporter.
The digit is the panel_guard.h enum value.

| Digit | Meaning |
| --- | --- |
| 1–4 | Profile, panel, power, watchdog respectively |
| 5–8 | Clock control, PLL, divider, gates respectively |
| 9 | Lock |
| A | Shared mux or DB0 low before startup |
| B–E | LCD, mux restoration, reset, wait respectively |

## CK803S panel size check

Run `make -C boards/hd2v3 target-check` with the project toolchain on
PATH. The target builds the assembly check and 25 C objects including
the receive, GPS and power experiments. It separately links a relocatable
panel object rooted at the three startup functions and one test workspace.
The check requires the RF shutdown hook in `.ramfunc` and no undefined
symbols in the panel object. Per-function stack estimates are in the
generated `.su` files. They do not include the complete call chain.

Measured with Binutils 2.43.1, GCC 14.2.0 at -O2 and Newlib 4.5.0.20241231
on the CK803S soft-float target, with unused sections removed.

| Panel object | Bytes |
| --- | ---: |
| Code and read-only data including the RAM function | 19,923 |
| Initialized writable data | 0 |
| Zero-initialized data including the workspace | 10,467 |
| Workspace alone, already counted above | 10,304 |

The shutdown hook occupies 110 bytes in the RAM function section. A final
link must provide its execution space in RAM. These totals exclude final
alignment, the CPU entry, stack, hardware bus callbacks, the RTOS and
unrelated drivers. There is no physical panel binding, memory placement
or hardware boot result in this test.

## Offline startup layout test

Run `make -C boards/hd2v3 layout-check` with the same toolchain. The test
links the shared CPU entry, panel object and a C startup check. The host
inspects the temporary ELF and removes it without running it or exporting
a binary. The test main returns to the reset loop without peripheral I/O.

The link requires contiguous copied sections and keeps main in XIP flash.
The C check compares RAM code and initialized data against their load
bytes and checks every byte of BSS for zero. It requires trusted, readable
spans and has no check for corruption shared by both copies. Its host build
receives the reset trace output and load bytes from the same temporary ELF.
The host toggles the low bit of each of 10,592 RAM bytes individually,
checking the returned error class and restoring the byte after each test.
The 112 RAM code bytes include padding. Actual CK803S execution time and
watchdog margin are unknown. No clock setup or panel startup is attempted.

Do not use this test script as a radio memory map.

The fixture models a 32 KiB XIP budget from the inferred 0x0300D000 entry
and a 16 KiB RAM budget from 0x00010000 with the top 4 KiB reserved for
the stack. Both sizes are test choices. The test stack top 0x00014000
differs from the older V3.1.9 application. These choices establish no
physical memory sizes, erase boundaries or actual stack requirements.

The host checks separate executable code and writable data segments,
matches the ELF load addresses to the shared startup copy symbols and
models the RAM initialization against a prefilled buffer. The CK803S
fixture uses 20,288 load bytes and 10,592 RAM bytes before the stack,
leaving a 1,696-byte gap. Negative cases require rejection of an earlier
entry, stack overlap, gaps in RAM or load addresses and flash overflow.

The reset trace follows the source instructions of the shared crt0.S up
to the call to main. It checks the stack pointer, PSR, interrupt mask,
word writes, final RAM against the ELF segments and the return trap.
Six mutations cover an incorrect stack pointer, skipped copy, wrong
source, nonzero BSS fill, stack overwrite and missing interrupt mask.
This source model cannot check encoding, hardware timing or the actual
bootloader jump. The guarded host test separately uses the board RF hook
on simulated registers. It starts with TX controls asserted and injects
lost output state on power-fault release. Shutdown must restore the
inactive register values before the next backlight callback.

An actual reset test still needs independent evidence of the bootloader
handoff, RAM reservations, clock source, watchdog, power latch and panel
bus. No clock or power configuration from another radio is applied here.

## Offline reset and watchdog timing

The host checker receives the modeled PSR and stack pointer immediately
before the call to main. It expects 0x80000100 and the aligned stack top.
The incoming bootloader register state remains unknown.

The [watchdog model](../../docs/spec/watchdog.md) supplies a test case
from another board. A 35-bit load of 0x7fa472800 at 24 MHz gives 4000 ms.
The helper rounds down at the supplied upper clock bound and subtracts
an upper bound on time since reload. Unknown or expired budgets return zero.

Before the first panel reset and at each service check, the guard
requires more than the remaining requested waits plus the reserve.
It checks available time before subtraction to avoid unsigned wrap.
The minimum starting budgets below assume a synthetic 15 ms reserve.

| Reset low | Panel types | Requested waits | Minimum starting budget |
| --- | --- | --- | --- |
| 11 ms | 0 and 1 | 382 ms | 398 ms |
| 11 ms | 2 and 3 | 182 ms | 198 ms |
| 20 ms | 0 and 1 | 391 ms | 407 ms |
| 20 ms | 2 and 3 | 191 ms | 207 ms |

At each limit, an extra millisecond in the first wait blocks the next reset edge.
These thresholds exclude CPU and I/O costs. A real provider must
bound those costs and refresh its lower bound at every check.
Recheck the delay totals whenever the shared driver changes.

These host checks provide no on-radio measurements.
The helper never accesses the watchdog. The separate relocatable link with
libgcc checks arithmetic dependencies outside the panel size estimate.

## V3.2.1 reference package

The supplied December 24 archive contains a changelog and one application file,
`AilunceHD2_Ver_3.2.1_2026_12_24App.bin` (909,708 bytes). The changelog lists
December RTC and UTF-16 Talker Alias fixes. It does not identify a PCB revision.
Keep the original package outside the repository.

From the repository root run
`python3 boards/hd2v3/tests/image_info.py /path/to/package.zip` or supply a local
`.bin`. Exit codes are 0 for an exact reference match, 1 for an unknown file
and 2 for input errors. Neither a filename nor an exact match establishes the
image installed on a radio or permission to flash.

The reference has 168 distinct aligned pointer values targeting the starts of
NUL-bounded printable ASCII runs of at least 12 characters at a candidate base
of `0x0300D000`. The next candidate, `0x0300E000`, has 39 across the same
4 KiB grid in the first MiB of the program window. This supports the earlier
base estimate. The implied exclusive file end is `0x030EB18C`. Neither address
defines safe erase limits or establishes bootloader behavior. The classifier
uses size and SHA-256 only. The address ranking is diagnostic.

## Offline recovery file check

Run from the repository root with local files only.

```sh
python3 -B boards/hd2v3/tests/recovery_check.py reference.zip core-snapshot.json
```

The application comparison accepts the reference ZIP or extracted BIN.
The inferred V3.2.1 file interval is [0x0300D000, 0x030EB18C). Treat the
52 KiB preceding it as reserved. The end of the file does not define
the partition end, erase alignment or available space. Leave the linker
and flasher disabled until those limits are independently verified.

The second input is the MM-HD2-v4 core export. The check verifies the
embedded SHA-256 against the compact snapshot object, page lengths, block
order, version fields and zone membership against channel slots. It tests
both 48-byte and 80-byte records after the 130-byte zone header. A single
consistent format returns 0, ambiguity returns 1 and invalid or unsupported
inputs return 2. The checksum detects accidental changes only.

The report counts active channels and zones. For an unambiguous layout it
also counts zone memberships and distinct channel slots referenced by zones.
A channel in two zones contributes two memberships but only one distinct
slot. The extended report counts zones using more than 16 positions and
memberships past position 16. These counts cannot predict how an incompatible
reader will interpret the different record stride. The core profile excludes
the type 31 address book. The report does not print names, IDs or frequencies.

The tested unit uses extended records. Preserve its working application,
the exact extended firmware build or reproducible build inputs, the CPS
project and separate contacts export. The stock reference digest cannot
identify the installed build or establish 32-channel support. Never load
the diagnostic JSON into a flasher. No exit code authorizes flashing.

A silent listen-only session was also reported on IAP 1.0.03. Silence
alone is inconclusive. The menu observation above does not prove that a
failed application can be restored with the cable.

## Read existing samples

The offline tool compares three sets of hexadecimal register values, each in the order
IO_DIPLEX1, GPIO B direction, GPIO B external levels. Supply idle, held, then released.
For example, these synthetic values exercise a single active-low transition.

```sh
build/hd2v3-bringup/identify 0 0 A80 0 0 880 0 0 A80
```

The example reports PTB9. This does not assign a key. A matching return to idle,
stable mux and input directions are required. The program accepts no serial connection
and cannot obtain samples from a CPS backup. Do not key a live transmitter to collect data.

## Observations from the US GPS unit running V3.2.1

The main board reads **HD2PD 202404** and the front board reads **LHD2PA 202212**.
Treat these as printed identifiers. Their relationship to production dates
and other V3 variants is unknown.

- The front board carries a **ZHONGXINGYU ZXY1612U7M3LF** GPS module.
  Trace the connection from this board before assigning a UART or power pin.
- The soldered orange flex beside the GPS module has 20 contacts marked
  1 through 20 at the ends. The marking appears to read `177A20F125SP CY`.
  The middle characters are uncertain. This does not identify the LCD controller.
- The small daughterboard at the lower left of the main board reads **BTA512**,
  consistent with the Bluetooth candidate in the hardware draft.
- The device between the two mounting holes beneath the metal plate reads
  **RENESAS RQA0011**. The [Renesas RQA0011DNS datasheet](https://www.renesas.com/en/document/dst/rqa0011dns-datasheet)
  lists this marking for an RF power MOSFET. This is evidence for the transmit
  power stage. The bias control, enable polarity and output calibration remain
  unknown. Keep TX disabled and restore the plate before any powered tests.

With the knobs at the top and the wide ribbon socket facing the viewer,
use these local labels when comparing photos of HD2PD.

| Labels | Location | Order |
| --- | --- | --- |
| A1–A7 | Vertical white outline to the left of the via array | Top to bottom |
| B1–B6 | Horizontal row above the array | Left to right |
| C1–C2 | White rings immediately above the wide socket | Left to right |
| D1–D4 | Below the socket, above the HD2PD text | Left to right |

These labels describe positions only. No ground, supply, serial or debug
signal has been identified on these pads. Leave them disconnected.

## Front panel and radio hardware

The unit label gives FCC ID **2A3OOHD2**. The owner reports a 1.77-inch
160 × 128 color panel. [Ailunce's V3 comparison](https://www.ailunce.com/blog/m8-ailunce-hd2-v3-upgrade-details-and-version-comparison-guide)
identifies the generation by the firmware prefix and describes better text and
color. It rules out updating a V2 radio to V3. The exact controller, orientation,
pixel offsets, RGB order and backlight circuit still need verification on V3.
Do not copy a V2 initialization sequence based on screen size.

### Processor side of HD2PD

The large package reads **HR_C7000**, matching the processor and DMR baseband
target. The RF package carries the **AT** logo and **1846S** marking. Use
AT1846S for this unit when comparing against the older draft's RDA1846S
description. The adjacent can reads `26.00AN`. Verify the actual reference
clock and bus wiring before using the simulated driver's settings.
The photos do not establish the broadcast FM part or the functions of the
separate `AUDIO-K` and `LN4898` packages.

With the knobs at the bottom, the two serial NOR devices are distinct.

| Location | Package marking | Device family | Nominal capacity |
| --- | --- | --- | --- |
| Above the HR_C7000 | GigaDevice 25Q16CSIG | [GD25Q16C](https://www.gigadevice.com/product/flash/spi-nor-flash/gd25q16c) | 16 Mbit · 2 MiB |
| Beside the round cell | Winbond 25Q512JVEQ | [W25Q512JV](https://www.winbond.com/hq/product/code-storage-flash/qspi-nor/w25q-jv/) | 512 Mbit · 64 MiB |

Treat the smaller device as a boot storage candidate and the larger as a
data storage candidate. Neither role is verified. The draft's PTA18 data
flash select has not been traced to either package on this board.
Before assigning partitions, correlate each chip select with independent
read evidence. A 24-bit byte address covers only 16 MiB. Verify addressing
above that boundary before accepting a full Winbond backup. Repeated banks
could indicate address wrap. Preserve both originals and keep writes disabled.

### Display and keypad checks

The candidate display adapter uses a 10,240-byte indexed frame buffer supplied
by the caller. A 16-entry palette expands each frame to 20,480 RGB565 pixels.
No physical bus is bound. The host test supplies a simulated ST7735-class bus
and exercises the shared driver. It checks the transaction boundaries, reset
sequence, full frame, final row and backlight control. A successful run cannot
identify the LCD. Any future physical bus must hold the shared pin lock for each
transfer and drain the controller before releasing the pins.

The keypad decoder takes one idle and four row samples from port C. Each
sample contains IO_DIPLEX2, GPIO direction and external levels. It assumes
active-low rows and columns with the eight LCD data lines in GPIO mode.
Bit 4r + c identifies a position for row r (PTC11–14) and column c (PTC7–10).
The decoder masks columns already low at idle and rejects duplicate rows,
mixed display data and invalid drive directions. It never drives a pin or
assigns a position to a radio function.

## Startup panel bench test

**V3 failure test.** Simulate LCD readiness stuck low. Expect a dark
screen with PTB13 released and the watchdog still armed. If power remains,
expect a restart about 4 s after arming or the last successful feed.
Repeated failures can cause a reset loop. A clock rejection before arming
releases PTB13 with the watchdog stopped. The host checks register state
and timeout only, with no physical reset measurement.

After the Linux checks, run
`build/hd2v3-bringup/test_panel /tmp/hd2-panel.ppm` from the repository
root to capture the simulated panel output. A second argument is a file
name prefix for the four listening screens (sound on or off, squelch open
or shut). This board-only fixture runs
before any UI framework. It has no reset vector, radio tuning, storage,
live key scanning or transmit path.

The caller keeps one startup workspace alive until shutdown. The host
uses 10,304 bytes including the 10,240-byte indexed frame. A compile-time
limit of 10,304 bytes covers this structure only, so it is now full. Font data, palette,
adapter globals, call stack and the test harness are separate.

The fixture checks the RF shutdown call, dark backlight during setup,
panel clear and first full frame before requesting 35 percent brightness.
The basic panel test substitutes a counter for RF shutdown. The board test
separately exercises the real hook against simulated registers. Neither
test measures an electrical signal. The backlight callback must work
before panel initialization. Panel writes have no acknowledgement.

The host fixture starts with an unread RF field. Only the RAM entry
requests the ID. Invalid input samples shut down the test.
The TX OFF label describes the test design only.

## LCD controller simulation

Use `hd2_lcd_start` and `hd2_lcd_observe` together with one workspace.
Call `hd2_stop` before releasing it. The adapter replaces the candidate
bus and limits each hidden offset to one visible dimension to bound
the clear time. No physical provider is installed.

The provider must check power, clock readiness and watchdog budget even
during transfers. Waits are split into at most 10 ms per call. Acquire
must check controller readiness with a timeout and leave the keypad
available on failure. Finish must drain pending writes and restore the
keypad pins even on error. All hooks must return promptly. A failed
check blocks further writes until restart and requests darkness.

The host captures writes from the HR_C7000 LCD driver. It checks RGB565
byte order, red/blue exchange, forced RGB, bus ownership, and failures
during reset, waits, acquisition, drain, pixel output and observation.
It cannot verify panel identity, physical timing or actual pin release.

V3.2.1 uses 11 ms high followed by 11 ms low on PTC2. The HD2 adapter
extends the initial high interval to 11 ms for all experiments.
The shared driver requests 20 ms. The HD2 adapter requires an explicit
`reset_low_ms` of 11 or 20 for the low pulse. The host checks the three edges and compares every command and
data write through the initial frame between both runs for each type.
For candidate types 0 and 1 the first command is Sleep Out (0x11).
[ST7735S v1.3, section 9.17, note 7](https://e2e.ti.com/cfs-file/__key/communityserver-discussions-components-files/908/ST7735S_5F00_v1.3.pdf#page=93)
requires 120 ms from reset release to that command. The HD2 adapter
extends the initial recovery wait from 20 to 120 ms before acquiring
the bus. The later 120 ms delay after Sleep Out is separate. Host tests
timestamp both intervals in requested wait time and interrupt each
recovery slice. Types 2 and 3 start with 0xFE and retain their previous
experimental timings pending identification. The ST7735S limits have
not been verified for those variants or for the installed module.

The shared driver stays unchanged. Verify electrical timing on the board
before enabling an image target.

## Guarded keypad handoff

The optional `hd2_guard_start` entry wraps the LCD adapter. Continue with
`hd2_lcd_observe` and stop with `hd2_stop`. Use one caller before scheduling.
The generic fault tests supply synthetic profiles. The V3 test uses section 7.

The guard checks for a locked PLL and a completed clock switch, then
compares the PLL, divider and clock gates with the supplied profile.
The caller must independently establish the oscillator frequency, power
sense, LCD timing and control pins before using these checks. The guard
never programs a PLL, changes a power latch or feeds a watchdog. The V3
entry sets PTC0 high once before starting the guard.

Read `hd2_guard_fault()` after a failed guarded start or redraw. It
keeps the first guard failure through bus cleanup and shutdown. A new
guarded start clears the prior code. See panel_guard.h for the enum.
Invalid input samples can stop a redraw with no guard fault. The host
suite exercises all 14 guard diagnostics. The host guard test intercepts
IO_DIPLEX2 reads to model each of the eight shared lines failing to
return to GPIO mode, both alone and after an earlier LCD fault. It
checks lock release, a dark backlight, shutdown and rejection of a
retry while the line is still unavailable. This injection exists only
in the host test. Physical pin state remains unverified.
No fault data is sent over the cable.

Each power and budget sample must be fresh. Reserve enough milliseconds
for the longest uninterrupted step (including a wait of up to 10 ms),
failure cleanup and timing uncertainty. A remaining budget at or below
the reserve aborts the operation. The caller must ensure register access
and cleanup remain possible throughout that interval.

With the shared lock held, require all eight lines in GPIO mode and
an already enabled, ready LCD controller. Fail immediately on a busy
lock or missing readiness. Save and clear IO_DIPLEX2 bits 3–18 for each
transfer. Drain writes, restore the saved fields and check readback before
unlocking, including after a transfer fault. GPIO directions, pin levels
and unrelated mux bits are left alone. The keypad owner must park its
lines safely before it releases the lock.

The Linux test maps anonymous memory for the system and LCD registers.
It rejects all 255 unexpected initial mux patterns and injects loss of
PLL lock, mux ownership, controller readiness, power or watchdog margin
during transfer. These checks cannot measure physical bus timing or
prove that this mux assignment matches the V3.2.1 unit.

## Receive and power experiments

The host checks run the shared AT1846S driver against a simulated register bus.
The test fixture starts after chip initialization. It covers FM and DMR tuning,
the 400 MHz band transition and communication failures. The receive path is
disabled before tuning and enabled only after successful programming. If the bus
fails, an idle command may never reach the chip. The external receive gate and
the independent transmitter shutdown hook serve different purposes.

The 136–174 and 400–480 MHz windows are test inputs only. No board wiring,
reference-clock corrections, audio routing, DMR synchronization or hardware
startup sequence is established by the tests.

The battery helper interpolates millivolts only inside two supplied calibration
points. Neither a timeout nor a saturated ADC value is a usable measurement.
The numbers in the tests are synthetic. Do not use them as a shutdown threshold.
The separate V3 conversion below needs comparison to a calibrated meter.

## Keys that can be set

Settings > Keys lists SK1, SK2 and Top, each with a row for the press and one for the hold. What is stored there wins. "Default" is:

| Key | Press | Hold |
|---|---|---|
| SK1 | Monitor | Monitor |
| SK2 | A/B | Dual watch, or scan in a build without it |
| Top | Power level: 0.5W, Low, Mid, High, then 0.5W again | Monitor toggle: digital monitor on or off |

The top key, marked as an emergency key, never sends an emergency unless the user sets that. It no longer steps the zone.

- **Power level.** For now, as the Power tile does it: a toast and Home show the level. In dual watch it is the selected side's. Ignored
  while transmitting. A receive-only build has one level and says so.
- **Monitor toggle on DMR.** Every talkgroup, slot and color code. A toast says on or off and Home shows DMon. It ends with the channel, the mode
  or a restart, unless Settings has "Monitor by default". In dual watch each side has its own.
- **On FM.** The squelch is held open until the next hold. Home shows MON, and there is no toast. It lasts through channel changes, not a restart.
  Dual watch stays on the selected side meanwhile. On a DMR channel it acts as digital monitor, and a hold ends it there.
- **On P25, NXDN and YSF.** No effect on the sound: only the MON mark, and scan and dual watch stand still.
- With the keys locked both only show the lock's toast. A hold during an APRS packet stops the packet, as other keys do.

## Dual watch

The normal build alternates between A and B on one receiver. While idle it spends
about 400 ms on each side. This target comes from the stock timing estimate in
[§7.18](../../docs/spec/hardware-hd2v3.md#718-dual-watch). A call, transmission or
reply delay keeps the receiver on one side. You can miss traffic on the other side,
including short calls. The existing dual delay setting controls the wait after activity.
Both receive-only GPS profiles default to dual watch off. The APRS transmit trial has it on: the user's setting starts and stops
it, as on the other radios. In that image it shares the receiver with APRS:

| While | Dual watch |
|---|---|
| The APRS map tracks stations | Is paused. Home and the map say so ("Dual watch paused: APRS", "A/B paused"). It continues with the same pair when the map is left or PTT is pressed |
| A packet of ours goes out | Stands still from the channel check until the receiver is back. A call, its reply delay and an answer to our text come first |
| Side A or B is on the APRS frequency | Runs. A packet that starts during that side's 400 ms is heard whole, one that starts on the other side's turn is lost. Use the map's tracking to hear them all |

A text or a private call on the side that isn't selected is acknowledged and heard there. PTT talks on the selected side. Opening
the text selects its side. "Dual watch talk back" in Settings > Talk & listen does the same for 10 s after a call. It is off by default.

## Bluetooth headset

In the APRS transmit trial only (`CONFIG_BT_AUDIO`, spec [§7.22](../../docs/spec/hardware-hd2v3.md#722-bluetooth-audio-module)). **Never run on
the radio.** The radio's sound to a headset, and its microphone. Off until the user turns it on.

| Where | What |
|---|---|
| Settings > Connections > Bluetooth headset | On gives the module power and has it look for a headset. Stored |
| Settings > Connections > Pair headset | OK presses the module's key for 500 ms again. The row says Off, Waiting or Connected |
| Home's top line | The Bluetooth symbol while on, a dot either side once connected |
| Diagnostics, the GPS and APRS page | `bt conn pin1 out1 key1 up1`: the state, the status pin as it reads now, sound going to the module, key pulses and connections since start-up |

- With a headset connected, FM, DMR, beeps and alerts play there and the radio's speaker is off. **That includes emergency and low battery
  tones**: one sound path carries them all. Their screens show as before. A headset that drops gives the sound back to the speaker
  within about 0.15 s, in the middle of a call too.
- Talking takes the radio's PTT. The headset is silent meanwhile. **Settings > Connections > Headset mic** chooses the microphone: Off, the
  radio's own, as before. On, the headset's (0x3A). On + accessory, the same with 0x30 held low during the transmission, **for the bench only, to
  be removed once the radio has shown whether it matters**. Voice only: packets, texts and answers never have it.
- Not known: whether 0x3A cuts the radio's own microphone or both are heard. Compare them **without transmitting**: headset connected, Headset mic On,
  Diagnostics, `*` to the page with the `bt` lines. `mic 45 pk 1200 3A=1 30=1` is the level at the codec's input (0 to 100), the last 10 ms' peak and
  the two pins. 0x3A is up while that line is shown and nothing is received. In FM the microphone reaches the RF chip by another way (0x31), so
  this answers which microphone is live, not the FM level. 0x30 isn't driven here.
- **Not there:** PTT from the headset (no pin for it is known).

## Radio-wide GPS trial

Build with `make -C boards/hd2v3 image-check CONFIG_GPS=y HD2_TX=off`.
The shared driver probes UART2 at 9600 baud for five seconds. After detection, Settings →
Location → GPS controls PTB15 across channels. Only PTA11 is routed. Shutdown disables
the UART interrupt and supply 50 ms before RF shutdown. This profile defaults to dual
watch off for GPS testing. APRS stays off.

One private install by Joseph can cover these outstanding checks. On three cold starts,
record the first valid sentence time on diagnostic page four. This measures the first
successful poll, with 20 ms polling and startup scheduling latency. Record any timeout
separately from time to a position fix. Without sending coordinates, check the position
screen, change channels, switch GPS off and confirm the fix clears. Enable it again and
confirm fresh reception. Power down and confirm normal shutdown. The UART interrupt
is masked while off, so this cannot settle the earlier off-state electrical observation.

## GPS receive-only bench test

Use `make -C boards/hd2v3 image-check HD2_GPS_TEST=on HD2_TX=off` from the repository root.
This optional build measures the owner's §7.17 findings. Normal builds leave GPS off.
No module commands, coordinates on screen, automatic packets or RF transmission.
At startup, UART2 listens with PTB15 low for at least three seconds. The radio then
raises PTB15 and keeps listening until shutdown, even after five seconds of silence.
Only PTA11 is routed for receive. PTA12 is left alone.

Outdoors with a clear sky, open Diagnostics and press `*` three times. On page 4 check

- `GPS UART2 ON` and the saved off interval. Record off bytes and errors separately.
  A held-low UART line can produce framing errors without usable data.
- Increasing on bytes and checksum-valid lines (`ok`). `bad` counts rejected lines,
  `err` flagged UART characters and `lost` ring overflow. Record any nonzero counts.
- `first ms` from power-on to the first valid sentence processed by the radio task.
  This includes polling latency. It is independent of time to satellite fix.
- Up to twelve distinct talker and sentence IDs, with + for additional types.
  RMC/GGA counters require a parsed sentence of at least twelve fields.
  `fix yes` requires a valid RMC A in the last three seconds. This short freshness
  window is for diagnosis. Satellites come from the last parsed GGA.

On December 29 the owner observed a seven-satellite fix and a first valid sentence at 422 ms. The off window recorded one byte and two errors. See HANDOFF-LOG.md for the follow-up.

Save a photo after first reception and another after an outdoor fix. If no data
arrives, record the page after a minute. A nonzero off count, UART setup error,
persistent data errors or missing fix needs investigation before APRS integration.

## GPS capture check

After the host tests, feed an existing NMEA text capture to the offline reader.

```sh
build/hd2v3-bringup/gps_replay < capture.nmea
```

Only counters are printed. A checksum-valid sentence indicates data reception.
Only parsed RMC or GGA reports with a fix contribute to fix_sentences. Multiple
sentences may describe the same fix. Exit status 0 means at least one valid
sentence, 1 means none and 2 means an input error. The replay has no timing
information. The separate simulated power test exercises the shared platform's
five-second discovery window, including a disabled user setting and timer wrap.
The UART and supply findings still need verification on the radio.

## Before integration

Check the target against the board markings above and confirm GPS wiring. Establish a recovery path and verify
the application boundary, calibration locations, boot pin multiplexing, clock and power
hold before building a bootable target. Verify the PA and TX switch stay inactive under
reset and fault conditions on an isolated bench. Leave flash writes disabled.
Identify side keys, encoder phase and LCD controller independently.
Do not derive the V3 wiring or updater from a V2 image.

### APRS receive and map trial

Build with `make -C boards/hd2v3 image-check CONFIG_GPS=y CONFIG_APRS=y HD2_TX=off`.
Run `make -C boards/hd2v3 full-test CONFIG_GPS=y CONFIG_APRS=y` on the host.
The unlisted board uses the reserved placeholder for local processing only.
It has no assigned transmit identifier. Leave dual watch and all sending off.

On one install, tune the North American APRS frequency (144.390 MHz, wide FM,
no tone). In Tools → APRS confirm the frequency and turn on Mute APRS audio.
With the VFO still tuned, check Diagnostics page four. Blocks should increase
and peak should rise above zero with audio. Record lost blocks, failed starts,
frames and FCS errors. Use Tools → APRS → Stations heard to check reception.
With a GPS fix, open APRS map, select 1 for tracking and check a station with
a position. Exit and verify return to the prior channel. An empty map alone
cannot distinguish quiet air from an audio or decoder fault.

### APRS transmit trial

Unproven on the air. GPS, APRS both ways, FM and DMR in one image. The facts, limits and what has to be measured are in
[spec 7.20](../../docs/spec/hardware-hd2v3.md#720-aprs-transmit-trial). The receive-only build above is unchanged.

```sh
make -C boards/hd2v3 full-test CONFIG_GPS=y CONFIG_APRS=y HD2_TX=on HD2_APRS_TX=on
make -C boards/hd2v3 image-check CONFIG_GPS=y CONFIG_APRS=y HD2_TX=on HD2_APRS_TX=on
```

The image also has dual watch, zone sharing, satellites and a debug link that can't write the chip's registers
([PARITY.md](PARITY.md)).

All four switches are needed. APRS or GPS beside a transmitter without `HD2_APRS_TX=on` still stops the build, and the UART
diagnostic stays receive-only. Every build writes the same file, so copy the image before the next one.

| Item | In this build |
|---|---|
| Destination | `APRDFH`. The board stays out of the registry (`BOARD_APRS_TOCALL` in config.mk) |
| APRS settings | Start over: what another build saved isn't taken. Set the region, SSID and mute again. Position settings stay |
| Power | 0.5 W to start with. Tools > APRS > Power steps through As channel and the four levels. **As channel can mean High** |
| Automatic beacons, boot, after PTT | off. Send position now sends one |
| Callsign | from Settings > My radio or the codeplug. Without one nothing goes out |
| Position | a GPS fix not older than 60 s. A fixed position set in Settings > Location is sent as it is |
| Acknowledgments | **automatic**: a message to our callsign with a number is acknowledged on the air while the radio listens on the APRS frequency, automatic beacons on or off. They pass every check of a packet. TX inhibit in the settings holds them back, as it does all packets, and a receive-only build has no way to send them |
| KISS on USB | off. Turned on, a program on the cable can send frames under our callsign |
| PTT during a packet | stops the packet. The voice needs a new press after 0.3 s |
| Level | `HD2_APRS_AMP=28`, an estimated 1.5 kHz at 25 kHz. Not in the menus: another value is another build |

The fourth Diagnostics page is the transmitter's, the fifth has GPS, APRS receive and packets:

| Line | |
|---|---|
| `pkt sent 3 ref 1 cut 0` | whole packets, refused or failed before the carrier, cut on the air |
| `pkt band` | how the last one ended: `sent`, `stopped` (PTT or a key), `cut by timer`, `RF chip lost`, or why it was refused: `band`, `length`, `PTT down`, `not in FM`, `battery`, `no level`, `wait`, `busy`, `driver`, `speaker on`, `RF chip` |
| `air ms 1010 tones 900` | how long the carrier was up, and how long the tones take. Far apart: the tones stalled. The FIFO has no underrun flag to count |

First try, in this order, on a dummy load, with the owner's word:

1. Check on page four that the last transmission is `none`. In Tools > APRS check Automatic beacons Off and Power 0.5W.
2. Set the callsign, region and SSID. Wait for a GPS fix.
3. Send position now, once. Page five: `pkt sent 1`, `air ms` about 100 above `tones`. Page four: 30=4046, 0A=4381.
4. A second radio beside it: tones, not a bare carrier. Then its decoder. Measure the deviation if possible.
5. FM voice, then a DMR call, then reception of both and of a packet.
6. A message to and from a second station, with its acknowledgment.
