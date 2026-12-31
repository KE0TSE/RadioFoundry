<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 MM ComTech -->

# MM ComTech · Ailunce HD2 V3 progress log

Updated December 30, 2026

## Resume here

**December 31 · DMR start tone fixed, and six features added, none run on the radio.** The start tone was silent in DMR: the speaker now opens
before the first burst. New: MDC-1200, frequency search, broadcast FM, the DCS turn-off tail and the receiver's sleep. README "MDC-1200, broadcast
FM, frequency search", sizes in "Build options". Check in this order: DMR start tone. 99.5 MHz or another local station in the VFO. The
search with a second radio. On a dummy load at 0.5 W: MDC-1200 at press and release read by another radio, then a DCS channel's end.
Battery saver last: does the first second of a call come through.

**December 30, 20:40 · For Joe's next update, nothing below has run on the radio.** Also new: Speaker EQ, Mic EQ and Receive
sensitivity on, NOAA weather alerts, and the start and end tones on the speaker in P25, NXDN, YSF and D-STAR (they were skipped
there; those modes take the DMR output). `options.json` lists the extras for the web flasher (`main`), which needs the new
`tools/fork_build/worker/worker.js` pasted into the build service once. Check FM voice first: its key-up changed.
Still to do: the items PARITY.md marks as waiting for a bench or a hardware fact.

**December 30 · Hotspot and SFR on, four build options, none run on the radio.** `HD2_OPT_ARS`, `_EMERGENCY`, `_TRUNK` and `_NET`, off by
default, for the web flasher to tick. README "Hotspot and repeater" and "Build options". Remote monitor isn't an option: the core has none.
First on a dummy load at 0.5 W: an SFR channel with a second radio talking, and how many of its bursts come back.

**December 30 · Five DM-32UV features added, none run on the radio.** Speaker mute, Freq trim, Spectrum scope, FM transmit tones and
DTMF. README "Tones in FM voice". First bench check, on a dummy load at 0.5 W: 1750 Hz during PTT heard as a clean tone on a second
radio, then voice again.

**December 30, 16:50 · Two things wait for a radio check.** Power trim VHF and UHF (09086b14: dummy load and wattmeter), and
the street map under the APRS map (the newest commit: `docs/spec/aprs-map.md` 6). The map is made and written in the
Codeplug Editor's Map tab, which is on `main`. The display pass a3200a46 is in between and is kept as it was. Joe's
next step is the Fork web site workflow, then the HD2 update from the main web flasher.

**December 30 · D-STAR and MM Mesh in use.** Joe reports D-STAR transmits fine from the HD2, and that
everything is working after two causes outside this branch were found: the missing D-STAR voice came from the
DM-32UV (fixed in radioworks), and mesh texts failed because every radio had the same DMR ID on the mesh channel. See the
log. He confirmed at 16:15 that D-STAR receive works on the HD2 too.

**December 30 · Display and host checks.** See HANDOFF-LOG for the follow-up
to the baseline failures. The Text rate setting keeps its existing codeplug ID.

**December 30 · D-STAR and MM Mesh pushed as 0f0bb0d65.** Both are in the same
GPS/APRS image. See README for setup. D-STAR shares idle engine memory with
YSF and NXDN on the HD2. By the owner's request it now uses the selected power and
the standard 180 s voice guard, like the other modes.
Keep the hardware verification flag clear. MM2 relays can transmit automatically
on the dedicated channel. Use Client only for the initial texting test.

**Previous results.** Joe tested
P25, YSF and NXDN receive and reports live TX success with the half-watt trial. He also reports Bluetooth working and
DMR repeater audio working with the monitoring radio farther away. The diagnostics show the
expanded storage map and a running radio. The installed revision was not read back.
Avoid 5624aa2d. Earlier trial notes below are historical.

Port of MM ComTech (RadioFoundry) to the owner's Ailunce / Retevis HD2 GPS. The owner restored stock for comparison. Both chips are backed up.
Private HD2-FM-Voltage.html prepared from a45fab6. Retry passed. The owner subsequently installed d08c1c0 FM Trial 2.

