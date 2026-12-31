<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 MM ComTech -->

# MM ComTech · Ailunce HD2 V3 engineering log

Finished work, for reference. [HANDOFF.md](HANDOFF.md) has the current state and next work. Read that first; this file only when a
past detail matters. Add new entries at the end.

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

- December 28 · Claude, spec side. Reviewed 6c113e3. It follows the spec it was
  given and keeps the transmit lock. No defect in the code. The spec was wrong.
- December 28 · KE0TSE hardware runs, reports read by Claude. Three RAM runs
  of the unchanged 6c113e3 objects with reporting mains.
  1. Sound as written (33,500 bytes, bb3e9dca…): one click, no sound. All
     pins and 0x30 read back as intended, WX4 signal 72, noise 37.
  2. Eight sound setups (35,236 bytes, caa6fb65…): all silent, codec beeps too.
     That pointed at the amplifier. Spec section 5 had the built-in speaker and
     the accessory output swapped.
  3. Six setups on the right output (35,220 bytes, b9f3a0e0…): **sound**. Beeps,
     weather with the shared values and weather with stock's values were all
     heard, and it went silent when closed. Stock's values sounded better, the
     shared ones much louder. Results in spec 7.12.
  Nothing flashed, no TX, 0x30 bit 6 never seen.
- December 28 · Clean Claude session, code side. 24109c20 corrects the sound
  output from spec sections 5 and 7.12. Built-in speaker or accessory by PTB16,
  with a change while open closing the first output before the other opens.
  board_rf_safe holds both amplifiers off and leaves the select alone. PTB20
  and PTB21 low before the first sound. Stock's six audio values on every
  tune, muted, through locked_write, which is unchanged. Shared driver unchanged.
  Host tests cover the pin order for both outputs, a detect change while open,
  shut, closing and tuning, the safe state, all six values after each tune, and
  a fault at each of 159 transfers and 37 guards. 13 deliberate mutations each
  failed the suite. Host suite, layout-check, v3-check, ram-check and doc links
  passed. RAM build 30,816 load bytes, 49,568 in all. Simulated only, nothing
  run on a radio. Open: debounce of PTB16.

- December 28 · Claude, spec side. Reviewed 24109c2: outputs, safe state and the
  six values match spec 5 and 7.12, `locked_write` unchanged. No defect found.
- December 28 · KE0TSE hardware run, report read by Claude. **The board code's
  own sound works.** The unchanged 24109c2 objects with a reporting main
  (33,712 bytes, f87aeae2...) passed all six steps: weather heard, MENU off
  and on, quiet on an empty channel, sound back, clear. 0x30 = 0x7026 open and
  0x70A6 shut. 0x2A and 0x2E read 1 when shut, 0x2A 0 when open. Accessory
  output and switch-off while playing were not reported. Nothing flashed, no TX.

- December 28 · KE0TSE hardware run, report read by Claude. **Storage chip backed
  up.** The shared RAM loader read all 64 MiB in 789 s at 250000 baud, every
  4 KB sector checked against the radio's CRC, and spot reads with full 4-byte
  addresses agreed. ID EF 40 20, status 1 = 0x00, status 3 = 0x60. The owner
  holds the private file. 500000 and 375000 baud failed on his CH340 cable and
  fell back by themselves. Nothing stored was erased or written.

- December 28 · KE0TSE hardware run with his OK, report read by Claude. **First
  writes from our own page, both chips.** Through the ROM loader and the shared RAM
  loader, one blank 4 KB sector on each chip was programmed, read back, erased
  and read back: 0x1FF000 on the program chip, 0x3FFF000 on the storage chip
  (full 4-byte address commands 0x12, 0x21, 0x13). CRCs of the whole program
  chip and the first 2 MiB of storage were the same before and after. The
  installed firmware started as normal. Restore of real contents is still untested.

- December 28 · KE0TSE hardware run with his OK, report read by Claude. **Restore
  proven for the program chip.** Our page wrote all 223 application sectors
  (0xD000 to 0xEBFFF) back from the owner's own backup through the ROM loader in
  108 s, no repeats, each checked by CRC. The whole 2 MiB matched the backup
  before and after. He reports normal start, receive, channels, zones and
  settings intact. The bytes were the same as before, so recovering a radio
  whose application is broken has only been simulated. No storage restore yet.

- December 28 · clean code session, offline only. **First full image, stages A to E.** `make BOARD=hd2v3`: FM receive, menus,
  stored settings and channels, CPS on the cable. About 225,600 bytes at 0x0300D000, 83,576 of 294,912 bytes of RAM.
  No transmitter, DMR, codec, debug link or stub. `locked_write` is unchanged, byte for byte. Shared code touched: a write limit
  and an address mode check in the SPI0 flash driver (compiled in for this board only), one guard in the menus, and
  `BOARD_UNLISTED`, which keeps a board out of the registry, site, flasher and CI. Three other images on this SoC, the closest board
  included, are byte identical before and after. The host test fails when a storage limit, the transmit refusal, a sound step or the screen
  repair is broken on purpose. Not run on a radio.

- December 28 · Claude, spec side. Reviewed 51cec94 to 56193c9: transmit refused
  in the board code, one RF write path with `locked_write` unchanged, storage writes
  limited to 2 to 8 MiB, start-up and power-off order as the spec. All board
  checks pass in a second build, image byte-identical (225,608 bytes, ede2b95d...).
  Questions answered in HANDOFF.md. No defect found. Not run on a radio.

- December 28 · KE0TSE hardware run with his OK, report read by Claude. **First full
  MM ComTech firmware on the HD2.** 56193c9e (225,608 bytes, ede2b95d...) was
  written through the ROM loader, 56 sectors in 33 s, no repeats, whole chip
  checked. The stock bootloader starts it. Before the write, quad enable was set
  and storage 2 to 8 MiB blank. He reports everything working and calls it a very
  light firmware so far. No details yet on each item: settings after a power
  cycle, clean switch-off, UHF, beeps, accessory output.

- December 28 · Claude. Merged the owner's firmware branch `p25-rx-release2`
  (88056b8d) into this one, which had started from `main`. The firmware side
  (core, drivers, platform, boards, tests, tools, docs) is that branch's, `site`
  and `.github` stay as they were here, and the HD2 changes were put back on top.
  Guards in core/ui/ui_dual.c let a build without DMR compile; the DM-32UV's code
  is unchanged by them. HD2 build now has the tactical themes, RSSI graph and
  the owner's start screen. 254,740 bytes, all HD2 checks pass. Not yet run.

- December 28 · Claude, spec side. The V3.2.1 image holds the HR_C7000 voice codec
  (spec 7.13), a build not seen before. A bench page to load the owner's own
  channels into the 2 to 8 MiB area was made; private, not in the repository.

- December 28 · KE0TSE hardware run, report read by Claude. The owner's converted
  codeplug (453 channels, 26 zones, 78 contacts) was written to our storage area and
  passed its check. He reports FM receive working as it should, DMR channels
  receiving a signal but not decoding, as expected without DMR in the build.
  Spec 7.14 is new: DMR receive.

