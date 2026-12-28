<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 MM ComTech -->

# MM ComTech · Ailunce HD2 V3 progress log

Updated December 28, 2026 · Last tested code 25631bd5995f42a63c3cf9d3cffcea5ba1ac985d

## Resume here

Port MM ComTech to the Retevis / Ailunce HD2 GPS. Owner KE0TSE
prefers the existing programming cable, no soldering, minimal steps and
brief milestone updates. The first hardware goal is a TX-disabled panel
and input diagnostic. Current stage is offline bring-up. No independent
MM ComTech image has booted on this radio. No release or flash target exists.

- [Branch](https://github.com/KE0TSE/RadioFoundry/tree/mmcomtech-hd2v3) · [Detailed board record](README.md) · [Older hardware draft](../../docs/spec/hardware-hd2v3.md)
- Keep work on `KE0TSE/RadioFoundry` branch `mmcomtech-hd2v3`. Check
  the remote head and any newer log entries before editing. A local base
  checkout may be stale. Preserve unrelated edits and production builds.
- Read root AGENTS.md and docs/CLEANROOM.md. Follow MIT attribution rules.
  No foreign firmware source, disassembly, private firmware, serial numbers,
  backups, keys or dumps in commits. Do not upload user files to others.
- Keep the working extended application intact. No writes, erase, IAP
  selection, RF transmission or substitute image from another model.

## Next work in priority order

1. Locate the exact extended V3.2.1 build or reproducible inputs and
   separate contacts export. The available stock ZIP and CPS core snapshot
   passed recovery_check.py. Neither item proves full recovery. Keep all
   originals private. No repeated IAP probe needed.
2. Seek independent, revision-specific evidence for application entry,
   accepted package format, erase boundaries, reserved RAM and recovery
   if the application fails. A menu and a successful stock update cannot
   prove recovery after a failed boot. Document what the cable cannot read.
3. Verify the CPU reference and PLL settings, watchdog budget, power sense
   and hold, LCD control pins, reset timing, offsets, color order and light.
   Obtain measurements or permitted documentation before selecting defaults.
   PTC0 high at startup has unknown purpose. Keep it untouched.
4. If a candidate extended build becomes available, record its provenance,
   size and digest privately. Compare against an independently known
   matching build. A digest difference from stock by itself cannot prove
   compatibility. No need to repeat the completed mux fault campaign.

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
- Reported 160 × 128 color panel, 1.77 inches. Controller unknown.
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
