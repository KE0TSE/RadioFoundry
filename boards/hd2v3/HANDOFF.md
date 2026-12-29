<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 MM ComTech -->

# MM ComTech · Ailunce HD2 V3 progress log

Updated December 28, 2026 · Last tested code 24109c20e430fc507090567a822903e742bc6cf0 (offline only). Last run on the radio: 6c113e32.

## Resume here

Port MM ComTech to the Retevis / Ailunce HD2 GPS. Owner KE0TSE
prefers the existing programming cable, no soldering, minimal steps and
brief milestone updates. The first hardware goal is a TX-disabled panel
and input diagnostic. The owner's extended V3.2.1 application file
has been reproduced byte for byte. The later copy ending in `(1).bin`
matches stock despite its patched label. Use content checks for identity.
A private archive now preserves both application variants and the core
snapshot. KE0TSE confirmed the installed 32-channel application by
readback. Recovery steps 1 and 2 passed on the real radio. The owner
holds the private 2 MiB program backup. No restore has been tested.
Step 3 passed on the real radio on December 28, with two clock checks
corrected in a bench build: MM COMTECH on the screen, buttons read, knob
shutdown works. 85279d3 incorporates both comparisons and adds key
and UART diagnostics. It ran on the real radio: picture, all 16 front
keys, the top key, PTT, both side buttons and the knob (spec 7.9).
e041022 adds the measured input map and a single RF ID read. It passed
on the radio: RF ID 1846, knob clicks counted right both ways. ee15ddf adds the TX lock and
NOAA signal sweep from RAM. **It received on the radio**: 162.475 MHz stood
30 above the other channels. 24109c20 adds sound from RAM.
**56193c9e, the first full firmware, is installed on the owner's radio and
works**, FM receive only (December 28). Both chips are backed up and the
program chip restore passed. The owner's channels are on the radio.
**DMR receive with voice is written and passes every offline check. It has
not run on the radio.** Next is that run, items 1 and 1b below. No release exists.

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
- Keep the working extended application intact. No writes, erase, IAP
  selection, RF transmission or substitute image from another model.

## Roles from here on

[CLEANROOM.md](../../docs/CLEANROOM.md) keeps the two jobs apart, so they are split between the assistants.

- **Spec side: Claude.** It has read the stock V3.2.1 image. It writes facts in
  `docs/spec/hardware-hd2v3.md` and answers questions about them. It writes no
  HD2 driver or start-up code.
- **Code side: ChatGPT, or a separate clean Claude session.** It writes the board code from the spec, datasheets and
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

## Transmit, first step (owner's OK to write it, December 28)

The owner has a dummy load and a power meter. Each new kind of transmission still needs his word at the time. Facts and guards: spec 7.16.

- Build choice `HD2_TX`: `off` (default, as now: refused everywhere) or `carrier`. Only `carrier` links any transmit code.
- `carrier`: PTT on an FM channel sends an unmodulated carrier at the 0.5 W level for at most 2 s, then nothing until PTT is released and 3 s have
  passed. Microphone path closed, no tones. DMR and data stay refused.
- Written, offline only, never keyed: `full/tx_full.c`, README "The bench carrier". First try: 146.520 and 446.000 MHz simplex, one press each.
  Look for the meter's reading, the frequency on a second receiver, `sent` or `cut at 2 s` on Diagnostics, and FM receive working after it.
- It passed. Next, written, offline only, never keyed: `HD2_TX=fm`, README "FM voice on the bench". First try: a channel without a tone, then one with
  CTCSS and one with DCS, heard on a second radio with the same tone. Listen for level, hum and clicks. Then FM and DMR receive again.
- Next, written, offline only, never keyed: `HD2_TX=dmr`, README "DMR voice on the bench". First try: simplex on 446.000 and 146.520 MHz, color code 1, a
  second DMR radio listening. Look at the two new lines on Diagnostics, then DMR and FM receive again. A repeater last.
- After that: levels.
- `dmr` lifts `HRC_DMR_RX_ONLY` alone (config.mk). `BOARD_RX_ONLY` stays for the rest of the modem code, so P25, NXDN and YSF have no transmit half.
- Guards that may change for `carrier` only: `BOARD_RX_ONLY` stays set for the modem code (no modem transmit yet), so the carrier path is board code. `locked_write`
  may let 0x30 bit 6 through only while the carrier code has armed it; every other caller is still refused. `check_image.py` gets a second profile that
  allows exactly that code, DAC B writes under the ceiling, and pins 0x23 and 0x36. The `off` image must still pass today's check unchanged.