- December 28 · clean code session, offline only. **DMR receive without voice** (next work item 1 a to e). The shared glue has a
  receive-only build, `HRC_DMR_RX_ONLY`: every transmit step returns before the engine, and its transmit code isn't linked. The glue's
  object for the DB25-D, DM-32UV and RT10 is identical before and after. `locked_write` is unchanged. The board tunes the RF chip for
  DMR with the shared table (stock's words by a build choice), sets RF_MODE 0x034C9860, and puts every RF register back for FM.
  Beeps keep the path heard on the radio. No codec or host for one: DMR is silent. Diagnostics shows PHASE_OUT, its widest swing,
  the build's choices, bursts, color code and errors. The codec's flash slot and RAM window are kept free. P25, NXDN and YSF stay off:
  they need memory the codec's host lends. 393,104 bytes, 114,280 of 216,576 bytes of RAM. The host test runs the real glue and
  engine: a call header to the stack, transmit refused in the radio interface and every modem call, no TX pin, DAC or RF transmit bit in
  any path, FM to DMR to FM on both bandwidths and both register sets, and each bus failure during a DMR tune. The image check also
  requires that only `board_rf_safe` names the DACs and that no codec signature is present. Not run on a radio.

- December 28 · clean code session, offline only. **DMR voice** (next work item 1b). Slot, RAM window and table window as spec 7.13.
  The shared codec host is linked without its encoder: `HRC_DMR_RX_ONLY` now covers vocoder.c, whose object is identical for the DB25-D,
  DM-32UV and RT10. Beeps and voice share the platform's PCM stream. The radio task alone switches the speaker, and in DMR only once a
  sound other than silence plays, so calls without a codec never open the amplifier. The host test runs the real host and stream
  with a synthetic slot of the real sizes: relocation, table copy, frames to the FIFO, amplifier at call start and end, both
  outputs, FM to DMR to FM during a call, an RF bus fault during a call, and empty, bad CRC, unmoved table, too long and old version
  slots. The image check refuses a codec signature outside the host's own comparison. P25, NXDN and YSF stay off (item 1b). Not run on a radio.

- December 28 · clean code session, offline only. **The modem's audio bias**: DAC channel C at 1825 while in DMR (`HD2_DMR_AF_BIAS`), off in
  FM. Its two functions in full/dmr_full.c are the only users of the DACs besides `board_rf_safe`. The image check follows every store in them: never
  channel B's level, always its power-down bit. The host test checks the same in every path. Diagnostics shows the level read
  back. Not run on a radio.

- December 28 · clean code session, offline only. **The audio codec's start** as spec 7.15 in full/codec_full.c, after the shared power-on
  set-up, the wait for LINEOUT_CTRL bit 31 limited to 500 ms, the amplifiers off. Stock's RF words are the default. Entering DMR
  rewrote the microphone gain to 0 dB; it keeps stock's 0x8E now. Third Diagnostics page for sound. The sound chain from the stream's
  start to the amplifier was read again without finding a fault that explains the silence from flash. Not run on a radio.

- December 28 · clean code session, offline only. **Beeps from rest**: a longer first lead and the core's amplifier hang, so a beep after a
  beep, a tune or FM sound doesn't reopen the output. A retune no longer closes it under a beep. DMR calls open it as they start.
  The beep level comes from the setting alone: this board has no volume to read, so the core doesn't scale it. Not run on a radio.

- December 28 · clean code session, offline only. **P25, NXDN and YSF receive.** New board trait `BOARD_RX_ONLY` (hal/hal_traits.h): the modem
  glue, the air interface driver and the full-rate voice path build no transmit code or encoder with it. Those objects are identical for
  the DB25-D, DM-32UV and RT10. The host test runs the real driver and soft modem for the three modes: from FM, from a DMR call, back to
  either, an RF fault, transmit refused, FM registers restored. It feeds noise and a tone, not real frames of a mode. Not run on a radio.

- December 28 · clean code session, offline only. **The modem's center from the radio's tuning data** (spec 7.16), read once at start, 150 bytes
  from 0x40 and nothing else of stock's areas (the host test's chip model checks that). Used for SIG_CENTER and RF_MOD_BIAS in every mode if
  all six values agree within 64 to 192, else 0x80. Not run on a radio.

- December 28 · clean code session, offline only. **First transmit step** behind `HD2_TX=carrier`; `off` stays the default and holds none of it. Order,
  pins and ramp as spec 7.16, the level from the radio's own table. `locked_write` lets one armed value with the transmit bit through, once; its
  code in the `off` build is as before. The timer's interrupt switches drive and pins off without the radio task, and every step that raises
  something checks that under the same lock. The host test runs the order, both bands, 120 cuts across the ramps, each RF chip write failing, a
  silent chip on air, the release and rest rules, band edges, battery, bad tables, mode changes and a power off in the ramp. The image check
  has a profile for each build and follows the only store to the drive. Never keyed.

- December 28 · clean code session, offline only. **The carrier keeps the FM receive values**, 0x0A = 0x4380 and 0x44 = 0x0AAF included, written
  again at each key-up. 0x0A is read from the chip before its transmit bit is set, and anything else refuses with `driver`. Never keyed.

- December 28 · clean code session, offline only. **FM voice** behind `HD2_TX=fm`: the carrier's key-up with the microphone, the channel's bandwidth and
  its CTCSS or DCS. What a transmission changes in the RF chip is saved before it and put back by the next tune. The host test compares every
  register of FM and DMR receive before and after, over 64 combinations of tones and bandwidths. The RF chip is looked at every 250 ms on
  air, not every 10, so its bus isn't heard. After a cut the core gets a PTT release, in the carrier build too. Never keyed.

- December 28 · clean code session, offline only. **DMR voice** behind `HD2_TX=dmr`, on the shared per-burst scheme (`dmr_rfburst.h`). One gate in
  `full/dmr_full.c` starts a transmission only with PTT held and passes only voice and a repeater's wake-up. The PA has a 35 ms limit per burst on
  TIMER_PA, the transmission 30 s on TIMER_AFSK. The lead comes from the RF chip's write time, measured at each start. In `dmr_glue.c` the air
  interface now follows `RFOUNDRY_RX_ONLY` too, other boards' objects are unchanged. The host test runs the real burst code with lost interrupts, a lost
  task, bus faults and cuts at the steps of both ramps. Never keyed.

- December 28 · clean code session, offline only. **`HD2_TX=on`, the everyday build**, replaces the bench builds carrier, fm and dmr. Four levels from TPWR with
  a limit per level and a ceiling of 52 %, channel powers from the one-level board become Low, a low battery holds Mid and High down. RF chip bus at
  2 us a half bit after the ID is read (this build only). The DMR lead has 600 us of margin and grows with the slowest key-up measured, to 3.5 ms at most. 180 s limit
  in six rounds of TIMER_AFSK. DMR data that the user sends passes the gate, the core's own doesn't. In `core/dmr/dmrDataService.c` the name of a TMS ACK is
  "reply" behind `DMR_DATA_TMS_ACK_IS_REPLY`, 0 for every other board. Never keyed.

- December 28 · Power tile 1 over fd3566b9. Owner reported 0 W, 0.05 W and 7.5 W on UHF at
  0.5W, Low and High. Mid was missing. The shared Quick Settings tile jumped from the board default
  (Low) to the highest index. HD2 Everyday now opts into a single step per press across all four
  levels. Other boards retain their shortcuts. No change to factory data, drive, limits or TX defaults.
  Tested the sequence, names and simulated DAC writes at 446.050 MHz with synthetic data. UI flow,
  full-test on, RAM, layout and both image checks passed. Image builds selected the installed FreeRTOS
  submodule only. Private install page uses the same write gate with new images and test text.
  The revised build has not run on hardware. Check all four outputs before considering any correction.

- December 28 · Power tile 1 (fd3566b9 plus the tile change recorded in 8ef4a5a).
  Owner installed on hardware, 148 blocks verified with no repeats. On 446.050 MHz FM into a
  dummy load, all four choices keyed with distinct increasing drive, ok15, no block or battery hold.
  Each displayed DAC command matched the integer conversion. The Surecom SW-33PLUS indicated below
  its 0.1 W range on the first two settings, 2.48 W on Mid and 7.35 W on High. The earlier stock
  comparison also showed an unreadable UHF half-watt setting. No drive, limits or defaults changed.
  Compare VHF and verify the stock compensation question before deciding on a correction.

- December 28 · Power tile 1 follow-up (same build). Photos confirm 146.550 MHz FM.
  Owner reports 0.01, 0.57, 4.23 and 8.94 W in ascending selector order. First indication below
  meter range. All four showed sent, blocked0, ok15, no battery hold and expected FM driver 0x4380.
  Recomputed each displayed DAC command using integer truncation. All matched. VHF photo key times
  ranged from about 0.43 to 1.41 seconds. Check whether meter readings came from separate longer
  transmissions. No firmware or tuning changes.

