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
30 above the other channels. 6c113e3 adds FM sound from RAM: squelch, knob
channels and a MENU sound key. It was silent on the radio because the spec had
the two sound outputs swapped. With the right pins a bench build **played the
weather station through the speaker** (spec 7.12). 24109c20 puts that fix in
the board code: both outputs, the safe state and stock's audio values. It
**passed on the radio**: weather, MENU, squelch and channel change. The first
full image (item 1 below, stages A to E) builds and passes its offline checks.
It has never run on a radio. Next: questions 1 to 3 below, then a decision by
KE0TSE on installing it. No release or flash target exists.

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

## Questions for the spec side

Open, from the first full image (December 28). The first three should be answered before it is installed.

1. **Program flash quad mode.** `hrc_clock_init` sets 0x1100005C to 0x01000001 and the divider to 2, so code then runs from
   flash with quad reads. The RAM tests made the same writes but ran no code from flash. What does stock write to 0x1100005C,
   and is the quad enable bit set in the GD25Q16's status register?
2. **Pad mux at the application's entry.** The bootloader's 0x034, 0x038 and 0x03C are unknown. This image sets only the bits
   it knows: PTA7/8, SPI0, PTB2 to PTB4, the ADC, LCD and keypad pads. Which bits hold PTB22 (TX on) and the other port B
   pads used here, and does stock ever write them? If a pad were left on a peripheral, a low level on its GPIO wouldn't count.
3. **What the bootloader needs from an image:** a check on the first bytes, a smallest size, and whether it erases the rest of a
   longer application before it. This one is about a quarter of stock's size.
4. Beeps use the shared modem power-on set-up with a mid-scale TX center (0x80) and 0 dB microphone gain. Which values did the
   bench build use, and does the bias reach the RF chip's 26 MHz reference on this board?
5. Time from 0x2A or 0x2E low to sound. Beeps now allow 20 ms.
6. Is PTT (0x2B) also the programming cable's serial line, as on another radio with this SoC? Here a false press can only show a message.
7. LED colors on 0x20 and 0x21 (also in spec section 6).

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

1. Code side: first full MM ComTech firmware for the HD2, FM receive only.
   KE0TSE approved starting it December 28. Work in the stages below, commit
   after each one that builds, and mark it here, so whoever is on the branch
   can take over at any point. Reuse the tested board code in this directory.

   | Stage | Work | State |
   |---|---|---|
   | A | Board registered in the build like the other HR_C7000 boards: board files, memory layout with the application at 0x0300D000 (flash offset 0xD000, chip 2 MiB), a full image that compiles and links | done: `make BOARD=hd2v3` links at 0x0300D000. In no registry list (`BOARD_UNLISTED`) |
   | B | Tested parts joined to the shared interfaces under the scheduler: start-up order, power hold and switch-off, watchdog, screen, keys, knob, battery, backlight | done offline: `full/board_full.c`, `power_full.c`, `display_full.c`, `input_full.c`, tested on a model of the radio. The LEDs are not driven (colors unknown) |
   | C | FM receive in the shared radio task: tuning, squelch, both sound outputs, beeps | done offline: `weather.c` (part `HD2_FULL_BUILD`), `full/radio_full.c`, `full/tone_full.c`. The signal strength in dBm is not calibrated |
   | D | Settings and channels stored only in the 2 to 8 MiB area of the storage chip. Any write or erase elsewhere is refused in the driver, even if asked | done offline: limits in `platform/hrc7000/flash_spi0.c` (floor 0x200000, `HRC_FLASH_WRITE_END` 0x800000), layout in `full/board_full.c` |
   | E | Host tests, a check of the finished image, size and memory report, README | done: `make -C boards/hd2v3 test` (includes `full-test`) and `image-check`, README "First full image". Never run on a radio |

   Build: `make BOARD=hd2v3` with the C-SKY compiler on PATH, output in `build/hd2v3/`. The Makefile wants every
   `third_party/` module present. Only FreeRTOS is used, so an `RFOUNDRY_THIRD_PARTY` directory with a dummy file
   for each of the others is enough. The board files are in `full/`. They share the tested files in this directory.

   Rules for this build: transmit refused in the board code whatever the menus
   ask (PTT may only show a message), `locked_write` stays the only way to the
   RF chip, PA pins and DAC B stay at their safe levels, DMR and the voice
   codec left out for now. Not in any release list, flasher list or workflow,
   and no image published. The bootloader below 0xD000 and stock's data on the
   storage chip are never written. Installing it is a separate step on the
   spec side with its own OK from KE0TSE. Put missing hardware facts under
   "Questions for the spec side" and carry on with what doesn't need them.
   Both chips are backed up (private files held by the owner) and the program
   chip restore passed. Still to try: the accessory output, and switching off
   while sound plays.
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
