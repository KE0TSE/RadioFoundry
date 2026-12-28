<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 MM ComTech -->

# MM ComTech · Ailunce HD2 V3 progress log

Updated December 28, 2026 · Last tested code 6c113e32c2ad632f3e07b57059de9dbb4e3596b6, offline only. Last on the radio: ee15ddf02fed45628e72ab12d437e954e50d81ce.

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
channels and a MENU sound key. It passed offline and **has not run on the
radio**. Next is the bench run, item 1 below. No release or flash target
exists.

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
- **Code side: ChatGPT.** It writes the board code from the spec, datasheets and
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

## RAM-only build · updated offline in 6c113e3

1. Failed hardware starts and sustained switch-off release PTB13. The
   pre-arm clock failure no longer strands the power latch.
2. ROM build assumes 24 MHz oscillator entry. Reset_Handler starts at
   0x10000. The link uses 30,712 load bytes, 10,560 BSS and 8,192 stack,
   totaling 49,464 bytes. Stack spans 0x1A138–0x1C137. High-water use
   is unmeasured. The temporary ELF is deleted after checks.
3. Poll direct keys and encoder, scan the matrix, display voltage, feed
   after a guarded redraw or validated idle check while DB0 is low. No TX actions or flash target.
   No diagnostic binary published. See README for limits and timings.

## Questions for the spec side

1. Pad mode of PTB2, PTB10, PTB14 and PTB17. The code only sets level and
   direction. Are all four GPIO with the entry values in 7.9, where 0x038
   has bit 20 clear and 0x03C bit 2? If not, which mux bits?
2. Section 5 gives 0x2A = 1 in the audio start-up state, with 0x22 and 0x2E
   at the off level. Its speaker-closed row gives 0x2A = 0. The code uses 0
   for off everywhere. Is that right, and does 0x35 need to be driven low
   for FM sound? The code leaves 0x35 alone.

Earlier answers. Keypad settling: stock waits about 2.3 to 4.5 microseconds after
a row goes low (7.6), so 10 is ample. All five from 153cbe4 are answered in spec section 7.

- Off samples: a change plus three matching reads, 170 ms apart (7.4).
- PWM clock: stock assumes 84 MHz, the image can't prove it. Keep the
  period of 16,800, brightness is right at either rate (7.3).
- ADC2 trim: not used by the battery reading. Rounding is in 7.5.
- Entry state: 7.6. Whether the loader holds power is still unknown.
- Second PLL: not needed for the panel diagnostic (7.1). PTC0: 7.6.

## Next work in priority order

1. Spec side: bench run of 6c113e3, FM sound from RAM. Code side work a to e
   is done and has only been tested offline. Entry points and call order
   are those of ram_main.c. v3.o now needs weather.o in the link, which the
   ram-check object list already has.
   a. Review the pin sequences against spec 7.12 (table in README) and
      answer the two questions above.
   b. Volume knob low, antenna on. Expect WX4 162.475, SOUND ON and SQL
      OPEN within about 0.3 s of the screen showing the channel, then speech.
      `speaker_open` tells whether the code switched the amplifier on.
   c. Read back 0x30 through the reporting main: 0x7026 while playing,
      0x70A6 while shut. Bit 6 clear both times. Check that 0x1B reads the
      same with the chip muted. The squelch depends on it.
   d. Knob to an empty channel: silence, SQL SHUT, no click or burst of
      noise. Back to WX4: sound within about 0.3 s. Two or three quick
      clicks move two or three channels.
   e. MENU: one press off, one press on. Hold it: one change only.
   f. Switch off while it plays: silent after about 0.5 s, then off.
   g. If the sound is thin, boomy or hissy try 0x58 = 0x8005 first (7.12),
      then the 800 Hz offset. Neither is in this build.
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

## Engineering log · earliest first

- Established isolated CK803S board checks. Simulated DAC B, PTB22
  and PTB3 shutdown, GPIO capture, raw side keys and encoder phase.
  Physical TX inhibition, polarity and key names remain unverified.