- December 28 · Owner confirmed meter readings were separate from the diagnostic photos.
  Photo key times do not establish meter dwell. Extended the synthetic Quick Settings test to
  both bench frequencies, checking rising and falling interpolation, all four selections and
  simulated DAC writes. HD2_TX=on full-test passed. This verifies command calculation only.
  No changes to radio code, factory calibration, limits or installed image.

- December 28 · Stock baseline reviewed with owner against spec 7.16 and the earlier handoff.
  Only the 0.5 W selection has documented comparisons. Similar below-range indications on each
  band cannot establish exact RF output. No stock comparison for Low, Mid or High was found.
  Next spec check is whether FM applies bias or supply compensation after table interpolation.
  No radio changes.

- December 28 · Based on 78ce94e. Added opt-in private FM trials for 146.550 and 446.050 MHz.
  The owner agreed to separate adjustments. The one-point maximum is a conservative trial choice,
  not a measured correction. Reject a mismatched row, disabled level, overlap or excess adjustment
  by retaining factory behavior. No changes to factory storage, DAC ceiling, timeout or band limits.
  Host full-test passed all six codec cases each for receive-only, normal TX and bench TX. Covered
  factory matching, bad levels, battery hold, DMR selection, adjacent frequencies, High and DAC writes.
  C-SKY GCC cross-compiled cal_full and tx_full as objects using the local private profile.
  No linked trial image, hardware test or push. Keep the original firmware analysis on the spec side.

- December 29 · Owner set priorities for HD2 V3. Power levels first, then DMR and FM stability,
  GPS and full APRS, DMR text messaging, private calls, and other modes starting with P25.
  The tracked branch's spec and handoff files matched the fork at review. No new FM compensation
  facts. Built local images from 30582d1 using C-SKY GCC with the available FreeRTOS submodule.
  Both image-check and stack-check passed for private FM bench TX (514228 bytes) and receive-only
  (502116 bytes). Least predicted stack margin 148 bytes in Idle on both. Bench symbols present
  only in TX. No hardware measurements, installer, release or push. Owner still runs Power tile 1.

- December 29 · Owner restored stock for FM comparisons. Applied spec-side rounding facts
  in 1c46e17. Whole-percent TPWR interpolation for FM and DMR, no change to modulation or
  guard logic. Added falling-slope boundary tests. Both normal TX and synthetic bench full-test
  passed all six codec cases each. Normal TX linked and passed image-check and stack-check,
  with no trial symbols. Old private profiles deliberately left unmatched. No hardware result,
  installer or push. Await stock meter comparison.

### December 29 · Owner's FM comparison, Surecom SW-33PLUS and dummy load

| MHz | Firmware | Half watt | Low | Mid | High |
|---|---|---:|---:|---:|---:|
| 146.550 | Stock | 0.0* | 0.25 | 3.99 | 7.89 |
| 146.550 | Power tile 1 | 0.01* | 0.57 | 4.23 | 8.94 |
| 446.050 | Stock | No detection | 0.0* | 2.20 | 6.69 |
| 446.050 | Power tile 1 | 0* | 0.04* | 2.48 | 7.35 |

Watts as displayed. Asterisks mark readings below the stated 0.1 W range. No detection is
distinct from displayed zero. Neither establishes zero RF. Separate sessions, battery and
temperature not controlled. Power tile 1 read higher in all five in-range pairs. VHF High
uses an integer drive already, so truncation cannot explain that difference. The newer
whole-percent build has not been measured. No tuning, installation or push.

- December 29 · Owner reported 100% charge for the stock FM comparison. No loaded voltage
  was recorded and the earlier Power tile 1 charge is unknown. Local a45fab6 captures pre-key
  and first successful FM poll voltage on page 4. One loaded sample cannot establish minimum
  voltage. No change to drive or safety limits. Normal and synthetic bench TX each passed six
  codec cases, including simulated sag. Normal TX passed image and stack checks. No install or push.

- December 29 · Prepared private HD2-FM-Voltage.html from a45fab6 with bench trims off.
  TX 514196 bytes and RX 502116 bytes passed image and stack checks. Verified embedded hashes.
  Node with simulated UI passed button, invalid backup, application bounds and restore gate checks.
  Chromium unavailable. No real serial install or restore tested with this page. No push or release.
  Repeat stock VHF High before changing firmware. Then record High FM forward watts and page 4
  pre-key and loaded mV at 146.550 and 446.050 MHz with the same load and meter.

- December 29 · Stock V3.2.1 High FM timed baseline complete. Surecom SW-33PLUS into dummy load.
  At exactly 3 s, 146.550 MHz produced 7.07 W and 446.050 MHz produced 6.40 W.
  Earlier 6.92 and 7.75 W readings had inconsistent PTT duration. Exclude from timed comparison.
  Owner previously reported 100% charge. Loaded voltage unknown. Installer download failed before
  installation. Resume with private installer delivery, then matching High FM tests and page 4 photos.
  No firmware changes or push.

- December 29 · Owner added Bluetooth to the roadmap. Provisionally placed sixth after private calls, before P25. Power calibration remains first.

- December 29 · FM voltage 1 (a45fab6) downloaded and attempted. Owner report shows four
  attempts at RAM stub block 0 with repeated ROM greetings and sign-offs (00 10 00 03).
  No ACK. Stopped before flash access. No wattage or voltage readings. Cause unresolved.
  Retry once with a seated cable, direct USB and radio off until prompted. If repeated,
  check normal stock startup and cable communication before another install. Keep timed baseline.

- December 29 · FM voltage 1 a45fab6 installed on retry from stock. Stub v8 ran.
  148 blocks written in 74 s, zero rewrites, zero incorrect blocks and zero repeats.
  Both High photos show 41.00%, DAC 1678 and ok15. Owner report and photos by frequency:

  | MHz | Report W | Pre mV | First FM mV (photo) | Photo TX ms | Stock W at 3 s |
  |---|---:|---:|---:|---:|---:|
  | 146.550 | 7.78 | 7700 | 7130 | 2054 | 7.07 |
  | 446.050 | 7.04 | 7730 | 7130 | 1530 | 6.40 |

  UHF note says 7120 mV. Preserve both sources. Loaded sample is early. Confirm whether
  meter readings used separate 3 s transmissions. No causal conclusion or drive changes.

### December 29 · a45fab6 FM meter readings

Owner confirmed the High photographs came from separate key-ups after the three-second
meter tests. Do not attribute those voltages or durations to the meter runs.

| MHz | 0.5 W | Low | Mid | High |
|---|---:|---:|---:|---:|
| 146.550 | 0.10 | 0.41 | 3.71 | 7.78 |
| 446.050 | 0.00 | 0.04 | 2.66 | 7.04 |

Watts as reported. Both lowest UHF readings fall below the recorded 0.1 W meter range.
Verify actual commanded percentages and DACs from page 4 before tuning. The pre-key
battery check only reduces Mid and High to Low. No change to firmware, trims or High.

### December 29 · Private FM trial 1 ready for owner testing

All six lower-level page 4 photos agree with whole-percent truncation and the DAC formula.
The radio reported levels OK. Meter readings near zero remain uncertain.
Private a45fab6 trial adds one percentage point at 0.5 W, Low and Mid on 146.550 and
446.050 MHz FM with matching calibration and adequate battery. High and DMR unchanged.
No profile or installer committed. No change to defaults. No push or release.

Image and stack checks passed. A temporary host fixture checked both bands, all four
DAC outputs and fallback on profile mismatch. All six codec scenarios passed.
Installer checks covered image hashes, backup rejection and simulated write bounds.
Installation, physical rollback and RF results unverified. Next collect watts at 3 s
for the lower three settings on each frequency, with 60 s cooling between tests.

