<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 jonmead -->
# HD2 V2 GPS · Analog FM transmit development

## Status

**Test 18** restores receive after PTT. Test 17 could leave the radio idle
with a valid channel on screen but a hardware frequency of zero, no valid RX
sample and no PTT release credit. The board now restores the previous receive
frequency, bandwidth and tone when TX ends, whether the radio task or the
release handler finishes first. The simulated radio completed 12 consecutive
cycles across all four levels.

On one HD2 V2 GPS, the operator confirmed clear speech on a second radio,
repeated PTT without refusal and normal receive after release. This was a
functional test on 462.6375 MHz narrow FM. Output power and deviation remain
unmeasured. The four levels were exercised together only in simulation.

All 91 application sectors verified on one HD2. The channel editor changed
Power from Radio's to XLow and showed XLow after closing and reopening.
The debug link confirmed `ch.power=0`, `power_name=XLow` and valid receive at
462.6375 MHz. The built-in channel keeps power in RAM until restart. Edits to
other channel fields still require codeplug storage. Quick Power now cycles
through all four settings. The timeout still defaults to Off.

## Physical PTT

**Test 17 uses the physical PTT without a PC unlock.** On the built-in
462.6375 MHz narrow FM channel the TX timeout defaults to Off. Holding PTT
can transmit continuously. Settings → Talk & listen → TX timeout allows a
timed limit. Power starts at XLow. The four drive profiles remain unmeasured.

The radio requires a stable PTT release for 30 ms while receiving before
the first press and between attempts. The 1 ms tick cuts drive on release
or switch-off. Radio task checks for loss of PLL lock and control faults
remain active. A held or stuck button after startup can keep the radio keyed.
The host drive command is absent, and the bench tool only reads status.
Use a rated 50 Ω UHF dummy load and suitable instruments for measurements.
Do not connect the transmitter directly to a NanoVNA.

The simulated driver stayed active for 200 seconds on each level and stopped
on release. This test says nothing about actual RF output or thermal limits.
The running Test 16 application handed off to the RAM updater on one HD2 V2
GPS. All 91 Test 17 sectors and the stock label verified byte for byte.
The rest of program flash matched stock CRCs. After restart the radio reported
build 17, TX enabled, idle, PTT released, XLow, zero timeout and no RF errors.
No live transmission was performed during installation.

## Earlier PC-controlled builds

**Test 16 passed offline tests.** The built-in 462.6375 MHz FM channel uses
Settings → Talk & listen → Default power. It starts at XLow with TX locked.
The four [drive profiles](../../boards/hd2/fm_levels.h) are experimental.
Their output in watts and even their relative order need measurement.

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
The firmware cannot sense the load. On Test 16 the tool checks that
`--level` (xlow by default) matches the radio, then reads back the pending
drive and power selection. Test 15 accepts only xlow. The tool never sends PTT.
A successful request expires
after 30 seconds or one attempt. Restart clears it. Verify
`board.tx_window_ms` and `board.tx_enabled` return to zero.

- The bench build checks physical PTT, the power switch, one narrow FM channel,
  no tones and the requested drive. A mismatched selection at PTT consumes
  the attempt. Drive stays off while tuning.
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

## Test 16 power levels

**The best published candidate is 96 DAC counts. The stock 0.5 W analog FM drive pair is still unknown.** The [APRS hardware notes](https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/09-aprs.md#L152-L154) list the following reference values. They describe a separate implementation, with no calibrated wattage at 462.6375 MHz.

| Display | Host level | DAC B reference | Decimal | Assumed RF driver |
|---|---|---|---|---|
| XLow | xlow | 0x060 | 96 | 8 |
| Low | low | 0x100 | 256 | 8 |
| Med | med | 0x200 | 512 | 15 |
| High | high | 0x400 | 1024 | 15 |

The split at Medium is a working assumption. All four levels keep Test 15's
microphone gain, limiter and modem initialization.

That source gives two RF driver settings, 8 and 15, without assigning each of the four levels individually. The [DMR bench notes](https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/06-dmr-tx.md#L68) give a different combination for Medium and a Low setting of 262 counts with driver 8. Neither establishes an Extra Low FM pairing. Selecting a smaller DAC count does not establish proportional RF power.

The installed HD2 CPS v1.14 has separate labels for a 0.5 W switch and the three regular levels. The [channel format](https://github.com/fenfir/hd2_infodump/blob/main/docs/channels.md) documents Extra Low as masked values 0x04 and 0x08 at channel offsets 0x21 and 0x29. The owner's stock DMR record at 0x6F3130 yields 0x0C and 0x08. It cannot serve as a known 0.5 W example. Even a matching codeplug record would identify a selection, not calibrated DAC counts.

The [inventory](hd2_tuning_report.py) includes a search of the stock program and external data images for the four reference counts, in any order, as little-endian 16- or 32-bit words with a regular stride up to 32 bytes. There were no matches. The 0x7AF000 sector does not even contain 96 as a direct little-endian 16-bit word. The search cannot rule out split, scaled or computed values.

The [adapter](../../boards/hd2/fm_tx_board.inc) now clears the DAC B power-down mode bit before enabling the channel at zero drive, following the [HD2 DAC setup notes](https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/06-dmr-tx.md#L50). Readiness reporting and keying share the same profile checks. The tests reject a partial profile containing only 96 counts, with or without the hypothesized driver setting of 8. Test 15 contains the candidate settings with the drive locked at startup.

## Verification and remaining work

The [host tests](../../boards/hd2/tests/fmBenchTest.c) exercise all four levels
against matching, mismatched and invalid menu selections. They cover 23 bus fault
positions, 18 early PTT releases, lock loss, wrong channel or mode, tones,
power-off and timeout. The simulated Test 15 to 16 upgrade preserved protected
ranges and reproduced the entire stock image on rollback. Both images use
91 sectors ending before 0x68000. Test 17 uses the same extent and passed the
simulated upgrade from Test 16 and full stock restore. Test 18 passed the
same checks from Test 17. Use the matching
`--test15`, `--test16`, `--test17` or `--test18`
for both installation and rollback. The installer defaults to Test 14.

A calibrated profile requires measured drive, RF driver setting, modulation balance, center, limiter and microphone gain. A known-good factory tuning map or stock measurements with a rated 50 Ω load and calibrated RF instruments would let us identify those settings. Confirm power, deviation, frequency, unwanted emissions and return to receive under load before relying on the implementation. No RF output has been measured. For US GMRS use see [47 CFR §95.1761](https://www.law.cornell.edu/cfr/text/47/95.1761) and [§95.1767](https://www.law.cornell.edu/cfr/text/47/95.1767).
