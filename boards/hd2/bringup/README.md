<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 jonmead -->

# Ailunce HD2 V2 GPS bring-up

## Programming mode

These observations apply to one **Ailunce HD2 V2 GPS** with the V2.1.3 GPS factory
loader and a CH340 three-pin cable. Use a charged battery. Close other serial
programs and browser tabs. The Windows tools currently check COM4 and USB ID
`1a86:7523`. Confirm the board and cable before proceeding. The [bench tools](../../../tools/hd2/README.md)
require private backups and pinned artifacts. This branch has no public installer.

### 1. From a running RadioFoundry application

Use this path first. It worked for repeated application updates on this unit.

1. Power on with the battery installed. Once the home screen appears, connect the
   programming cable. Leave the power switch ON.
2. The host opens the debug link at 115200 8N1, checks for `HD2-V2-GPS`, then requests
   [RAM updater entry](../../../docs/spec/stub-entry.md). See
   [enter_running](../../../tools/hd2/hd2_app.py). No knob cycle or battery removal is needed.
3. Wait for the application to accept entry before changing baud. The first screen can
   say to exit with the PC. The monitor on this unit answers at 262500 baud. Verify
   its identity, addresses and capabilities before any operation.
4. For an approved update with the progress panel, the host sends Preparing,
   Updating and Verifying counts to the [RAM display](../../../tools/hd2/hd2_progress/screen.c).
   Leave power and cable attached through final readback and the host completion
   message. A dark display or a completed counter alone does not confirm success.
5. With the restart option the host resets the chip and holds cable TX low for five
   seconds. Check for a fresh home screen and a working debug link after startup.

### 2. From stock or if the application cannot answer

1. Start on battery with the radio ON. Attach the three-pin plug and USB. Wait for
   the host to assert **serial BREAK** at 115200 8N1. This holds the adapter's TX
   contact (B in the bench notes) low. It does not turn off USB power.
2. Only after the host reports **B LOW**, turn the power knob OFF for **15 seconds**,
   then ON once with no keys held. Keep the battery and cable connected.
3. The Windows [startup listener](../../../tools/hd2/knob_trace.py) waits for a quiet
   interval and a startup marker, releases BREAK and answers the ROM greeting. A
   greeting alone is insufficient. Verify the handshake, RAM transfer and monitor
   reply before flash access. The screen can stay black throughout ROM entry.
4. The cable can keep the radio partially powered or cause a false startup.
   If the switch is ignored or the radio remains stuck **after the host has stopped
   and confirmed no write is active**, disconnect the plug and charger, turn OFF,
   remove the battery for 15 seconds, refit and start without the cable. Reconnect
   at Home. For a non-booting application, the cold-start listener can hold B low
   with the switch OFF before the single ON transition. Never interrupt an update.

### 3. Factory recovery

With the programming plug disconnected and radio OFF, hold **PTT + Side Key 1**
and switch ON. Release both immediately. Confirm a steady red LED, then connect
the cable. This is the vendor updater path. Use the official updater and the
exact GPS firmware for the hardware revision. A V2.1.3 GPS reinstall restored
stock boot after our one-sector test. Recovery after every possible fault is unproven.

On this unit the factory loader occupies offsets below `0xC000`, the version
record occupies `0xC000–0xCFFF`, and the application starts at `0xD000`.
Test 14 uses 90 sectors through `0x66FFF`. Preserve the rest, including the
stock voice windows. Never write an application at offset zero.

## Development order

- [ ] **First, analog FM transmit.** Validate drive, modulation, carrier and
      dekey on a calibrated bench. See [TX status](../../../tools/hd2/FM-transmit.md).
- [ ] **Then, local web updater.** Run the site on localhost with Web Serial.
      Detect the exact HD2 variant. Try the running application first, then
      offer the CH340 BREAK and knob sequence. Test cancellation, BREAK release,
      boot loops, errors, progress and recovery without erasing the loader or label.
- [ ] Exercise a simulated firmware flash and readback before a supervised local
      browser install. Verify the entry last, check protected regions and reboot.