### December 29 · FM trial 2 supersedes trial 1

Owner requested High too. d08c1c0 allows the same one-point maximum addition for
High in a private bench profile, subject to the existing 52% ceiling. Trial 2
steps all four levels once from factory at the same two FM frequencies. Normal
builds, DMR, battery checks and factory data unchanged. Profile stays private.
Image, stack, six host scenarios including private DAC checks, installer hashes
and simulated write gates passed. No push. Physical install and rollback untested.
Next collect eight 3 s watt readings, plus page 4 pre and FM mV from the same
High key-ups. Allow 60 s between tests. No measured trial output yet.

### December 29 · FM Trial 2 bench results

Owner report confirms installation of d08c1c0 over a45fab6 with stub v8.
148 blocks in 74 s, zero rewrites, wrong blocks or repeats. Rollback remains untested.
All eight new diagnostic captures (key counts 2–9) matched the planned drive
and DAC values with levels OK and zero blocked. Excluded earlier captures 20–23.

| MHz | 0.5 W | Low | Mid | High | High pre → early FM (mV) | High TX (ms) |
|---|---:|---:|---:|---:|---:|---:|
| 146.550 | 0.04 | 0.65 | 4.24 | 7.14 | 7680 → 7110 | 3630 |
| 446.050 | 0.00 | 0.18 | 2.61 | 6.89 | 7680 → 7090 | 4114 |

SW-33PLUS readings in watts into dummy load. Both half-watt readings fall below
the recorded 0.1 W range. Actual RF output there remains uncertain.
High drive rose from 41% to 42% while displayed power fell by 0.64 W VHF and
0.15 W UHF versus a45fab6. Meter sample instant and pairing with photos are
unconfirmed. Early FM voltage alone cannot establish the cause or a power ceiling.

Keep Trial 2 installed. After charging, repeat High on UHF, VHF, UHF, VHF with
at least 60 s cooling between tests. Record watts at 3 s and page 4 pre/FM mV
from each same transmission. Stop on heating, reset, held level or mismatch.
Hold further drive changes pending repeatability. DMR remains on factory drive
during FM calibration. Validate burst power separately before adopting changes.

### December 29 · Trial 2 accepted for everyday FM and DMR

Owner accepted the current numbers and requested uniform adjustments throughout
both supported transmit bands. This supersedes the proposed High repeat requirement.
Each band has four +1 percentage point additions after factory interpolation.
The same drive selection serves FM and DMR. No factory writes, new frequencies,
battery bypass or change to the default TX lock. Incomplete calibration, low
battery, per-level ceilings and adjacent-level conflicts suppress adjustments.
FM bench builds keep the previous private two-frequency behavior.

All six host scenarios passed for everyday TX, FM bench and TX off. Checked
both bands across ten additional frequencies, all levels, FM DAC and DMR
drive selection. Trial 2 arithmetic reproduced all eight photographed DAC
values. Target image and stack checks passed (514380 bytes, 135176 bytes RAM).
No hardware installation or band-wide RF validation yet. DMR burst power
remains unmeasured. Next focus on FM/DMR stability. Optional later work is
a user adjustment like the DM-32UV. No push or publication.

### December 29 · Owner confirms FM and DMR voice operation

Two-way DMR simplex, two-way FM simplex, DMR repeater and FM repeater all
worked as expected. Build and bands unspecified. These checks do not establish
RF output for the new band-wide tables in 976b79a. No repeat requested.

Next is GPS acquisition before APRS. The spec lists PTB15 active high as
probable power control and UART2 at 9600 baud as a possible GPS port.
Confirm routing and NMEA reception before enabling position features.
Automatic beaconing remains off. Documentation only, no push.

### December 29 · GPS receive-only diagnostic

Owner supplied the spec-side §7.17 findings in chat. The local hardware spec
still ends at §7.16. Stock-derived facts awaiting bench verification include
PTB15 active high, UART2 at 0x14050000, IRQ 11, 9600 8N1, APB 84 MHz and
divisor 546. Stock clears IO_DIPLEX0 bits 11 and 12. PTA11 is RX and PTA12
is inferred TX. No module commands. Stock switches power per channel (byte 30
bit 2), waits 50 ms after power-off before RF shutdown and holds a lost fix
for about 30 RMC sentences. No per-channel behavior implemented in this probe.

HD2_GPS_TEST=on requires HD2_TX=off. Uses shared UART formatting and ISR,
GPS ring, checksum framer and NMEA parser directly so the off interval is
observable and slow modules can answer after five seconds. Only RX mux changed.
Diagnostics page 4 retains off counts and reports on counts, errors, first
valid sentence processing time, talker/type IDs and fresh fix status. No
coordinates published, APRS or automatic TX. Normal builds leave GPS off.

Six host codec scenarios passed including delayed first line at 6000 ms,
checksum rejection, two talkers, fix expiry and power-down. TX combination
rejected. C-SKY image and stack checks passed (505856 bytes, RAM 133592,
no transmitter). No hardware run, installer, push or release. Next collect
page 4 outdoors using the README procedure after private installation.

### December 29, 2026 — Private GPS installer ready

HD2-GPS-RX.zip contains one offline installer. GPS RX source 618eea6
(build stamp 62e4b9d5-dirty). Restore FM Trial 2 uses the exact previous
TX-capable d08c1c0 image. Restore original backup uses the owner's local
program backup. Neither restores settings. No backup included.

ZIP integrity, embedded hashes and sector recognition passed for both images.
Node checks passed for missing file handling, invalid backup rejection and
sector write boundaries with synthetic data. Chromium executable missing.
Browser, physical installation, rollback and GPS reception remain unverified.
Next collect Diagnostics page 4 outdoors. No push or release.

### December 29, 2026 — GPS RX confirmed on the owner's HD2

Owner's install report confirms d08c1c0 FM Trial 2 to 618eea6 GPS RX,
146 blocks in 73 s, no rewrites, repeats or verification mismatches.
GPS RX is now installed with TX disabled. Rollback remains untested.

Outdoor Diagnostics page 4 showed GPS UART2 ON, fix yes, seven satellites.
First valid sentence processed at 422 ms after module power-on. Time to fix
is unknown. Powered reception showed zero UART errors, bad lines or losses.
Observed GPTXT, GPRMC, GPVTG, GPGGA, GPGSA, GPGLL and GPGSV.

PTB15 low for 3000 ms gave one byte and two errors. Silence unconfirmed.
Repeat on cold starts, record early and late off counts separately if needed.
Check for continuing bytes or valid NMEA while off. A startup transient is
possible but unproven. Verify power cycling and stale fix clearing before
normal GPS and APRS integration. No new RF approval or APRS test implied.
Owner supplied §7.17 facts in chat. The section is absent in this checkout.

## December 29, 2026 · recovery and shared GPS trial

Recovered 26 commits and merged 9b54222e. Direct Git authentication failed. The GitHub
app replayed each verified tree with new metadata. Remote 2bb53caa matches local merge
8a276853 byte for byte in Git. Start from the remote history. Keep the original bundle
for archival recovery only.

Joseph chose radio-wide GPS and DM-32UV behavior for shared features. The RX-only
CONFIG_GPS=y profile now uses the shared HR_C7000 driver. Diagnostics report first
valid poll time and sentence counts without coordinates. The 422 ms observation was
from the earlier diagnostic. No cold-start timing or hardware pass for this image yet.
See README for one combined session. Do not send automatic packets.

Simulations passed six codec cases each for default RX, GPS diagnostic and shared GPS.
Shared GPS covers a 4840 ms poll, missing module, settings toggles and final shutdown.
GPS power and RX unit tests passed. APRS radio host suite passed 770 checks. C-SKY
image and stack checks passed at 471624 bytes, RAM 130240 bytes. Dependency check
scoped to FreeRTOS-Kernel, the HRC7000 platform dependency. Image checker now
considers all local symbol addresses for duplicate names. A second injected signature
in a disposable test copy was rejected.