- Added offline package identification and MM-HD2-v4 snapshot checks.
  Zone records tested at 48 and 80 bytes. The unit uses extended records.
  Core JSON does not cover all contacts or prove calibration recovery.
- Tested simulated AT1846S receive tuning and 45 bus failures, battery
  interpolation, GPS power simulation and NMEA replay. No live RX or GPS.
- Built 4-bit indexed panel fixture with MM COMTECH, TX OFF, key mask
  and dial indication. Tested matrix decoding, invalid input shutdown
  and a 10,272-byte workspace. No live key scan or PTT assignment.
- efd2a89 · Temporary CK803S link, entry and section checks. Synthetic
  budgets of 32 KiB flash and 16 KiB RAM with 4 KiB reserved stack.
  Test stack top 0x14000 differs from older V3.1.9 draft 0x58000.
- 246ae02 · Shared LCD controller byte capture, RGB/BGR and injected
  faults. A service fault stopped a transfer after 64 pixel bytes.
- 91d277a · Simulated power, clock and watchdog checks, keypad locking
  and mux restoration. Rejected 255 unexpected mux patterns and tested
  five mid-transfer faults. No physical provider configured.
- f9db6f3 · December 28. Source replay of shared crt0.S reached main
  after 2,616 word writes and caught six mutations. Integrated real board
  shutdown hook with anonymous register pages. A forced loss of RF output
  state on failed bus release initially reached the light callback too
  early. Fixed by reasserting shutdown immediately after failed release.
  Host suite and layout checks passed. 18,116 load bytes, 10,464 RAM
  bytes and 1,824 bytes before reserved stack. No physical boot or CPU
  emulation. The temporary main checks a sentinel only.

- cf43f01 · December 28. Added hd2_guard_fault() for the first startup
  or redraw guard failure. Tested shutdown, restart, validation, clock
  fields, power, watchdog, locks, mux, LCD, reset and delay failures.
  Restore readback failure remains untested. No on-radio reporting.
  Host suite and CK803S layout passed with 2,618 RAM word writes,
  18,444 load bytes, 10,472 RAM bytes and 1,816 bytes before the test
  stack. Rechecked the stock ZIP and 32-channel core snapshot locally.
  Exact extended build and separate contacts export still unconfirmed.

- 25631bd · December 28. Simulated each of eight keypad lines failing
  to return to GPIO mode with and without an earlier LCD failure.
  All 16 cases passed. A failed retry exposed a shutdown ordering gap
  when the simulated controls lost state at unlock. Reasserted RF
  shutdown after failed acquisition before any light callback.
  All 14 guard codes covered on host. Host suite, layout and doc links
  passed. 18,452 load bytes, 10,472 RAM bytes and 1,816 bytes before
  the synthetic stack. No radio writes. Stock ZIP and extended core
  checks passed again. The CPS compatibility notes record a successful
  V3.2.1 modification but do not establish recovery from a failed boot.
  No exact extended image or separate contacts export found in the
  available HD2 files.