- [ ] Add a separate codeplug workflow. Back up and compare two reads, validate
      the format, bound the destination to verified settings storage, preview
      changes, write and read back, and rehearse rollback. Keep calibration,
      contacts and backups private. A firmware update must never implicitly
      rewrite the codeplug.

## Channel selector

On the V2 GPS bench radio a GPIO capture of six clicks clockwise viewed from above and six
back showed 24 transitions on PTB6 (A) and PTB5 (B). The clockwise sequence from 00 is
`00 -> 01 -> 11 -> 10 -> 00`, with two edges per click and resting states 00 and 11.
The board sends signed detents to the normal encoder UI through `CAP_ENCODER`. Check
`input.enc_detents`, `input.enc_transitions` and `input.enc_illegal` on the debug link.
A later application probe identified PTB12 as the OFF signal and PTB13 as the
power latch. Test 07 confirmed shutdown and a fresh splash with the cable removed.

## RadioFoundry application

Build the application ELF with the repository's C-SKY toolchain and pinned submodules.

```sh
make -C boards/hd2/bringup app
```

The build produces `build/hd2/rfoundry_hd2.elf`. It links the normal RadioFoundry core with the ST7735
display, keypad, channel selector, UART0 debug link and stub entry at 115200 baud,
and UART2 GPS at 9600 baud. The GPS variant allows 30 seconds for initial NMEA detection.
The bench radio received analog FM speech and obtained a GPS 3D fix. Test 14
defaults to receive-only narrow FM on 462.6375 MHz. DMR voice, battery voltage
calibration and transmit power remain unverified.

## Test 04 dependencies

The build targets this V2.1.3 GPS layout only. Its final 140 bytes describe the existing
stock voice windows. No codec bytes are included. The table begins at flash offset `0x6F5D8`
and is 11,600 bytes long. The 77,820-byte code window starts at `0x8AE20`. Keep every sector
from `0x6F000` onward intact. Verify the version record, both full windows and the boot area
before any write. At run time the platform checks the slot CRC and relocates three words.
An invalid slot leaves DMR voice unavailable. The monitor shares the codec RAM. Entering
the updater parks the codec until reboot.

The reference is RadioFoundry's [RT10 map](../../../docs/spec/hardware-rt10.md). The
owner's code matched the reference SHA-256 after normalizing three self references and
81 table pointers to reference addresses. Use the HD2 table address `0x18001068`, keeping
the original table pointers. The external bench audit is `hd2_codec.py`.

FM uses the standard AT1846S driver and the [HD2 analog path](https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/03-audio-path.md)
on PTB4, PTB10 and PTB17. The first live test should verify `board.rf_id`, `board.rf_ready`,
`board.rx_hz`, `board.rf_errors`, `dmr.codec` and `pos.gps_nmea` before evaluating reception.

Storage is disabled by default. A separate `HD2_STORAGE=y` bench build uses a W25Q512JV
with dedicated four-byte array commands, only after JEDEC EF 40 20. The write floor
is `0x03E00000`. The region must be independently checked before using that build.
The factory firmware may use currently erased space in future. There is no field-tested
data restore procedure. Do not deploy the storage variant on that evidence alone.

The ELF starts at `0x0300D000`. Keep it for application debugging.

## Preserve the factory boot path

Run the offline checks with the C-SKY toolchain.

```sh
make -C boards/hd2/bringup check-layout
```

The application build checks the ELF entry and all file-backed load segments, including
initialized data copied to RAM. The checks also show how possible erase sizes affect the
bytes preceding the application. The board has no registered install target. The ELF is for offline use.

| Address range, end excluded | Purpose |
| --- | --- |
| `0x03000000..0x0300D000` | Observed boot entry, updater strings and version record. Protection boundary unknown |
| `0x0300D000..0x03096000` | Conservative application link window |

The program chip on the GPS V2.1.3 bench unit reported C8 40 15 (2 MiB). The observed
boot entry was `0x03001000`. The former recovery target of `0x03201000` lies beyond
that chip's linear range. No independent recovery copy has been established. The old
`first-stage` and `candidate` targets now stop. Do not use raw candidates from earlier
builds. The 52 KiB before the linked entry is a layout observation, not a protection requirement.