Dual watch UI disabled for the shared GPS trial. Fixed Easy Read's reliance on
dual-watch-only helpers. Do not claim simultaneous reception until the second RF
path is identified and overlapping signals verified. See HANDOFF.md for Claude.

## December 29, 2026 · single-receiver dual watch

The spec-side response (§7.18) resolves the earlier RX2 question. Joseph chose stock-style
alternation. The HD2 leaves board.rx2 unset and uses a 400 ms idle dwell on each side.
Active calls hold through the reply interval even with timed scan resume configured.
The tuner skips other-side checks during hang time. The existing adjustable delay defaults
to one second because the factory hang duration is unknown. Other boards retain their
defaults. Both GPS trial profiles default to dual watch off.

Radio core passed 7453 checks. Radio features passed 1717 with dual watch and 1305
without. Tests cover idle timing, FM hold, mixed FM/DMR, reply delay, simulated PTT
and resumption. All six codec cases passed for each of normal RX, shared GPS RX and
diagnostic GPS RX. C-SKY image and stack checks passed for normal RX (502228 bytes)
and shared GPS RX (471656 bytes) with FreeRTOS as the platform dependency. No hardware
run. On a later normal build, verify idle timing and retention during overlapping traffic.

## GPS trial · menu detection

The driver was wired at 408ffc51, but CAP_GPS was missing. The menu and Position
screen check board_has_gps(), which also needs that flag. Advertise the capability
only with CONFIG_GPS. Check detection and power via the board helpers, including
no module, startup, a valid sentence, disabling and re-enabling. Keep the diagnostic
and trial separate. Hardware confirmation of the shared GPS interface is pending.

## GPS interface 3188c1b · owner hardware results

Joseph installed the RX trial over 618eea6. Verification passed on all 138 blocks
in 70 seconds with zero rewrites, retries or mismatches. Tested indoors by a window.

| Photo | Power off | First valid sentence | UART2 | Bad count |
|---|---:|---:|---|---:|
| 1 | 2 s | 518 ms | On | 0 |
| 2 | 5 s | 517 ms | On | 0 |
| 3 | 20 s | 517 ms | On | 0 |

Every start passed the five-second detection window. These short interruptions
do not establish a cold GNSS start or time to first position fix. Joseph reports
GPS retained on channel change, fix cleared on disable,
reacquisition on enable and normal shutdown. APRS remains untested on hardware.

Additional GPS Status photos show two indoor 3D fixes. The Sky and Signal
pages show the same satellite counts as Status.

| Satellites used / seen | Fix | HDOP | Speed |
|---|---|---:|---:|
| 6 / 10 | 3D | 1.5 | 0 km/h |
| 9 / 13 | 3D | 0.9 | 0 km/h |

Both Grid photos show the same six-character Maidenhead locator and display
coordinates in decimal degrees and degrees, minutes and seconds. The photos
do not tie either fix to a specific restart. Location data and images omitted.

## APRS reception and radar · awaiting owner hardware checks