- December 28 · Recovery file identification, no firmware code changes.
  The owner's 909,708-byte candidate matched the complete output of
  [MM ComTech CPS 1.1.2](https://github.com/KE0TSE/ailunce-hd2-cps/tree/86a852472006a85659ede3c2b7dec76b769e29d4)
  using the verified stock V3.2.1 BIN and only the 32-channel zone option.
  The independent comparison found zero differing bytes against the
  reproduced output and 157 against stock. The CPS zone check returned
  false on stock and true on the candidate. This resolves the missing
  extended file. No live readback, write or recovery attempt took place.

- December 28 · Compared two further uploads byte for byte with the
  verified files. Both the loose vendor BIN and the apparent patched
  duplicate ending in `(1).bin` match the original stock ZIP application.
  The earlier unsuffixed patched BIN still matches the recorded extended
  digest and differs from stock at 157 bytes. All three are 909,708 bytes.
  No files were flashed. This does not verify installed bytes or recovery.

- 23a1304 · December 28. Added offline counts for active channels,
  zone memberships, distinct referenced slots and use of positions
  above 16. Tested ambiguous records, repeated references and boundary
  sizes 16, 17 and 32. Host suite and documentation links passed.
  No firmware code changed. The extended layout is in active use.
  Type 31 contacts are outside the core snapshot. The private archive
  checker accepted intact files and rejected a stock substitution and
  a missing BIN. Keep the archive and all personal counts off GitHub.

- 6bea7e0 · December 28. Replaced the sentinel-only main with a C
  check of RAM code, initialized data and zeroed BSS. The host check
  consumes the reset source replay and ELF load bytes. It rejected a
  low-bit flip at each of 10,472 positions. All six reset mutations,
  five invalid link layouts, host tests and doc links passed. Synthetic
  link uses 18,604 load bytes, 10,472 RAM and a 1,816-byte stack gap.
  No CK803S execution, hardware I/O or radio writes. Ailunce's V3
  guide confirms normal update entry only. See README for the source.
  Next, establish a bounded watchdog budget and independently verified
  handoff state before adding board I/O. Do not infer safe timing from
  host execution or assume an oscillator frequency from the RF can.

- 54ce366 · December 28. Host and CK803S layout checks passed. The
  source trace now passes PSR and SP to the host checker before main.
  It rejected all 64 one-bit register changes and 10,472 RAM corruptions.
  This describes post-reset state only. The standalone timing helper
  linked with libgcc without unresolved symbols. The test used a synthetic
  4000 ms budget. Display types 0/1 requested 281 ms of waits and 2/3
  requested 181 ms. All stopped at 15 ms remaining and passed at 16 ms
  for a 15 ms reserve. No CPU or bus costs included. No measured HD2
  timings, panel identification, watchdog writes or flashable build.

- e72d086 · December 28. The panel guard now checks the remaining
  mandatory delays before the first reset and during startup. With the
  synthetic 15 ms reserve, 296/196 ms fail before reset and 297/197 ms
  pass for types 0–1/2–3 respectively. One extra millisecond in the
  first wait at the passing boundary blocks the next reset edge. Tested
  unsigned overflow and cleanup. Host and CK803S layout checks passed.
  Test link now uses 18,656 load bytes and 10,472 RAM bytes. The older
  V3.1.9 draft reports an 11 ms low reset pulse, while the shared driver
  requests 20 ms. Verify the fitted panel and timing before binding it.
  No hardware settings inferred, no device access or flash operation.

- 50f4d48 · December 28. Explicit reset_low_ms required by the HD2
  LCD adapter and guard. Both 11 and 20 ms passed for all four simulated
  panel types. Matching writes through the initial frame numbered 82,017
  each for types 0/1 and 82,003 each for 2/3. The 11 ms option reduces
  requested waits by 9 ms, to 272 or 172 ms. No hardware default chosen.
  Shared driver unchanged. Host and CK803S checks passed, 18,748 load
  bytes, 10,480 RAM bytes, 1,808 before reserved stack in the test link.
  Next seek panel controller identification and timing evidence for
  HD2PD 202404 with LHD2PA 202212. Preserve the no-solder approach.
  A matching simulation cannot establish physical reset or boot behavior.

- 510b45a · December 28. The flex marking remains inconclusive.
  ST7735S v1.3 section 9.17 note 7 (linked in README) separates reset
  low time from the 120 ms minimum after release before Sleep Out.
  HD2 types 0/1 now request 372 or 381 ms total for 11 or 20 ms pulses,
  superseding 272/281. With the test reserve, minimum budgets are 388
  and 397 ms. Types 2/3 retain experimental 172/181 ms waits.
  All eight combinations passed. Interrupting any of the 12 recovery
  slices prevented bus access. Host and CK803S layout tests passed,
  18,876 load bytes, 10,488 RAM bytes and 1,800 before reserved stack.
  No controller identification, measured timing or hardware binding.
  Next seek a panel part number or supplier datasheet matching the boards.
  Keep production drivers and the owner's installed firmware untouched.

- December 28 · Claude, spec side. Studied stock V3.2.1 outside the
  repository and added spec section 7: 168 MHz clock from a 24 MHz crystal,
  ST7735S-class LCD at offset 0/0 in RGB, PWM backlight, power switch on
  PTB12, power hold on PTB13, 10 second watchdog, battery on ADC 2 and the
  update protocol. The LCD, clock, watchdog and power facts match V3.1.9.
  Facts only: no vendor code, no board code changed, nothing sent to the
  radio. Host suite, layout check and doc links passed with GCC 14.2.0.

- December 28 · 87b5eb5 · Code side. Implemented the section 7 checklist
  from 8ab3544. No stock image accessed. The V3 host test runs shared
  clock, PWM, watchdog and LCD code against simulated registers. It tests
  50 ms switch retry, loss of power, stuck LCD readiness, timer wrap,
  expiration, dark transfers, RGB output and ADC errors. An initial test
  checked pin ownership before acquisition on an intentionally invalid
  mux. The integrated test now verifies the full mask on every actual
  simulated bus write. All tests passed. V3 requests 382 ms of waits
  plus CPU and bus costs. The 15 ms test reserve needs measurement.
  The RAM-only fixture used 18,992 load bytes, 10,488 RAM bytes and
  1,800 bytes before the reserved stack. The separate V3 relocatable
  object still depends on nine IRQ and FreeRTOS symbols. No bootable
  target, flash operation or physical test. Next resolve the questions
  above and verify recovery before connecting any startup image.

- December 28 · Claude, spec side. Answered the five questions, corrected
  the start-up switch check in spec 7.4, added 7.6 (pin state at entry) and
  reviewed 87b5eb5: six items to fix above. Added the 24 MHz crystal and
  flex marking from the owner's photos. No board code changed, nothing
  sent to the radio. Host suite, layout, v3-check and doc links passed.

- December 28 · aa27f2d · Code side. Applied the updated section 7 from
  3e351aa. All five earlier questions are answered. No new spec questions.
  Added regression coverage in tests/test_v3.c for each review item.
  1. Enabled shared PLL reconfiguration. Simulated a locked 72 MHz
     loader reaching 168 MHz and rejection on lost lock. Loader rate unknown.
  2. Started with shared mux bits clear and wrong pin directions. Checked
     high rows, input columns, bits 9–18 and restoration after LCD use.
  3. Removed the special-screen retry. Tested repeated samples, bounce,
     tick wrap and the 509/510 ms boundary for PTB12 high.
  4. Verified analog mux bits 19–21, ADC control pulse and timing, first
     valid sample, ten-sample mean, both truncations and invalid samples.
  5. Checked PTC0 high once before LCD reset. Its role remains unknown.
  6. Updated the README bench plan. A stuck LCD leaves the watchdog
     armed and unfed. Expect a restart about 4 s from arming, repeating
     on repeated failure. A pre-arm clock rejection leaves it stopped.

  Host suite, CK803S layout-check and v3-check, documentation links and
  whitespace checks passed. All failures above were simulated. No stock
  analysis, radio access, physical reset measurement or flashable output.

- December 28 · Claude, spec side. Reviewed aa27f2d: six fixes correct, one
  new item (a failed start can leave the power held). Added spec 7.8: stock
  uses UART0 for the cable, the port the chip's ROM loader listens on. Wrote
  the recovery and first boot plan above. The ROM loader hasn't been seen
  on this radio yet. No board code changed, nothing sent to the radio.
  Host suite, layout-check, v3-check and doc links passed.

- December 28 · KE0TSE hardware observation. Step 1 passed at 115200 baud.
  Passive programming cable capture was `02 24 00 03`, then `00 10 00 03`
  52 ms later. No bytes sent. No backup, download or recovery attempted.
- December 28 · f22a0c0 · Code side. Implemented the RAM diagnostic and
  shutdown fix above. The first partial link dropped hd2_capture, fixed
  by linking the full panel object list before garbage collection.
  Host tests cover nine simulated seconds of polling, watchdog renewal,
  matrix and direct keys, encoder, ADC, invalid mux and power release.
  CK803S ram-check rejected five malformed layouts, including flash
  placement. Host suite, layout-check, v3-check and doc links passed.
  No hardware execution. No flashable output. Step 2 pending.

- December 28 · KE0TSE hardware report, recovery steps 1 and 2 passed.
  The ROM loader accepted the repository universal stub over the
  programming cable at 115200 baud. Stub v8 executed at 0x10000.
  Program flash ID `C8 40 15`, 2 MiB. Full read checked by CRC, zero
  repeats. Application at offset 0xD000 matched the known extended
  SHA-256 `322f634b…` exactly according to the owner. The owner reported
  0xEB400 as the last used byte and everything above it blank. This
  address is the aligned end of the 1 KiB YMODEM padding (exclusive
  end by size calculation, final block byte 0xEB3FF). Preserve the
  observation separately from that calculation. No erase range inferred.
  Supply stayed on for at least 75 s in ROM and stub mode without our
  code driving PTB13. Switch-off behavior remains untested. No flash
  erase or write. The backup stays private with KE0TSE.
  Step 3 source f22a0c0 links at the same RAM entry. The stub result
  does not establish that the panel diagnostic boots. No binary published.

- December 28 · Claude, spec side. Reviewed f22a0c0 for the step 3 run. The
  only writes to PTB22, PTB3 and DAC B are the off states. Nothing sets up
  the RF chip or the modem. The link stays in RAM. Nothing blocks the run.
  Two notes for the code side, neither holds up step 3:
  1. A failed start is silent. The clock, gate, watchdog and LCD checks all
     end in the same dark screen. If step 3 stays dark, send a short fault
     code on UART0 at 115200 so the cable shows which check failed.
  2. The check that CLK_MGR 0x02C reads back as all ones is unproven on this
     radio. A reserved bit that reads 0 would end the start before the
     watchdog is armed: dark screen, no restart.
  Built the image outside the repository (21,948 bytes, SHA-256 aee70461…)
  and made a private page for KE0TSE that loads it through the ROM loader.
  The page can send only the loader answer, blocks to 0x10000-0x57FFF and
  the start at 0x10000. Tested against a simulated loader only. It records
  whether the chip restarts within 15 s and any bytes on the cable.
  Spec 7.6 and 7.8 updated. No board code changed. Step 3 is pending.

- December 28 · KE0TSE hardware runs, reports read by Claude.
  1. f22a0c0 unchanged (21,948 bytes, aee70461…): dark, no restart in 15 s.
  2. The same objects with a reporting main (e0a1d092…): start_panel
     returned false at the clock check, before the watchdog. CLK_MGR 0x004
     read 0xC0000000 and 0x02C read 0x00FF07FF.
  3. The same with only the two comparisons corrected (99f657a6…): picture
     on the screen, watchdog fed, 47 good reports in 65 s, no restart.
     PTT, upper side button, lower side button, key 5 and knob all seen.
     The radio went off within 2 s of switching the knob off.
  The reporting main also raised the backlight to full after 7 s. Bench
  builds were made outside the repository. Nothing flashed, no TX.
  Spec 7.9 holds the values. No board code changed in this commit.
  The owner's photo shows the layout right way up, whole and in the right
  colors, 8.42 V. The keypad was lit too, its pin is unknown.
  The radio also has a top programmable key beside the volume/power knob
  (KE0TSE). It wasn't pressed in this run. PTB7 is the likely pin, to test.
  Open: keypad light pin, knob steps per click, top key, other keys.

- December 28 · 85279d3 · Code side. Completed prior Next work 1a–e
  from section 7.9. Shared entry and guard comparison checks control
  under 0xC000000C against 0xC0000000 and gates against 0x00FF07FF.
  Modeled ROM entry, lock, reset and gate readback. Temporarily reverting
  either comparison separately failed the host regression as intended.
  Named PTB11 PTT, PTB9 upper, PTC7 lower with all rows high, and key 5.
  Added transition count and PTB7 indicator. Host checked 16 synthetic
  positions, five seconds of DB0 hold without redraw, guarded feeds,
  clock failure during hold and release recovery. A button pressed during
  a transfer may still affect that frame. Added bounded UART0 fault digit
  on failed RAM startup, including tests for ready and stalled FIFO.
  Host suite, layout-check, v3-check, ram-check, five invalid layout
  tests and documentation links passed. No radio access, binary export
  or RF bus probe. Actual mapping and UART retest pending.

- December 28 · Claude, spec side. Reviewed 85279d3: both clock fixes match
  7.9, failure paths still release PTB13, and the only writes to PTB22, PTB3
  and DAC B are the off states. No defect found.
- December 28 · KE0TSE hardware run, report read by Claude. The unchanged
  85279d3 objects with a reporting main (25,164 bytes, 4aeef7d7…) ran for
  157 s from RAM with no restart. Every button gave its own signal. The top
  key is PTB7. Knob: three clicks seen, one right and two left, two edges
  each. The page's repeated knob prompts looked the same, so the other three
  steps timed out. That was the page, not the radio. The table is in spec
  7.9. Spec 7.10 is new, for the RF chip read. Nothing flashed, no TX.
  Open: keypad light pin, PTC0, exact PWM rate.

- December 28 · e041022 · Code side completed prior Next work 1a–d offline.
  Named all 16 measured positions and active-low PTB7. Swapped decoder
  inputs (A PTB6, B PTB5), two edges per click at equal rest states.
  DIAL shows relative clicks. Tested list wrapping separately because
  the diagnostic has no live channel list. Sampling port B between
  indexed LCD chunks caught a whole click inside one simulated frame.
  The one-shot AT1846S register 0x00 read uses address 0x71 on PTA7/8
  with a 5 microsecond half-period delay. board_rf_safe brackets it.
  No RX enable or band selection. Simulated 1846 and ABCD, both stuck
  lines and all three NACK stages. Verified byte order, ACK then NACK,
  repeated START, STOP, no retry, screen changes and both safety calls.
  Host, layout-check, v3-check, ram-check, symbol and documentation
  checks passed. No binary published. Actual chip response pending.

- December 28 · Claude, spec side. Reviewed e041022: the ID read is one
  register read bracketed by `board_rf_safe`, with no write to a chip register
  beyond the pointer. No path sets a TX pin or DAC B. No defect found.
- December 28 · KE0TSE hardware run, report read by Claude. The unchanged
  e041022 objects with a reporting main (26,264 bytes, 619d9b4e…) ran for
  50 s from RAM. The board code read RF ID 1846. The reporting main then
  read it four more times with the same answer, 0x30 = 0x0000, and the
  broadcast FM chip's 0x5804. Three clicks right counted +3 and three left
  came back to 0, no missed samples. Nothing flashed, no TX. Spec 7.10 holds
  the values, 7.11 is new for receive.
  KE0TSE's photo shows RF 1846, TX OFF, 8.37 V and DIAL +000, all readable.
  The strip above the top line is the text upside down, most likely a
  reflection in the window's edge, not a row offset.
  The radio starts its installed firmware as normal afterward (KE0TSE).

- December 28 · ee15ddf · Code side completed prior item 1a–e offline.
  The sole RF register writer refuses 0x30 bit 6 on every page, including
  unknown. The receive tables never need it. A fault latches until restart.
  board_rf_safe now also forces PTB4 low on shutdown and fault. Existing
  PA, PTB22 and DAC B shutdown retained. No transmit setup or speaker pins.
  ID 1846 gates the shared AT1846S driver on PTA7/8. Standard initialization
  waits use 10 ms slices and guarded feeds. FM 25 kHz on VHF (PTB19 low),
  PTB4 high only after tune, low before retune. Sample 0x1B at the first
  poll after 100 ms. Keep all seven raw pairs and show the selected pair
  for a one-second channel dwell. PTT remains display only.
  Host checks passed for all 65,536 control words in three page conditions,
  both driver TX requests, 151 transfer faults, 37 setup guard failures,
  timing wrap, display changes and RX shutdown before releasing PTB13.
  CK803S v3-check, ram-check and layout-check passed, including link
  exclusions, five malformed layouts and 10,544 single-byte fault cases.
  No RF measurements or hardware run for this revision. No published binary.

- December 28 · Claude, spec side. Reviewed ee15ddf. `locked_write` is the
  only register write path and refuses 0x30 with bit 6 on any page. Every
  value the receive path writes to 0x30 has the bit clear. PTB4 goes low on
  each fault and stop. No defect found.
  Corrected spec 7.11: I had the FM and DMR tuning offsets swapped. Stock
  offsets FM, not DMR. Corrected section 3: PTB17 picks the audio source.
  New 7.12, FM sound.
- December 28 · KE0TSE hardware run, report read by Claude. **First receive.**
  The unchanged ee15ddf objects with a reporting main (32,664 bytes,
  e8859462…) ran four rounds from RAM. 162.475 MHz read 79 on average with
  noise 34. The other six read 49 to 53 with noise 64 to 65. The reporting
  main read 0x30 back on every channel: 0x7026, transmit bit clear. The
  owner's photo shows WX5, SIG 052, NOISE 065, TX OFF and 8.33 V. The knob
  turned the radio off and the installed firmware starts as normal.
  Nothing flashed, no TX.

- December 28 · 6c113e3 · Code side, a separate clean Claude session without
  access to the stock image or its analysis; ChatGPT was unavailable.
  Completed prior item 1a–e offline. **Tested offline only. Nothing ran on
  a radio and no sound has been heard.**
  Sound path is pins only: PTB17, PTB2, PTB14, PTB10 and LINEOUT_CTRL = 0.
  Mute is 0x30 bit 7 through the shared driver and the unchanged
  locked_write (0x7026 and 0x70A6). The amplifier goes on last and off
  first, and is off for every chip write, mute changes included.
  board_rf_safe now holds amplifier off and PTB17 low. Shutdown mutes the
  chip after that and before PTB13 is released, except on a clock fault.
  Starts on 162.475 MHz without scanning. Knob, squelch and MENU as in the
  README. New state fields: sound_on, squelch_open, speaker_open. The
  workspace is at its 10,304-byte limit.
  Host tests cover pin order at start, tune, open, shut, fault and stop,
  every transfer and all 37 setup guards failing in a run with sound,
  noise 49, 50, 55 and 56, the two-sample rule, tick and click count wrap,
  and MENU with other keys and the knob. The V3 test runs the real board,
  panel and receive code together: switch-off while playing (also with a
  dead bus), display, clock, watchdog and input faults, and the lower side
  key held for 5 s. All 65,536 control words are still checked in three
  page conditions. 16 deliberate mutations each failed a test, among them
  no amplifier-off before a tune and no shutdown on switch-off. Restored.
  Host suite, layout-check, v3-check, ram-check and doc links passed.
  v3-check now links the receive objects. The ram-check exclusions also
  cover codec, modem, microphone and beep names. No image published.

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
python3 tools/check_doc_links.py
```

The host test uses anonymous Linux register mappings. The layout test
deletes its ELF. Do not flash test objects. See README for individual
offline tools and keep their local inputs private.

## Maintaining continuity

After each milestone update Resume here and Next work, then append the
date, tested code revision, changes, checks, failures, hardware observations
and open questions to this log. Distinguish simulations from measurements.
Commit the log on the same branch. If offline, return the revised Markdown
to the owner and identify unpushed changes. Never assume another assistant
has access to this chat, local toolchain, uploads or GitHub credentials.
