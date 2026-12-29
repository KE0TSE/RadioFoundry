<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 jonmead -->
# HD2 V2 GPS · Analog FM transmit development

## Status

**Test 15 installed and booted on one V2 GPS.** The running application handed
off to the RAM updater. All 91 sectors and the stock version record verified
byte for byte. The remaining program CRCs matched stock. After restart the HD2
reported build 15, idle FM at 462.6375 MHz, no RX errors, no TX fault and a closed
TX window. No live TX attempt was made.

The [FM driver](../../boards/hd2/fm_tx.c) and [board adapter](../../boards/hd2/fm_tx_board.inc)
support one experimental physical PTT attempt. Test 15 uses **96 DAC counts
and driver 8** as a hypothesis. It keeps the existing C7000 FM initialization,
narrow limiter 4 and 0 dB mic gain. These inputs do not establish a power or deviation.
The normal Test 14 build remains receive-only and the zero-profile fixture rejects PTT.

The [bench tool](hd2_tx_bench.py) only reads status by default. Its explicit
`--allow-rf` and `--loaded` options are for a supervised measurement into a
rated 50 Ω UHF dummy load with a suitable power meter. Never connect a transmitter
directly to a NanoVNA input. The load confirmation is an operator assertion.
The firmware cannot sense the load. The tool requests the single drive value
through the existing debug link and never sends PTT. A successful request expires
after 30 seconds or one attempt. Restart clears it. Verify
`board.tx_window_ms` and `board.tx_enabled` return to zero.

- The bench build checks physical PTT, the power switch, one narrow FM channel,
  no tones and one power setting. It keeps drive off while tuning.
- The HD2 frequency registers do not reliably echo writes. The driver checks
  both acknowledged frequency words, requires two consecutive lock readings
  and rereads the carrier and drive controls. These checks cannot measure RF output.
- During TX the radio task polls the controls and PLL. A 1 kHz timer cuts drive
  on release, switch-off or a three-second timeout. The radio task handles I²C cleanup.
  A clean cancellation allows retry after retuning. A hardware or cleanup fault
  inhibits TX for the rest of that boot.
- Debug fields include `board.tx_armed`, `board.tx_fault`, `board.tx_cancelled`
  and `board.tx_left_ms`. A software timeout cannot guarantee silence if the
  clock, bus or processor fails. DMR transmission is outside this test.