GPS interface RX remains installed. The next private trial enables the shared
APRS decoder and APRS map with GPS, TX off and dual watch off. The host model
received simulated modem samples while the speaker was muted. All six codec
cases passed with each GPS and APRS combination. The shared radio and APRS
suites passed 7,423 and 770 checks. The build rejects APRS with HD2_TX=on.
Check the FM path, packet decoding and station plotting together using the
[trial checklist](README.md#aprs-receive-and-map-trial). Keep the earlier GPS
results. There is no hardware APRS result yet.

## APRS RX 3e2d5df · owner hardware results

The installer recognized 3188c1b and verified 146 blocks in 73 seconds with
zero rewrites, retries or mismatches. Joseph sent a packet from another radio
and saw his station on the HD2. Stations heard, APRS map, channel restoration,
audio and shutdown passed. The HD2 remained receive-only.

One snapshot showed 116,800 audio blocks, 0 lost, peak 18,573, 0 failed starts,
3 valid frames and 45 FCS errors. The decoder sums errors across two paths and
suppresses duplicate valid frames. These counters cannot establish packet loss.
No second timed sample was recorded. The separate 504 ms reading is consistent
with the GPS first-sentence field. APRS messaging and beaconing remain untested.

## December 29, 2026 · APRS transmit trial, offline only

Base b6f1bb99. Nothing here has run on a radio. New profile `HD2_TX=on CONFIG_GPS=y CONFIG_APRS=y HD2_APRS_TX=on`.

**Timers.** The 180 s cutoff and the shared APRS tone refill both used timer 4 and its interrupt. The cutoff keeps timer 4, now as a
1 ms guard that also counts a DMR burst's 35 ms (that was timer 3). The refill can be moved by a board, and runs on timer 3
here. The tests fail if anything stops, restarts or re-registers timer 4 while a transmission is on.

**Checked on the host model:** packets on both bands decoded back from the FIFO's samples, each refusal, PTT and channel changes in
the middle, a dead refill timer, a FIFO that never plays, a stuck radio task, the longest packet, a cut at 60 points of the key-up,
every failing RF chip write, the chip silent on air, power off, the microphone's path at each step, the receive path given back,
then DMR calls and a lost burst after packets.

**Results.** full-test 6 of 6 codec cases in each of four profiles (default, GPS + APRS receive, HD2_TX=on, the trial). radioCoreTestAprs
7,423 checks, aprsRadioTest 781 (770 before). With the version string fixed, the default and the GPS + APRS receive images are
byte for byte those of b6f1bb99. On other boards the four shared files touched compile to the same code.
Trial image 521,488 bytes, 138,112 of 218,804 bytes of RAM, least free stack 148 bytes (idle task, as before).

**Found on the way.** The image check took two adjacent instructions for a DAC register's address. It now skips instructions. Diagnostics
read past the power names after a refusal for an unknown level. It prints `level?`.

**Open.** Everything on the air: route, deviation, decoding. Questions for the spec side are in HANDOFF.md.

## December 29, 2026 · dual watch, private calls and parity in the APRS trial · not run on the radio

By owner's instruction dual watch is in the `HD2_APRS_TX=on` image. The receive-only GPS trial still leaves it out.

- Dual watch and APRS: the map's tracking pauses it and brings the same pair back, a packet of ours waits for a call, its reply
  delay and the answer to our data. A packet lasts longer than one side's 400 ms, so an APRS frequency as side A or B
  hears only what starts on its turn.
- A text on the side that isn't selected was acknowledged there already. The user's answer went out on the selected side,
  where the sender doesn't listen. Opening the text now selects its side. This changes the other radios with dual watch too.
- Private calls: received, talked back to within the reply window, back to the talkgroup after it, and started by us,
  direct and through a repeater. Alerts and checks are answered for our own ID alone.
- A burst's limit: 36 guard ticks, of which the first may come at once, so 35 to 36 ms and never less than 35.
- PARITY.md compares the build with the build it is to match. Turned on in the trial: zone sharing, the debug link without register, memory
  and pin writes, satellites, fast codeplug transfer.

| Check | Result |
|---|---|
| radioCoreTest, radioCoreTestAprs, aprsRadioTest | 11,687, 11,679 and 915 checks passed |
| radioFeaturesTest, without dual watch | 1,717 and 1,305 passed |
| uiFlowTest, no color, satellite | 4,203, 3,264 and 3,552 flows passed |
| uiFlowTest built with the APRS map | 3,911 of 3,913. The two side key rows failed at 2ecb0cf1 too: that build isn't in the Makefile |
| Board tests, six codec cases each | default, receive trial, HD2_TX=on and the APRS trial passed |

| Image | Bytes | RAM of 218,804 |
|---|---:|---:|
| default | 502,244 | 133,088 |
| receive trial | 506,496 | 135,888 |
| HD2_TX=on | 515,120 | 135,272 |
| APRS trial | 692,140 | 154,200 |

Built without a translation, the default and receive trial images are byte for byte those of b6f1bb99. With Spanish only the
numbers of text keys differ, since three texts are new. The idle task has the least stack room, 120 bytes past the margin.

## December 29, 2026, night · private installer for the APRS trial · not run on the radio

Spec side reviewed the diff from b6f1bb99, repeated full-test and image-check for the trial and the receive-only profile (all pass) and built
both images from 753598d1, clean tree. Trial 692,140 bytes, SHA-256 19715c9f8c62…, receive-only 506,496 bytes, 104037c52903….
The owner's private install page ("HD2 MM ComTech APRS Trial v1", not in Git) holds both and restores the original. On a simulated radio
install, upgrade, switch, restore, cut-off, bad and flaky writes and wrong files behaved, and nothing outside the application area could be
written. It doesn't know 3e2d5df by name and asks before replacing it.
Bluetooth pin facts are in spec 7.22. Next: the owner's session on a dummy load, starting with the first packet.

## December 30, 2026 · the top key's default · not run on the radio

By owner's instruction the top key steps the power level on a press and turns digital monitor on or off on a hold, in every HD2 V3
image. Stored assignments still win. Two shared changes for any key with these functions: Power level now shows its level in a toast, does
nothing while transmitting and says so on a radio with one level. Monitor toggle on a DMR channel now also ends a squelch latched open on
an FM channel, where a hold could only add to it and SK1 was the way out.
Tests: test_full.c holds the key through the scan and the gesture engine (one event a hold, no power step), uiFlowTest has the wrap, FM,
lock, transmit and dual watch cases. full-test and image-check passed for the APRS trial and the receive-only GPS and APRS profile.

## APRS trial v2, 8df097b3 · owner hardware results, December 30, 2026

Installed over 3e2d5df: 192 blocks in 94 s, none written again, none wrong after, no repeats. The owner's report says "Everything worked in
every step. All testing passed". The page's steps were: one position packet (tones, decode), an FM and a DMR call both ways, dual watch with
FM on A and DMR on B, a text on the unselected side with its delivery and the answer, a private call and the return to the talkgroup, a
call alert and a radio check, and the APRS map pausing dual watch. Don't ask for these again.

The report has no figures. Still not measured: packet deviation (`HD2_APRS_AMP=28` stays an estimate), power per level on packets, the
packet counters on Diagnostics. The top key wasn't a test step of its own. Not covered: P25, NXDN and YSF on a real signal, a long time idle,
APRS messages with their acknowledgment, automatic beacons.

## December 30, 2026 · Bluetooth headset, first stage · not run on the radio

From spec §7.22 alone. `CONFIG_BT_AUDIO` is on in the APRS trial and refused in every other HD2 image. The user's setting starts off.
Shared: `hal_bt_audio_t`, two rows in Settings > Connections, the top line's icon, the debug link key `input.bt_audio`. The existing
`CONFIG_BT_PTT` reads a module on a UART and wasn't usable here: its setting is on by default and never switches a supply.
Board: `full/bt_full.c`, stepped by the radio task without waiting, and one more output in `hd2_sound` (weather.c). Transmit limits, gates and the
microphone's path are as before. 0x3A stays low and 0x30 stays an input: the open questions are in HANDOFF.md.

Tests: `tests/test_bt.h` on the pin model. Off at start-up whatever the status pin does, the pulse (500 ms) and the 400 ms wait, dropouts of 58 ms
ignored, connect and disconnect in FM, a beep and a DMR call, search in a call, key-up in FM as fast in a pulse as without one, no DMR burst
late or missed over a whole pulse, a packet, an RF fault, off in a call, power-off in use and in a pulse, and a power-off that doesn't take. Six
deliberate faults in the code were each caught. uiFlowTestSatellite has 8 flows of the rows and the icon, radioCoreTestAprs the stored setting.

| Suite | Result |
|---|---|
| Board tests, six codec cases each | default, receive trial, HD2_TX=on, the APRS trial, and the trial with `CONFIG_BT_AUDIO=n` passed |
| radioCoreTest, radioCoreTestAprs, radioFeaturesTest | 11,687, 11,689 and 1,717 checks passed |
| uiFlowTest, no color, satellite | 4,212, 3,273 and 3,601 flows passed |

| Image | Bytes | Before | RAM of 218,804 |
|---|---:|---:|---:|
| receive trial | 506,644 | 506,628 | 135,888 |
| HD2_TX=on | 515,260 | 515,236 | 135,272 |
| APRS trial | 694,584 | 692,256 | 154,248 |

Built without a translation, the default, receive trial and HD2_TX=on images are byte for byte those of 5debc5ba. With the translations
the few bytes are the numbers of the new text keys.

To check on the radio, in this order: the setting on, Diagnostics while a headset pairs (`pin` goes to 1), FM receive in the headset and its level
against the knob, a headset switched off in a call, then a short FM and DMR transmission on a dummy load with the headset connected.

## December 30, 2026 · the headset's microphone · not run on the radio

From spec §7.22 with the spec side's answers of the same day. Headset mic (Off, On, On + accessory) is stored in the second of two reserved
bytes, so `settings_t` stays 456 bytes. `hd2_bt_talk` raises 0x3A when PTT has begun a voice transmission, `board_rf_safe` and
`hd2_bt_mic_off` end it. Limits, gates and the microphone's switch to the RF chip (0x31) are as before.
The level on Diagnostics takes the meter that voice activated transmit has in `platform/hrc7000/audio_pcm.c`, now also built with
`CONFIG_BT_AUDIO`. It runs only while the line is drawn and stops a second later. That the codec's input runs while idle is taken from
the key beeps, which read it as their clock on the radio, with a microphone peak of 7188 (spec §7.15).

Tests (`tests/test_bt.h`): ten ends of an FM transmission in both On values, with and without an accessory plugged in (PTT, the core, the limit,
`board_rf_safe`, a dead RF chip, headset gone, either change of the setting, Bluetooth off, a search), power-off, refusals, a failure and a cut in the key-up,
packets, DMR voice with its limit and a lost RF task, a text's transmission, the level line, and 0x30's return with a slow rise. All of
test_calls.h runs with the headset's microphone set: each voice burst had it, no data burst did. Eight deliberate faults were each caught.

| Suite | Result |
|---|---|
| Board tests, six codec cases each | default, receive trial, HD2_TX=on, the APRS trial, and the trial with `CONFIG_BT_AUDIO=n` passed |
| radioCoreTest, radioCoreTestAprs, radioFeaturesTest | 11,687, 11,694 and 1,717 checks passed |
| uiFlowTest, no color, satellite | 4,212, 3,273 and 3,616 flows passed |

| Image | Bytes | Before | RAM of 218,804 |
|---|---:|---:|---:|
| receive trial | 506,660 | 506,644 | 135,888 |
| HD2_TX=on | 515,268 | 515,260 | 135,272 |
| APRS trial | 696,080 | 694,584 | 154,296 |

Built without a translation, the default, receive trial and HD2_TX=on images are byte for byte those of 5debc5ba.

To check on the radio, in this order: the level on Diagnostics with Headset mic On, speaking into the headset, then into the radio. Receive sound in
the headset. Then on a dummy load at 0.5 W with a second radio: FM with Off, On and On + accessory, a DMR call with the value that worked, and
the headset switched off while talking.

## December 30, 2026 · room for the ID database · not run on the radio

The owner approved the upper half of the data flash for it. 32 to 48 MiB are in use now, at 0x700000 of the addresses the core sees, and the
native area is behind them at 0x1700000, in its old place on the chip. `openfw_end` 0x700000 → 0x16FF000. Map, first start and limits:
spec §6.1. Everything stored below 0x700000 stays where it is. No core code changed: the CPS address checks and the ID database's sizes hold
up to the new end.

Tests (`tests/test_high.h`, on the 64 MiB chip model, which stops on any program or erase outside the two windows, on a lock given back with the
register not at 0, and on a read that runs into the next 16 MiB): every edge of the map, operations over 0x700000, refused ranges without a
command, each command of a write failing alone and with all after it, a register that doesn't take, takes another value, slips or
doesn't go back, a program that never ends, first and second start, cuts in the check and at every command of the marker, foreign data at
seven places, four other chips, an ID database of each format filling the room, the journal cut over the edge, and the fast codeplug protocol. Nine
deliberate faults in the driver were each caught.

| ID database, full | Records | Bytes on the bus for a lookup, at most |
|---|---:|---:|
| Format N, 27-byte records | 792,347 | 820 |
| Format C, short names | 1,926,457 | 5,711 |

| Image | Bytes | Before | RAM of 218,804 | Before |
|---|---:|---:|---:|---:|
| default | 503,772 | 502,384 | 133,104 | 133,088 |
| HD2_TX=on | 516,648 | 515,256 | 135,288 | 135,272 |
| APRS trial | 697,460 | 696,064 | 154,312 | 154,296 |
| receive trial | 508,036 | 506,644 | 135,896 | 135,888 |

On dm32 and db25d the files changed here compile to the same linked code as before.

To check on the radio: the first start with its time on Diagnostics, page 2. The second start without the wait. Channels and settings as before.
Then an ID database larger than 4.6 MB, with a high ID looked up, and stock's data unchanged by a backup before and after.

## December 30, 2026 · boot loop on 5624aa2d

Joe saw the MM ComTech logo repeat every second or two immediately after a successful install.
The Fork web site job bundled ke0tse-20261230-5624aa2d. No radio crash record was available.
The first-start display delays allow idle to run. The 16 MiB scan then keeps idle out and fed only
the hardware watchdog. With crash logging enabled the tick interrupt uses the software feed time
and can call the hang handler after 3 s of a 4 s timeout. This explains a possible reset before
the marker is written and another full scan next boot. Actual reset cause on the radio is unconfirmed.

Use watchdog_kick after each completed 128 KiB of scan progress. Keep hang detection enabled and
the same write guards, map, marker and scan. The host regression links the real watchdog logic,
models an idle pass and a 2 MB/s scan, and checks the hang predicate during reads. The old code
failed this assertion. Recovery on the radio is pending. Do not repeat unrelated RF tests.

With the fix, full-test passed all six codec cases per profile, including the timed scan.
C-SKY image-check and stack-check passed for default, HD2_TX=on and the GPS/APRS release profile.
The release test build used 697,488 bytes of flash and 154,312 bytes of RAM. Documentation links passed.
No radio was connected during these checks.

## December 30, 2026 · combined voice TX trial based on 5b683f970

Joe verified P25, YSF and NXDN reception on his HD2, and reports working Bluetooth.
DMR repeater audio worked with more distance between transmitter and monitor after the
talkgroup correction. No further DMR diagnostics requested. The storage map was visible
on the running radio. No exact installed build or headset mic selection was recorded.

The full GPS/APRS web build now includes conventional P25 Phase 1, YSF and NXDN
transmit through the shared modem. HD2_AIR_TX=off restores the prior feature set.
No workflow or shared firmware changes. Require physical PTT, force the half-watt
setting and use a 15 s timer for continuous voice. Keep the 35 ms DMR burst limit.
Trunked P25 stays receive only. Keep air_verified clear.

Simulation covers queued modem chunks, one continuous key-up through multiple slots,
receive restoration, denied starts, stuck PTT release handling and the hard cutoff.
The timer removes RF first. The next radio poll records the cutoff and retunes.
Separate host tests cover the protocol engines, soft modem, IMBE and HRC7000.
C-SKY image and stack checks passed for default, FM/DMR, APRS fallback and combined
profiles. The combined test image used 705040 bytes of flash and 155360 bytes of RAM.
Open hardware checks include decoded speech, actual power, modulation and return to
receive in each new mode. Use one install and the README trial steps. No radio flashed.

All six codec-slot cases passed for each of the four board profiles. Documentation links passed.

## December 30, 2026 · conventional voice power and timeout after 8ab43a287

Joe reports successful live P25, YSF and NXDN calls using the trial settings.
Exact submodes, rates and measured wattages were not reported. Joe asked for the
existing voice power settings and removal of the trial timeout.

Use the channel's power and the same independent 180 s voice guard as FM and DMR.
The menu timeout can end a call sooner. Preserve physical PTT, battery and band checks,
the drive ceiling, DMR burst timing and the block on trunked P25 transmit.
Existing saved power selections now take effect. No codeplug migration is needed.

Host simulation checks all four drive levels on VHF and UHF for P25, YSF and both NXDN
rates. It also checks low-battery reduction and refusal, held and released PTT, and
receive restoration. Higher power on the radio remains unmeasured. Check the saved
setting before keying and use brief dummy-load measurements in one install.

All 18 board simulations passed across default, FM/DMR and full GPS/APRS profiles.
Image and stack checks passed for all three. Documentation links passed.

## December 30, 2026 · D-STAR DV and MM Mesh on top of 4470a0c0b

Joe requested D-STAR first and DMR mesh texting next. One full GPS/APRS build includes both.
No new radio tests reported. The prior live results covered P25, YSF and NXDN at trial settings.

On a board lending the DMR codec state to P25, D-STAR now uses the aligned union
shared with idle NXDN and YSF engines. Other platforms retain the P25 idle-memory path.
Both layouts passed the D-STAR radio-core test. The HD2 uses the built-in MBE2400
voice codec. A valid MY call is required by the core. D-STAR alone has the half-watt
setting and 15 s limit for first testing. The modem reports approximate pulse shaping.

The shared MM Mesh service handles the dedicated simplex channel, roles, callsign,
one hop, expiry and duplicates. User texts use the existing SMS gate. Mesh forwards
and legacy receipts use the restricted data reply gate. The HD2 service test sends
as 990004, receives the same message twice and verifies one delivery and one forward.
See README for the one-install test. Confirm permission before new transmissions.

All six codec-slot cases passed on each of default, FM/DMR and full builds.
C-SKY image and stack checks passed. Full build used 725692 bytes of flash and
158664 bytes of RAM, leaving 97604 bytes before the codec slot. D-STAR, MBE2400,
HRC7000, mesh service and mesh menu host checks passed. The host Makefile now builds
the missing pager test prerequisites and links the CRC helper for the pager radio test.
The aggregate suite stops on three dual-VFO overlay assertions (gfxTest.c lines 910,
921 and 930). Both gfxTest variants fail identically on unchanged 4470a0c0b.
The layout scan reported 524 problems across 10175 screens. Its output matches the
baseline byte for byte. Standard, no-color, satellite and mesh UI flows passed separately.
The field theme executable needed a non-PIE build here and the framebuffer edge check
ran with leak detection off because the sandbox cannot run LeakSanitizer under tracing.
Running the interrupted protocol group separately exposed one radioKeysTest key-range
assertion at line 235. It failed identically on 4470a0c0b. The remaining protocol tests passed.

## December 30, 2026 — Follow-up to D-STAR and MM Mesh

GitHub branch mmcomtech-hd2v3 received 0f0bb0d65 with [skip ci]. Verified the
parent 4470a0c0b and an identical tree to local fde413616. No main merge,
web deployment, flash or RF test.

The pre-existing display failures came from changing the space reserved for
volume bars when a status appeared, drawing the caller card across dual-watch
text, a clipped monochrome header and the long Connections label. Keep both
panes in place during status changes. In Modern Pro, show the card in place
of the panes during a call. On mono the volume overlay can replace the header.
The menu now says Text rate. Regenerated both galleries and compared them.
Updated the 36 affected individual screens only. Composite sheets also contain
unrelated changes from the older checked-in gallery and were left alone.

The host radio key test assumed upstream keys only. The fork already assigns
0x805B to Text rate. Keep that assignment, test saved settings and reject an
invalid rate. The field theme color test now links only the sections it uses.

Three HD2 image and stack checks and all 18 board simulations passed. The
GPS/APRS TX image uses 725236 bytes and 158664 bytes RAM, leaving 98060 bytes
before the codec slot. Hardware status unchanged. Use one install for the
pending D-STAR and MM Mesh checks.

The aggregate host run passed with ASAN_OPTIONS=detect_leaks=0 for the
sandbox tracing limitation. Both graphics tests and all UI flows passed.
The layout check went from 524 reports to zero on 10175 screens. All 44
radio key checks passed. Documentation links and all four catalogs passed.

## December 30, 2026 · D-STAR power and timeout after 3ecde5f6

Joe asked to remove the D-STAR trial restrictions. D-STAR now uses the channel's
power and the same independent 180 s voice guard as P25, YSF and NXDN. The menu
timeout can end a call sooner. Physical PTT, the MY callsign check, battery and
band checks and the drive ceiling are unchanged. Keep air_verified clear.

Host simulation checks all four drive levels on VHF and UHF, low-battery reduction
and the 180 s cutoff for D-STAR. It has not been verified on air yet. No radio flashed.

## December 30, 2026 · Power trim after e5fd7773

Joe asked for the DM-32UV's power trim. Settings > Advanced > Power trim VHF and UHF, -30 to +40 % of each level's
drive in 2 % steps, stored under the same codeplug key (0x8059), so a codeplug carries the trim over. The core reads the
key before each key-up, APRS packets included. `trimmed_power()` in `full/tx_full.c` holds the limits: the 52 % ceiling, the
factory 0.5W drive as the floor, and no increase on a low battery or an incomplete table. The factory table is only read.

Host tests cover both bands, all four levels, the limits and the menu value reaching the next key-up. **Not yet run on the
radio.** First use: dummy load and wattmeter, one step at a time.

## Modern Pro 2.0 tactical display pass on 09086b141

HD2 opts into UI_PRO2_SHARP for the eight tactical palettes in dual watch.
Check the selected badge on both sides, RX/TX separator, history and call
cards on the physical display when convenient. No tuning or TX changes.
Both host graphics variants, theme contrast and 1628 layout cases passed.
Compared 40 paired tactical renders and 36 unchanged controls. The standard
gallery was identical. All three C-SKY image and stack checks passed.
The full build used 726952 bytes of flash and 158672 bytes of RAM. No flash
or live radio check performed.

## December 30, 2026 · Owner results and handoff at 09086b14

- **D-STAR:** transmits fine from the HD2 (Joe). Calls from his DM-32UV showed the caller but had no voice, between two
  DM-32UVs as well, so the fault was in that radio's transmit. Fixed on radioworks `p25-tx-audio`: 1ad0ea4 starts the
  microphone's stream before transmit and restarts it if it stops, f2a975b turns the speaker route off at key-up, which a
  start tone had left on. Joe confirmed that D-STAR receive with voice works on the HD2. Fixed in radioworks only. This branch was not changed or checked for the same fault.
- **MM Mesh:** texts did not pass because every radio had the same DMR ID on its mesh channel, and a radio ignores its own
  ID. With separate IDs it works. A copied codeplug carries the ID along, so change it on each radio.
- **Power trim:** 09086b14 pushed. The published profile passed `full-test` and `image-check`: 97 KB free before the codec
  slot. Not run on the radio.
- **Known gap:** the web Codeplug Editor has no row for the trim (key 0x8059). It should keep the key as it is. Not tested.

## December 30, 2026 · Street map under the APRS map

Joe asked for the N2UGS firmware's street map on the HD2 and the DM-32UV. The core reads a map from the last 2 MiB of the
codeplug image (`docs/spec/aprs-map.md` 6, N2UGS's MIT code) and draws its roads under the stations. The Codeplug Editor
builds and writes it. The HD2's image ends in the upper data flash window, so the ID database keeps about 19 MB. No
board code changed. Host tests and the published profile pass. **Not yet run on the radio:** check drawing speed when
zoomed in, and that audio stays clean while the map redraws.

## December 30, 2026 · Speaker mute, Freq trim, Spectrum scope, FM tones and DTMF

`speaker_mute`, `scope_*`, `ref_trim`, `tx_tone`, `tx_tone_key` and `tx_dtmf` in `boards/hd2v3/full`. The tone player is
`hrc_afsk_tone` beside the packets' code. FM voice now readies the modem and powers DAC C at key-up, before the PA drive's DAC,
because that code writes the DACs' power word. On air a tone changes one RF chip register (0x59, voice deviation) and pin 0x31.
`check_image.py` checks that no tone code calls a key-up. `test`, `full-test` in nine profiles and `image-check` in three pass.
**Not run on the radio.** Open: whether the modem's outputs modulate with the RF chip in its FM register set.

## December 30, 2026 · Hotspot, SFR and the build options

Joe's decision: hotspot and SFR on in the published profile, the rest as options that start off. A role is armed by the core
(`hd2_tx_arm`) and keyed for each of its transmissions. The hotspot runs in the cable's task, so it waits up to 50 ms for the radio task
to key: only that task may touch the RF chip. Named at the gate: `ars`, `lrrp` (its own name now), `emergency`, the trunking engine's
sending state, the emergency's hot mic. The LRRP reply setting starts off, and an older record saved with the old default reads as
off. `full-test` in the usual profiles and with each option, `image-check` with each and all, five core host tests: pass.
**Not run on the radio.** Not built: split hotspot, CW ID, web page, TFTP, SNMP, remote monitor.

### 2026-12-31 • Full-screen caller cards

The 160×128 indexed display uses the full panel for single and dual watch
caller cards. DMR receive prioritizes callsign, name, numeric ID and the
cached directory suffix. Extra text wraps over two lines when needed.
No directory format, RF or timing changes. Graphics tests cover RX and TX
in eight palettes. The local TX/GPS/APRS build and stack check passed.
Pending on the radio: inspect a known DMR caller with location, a caller
without a directory record, and the transmit card. Check that the usual
Home screen returns after the card closes.

### 2026-12-31 • DMR start tone audible

Joe's radio played the start-of-transmission tone in every mode but DMR. There the core plays it after the key-up call and before the
first burst, and the board shut the speaker for the whole transmission. Now the output (or the headset) opens in that wait alone
(`hd2_tx_permit_hold`), at PTT, again after a busy channel, and once a repeater was woken. It shuts as the call begins, before anything is
queued, and a burst that finds an output open is cut. The headset's microphone opens after the tone. The core waits for the tone's end, so
the voice starts about 0.3 s after PTT, 0.16 s of it `HD2_BEEP_LEAD_MS`. Data plays none. `full-test` (`start_tones`) fails without it.
**Not run on the radio.** To check: the tone's first moment isn't clipped, and nothing of it is in the transmission.

### 2026-12-31 • MDC-1200, frequency search, broadcast FM, turn-off tail, receiver sleep

- MDC-1200 from RadioWorks (`core/mdc`): keys 0x803C, 0x803D, 0x8047 and 0x805C. `hal_afsk_t.tx_gen_start` is new.
- Frequency search from RadioFoundry's later core, with `core/radio/freq_sweep.c` in place of a counter. PTT ends a search first.
- Broadcast FM: `full/bcast_full.c` over the shared chip driver. The platform's `bcast_hrc.c` isn't used: its bus recovery clocks the RF
  chip's lines, and `check_image.py` bans it. That check now knows the tuner's two functions, with 0x11 as their only address.
- DCS turn-off tail and receiver sleep as in spec 7.23. No CTCSS tail.
- Checks: `full-test` (`test_burst`, `test_search`, `test_turn_off`, `test_sleep`, `test_bcast`, `start_tones`), `image-check` for the published
  profile, each option and all four, `HD2_TX=off`, and the host tests. **Not run on the radio.**
- Open: how fast the RF chip's level follows a tune (`HD2_SEARCH_SETTLE_MS`), whether 0x31 = 0 is the tuner's sound, the burst's deviation.