**December 29 checkpoint** — GitHub merge 2bb53caa includes §7.17 and the 26 recovered changes.
Use DM-32UV behavior for shared settings. GPS is radio-wide. For dual watch follow
§7.18. Leave board.rx2 unset. Alternate every 400 ms while idle, hold through calls,
PTT and the configured reply delay, and skip other-side checks during that delay.
The dwell is an estimate. Keep dual watch disabled in the GPS trial.
**Next test image: the APRS transmit trial with dual watch** (December 29). Dual watch, private calls, automatic answers to our own
ID, zone sharing, satellites and a read-only debug link are in it. All of it is host tested only. Dual watch pauses while the
APRS map tracks and stands still during our packets (README "Dual watch"). What still differs from the build it is to match is in
[PARITY.md](PARITY.md). The "keep dual watch disabled" line above is for the receive-only GPS trial. The owner asked for it in this one.
**Top key** (December 30, owner's choice): press for the next power level, hold for digital monitor, in every image. It was previous and
next zone. Host tested only. Details in README "Keys that can be set".
**ID database room** (December 30, owner's choice): 21.4 MB instead of 4.6 MB, in 32 to 48 MiB of the data flash, in every image. The first start
checks once that this part is blank. Host tested only. README "Room for the ID database", spec §6.1.
**Bluetooth** (December 30): the radio's sound to a headset, and Headset mic for talking with the radio's PTT, in the APRS trial behind
`CONFIG_BT_AUDIO`, both off until the user turns them on. Host tested only. README "Bluetooth headset", spec §7.22. The other images are
unchanged but for the numbers of text keys. "On + accessory" is a bench value: remove it (`HAL_BT_MIC_LINE`) once the radio has answered.
**APRS transmit trial, code only** — `HD2_APRS_TX=on` with `HD2_TX=on CONFIG_GPS=y CONFIG_APRS=y`. Host tests and
image checks pass. **Never run on the radio, and the modulation route is unproven.** The owner approved APRS transmission, first
on a dummy load at 0.5 W. Read README "APRS transmit trial" and spec §7.20 first. Timer 4 is now the guard of every transmission
and counts a DMR burst's 35 ms too, so the HD2_TX=on image changed as well and wants a short voice and DMR check.
The receive-only images are byte for byte the same as before.
**Now installed** — 8df097b3 APRS transmit trial v2 replaced 3e2d5df. The owner reports every step passed (HANDOFF-LOG.md, December 30).
Before it: 3e2d5df APRS RX replaced 3188c1b GPS interface RX.
Joseph received his other radio’s station and verified Stations heard, the APRS
map, return to the previous channel, audio and shutdown. TX and dual watch
remain off. Packet reception rate is unmeasured.

**Earlier GPS checks** — 3188c1b replaced the 618eea6 diagnostic.
Joseph confirmed GPS across channel changes, clearing and reacquiring the fix,
Sky, Signal, Grid and shutdown. Status photos confirm 3D fixes with 6 of 10
and 9 of 13 satellites used. Three starts returned valid sentences in 517–518 ms.
The earlier diagnostic's
off-state UART observation remains unresolved because this driver masks interrupts
when off. See HANDOFF-LOG.md for the test conditions.

| State | What |
|---|---|
| Works on the radio | FM and DMR receive with voice, keys, screen, beeps, the owner's channels. FM and DMR voice transmit at the 0.5 W setting on 2 m and 70 cm into a dummy load, with bench builds since folded into the next line |
| Everyday build under bench test, power tile verified on VHF and UHF FM | `HD2_TX=on`, the everyday build: four power levels, DMR data that the user sends, repeaters, Mic gain (README "Transmit") |
| Owner confirmed on the radio | Two-way FM simplex, two-way DMR simplex, FM repeater and DMR repeater operation. Exact build and bands unspecified |
| Unverified separately | Higher power on P25, NXDN and YSF, CTCSS and DCS on transmit, the accessory output |

**Power levels first.** Owner completed the factory FM comparison. See the December 29 table in HANDOFF-LOG.md.
Power tile 1 used fractional drive. All four levels measured on both bands with whole-percent drive. High wattages taken at 3 s, photos from separate transmissions.
All six lower-level photos match whole-percent drive. Trial 2 installed successfully. All eight drive values matched. High readings fell on both bands. Owner accepted Trial 2 as the working baseline. Everyday TX builds now apply its one-point adjustment across both supported bands in FM and DMR. The installed FM trial remains limited to two test frequencies.
On a45fab6 VHF half watt was at the reported meter floor. UHF half watt and Low were below it.
`HD2_TX=off` is still the default build.

- [Branch](https://github.com/KE0TSE/RadioFoundry/tree/mmcomtech-hd2v3) · [Detailed board record](README.md) · [Hardware spec](../../docs/spec/hardware-hd2v3.md)
- Keep work on `KE0TSE/RadioFoundry` branch `mmcomtech-hd2v3`. Check
  the remote head and any newer log entries before editing. A local base
  checkout may be stale. Preserve unrelated edits and production builds.
- Read root AGENTS.md and docs/CLEANROOM.md. Follow MIT attribution rules.
- KE0TSE has approved studying the stock HD2 V3 firmware for this port.
  Keep firmware analysis separate from implementation. Record only hardware
  facts about pins, registers and timings. Implementers use those facts.
  Never include vendor code, disassembly or vendor files in the repository
  or handoff. Keep serial numbers, backups, keys and dumps out of commits.
  Do not upload user files to others.
- Keep this work in the KE0TSE fork on `mmcomtech-hd2v3`. Do not send
  findings, documentation or code upstream or open an upstream pull request.
- The owner installs every image himself, and gives his word before each new kind of transmission. Never an image of another model.

## Roles from here on

[CLEANROOM.md](../../docs/CLEANROOM.md) keeps the two jobs apart, so they are split between the assistants.

- **Spec side: Claude.** It has read the stock V3.2.1 image. It writes facts in
  `docs/spec/hardware-hd2v3.md` and answers questions about them. It writes no
  HD2 driver or start-up code.
- **How December 28 worked:** Claude ran a separate helper session as the code side. The helper wrote all code from the spec and never saw the stock image, its
  analysis or the owner's backups. Claude read the image, wrote the facts, reviewed the helper's code, and built and simulated the install pages.
- **Code side: ChatGPT from here on, or a separate clean Claude session.** One assistant at a time on this branch. It writes the board code from the spec, datasheets and
  this repository. It must not disassemble the stock image. If a fact is
  missing, add the question to "Questions for the spec side" below.

## Section 7 code checklist · completed offline

1. pins.h names PTB12 sense, PTB13 hold, PWM0 on PTA15 and ADC2.
2. v3.c asserts hold after clock setup, and rejects a switch held
   off for 510 ms of observed time. A low cancels the timer.
3. The 168 MHz profile checks only PLL bits 23–0 and divider bits 3–0.
4. Type 0 RGB at 0/0 uses 11 ms high and low, 120 ms recovery and
   inversion off. Both timing words use 0x050505. Transfers save, clear
   and restore IO_DIPLEX2 bits 3–18 including the read strobe.
5. PWM0 stays off until the frame completes. The test requests step 4.
6. The shared 4 s watchdog starts after sense setup. The budget
   tracks elapsed milliseconds. No implicit feed during panel delays.
7. ADC2 uses one sample first, then ten. See 7.5 for truncation. No trim.
8. Host, CK803S layout and V3 relocatable checks passed. No image built.

## Review of 87b5eb5 by the spec side · resolved offline in aa27f2d

Original review follows for context. See the December 28 log for fixes.

1. **CPU clock (likely stops the first boot).** `hrc_clock_init` sets the PLL
   only when the loader left the chip on its oscillator, or when
   `HRC_LOADER_CPU_HZ` differs from `HRC_CPU_HZ`. The HD2 build doesn't
   define it, so a loader that leaves another PLL rate makes
   `hd2_v3_start` return false with a dark screen. The DB25-D and GD-88
   IAP loaders leave 72 MHz. The HD2 loader's rate is unknown. Define
   `HRC_LOADER_CPU_HZ=72000000u` as those boards do: that branch then
   programs our PLL whatever the loader left. Add a host test that
   starts on a locked 72 MHz PLL.
2. **Keypad mux at entry (likely fault).** The guard needs IO_DIPLEX2 bits
   9-16 set before its first transfer. Stock leaves them clear between
   scans and the loader's state is unknown. Set bits 9-18, rows high and
   columns as inputs in `hd2_v3_start` (spec 7.6).
3. **Power switch.** Three guard reads happen back to back, so contact
   bounce can end a start. Count time instead: off for about 0.5 s (7.4).
   The 50 ms start-up check came from a spec mistake, now corrected.
   It does no harm if kept.
4. **Battery.** `hrc_adc_init` doesn't clear IO_DIPLEX2 bits 19-21. Do it in
   the board code. No trim (7.5).
5. **PTC0.** Drive it high before the LCD reset, as stock does (7.6).
6. **After a failed start** nothing feeds the watchdog, so the chip restarts
   every 4 s. Say so in the test plan, so it isn't mistaken for a crash.

Checked against the facts and correct: hold pin, PLL and divider masks,
LCD timing words, type 0 at 0/0, reset times, mux bits 3-18 and their
restore, PWM set-up, watchdog order and battery scale.

## Review of aa27f2d by the spec side · addressed offline in f22a0c0

All six fixes match the facts. Checked against spec section 7: the PLL path
from a locked loader clock, mux and pin set-up, the 510 ms switch timer, the
ADC set-up, both truncations and PTC0 before the LCD reset. Two new items:

1. **A failed start can leave the radio stuck on.** PTB13 is held high and
   the clock check returns before the watchdog is armed. The screen is dark,
   the knob can't turn the radio off and only pulling the battery ends it.
   Release PTB13 or arm the watchdog on every failed return, and when the
   switch reads off for 510 ms.
2. **There may be no need to flash the first test.** See the plan below.

## Recovery and first boot plan

The chip's ROM loader (spec 7.8) replaces the old plan of trusting the IAP
menu. Each step needs KE0TSE's OK. Stop if a step fails.

1. **Passed · listen at power-on.** KE0TSE received `02 24 00 03` then
   `00 10 00 03` 52 ms later at 115200 baud over the programming cable.
   Nothing sent. This supersedes the "not yet seen" note in spec 7.8.
2. **Passed · full 2 MiB read.** The universal v8 stub ran at 0x10000.
   CRC verified with zero repeats. The private backup includes the first
   52 KiB and the installed extended application at flash offset 0xD000.
3. **Passed with two corrections · panel diagnostic from RAM.** f22a0c0
   as pushed stayed dark. With the two clock checks corrected the picture
   came up and ran over 65 s (spec 7.9). 85279d3 has the fixes and passed
   on the radio with every input mapped.
4. Only then discuss writing flash, with the restore proven first.

## RAM-only build · updated offline in 24109c20

1. Failed hardware starts and sustained switch-off release PTB13. The
   pre-arm clock failure no longer strands the power latch.
2. ROM build assumes 24 MHz oscillator entry. Reset_Handler starts at
   0x10000. The link uses 30,816 load bytes, 10,560 BSS and 8,192 stack,
   totaling 49,568 bytes. Stack spans 0x1A1A0–0x1C19F. High-water use
   is unmeasured. The temporary ELF is deleted after checks.
3. Poll direct keys and encoder, scan the matrix, display voltage, feed
   after a guarded redraw or validated idle check while DB0 is low. No TX actions or flash target.
   No diagnostic binary published. See README for limits and timings.

## DMR bench result, December 28

- Without the modem's bias: no sync. With it (ba9eeca7) and `HD2_DMR_WORDS=stock`: **calls decode**, caller on the screen, no CRC errors.
  With the shared RF table: no caller. Stock's words become the default.
- With the codec started in steps (e04d5f8b, `steps`): **DMR voice plays**, with digital monitor on (`*`, 5 on a DMR channel). Without it,
  a call on another talkgroup than the channel's shows and stays silent, as designed.
- Key beeps are weak or missing at rest and good while FM sound is open. See spec 7.15.
- Written for that, offline only: 160 ms of silence before the first beep (`HD2_BEEP_LEAD_MS`), and the output kept open for 5 s after a
  key, a beep or a reception. `HD2_CODEC_START=steps` is the default. To try: one key after 10 s of rest, then several quickly.

## Questions for the spec side

Bluetooth (§7.22): the four questions of December 30 are answered there. Open for the radio: does 0x3A cut the built-in microphone, and does
0x30 matter for it?

APRS transmit (§7.20), December 29. Each has a default in use:

1. In FM (0x100 = 0x80, 0x560 = 1), does the modem drive both modulation outputs with 0x104 = 0x034C9860, at the levels of 0x114?
   Does any pad or mux write separate DMR's modulation from it? Default: as DMR, no extra write.
2. Does stock ever start the HR_C7000's own FM transmitter, for any tone, and with which 0x500, 0x504 and codec mixer values?
   Default: the shared driver's.
3. Does stock put any CPU or codec audio on the air in FM, and by which path? Default: none known.
4. Does the RF chip's bandwidth (0x30 bits 13:12, the 12.5 kHz set) touch a carrier modulated through its reference and VCO?
   Default: DMR's 12.5 kHz set for packets on 25 kHz channels too.

From the parity list (December 29), each with the default used:

1. FM transmit tones and DTMF: every register of the RF chip's tone generator, its frequency and level scale, and what stock restores
   after it. §7.16 names only 0x41, 0x57 and 0x79. Default: no tones.
2. The CTCSS and DCS turn-off tail: which phase in 0x4E bits 15:14, how long, and what stock sends for DCS. Default: no tail.
3. RDA5807 broadcast radio: its power or enable pin and the path of its audio to the speaker. Default: off.
4. RF chip sleep and wake for the battery saver: registers, order and settling time. Default: always on.
5. Does stock receive AM on the air band with this chip, and with which words? Default: off.

- Answered by the spec side in §7.18. Stock uses one two-way tuner. Offer dual watch.
  Verify idle timing and hold behavior on hardware in a later non-GPS test.

- Answered December 29 by the spec side for V3.2.1. FM and DMR interpolate TPWR at TX frequency,
  truncate to whole percent and cap at 100. Beyond a band’s samples stock uses the nearest endpoint.
  The ramp ends at floor(percent × 4095 / 100). No extra scale, offset, minimum, PA bias, TBAT,
  battery, thermal or forward-power adjustment was found in this path. Band differences are table
  rows and pin 0x33. This does not settle stock low-battery refusal or internal PA regulation.
  MM ComTech retains the narrower band checks, 52% ceiling and battery guards.

From the carrier step (December 28), each with the default used:

1. Answered (spec 7.16): stock keeps 0x0A = 0x4380 and 0x44 = 0x0AAF. The carrier does too, and reads 0x0A back before it keys.
2. Answered (spec 7.16 "FM voice"). Our receive table holds 0x3A = 0x00C3, whose bits 14:12 are 0, so the voice step sets them to 4 itself.
3. Answered: the RF chip. The shared driver writes CTCSS and no tone as stock. For DCS it writes 0x4D = 0 where stock has 0x3480, and it sets 0x4E bits 8:6
   and clears 15:14. The shared values are used.
4. The ramp's step time. Default: 50 us up and 25 us down, 3 ms and 1.5 ms in all.
5. DAC channel B's pad (IO_DIPLEX2 bit 28) between transmissions: does stock leave it routed? Default: routed and powered only on air.

From DMR transmit (December 28), each with the default used:

1. 7.16 gives 0x30 = 0x4046 for a burst, while our DMR receive value is 0x6026: bit 13 differs. Is it really off on air? Default: 0x4006 and
   0x4046 for the burst, 0x6006 and 0x6026 back in receive.
2. Stock's default levels between the ends of each band. Default: a straight line, 87 to 66 and 29 to 22.
3. Settled in the code: while a repeater is waited for, the RF chip has its plain receive values.

From the codec start (December 28): our clock set-up doesn't write the second PLL, 0x018. Spec 7.1 has stock write 0x10A80C0C there. After
the stock bootloader it is whatever that left. Does the audio codec's clock come from it, and when does stock set SYS_SOFT_RSTN bit 4
again in the steps of 7.15? Default: 0x018 is left alone and shown on the page, and bit 4 is set at the end.

Open, from the DMR receive code (December 28). The build uses the default in each line until there is an answer:

1. Answered: stock sets 0x42 = 0x1036 and 0x43 = 0x00A9 once in set-up and its DMR branch leaves them. No immediate write of 0x40 was
   found. Use the two values in the stock variant if the first bench try needs a third version.
2. Answered: the bandwidth set comes first, then the DMR list, then the squelch write of 0x49 and 0x48 and 0x3A |= 0x00C0. The
   default is right.
3. Answered in part: stock writes 0x0A = 0x4381 and 0x39 = 0x0F24 on DMR, so the stock variant has them. Keep the default with the
   shared table.
4. Does the RF chip's mute bit (0x30 bit 7) also stop the audio to the modem? Default: assumed yes, so it stays clear on DMR.
   The speaker source is the codec and both amplifiers are off, so nothing should be heard.
5. RF_CONTROL: is any field of stock's 0x00040A09 more than transmit timing? Default: the shared value.
6. Answered: spec 7.13.
7. No longer needed: the slot now ends at 0x030EC000, inside the area written on the radio before.

`image-check` builds the default choices again: copy a `HD2_DMR_WORDS=stock` image before running it.

Answered for the first full image, December 28, from the V3.2.1 image and the bench runs:

1. Quad mode: stock writes the same 0x01000001 to 0x1100005C and the same divider 2 at 168 MHz. It first reads status register 2
   (0x35) and sets the quad enable bit if it is clear, so a radio that has run stock has it set. The install page checks it.
2. Pad mux: stock changes 0x034, 0x038 and 0x03C only by read-modify-write, for blocks it uses, and no write for PTB22 was found.
   Stock transmits with plain GPIO levels on that pad, so it must already be GPIO when the application starts. The registers' values
   there are still unmeasured. After the ROM loader they read 0x800FFFE0, 0xFFEFFFFF, 0x3FFFFFFB.
3. Bootloader: no checksum over the application (the owner's changed 32-channel image starts). Stock's image has no header either,
   its first byte is code. It starts our 225,608-byte image, written over the old one.
4. The bench build used the same values: 0x80 and 0 dB. Whether the bias reaches the 26 MHz reference is unknown.
5. Not measured.
6. No. PTT (0x2B) read correctly with the programming cable in use.
7. Still unknown.

Accessory detect 0x30: stock polls it from a slow task with an 85 ms wait per pass and acts on a single
reading, with no matching-reads rule found. Reading it with the 100 ms signal sample instead of every poll
is close to that. Do this with the next code change.

Answered December 28: the four sound pins follow the level set with no mux change. 0x2A = 1 is off
for the built-in speaker, so the code's 0 was the wrong way round (section 5). Drive 0x34 and 0x35 low.

Earlier answers. Keypad settling: stock waits about 2.3 to 4.5 microseconds after
a row goes low (7.6), so 10 is ample. All five from 153cbe4 are answered in spec section 7.

- Off samples: a change plus three matching reads, 170 ms apart (7.4).
- PWM clock: stock assumes 84 MHz, the image can't prove it. Keep the
  period of 16,800, brightness is right at either rate (7.3).
- ADC2 trim: not used by the battery reading. Rounding is in 7.5.
- Entry state: 7.6. Whether the loader holds power is still unknown.
- Second PLL: not needed for the panel diagnostic (7.1). PTC0: 7.6.

## Next work in priority order

**Next, one install for the power trim and street map checks.** D-STAR transmit and mesh texting are done. Ask before pushing new commits to
`mmcomtech-hd2v3`. Joe runs Fork web site from main and checks the built revision.
Use the existing full GPS/APRS build. Confirm new transmissions with Joe. Check saved power before keying. See README for the bench steps.
Keep air_verified unset. Capture the revision and mode for each result.
The remaining items below are historical planning notes. Skip completed tests.

1. **Power levels accepted for now.** Owner deferred further calibration and requested uniform
   adjustments across VHF and UHF. See December 29 log. Everyday builds use two rows in
   full/tx_full.c, adding one percentage point after interpolation at all four levels on FM
   and DMR. Factory data stays read-only. Low battery and incomplete tables retain factory
   drive. The next original level and per-level ceilings still constrain the adjustment.
   Only the two original FM points have bench measurements. Check DMR burst power and
   other frequencies during stability testing. The DM-32UV-style adjustment is in as Power trim (09086b14).
   The bench switch HD2_FM_BENCH=on requires HD2_TX=on. Host tests use synthetic profiles.
   Only FM bench target builds require an ignored build/hd2-fm-private.inc with two initializer rows, VHF then UHF.
   Each row holds four factory percentages and four nonnegative additions, all in hundredths of a
   percentage point. Keep it private and outside commits. A missing file stops the target build.
   Each valid adjustment is limited to one percentage point above factory. High is capped at 52%. Other levels stay below
   the next original drive. In FM bench builds DMR, other frequencies and low battery use factory drive.
   Both a45fab6 images passed offline checks. Restore write limits passed synthetic checks only.
   Physical rollback with this page remains unverified.
   Ask before each push to KE0TSE only. No release or CI.

2. **DMR and FM voice passed owner checks.** Both simplex directions and repeater operation
   work in both modes. Proceed to GPS. Keep extended idle/PTT recovery, tone modes, mic gain
   and burst timing as follow-up checks. No need to repeat basic voice tests.
   Use the dummy load for initial bench checks. Get owner approval before each new kind of TX.
   Check page 4 for zero late bursts and longest up time below lead × 100 + 850 us.
   Investigate SPREAD_US if late. For new RF faults, check rf_bus.half_us in weather.c against 5.
   Keep TX off by default pending completion of the full Everyday checks, including messaging.

3. **One session with the trial image**, `build/hd2v3-trial/aprs-tx.bin`, on a dummy load at 0.5 W, with a second DMR radio and an APRS
   receiver. In this order: the APRS packet (README "First try"), dual watch with one FM and one DMR side, a text and a private call
   on the side not selected, the map's pause and return, a call alert and a radio check, then a zone share.
   **GPS and full APRS.** GPS, APRS reception and station plotting passed on
   hardware. Keep those results. APRS messaging and beaconing remain unverified.
   Confirm owner approval before enabling automatic transmissions.

4. **DMR text messaging.** Test send and receive on a second radio, including replies after idle.
   Check delivery acknowledgments separately. Automatic replies remain gated in gate_queue and
   hd2_dmr_by_user in full/dmr_full.c pending the owner's decision.

5. **Private calls.** Verify two-way individual DMR voice calls and return to group operation.
   Check call alerts and radio checks with a second radio.

6. **Bluetooth.** Joe reports it works. Headset microphone selection was not recorded.

7. **Digital voice.** Conventional RX and TX passed at trial settings. Only higher levels need bench validation.
   Keep broadcast FM and accessory audio for later.
   Emergency alarm transmission still requires a separate owner decision.

Standing rules: storage writes only in 2 to 8 MiB and, behind the driver's marker, 32 to 48 MiB. Bootloader and stock's data never written, no codec or stock bytes and no radio's own calibration values in the
repository, no release, flasher or workflow entry until the owner asks. Keep the backups private.

## Owner observations and hardware inventory

- US GPS HD2, FCC ID 2A3OOHD2. Version screen V3.2.1 dated 2026-12-24.
  The owner reassembled and tested the working radio. The CPS estimate
  V1.0 does not identify board generation. Keep H1 and HD2 work separate.
- Main board HD2PD 202404, front LHD2PA 202212. Photos show HR_C7000,
  AT1846S, Renesas RQA0011 RF power device, BTA512 module and
  ZHONGXINGYU ZXY1612U7M3LF GPS. The BN24.0 part beside the HR_C7000 agrees with the
  24 MHz reference. The 26.00AN can sits with the AT1846S. Broadcast FM part unverified.
- GigaDevice 25Q16CSIG (2 MiB) and Winbond 25Q512JVEQ (64 MiB).
  The 2 MiB part holds the program. The larger part was read whole by the RAM loader. Our driver's addressing beyond 16 MiB is host tested only.
  The README records flex markings and A–D pad groups. No pad pinout proven.
- 160 × 128 color panel, 1.77 inches. Stock drives it with ST7735S commands
  and has no other panel type (spec 7.2). The flex reads
  177A20F125SP CY, 20 contacts. The driver chip itself is not visible.
  PTC2 reset and PTC7–14 shared data/keypad are older draft candidates.
  Reset low is 11 ms in that draft versus 20 ms in the shared test driver.
- Cable v1 rejected an unfamiliar status. v2 found valid CRCs without
  version text. v3 decoded binary version fields 01 01 03 02 01.
  At 115200 8N1, RDTP handshake body 7 bytes, byte 20 FF. Type 4
  page 0 returned one page, 16 body bytes, 10 payload bytes. Firmware
  matched the screen. This proves version access only.
- IAP 1.0.03 observed after PTT + SK1 startup. Menu repeated six
  times with conflicting invalid-number help. It advertises 1 for
  download and 4 for execute. No dump command observed. v5 listen-only
  received zero bytes. Silence gives no transfer protocol evidence.
  Later correction: the protocol is known. The MM ComTech CPS flasher uses
  it (option 1, YMODEM-1K, then option 4) and wrote this radio twice.
- Stock reference ZIP contains a 909,708-byte application. Diagnostic
  pointer ranking favors 0x0300D000 (168 versus 39 at 0x0300E000).
  Inferred exclusive end 0x030EB18C. Reserve the preceding 52 KiB.
  No verified partition or erase range. The installed 32-channel zone
  modification is distinct from the stock reference. Preserve its build.

## Engineering log

Moved to [HANDOFF-LOG.md](HANDOFF-LOG.md) to keep this file short.

## Reproduce from the correct branch

Linux host with GNU Binutils 2.43.1, C-SKY GCC 14.2.0 and Newlib 4.5.
Use CK803S little-endian soft float. Adjust PATH for another installation.

```sh
git status --short --branch
git log -1 --oneline
export PATH="$HOME/toolchains/csky-elf/bin:$PATH"
make -C boards/hd2v3 test
make -C boards/hd2v3 layout-check
git submodule update --init third_party/FreeRTOS-Kernel
make -C boards/hd2v3 v3-check
make -C boards/hd2v3 ram-check
make -C boards/hd2v3 full-test HD2_TX=on
make -C boards/hd2v3 image-check
make -C boards/hd2v3 image-check HD2_TX=on
python3 tools/check_doc_links.py
```

The host test uses anonymous Linux register mappings. The layout test
deletes its ELF. Do not flash test objects. See README for individual
offline tools and keep their local inputs private.

## Maintaining continuity

After each milestone update Resume here and Next work, then append to
HANDOFF-LOG.md the date, tested code revision, changes, checks, failures, hardware observations
and open questions. Distinguish simulations from measurements.
Commit the log on the same branch. If offline, return the revised Markdown
to the owner and identify unpushed changes. Never assume another assistant
has access to this chat, local toolchain, uploads or GitHub credentials.