A link check cannot establish where the factory updater erases, what application
metadata the loader requires, or whether the original recovery menu works with a
different application. An erase rounded down to a 32 or 64 KiB boundary would overlap
bytes below the entry. A 4 KiB boundary fits the layout, but the actual erase behavior
is unverified. No installer or stock restore was tested with this build.

The stock backup has a version record at offset `0xC008`. Its last occupied 4 KiB
sector starts at `0xA2000`. The span from the linked entry offset `0xD000` to
`0xA3000` is `0x96000` bytes. This matches the earlier candidate size, but one
snapshot cannot show which bytes change during a factory update.

Recovery succeeds only if a cold start with PTT and Side Key 1 still opens the
factory updater independently of the new application, the matching official GPS V2
package restores stock, and the radio cold-boots with the expected stock firmware
ID. Inspect the affected ranges before any installation. Settings and channel
retention are separate from that test.

Bench checks after a verified boot path is available.

1. Boot and check the splash, the Home screen, and UART0 debug-link `VERSION`.
2. Check the keys and menu navigation, including SK2 with each of the unrelated keypad sense lines.
3. Enable GPS in the Location menu and check that UART2 receives checksum-valid NMEA. Check for a fix
   under open sky.
4. Verify that PTT leaves the radio idle and that the stock updater remains accessible.

## RAM probe

The probe runs from IRAM after a normal power-on through the HR_C7000 serial boot ROM. It starts UART0 at
115200 baud, draws red, green and blue bars, and reports keys on the same UART. The bottom strip lights
while a recognized key is held. PTT is sampled as a key, with the PA drive and modem transmit disabled.
Power-cycle the radio to return to the stock firmware.

From the repository root, with the FreeRTOS submodule checked out and the C-SKY toolchain available:

```sh
make -C boards/hd2/bringup
python3 boards/hd2/bringup/run.py /dev/your-programming-cable
```

The runner requires pyserial. Keep the radio off until the runner asks you to switch it on. Once you see
the bars, press the number and navigation keys, PTT, Side Key 1, Side Key 2, and the emergency key. Compare the serial
labels with the actual controls and note any missing, duplicate or inverted responses.

### Connect to a running HD2 V2

With the stock screen already up, connect the programming cable and use one of these commands.

```sh
python3 boards/hd2/bringup/run.py /dev/your-programming-cable --attach
python3 boards/hd2/bringup/run.py /dev/your-programming-cable --restart-stock
python3 boards/hd2/bringup/run.py /dev/your-programming-cable --reboot
```

`--attach` reads the stock firmware ID via the CPS `GetVer` command. `--restart-stock` verifies
that ID, sends the CPS `END` command, and checks the version again after restart. `--reboot`
sends the same command and immediately switches to 115200 baud to try the RAM upload. It
still needs the ROM greeting before it sends the probe. No mode writes program flash or the
codeplug. [Stock CPS protocol](https://github.com/fenfir/hd2_infodump/blob/main/docs/protocol.md#session-teardown)

On the bench GPS V2.1.3, `END` brought up the Retevis splash and stock answered `GetVer`
again. The capture after the soft reboot contained serial data but no recognized ROM greeting.
RAM probe startup after a software restart is unverified.

The RAM probe links at `0x10000`. On the Windows bench the serial boot ROM accepted
14 blocks, the color bars appeared and all 20 controls reported press and release.
A full power removal can be needed to leave the probe. Disconnect the external cables
and charging sources before removing the battery.

For a separate factory recovery check, the owner started the stock radio with the
programming connector unplugged, holding PTT and Side Key 1 at power-on. The red LED
stayed on. After connecting the plug, one carriage return at 57600 baud brought up
the three menu options. No option was selected. This verifies the existing stock
menu only. The vendor updater cannot load the RAM probe.

The wiring comes from the public HD2 hardware notes, with the report's board revision still to be confirmed
on hardware. [Peripheral notes](https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/10-buses-peripherals.md),
[display notes](https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/11-display-ui-codeplug.md),
[boot notes](https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/02-boot-flash-pipeline.md).