The [HD2 hardware notes](https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/04-fm-analog.md) describe two-point modulation through the HR_C7000, an AT1846S RF path, UHF selection on B19, microphone gating on B3, and power control via DAC B and the RF driver. The [chip guide](https://www.opengd77.com/downloads/datasheets/AT1846S/AT1846S-ProgrammingGuide-1.4.pdf#page=22) describes register 0x0A. Neither establishes the gain curve of this unit. The modem profile, GPIO behavior, DAC routing, power ramp, voice deviation, actual output and dekey behavior remain unverified on hardware.

## Stock evidence

The [read-only inventory](hd2_tuning_report.py) checks two 64 MiB data images and the original program backup. Locally generated candidate rows contain tuning data only. No channel identities, voice data or firmware images are included in that report.

- The [HD2 specification](https://www.ailunce.com/Product/HD2/Specification/) gives a 50 Ω antenna interface and 8, 4 and 1 W UHF levels. The [official manual](https://www.ailunce.com/Assets/file/AilunceHD2-Multi-language%20Manual-A0-Ailunce%20website.pdf#page=5) also lists 0.5 W and gives a different high rating. The stock program has Low, Middle, High, Extra low and a separate 0.5W Power label. None of these is a drive code.
- The owner's stock 462.6375 MHz channel is narrow DMR. Its power bits are ambiguous. Do not reuse a DMR channel index as an analog power setting.
- Both backups contain the same 4 KiB data sector at 0x7AF000. The last occupied byte is at relative 0x3D2. Of 979 bytes through that point, 932 are non-FF. Decoding the header as paired BCD values in tenths of MHz gives repeated 136–225 and 400–480 limits.
- Three 25-byte sequences at relative 0x139, 0x258 and 0x152 have strictly descending values at all 25 corresponding positions. Each sequence occurs once in the data chip and has no exact copy in program flash. This is consistent with related curves. It does not establish what they control. Additional candidates include a 25-word row at 0x1AD. A 13/12 split seems possible from the byte values at 0x120. The band order and frequency breakpoints are unconfirmed.
- The [public firmware notes](https://github.com/fenfir/hd2_infodump/blob/main/docs/firmware-summary.md) and stock labels identify audio and brightness tuning fields. The [open questions](https://github.com/fenfir/hd2_infodump/blob/main/docs/firmware-open-questions.md) leave the actual mapping unresolved. Do not treat this sector as a power lookup table. It is outside the application write range.

## Extra Low investigation

**The best published candidate is 96 DAC counts. The stock 0.5 W analog FM drive pair is still unknown.** The [APRS hardware notes](https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/09-aprs.md#L152-L154) list the following reference values. They describe a separate implementation, with no calibrated wattage at 462.6375 MHz.

| Level | DAC B reference | Decimal |
|---|---|---|
| Extra Low | 0x060 | 96 |
| Low | 0x100 | 256 |
| Medium | 0x200 | 512 |
| High | 0x400 | 1024 |

That source gives two RF driver settings, 8 and 15, without assigning each of the four levels individually. The [DMR bench notes](https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/06-dmr-tx.md#L68) give a different combination for Medium and a Low setting of 262 counts with driver 8. Neither establishes an Extra Low FM pairing. Selecting a smaller DAC count does not establish proportional RF power.

The installed HD2 CPS v1.14 has separate labels for a 0.5 W switch and the three regular levels. The [channel format](https://github.com/fenfir/hd2_infodump/blob/main/docs/channels.md) documents Extra Low as masked values 0x04 and 0x08 at channel offsets 0x21 and 0x29. The owner's stock DMR record at 0x6F3130 yields 0x0C and 0x08. It cannot serve as a known 0.5 W example. Even a matching codeplug record would identify a selection, not calibrated DAC counts.

The [inventory](hd2_tuning_report.py) includes a search of the stock program and external data images for the four reference counts, in any order, as little-endian 16- or 32-bit words with a regular stride up to 32 bytes. There were no matches. The 0x7AF000 sector does not even contain 96 as a direct little-endian 16-bit word. The search cannot rule out split, scaled or computed values.

The [adapter](../../boards/hd2/fm_tx_board.inc) now clears the DAC B power-down mode bit before enabling the channel at zero drive, following the [HD2 DAC setup notes](https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/06-dmr-tx.md#L50). Readiness reporting and keying share the same profile checks. The tests reject a partial profile containing only 96 counts, with or without the hypothesized driver setting of 8. Test 15 contains the candidate settings with the drive locked at startup.

## Verification and remaining work

The [host tests](../../boards/hd2/tests/fmBenchTest.c) use the real transmit driver with simulated control pins and registers. They cover 23 bus fault positions, 18 early PTT releases, intermittent lock, changed register values, absent or invalid PLL lock, uncalibrated power, wrong channel, wrong mode, tones, power-off and timeout. The layout requires 91 sectors ending before 0x68000. The [simulated installation](verify_hd2_tx_fixture.py) verified the protected ranges and exact full stock rollback. The normal build still matches Test 14 byte for byte. The installer defaults to Test 14. The explicit `--test15` option selects the separate 91-sector image for installation and rollback. Use the matching extent when restoring stock.

A calibrated profile requires measured drive, RF driver setting, modulation balance, center, limiter and microphone gain. A known-good factory tuning map or stock measurements with a rated 50 Ω load and calibrated RF instruments would let us identify those settings. Confirm power, deviation, frequency, unwanted emissions and return to receive under load before relying on the implementation. No RF output has been measured. For US GMRS use see [47 CFR §95.1761](https://www.law.cornell.edu/cfr/text/47/95.1761) and [§95.1767](https://www.law.cornell.edu/cfr/text/47/95.1767).