- Guards that stay in both: storage limits, `board_rf_safe` on every crash and reset path, no modem, codec encoder, DMR, tone or data transmission.

## Questions for the spec side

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
3. While the radio waits for a repeater's downlink, the RF chip already has the transmission's values (0x44 = 0x0AD1, 0x0A = 0x4381) with its
   receiver on. Does stock receive between its bursts that way? Default: yes.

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

1. **DMR receive without voice** (hardware spec 7.14): written, offline only.
   To do, with the owner's OK: install the default build and check that FM, sound
   and beeps are as before. Then a DMR channel with traffic: the call on the
   screen, no sound, and a photo of Diagnostics (MENU, 6, 7) during the call.
   README "DMR on the bench" explains each line and has the two build choices.
   - `swing` stays at a few counts: the RF chip's audio doesn't reach the modem.
     Try `HD2_DMR_WORDS=stock`.
   - `swing` over 2,000 but `tk` stands still or `V` and `H` stay 0: audio
     arrives without sync. Try the same, then `HD2_DMR_RF_MODE=0x034C9060`.
   - `V` counts but `crc` too: levels. Send the photo to the spec side.
   **1b. DMR receive with voice** (spec 7.13): code side written, offline only. The install page merges the codec from the
   owner's backup into 0x030D6000..0x030EC000 (spec side). On the radio, after 1's checks:
   - Beeps: they now use the PCM stream, not the path heard before. Check key beeps on an FM and a DMR channel.
   - Diagnostics, second page (`*`): `codec 321`. `codec none` means the slot is empty or failed its check.
   - A DMR call: `frames` climbs by 50 a second. Voice from the built-in speaker, the knob sets it, silence after the call.
   - `frames` climbs without sound: the audio path. Beeps on that channel tell which half.
   **1c. P25, NXDN and YSF receive**: written, offline only. The board stays in its DMR set-up (RF chip words, audio bias), and the
   shared soft modem reads the modem's receive copy. `BOARD_RX_ONLY` leaves the transmit half and the voice encoders out. To try:
   on the VFO, `*` then 4 steps the mode. Tune a known signal of that mode. Without one, Diagnostics' `swing` still shows whether audio arrives.
   After that, each with the owner's OK: GPS, broadcast FM, transmit into a dummy load.
   Rules of the first full build still hold: storage writes only in 2 to 8 MiB,
   bootloader and stock's data never written, no release, flasher or workflow
   entry. Still to try on the radio: the accessory output.
2. Keep the full program backup private. Its CRC does not prove a restore,
   external contacts coverage or calibration recovery. Check separately
   for a contacts export and CPS project. No repeated IAP probe needed.
3. Section 7.9 records measured clock, screen, battery and switch results.
   PTC0 function, keypad illumination control, exact PWM frequency and
   row settling time remain open. Keep PTC0 high at startup.
4. For any future file comparison use the pinned CPS revision below.
   Keep the stock and extended images separate. The extended zone
   records are incompatible with a stock 16-channel interpretation.

## Owner observations and hardware inventory

- US GPS HD2, FCC ID 2A3OOHD2. Version screen V3.2.1 dated 2026-12-24.
  The owner reassembled and tested the working radio. The CPS estimate
  V1.0 does not identify board generation. Keep H1 and HD2 work separate.
- Main board HD2PD 202404, front LHD2PA 202212. Photos show HR_C7000,
  AT1846S, Renesas RQA0011 RF power device, BTA512 module and
  ZHONGXINGYU ZXY1612U7M3LF GPS. The BN24.0 part beside the HR_C7000 agrees with the
  24 MHz reference. The 26.00AN can sits with the AT1846S. Broadcast FM part unverified.
- GigaDevice 25Q16CSIG (2 MiB) and Winbond 25Q512JVEQ (64 MiB).
  The 2 MiB part holds the program. The larger part remains unverified. Addressing beyond 16 MiB needs proof.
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
make -C boards/hd2v3 image-check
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
