<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 jonmead -->

# HD2 V2 GPS bench tools

[Programming mode and factory recovery](../../boards/hd2/bringup/README.md#programming-mode) · [Analog FM transmit](FM-transmit.md) · [Development order](../../boards/hd2/bringup/README.md#development-order)

This branch starts at RadioFoundry commit `fa816895`, the upstream revision used for the original HD2 port. It combines the Mac bring-up work with the Windows experiments through Test 19. Hardware observations apply to one V2 GPS unit with stock V2.1.3 GPS. **No general-purpose installer is provided.**

## What worked on the bench

- The RAM display and key probe ran through a CH340 cable. The stock updater recovered a one-sector application test.
- The channel selector advanced menus and settings one step per detent. The power switch shut down and restarted from battery power.
- GPS produced a 3D fix. The FM receiver passed speech on 462.6375 MHz. Test 14 starts at squelch 1 and FM gain 10/16. The physical volume control is separate. The earlier audio experiments are selectable from Diagnostics. A faint idle hiss was reported.
- The running application accepted the RAM updater, displayed block progress and restarted after verification. The normal build preserves the existing stock voice windows. DMR voice remains unverified.
- Test 15 installed with [experimental analog FM TX](FM-transmit.md) locked at startup. The driver was tested against a simulated bus. Power and modulation remain unmeasured.
- Test 16 booted with four experimental FM levels and checked the selection against the PC request.
- Test 17 uses physical PTT on the built-in channel with TX timeout Off by default. See [FM transmit](FM-transmit.md) for limits and checks.
- Test 18 passed clear speech to a second radio, repeated PTT and return to receive. XLow was saved and read back for the session. RF power remains unmeasured.
- Test 19 booted after the running-app update. DMR reported an active modem, codec available and Hear All enabled. Conventional P25 started with any NAC and processed 867 receive blocks. Switching back to FM stopped both digital receivers with zero reported RF errors. No digital voice frames were observed in this check.

## Issue 1. Persistent speaker buzz

A light buzz continues from the speaker. Compare the two FM audio policies on
Test 19 with the radio on battery power and the programming cable unplugged.

1. On a quiet FM memory channel, open **Tools → Diagnostics**. Keep the physical
   volume at the same setting throughout the comparison.
2. Press **9**, the startup policy. With squelch closed the display should read
   `FM0 B17=1 B10=0 B4=1`. This policy mutes the RF chip and leaves the analog
   route connected.
3. Press **8**. With squelch closed the display should read
   `FM0 B17=1 B10=1 B4=1`. This policy lowers receiver gain and disconnects
   the analog route between calls. Compare the buzz after any keypad tone ends.
   Press **9** to restore the startup policy.

For a read-only capture on macOS, reconnect the cable after the app has booted,
then substitute the cable's device path if it differs:

```sh
python3 tools/hd2/hd2_status.py --read --port /dev/cu.usbserial-130 --seconds 30
```

The capture reports `board.fm_policy`, `board.fm_gain`, `board.audio_path`,
and `board.rf_ctrl` during the comparison. Windows uses COM4 by default.

On the test unit, FM monitor audio was audible after restart. After switching
to DMR and back to the same FM channel it became silent or very faint, with
the same gain readback and speaker GPIO levels. Reapplying the bandwidth table
and switching the speaker policy left the symptom present. The HD2 now runs
the RF chip's startup sequence on return to FM, with the speaker route
disconnected during the retune.

During the connected-cable check, FM monitor remained silent after the
updated image rebooted. Each of the nine diagnostics policies reported the
analog route open with the same receive gain. Policies 4 and 6 held PTB4 high
while the other policies drove it low. The operator reported silence
throughout the comparison.

The fault also occurs in FM on its own. Copying the stored channel to the VFO,
turning the encoder while the one-channel zone wraps, and reselecting the same
stored channel over DebugLink each produced faint or inaudible audio. The
frequency, RX tone (`none`), gain (`0x06A7`), filter (`0xBC05`), and open Monitor
state were the same before and after. A cold restart with the programming plug
removed restored normal FM audio. Reconnecting the cable after startup kept it.

Three Monitor cycles on policy 9 kept the audio working. They toggled the RF
chip mute and PTB4 while PTB10 stayed low. Three cycles on policy 3 reproduced
the fault with the RF mute off and FM gain fixed. Those cycles drove PTB10 and
PTB4 high together, then low. A second with PTB10 high followed by a second
with PTB10 low and PTB4 still high did not restore audio. Matching the LCD
backlight PWM state in the audible and silent captures left the audible state
working.

The `HD2_DMR_AF_TEST=y` diagnostic now keeps PTB10 connected once policy 9 opens
it. PTB4 continues to follow the selected audio path, and the RF chip still
provides the FM squelch mute. The warm update reboot and an amplifier-first
reconnect left the already silent speaker quiet. After a cold restart, the
speaker stayed audible with the programming cable connected through five
same-channel retunes, an FM → DMR → P25 → FM round trip, and a physical encoder
detent. The operator also heard two local PCM sweeps in DMR, both with the
original codec mux setting and with bit 18 of `IO_DIPLEX0` temporarily cleared.
After restoring the original mux setting, the operator heard clear DMR speech
with the cable connected. The HD2 reported 190 decoded voice frames and zero
playback underruns. The operator then heard clear analog speech after the HD2
returned to FM Monitor with the cable still connected. The Diagnostics policies
that explicitly disconnect PTB10 can reproduce the original fault.

## Test 19 digital receive

Use clear DMR simplex or conventional P25 Phase 1 within 136–174 or 400–480 MHz.
Digital transmission, P25 trunking and Phase 2 are disabled. The existing experimental
FM PTT is still available on the bench frequency. Leave PTT released for receive tests.

1. From Home, press **Menu → 4 (Zones)**, select **VFO** and press **Menu**.
2. Type the receive frequency without a decimal point and press **#** to tune.
3. In the VFO, open **\* (Quick)** and press **4 (Mode)** to cycle FM → DMR → P25 → FM.
   On a stored channel the same tile copies the channel to the VFO.
4. DMR starts with **Hear All** enabled. P25 accepts any NAC (`0xF7E`) and all talkgroups.
   Check speech on two separate clear calls at a low volume setting with the cable unplugged.

For read-only checks with the cable connected, run `python tools/hd2/hd2_status.py --read --seconds 30`
on the COM4 bench. Look for DMR voice frames or P25 units and decoded frames during a call.
An advancing `p25.rx_chunks` counter alone only confirms that the receiver is processing samples.

### DMR simplex transmit bench

Build with `HD2_TEST19=y HD2_DMR_AF_TEST=y HD2_DMR_TX_BENCH=y` and a nonzero
`HD2_DMR_BENCH_ID`. The ID applies to the built-in codeplug. The separate
receive-only DMR build remains available with the transmit option disabled.
The conventional P25 path is receive-only in both builds.

The transmit test uses the built-in UHF bench frequency, 12.5 kHz, XLow,
and physical PTT. After switching to DMR, release the key before the first
transmit. No host arming command is needed. The `board.dmr_tx_*` fields report
whether transmit is enabled, the current keying state, faults, and time
remaining on the PA cut-off. The 96 DAC counts and RF driver code 8 are
bench inputs. They do not specify RF power.

The shared HR_C7000 driver supplies the DMR slots and the HD2 switches the
RF chip and PA in the shared RF burst task. The receiver leaves its corrected
receive frequency while armed and reacquires it after dekey. Power-off and an
RF register or PLL fault cut the PA immediately. A three-second call timeout
starts normal termination. The PA has a separate 4.5-second limit and the
modem has up to 700 ms from physical PTT release to finish its terminator.

The first linked test produced 50 RF bursts. The SDR recorded 60 ms burst
spacing and recovered mobile-station voice and data sync. Its carrier was
approximately 3 kHz below the Baofeng reference on that receiver. Set
`HD2_DMR_UHF_TX_OFFSET_HZ=3000` for this unit. The existing -3 kHz correction
remains in the receive path. The first test hit the earlier hard cutoff and
then reported a modem stall. The next attempt was refused before key-up when
the host-arming window expired. The current build uses physical PTT directly.

With the correction and direct PTT, the HD2 logged two calls on TS1, CC1, TG9
from ID 11235 at XLow, with 109 encoded voice frames and zero transmit
underruns. The corrected carrier matched the Baofeng reference within the
resolution of the bench comparison. The Baofeng played garbled audio during
the first test and subsequent XLow and Low tests on that build.

In a same-clock SDR capture, the Baofeng and corrected HD2 carriers were
within roughly 150 Hz of each other. The HD2's voice headers and terminator
decoded as CC1, TG9, and source ID 11235. Its voice bursts repeated nearly
identical AMBE codewords during microphone and generated-tone tests, even
though the encoder was fed a changing signal at a peak of 8192 PCM counts.
The repeated codewords had uncorrectable voice errors. The Baofeng reference
produced varying voice codewords that passed the same checks.

Keeping the modem's standard Layer 2 voice source restored the AMBE frames
written by the shared driver. On the revised build, the Baofeng played the
generated tone, and 15 sampled voice frames from that call passed their error
checks. The Baofeng then played clear speech from the HD2 microphone at Low.

During the subsequent receive check, the HD2 displayed the caller ID and
played 176 additional decoded frames into the local audio path without a new
underrun. The operator heard silence. FM Monitor also produced only faint
hiss, and locally generated tones were barely audible with the programming
cable connected or removed. Live diagnostics confirmed the FM gain changed
from step 10 to step 16 and that PTB4 and PTB10 could be driven to both levels.
The radio stayed powered throughout the pin tests.

The `HD2_DMR_AF_TEST=y` build can cycle the HR_C7000's codec analog power
from idle FM. In DebugLink, write `1` to chip 2, page 0, register 2, then read
that register for the result. The low byte reports pending (`1`), running
(`2`), refused (`3`), verified (`4`), or failed (`5`). Bits 15–8, 23–16, and
31–24 contain the codec mode readbacks before power-down, during power-down,
and after wake. The radio task restores the codec registers before returning.
FM routing stays open through the test. The diagnostic controls the internal
codec and leaves the external amplifier supply alone.

On the quiet HD2, the codec read back `0x0C` before the cycle, `0x0F` in
power-down, and `0x0C` after wake. Radio uptime advanced throughout the test,
and both local sweeps generated 230 PCM blocks. The operator heard no volume
improvement in the second sweep or in FM Monitor afterward.

### DMR simplex with normal channel settings

Use `HD2_DMR_TX=y` with `HD2_TEST19=y` to select the general DMR simplex
path. It accepts simplex channels and VFO frequencies within the HD2 driver's
VHF and UHF bands. The channel configuration carries the frequencies for the
operator's region and license. The driver does not select a country or apply
the bench frequency as a default transmit limit. FM retains its existing
bring-up path, and P25 remains receive-only.

DMR uses the radio's selected power level and the normal RadioFoundry timeout
setting, which defaults to 180 seconds. PTT release allows the final DMR
terminator. Power-off and RF faults still dekey the PA. The level table lists
DAC and RF driver codes. Power output at each level and frequency needs a
measurement before those levels can be described in watts. Split-frequency
DMR transmit is outside this simplex path.

On the first confirmed DMR simplex test, a separate receiver decoded the call.
Test 19 saw raw RSSI rise from about 50 to 95 while its call and voice counters
stayed at zero. In subsequent builds, **Tools → Diagnostics** on a DMR channel
shows the modem's maximum and minimum AF phase (`ph`), RF chip RSSI, and the
shared HR_C7000 timing and burst counters. The same lines are available through
`tools/rfoundry_debug.py --port DEV diag`. Compare them before and during a
known call to see whether the RF chip's discriminator signal reaches the modem.

The diagnostic build reported zero modem interrupts after several calls. A
separate 90-second idle capture showed a flat phase reading of `-1213/-1213`
with raw RSSI 48–53. For a bench comparison, build with
`HD2_TEST19=y HD2_DMR_AF_TEST=y` to try the platform's shared analog setup and a
DAC C bias of 1762. The bias and its effect on HD2 DMR receive remain unverified.

### Validate DMR receive on HD2 V2 GPS

The initial port called the shared AT1846S DMR profile from commit `d5d8adfb`.
Its receive gain and AGC were measured on the DM-1701 with an HR_C6000 modem.
The HD2 uses the independent RadioFoundry HR_C7000 Layer 2 engine. Treat the
shared RF values as starting points for this board. See the [AT1846S
profile](../../drivers/rf/at1846s/at1846s.c), [DM-1701
measurements](../../docs/spec/hardware-dm1701.md#55-mode-tables-data) and
[HR_C7000 modem](../../docs/spec/modem-hrc7000.md).

| Stage | Evidence on the HD2 V2 GPS |
| --- | --- |
| RF tune and bandwidth | The RF chip identifies as `0x1846` and the PLL locked. The initial DMR control word `0x6026` used a 25 kHz analog filter with a 12.5 kHz DSP filter. The updated build read back `0x4026` (both filters at 12.5 kHz) and `0x58 = 0x9CFD` (voice low-pass, high-pass, and de-emphasis bypassed). |
| Modem clocks and resets | The radio read `SYS_SOFT_RSTN = 0x1FF` and `CLK_MGR_GATES = 0x00FF07FF`. Its PHY and protocol blocks are out of reset. Current modem readbacks are work mode `0x6E`, Layer 2 mode `0xC0`, receive control `0x40`, RF mode `0x03268860` and ADC control `0x41C3`. The earlier AF test build counted 14 receive-slot and 20 system interrupts in one observation, with no voice headers. |
| Discriminator and AF gain | The AF test changed idle phase from `-1213/-1213` to `1216/-1213`. Temporarily reducing the HR_C7000's AF gain from `0x26` to `0x20` moved the idle readout to `1024/-1022`. Treat these gain-dependent extrema as bounds and use a known DMR call to evaluate acquisition. |
| DMR framing | Check the received color code on clear simplex. Require a voice header, voice bursts and decoded frames. Check both numbered slots in dual-capacity direct mode or through a repeater. Use both direct-mode and repeater signals to test their sync patterns. |
| Codec and speaker | The radio accepted the preserved stock AMBE+2 code and tables and reports `dmr.codec=1`. Confirm understandable speech on the HD2 speaker, then check that the speaker closes between calls and after switching back to FM. |

Two Baofeng test calls after the bandwidth correction raised raw RSSI to 91.
The HD2's receive interrupt, call, and voice counters stayed at zero and its
phase extrema stayed at `1216/-1213` throughout the capture.

The discriminator tap on this HD2 captured mobile-station data and voice syncs
from the same transmitter. In a separate native DMR run, raw RSSI reached 103
and 94 on two calls. Receive-slot and service interrupts and voice bursts all
stayed at zero.

On the `HD2_TEST19=y HD2_DMR_AF_TEST=y` diagnostic build, use DebugLink
`reg 1 0x04 --page 1` to read the HR_C7000's RF_MODE word and
`reg 1 0x28 --page 1` to read PHASE_OUT. While native DMR is idle, a write to
RF_MODE can change AF gain (`0x0C` through `0x60` in bits 23–16) and receive
polarity (bit 15). Read back each setting and compare receive-slot interrupts
and decoded bursts during a known call. Restore the saved RF_MODE after the test.

The tested HD2 and Baofeng pair acquired native DMR at a receive tuning offset
of `-3000` Hz on the 462.6375 MHz bench channel. The longer call delivered 132
voice bursts and 393 decoded audio frames. The bench check establishes a working
offset for this pair. An RF reference is needed to measure the HD2's own frequency
error.

For this HD2, add `HD2_DMR_UHF_RX_OFFSET_HZ=-3000` to the firmware build. The
offset is applied to the AT1846S synthesizer for UHF DMR receive. The channel
frequency is what the display and DMR stack use. DebugLink's board view reports
the synthesizer frequency as `board.rf_tune_hz`. The build default is 0 Hz.

The corrected image recorded 84 voice bursts and 250 decoded frames across
three calls, with a PCM peak of 2382 on the 16-bit scale. During the cable-free
speaker check, the display showed the sender's radio ID and the built-in
speaker stayed silent.

Register references are the [AT1846S programming guide v1.4](https://www.opengd77.com/downloads/datasheets/AT1846S/AT1846S-ProgrammingGuide-1.4.pdf)
and the [HR_C7000 user manual](https://www.connectsystems.com/products/top/radios/CS120D/HR_C7000%20Document%201.pdf).

## Offline checks

From the repository root on Linux or WSL with Python 3, GCC and Make, initialize the pinned kernel and run the native tests in a temporary directory.

```sh
git submodule update --init third_party/FreeRTOS-Kernel
python3 -B tools/hd2/verify_hd2_host.py
```

The host runner skips the private voice-slot test unless given `--program-backup` and locally built application and storage images. For the C-SKY toolchain see the [upstream build guide](../../docs/dev/building.md). Use `make -C boards/hd2/bringup check-layout` to cross-build the default application and check placement. On the original Windows bench the Docker image is pinned locally. The following command uses Windows PowerShell and Docker with Linux containers to reproduce the offline builds from this checkout.

```powershell
./tools/hd2/build_hd2_offline.ps1 -CheckVariants -Draft
```

The script checks that both legacy targets that overlap recovery are refused. It builds the TX link fixture, FM-only and storage variants and the normal receive-only application. Outputs stay in the ignored `verified/hd2-draft` directory. The Test 14 application is 368044 bytes with SHA-256 `2c2a8dbf7f105063ac57f7b858044971f0a4e3e4dd4971529791583097d177ee`. A build made directly with Git metadata can differ.

For the separately pinned Test 15 bench build, use `-Test15` alone. The image spans
91 sectors starting at `0xD000` and has SHA-256 `d7988510a5d6967c0dd08a73bbcd50227e6c9b12e014596a238aa2cb738bb3ca`.
Placement checks and the bench installer both take `--test15` to select this image.

Use `-Test16` alone to build the four-level version and `--test16` for placement
checks and staging. It covers the same 91 sectors. The 371436-byte image has
SHA-256 `f219b3ee37eb80c9b80d9e15d5db013d096c97ab79098e7fd16a08c992297b07`.

Use `-Test17` alone for physical PTT and `--test17` for placement and installation.
The 371152-byte application starts at 0xD000 and takes 91 sectors.
SHA-256 `4a8c69f6b3117e38fc1a9335d22a0d3c4fa65765450867503eb528b3895d9b07`.

Use `-Test18` alone for the receive restoration and session power fixes, then
`--test18` for placement and installation. The 371348-byte application starts
at 0xD000 and takes 91 sectors.
SHA-256 `1cf09b0399c81123baa7af0f221f568b0f3ac7afaeee79d14b2da4558de62c49`.

Use `-Test19` alone for the digital receive build with link-time optimization.
Select `--test19` for placement, installation and stock rollback so the last two
sectors are included. The 376844-byte application starts at 0xD000 and takes 93 sectors.
SHA-256 `263f9dfc2a24c0d5e6e8e8354a4f5de24226c52d9ecd8708e592bed352d126f0`.

## Source map

| Purpose | Source |
| --- | --- |
| Cable startup and RAM diagnostics | [knob_trace.py](knob_trace.py), [hd2_link.py](hd2_link.py), [RAM probe](../../boards/hd2/bringup/probe.c) |
| Backup and compare | [stock CPS reader](hd2_backup.py), [physical reader](flash_reader/README.md), [comparison](compare_hd2_captures.py) |
| Placement, stock voice windows and calibration research | [layout](verify_hd2_placement.py), [slot audit](hd2_codec.py), [tuning](hd2_tuning_report.py) |
| Selector and receive probes | [selector](selector_probe/probe.c), [RF](rf_probe/probe.c) |
| Application update and recovery | [sector trial](hd2_trial_tool.py), [bench installer](hd2_app.py), [progress display](hd2_progress/screen.c) |
| Runtime checks | [status](hd2_status.py), [FM](hd2_fm.py) |

The Windows scripts use Python 3 and pyserial. Some historical scripts open a serial port or manipulate cable BREAK. Inspect each script before running. Live installs require the original private backups, local verification files, matching artifacts and device identity. The full Windows integration suite also needs these private fixtures, including the archived upgrades. Data and tuning digest checks use the local environment variables `HD2_DATA_SHA256` and `HD2_TUNING_SHA256`. They fail closed if unset. Keep stock images, voice data, tuning bytes, channel lists, personal IDs, location reports and logs outside Git.
