<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 MM ComTech -->

# MM ComTech · Ailunce HD2 V3 progress log

Updated December 28, 2026 · Last tested code 510b45a9a6b28ac52c837428f3961c7e1e631a8d

## Resume here

Port MM ComTech to the Retevis / Ailunce HD2 GPS. Owner KE0TSE
prefers the existing programming cable, no soldering, minimal steps and
brief milestone updates. The first hardware goal is a TX-disabled panel
and input diagnostic. The owner's extended V3.2.1 application file
has been reproduced byte for byte. The later copy ending in `(1).bin`
matches stock despite its patched label. Use content checks for identity.
A private archive now preserves both application variants and the core
snapshot. Installed bytes and failed-boot recovery remain unverified. Spec section 7 now
holds the stock clock, screen, power and watchdog facts. The test main now checks RAM only. Current stage is offline bring-up. No independent
MM ComTech image has booted on this radio. No release or flash target exists.

- [Branch](https://github.com/KE0TSE/RadioFoundry/tree/mmcomtech-hd2v3) · [Detailed board record](README.md) · [Older hardware draft](../../docs/spec/hardware-hd2v3.md)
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

## Code to write next, from spec section 7

1. `pins.h`: power sense 0x2C, power hold 0x2D, backlight on PWM channel 0.
2. Power: drive 0x2D high early. Read 0x2C (low = on) as the guard's
   `power_good`, with several matching reads before believing "off".
3. Guard clock profile: 168 MHz. Compare only bits 23:0 of 0x010 and bits 3:0
   of 0x024. The guard compares whole words today, which would fail on the
   bits kept from the bootloader.
4. LCD profile: `st7735` type 0, offsets 0 and 0, RGB, 11 ms reset. Keep the
   120 ms wait before sleep out. Hand over the control pins as well as the
   data pins: the guard only moves IO_DIPLEX2 bits 9-16 now.
5. Backlight: PWM 0, 5 kHz, off until the first full frame is drawn.
6. Watchdog: `hrc_clock_init` stops it first. Arm it later at 10,000 ms or
   the shared 4,000 ms, and give the guard a real budget from that.
7. Battery: ADC channel 2 with the scale in section 7.5.
8. Host tests for each, then the CK803S build. Still no flashable file.

## Questions for the spec side

None open.

## Next work in priority order

1. Preserve the verified extended application, matching stock ZIP and
   extended CPS snapshot privately. Check for a separate contacts export
   and CPS project. The core snapshot cannot establish contact coverage,
   bootloader backup or calibration recovery. No repeated IAP probe needed.
2. Recovery is likely but not proven (spec 7.6). Still open: a recovery from
   an application that does not boot, an interrupted download, and how far
   the loader erases. Plan that test with KE0TSE before any first boot.
3. The clock, watchdog time, power sense and hold, LCD settings and light
   are now read from stock V3.2.1 (spec section 7). None is measured on a
   radio. PTC0 is set high at start-up for an unknown reason. Keep it untouched.
4. For any future file comparison use the pinned CPS revision below.
   Keep the stock and extended images separate. The extended zone
   records are incompatible with a stock 16-channel interpretation.

## Owner observations and hardware inventory

- US GPS HD2, FCC ID 2A3OOHD2. Version screen V3.2.1 dated 2026-12-24.
  The owner reassembled and tested the working radio. The CPS estimate
  V1.0 does not identify board generation. Keep H1 and HD2 work separate.
- Main board HD2PD 202404, front LHD2PA 202212. Photos show HR_C7000,
  AT1846S, Renesas RQA0011 RF power device, BTA512 module and
  ZHONGXINGYU ZXY1612U7M3LF GPS. The 26.00AN can near the RF chip
  does not establish the CPU reference. Broadcast FM part unverified.
- GigaDevice 25Q16CSIG (2 MiB) and Winbond 25Q512JVEQ (64 MiB).
  Boot and data roles unverified. Addressing beyond 16 MiB needs proof.
  The README records flex markings and A–D pad groups. No pad pinout proven.
- 160 × 128 color panel, 1.77 inches. Stock drives it with ST7735S commands
  and has no other panel type (spec 7.2). The chip marking is unread.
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

## Reproduce from the correct branch

Linux host with GNU Binutils 2.43.1, C-SKY GCC 14.2.0 and Newlib 4.5.
Use CK803S little-endian soft float. Adjust PATH for another installation.

```sh
git status --short --branch
git log -1 --oneline
export PATH="$HOME/toolchains/csky-elf/bin:$PATH"
make -C boards/hd2v3 test
make -C boards/hd2v3 layout-check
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
