<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 jonmead -->

# Ailunce HD2 V2 GPS bring-up

## Programming mode

Use a charged battery. Close other serial programs and browser tabs. These steps
were tested on one V2 GPS with a CH340 three-pin cable and stock V2.1.3 GPS loader.

**RadioFoundry is running — use this first**

1. Turn the radio ON. At Home, connect the programming cable to the PC and radio.
2. Start the [bench updater](../../../tools/hd2/README.md) with `--running`. Leave the knob ON.
3. Keep power and cable connected until the PC confirms verification. Check for Home after restart.

**Stock firmware or no response — use the ROM**

1. Start with the radio ON. Connect the cable and start the PC listener.
2. **Wait for the PC to say B LOW.** Turn the knob OFF for **15 seconds**, then ON once.
   Leave the battery and cable attached. Do not hold any keys.
3. The PC releases B and answers the ROM. A black screen can be normal.
   Wait for the PC to confirm the result. A greeting alone does not confirm an upload.

**Stuck after the host has stopped?** Confirm no write is active. Disconnect the
programming plug and charger, switch OFF, remove the battery for 15 seconds,
refit and start without the cable. Reconnect at Home. Skip battery removal on normal updates.

**Factory restore only** — Start OFF with the cable disconnected. Hold **PTT + Side Key 1**,
switch ON and immediately release both. Wait for a steady red LED, then connect the
cable and use the matching official GPS updater. This restored stock after the one-sector test.

<details>
<summary>What the Windows host does</summary>

- [Running application](../../../tools/hd2/hd2_app.py) — Check `HD2-V2-GPS` at
  115200 8N1, request [RAM entry](../../../docs/spec/stub-entry.md), then verify
  the monitor at 262500 baud. The built-in warning can precede the
  [progress panel](../../../tools/hd2/hd2_progress/screen.c). After a verified
  install, `--restart` resets the chip and holds B low for five seconds.
- [ROM listener](../../../tools/hd2/knob_trace.py) — Serial BREAK holds the CH340
  TX contact B low at 115200 8N1. The cable can partially power the radio even
  with the battery removed. Wait for quiet and a startup marker, release BREAK
  and confirm the reply. The listener also handles an isolated greeting.
  For cold recovery, arm with B low and the knob OFF before switching ON.
- The bench scripts check COM4, VID 1A86 and PID 7523. Live operations require
  matching private inputs. No public installer is available.

</details>

## Development order

- [ ] First, validate [analog FM transmit](../../../tools/hd2/FM-transmit.md) on a calibrated bench.
- [ ] Then run the web updater locally with Web Serial. Implement both entry paths,
      cancel and release BREAK cleanly, show progress and verify firmware and protected sectors.
- [ ] Add a separate codeplug workflow. Compare two backups, validate format and
      write bounds, preview changes, verify readback and test rollback. Preserve calibration.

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

## Stock dependencies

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
on PTB4, PTB10 and PTB17. Check `board.rf_id`, `board.rf_ready`,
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

| Flash offset, end excluded | Purpose |
| --- | --- |
| `0..0xC000` | Preserve the factory loader |
| `0xC000..0xD000` | Preserve the stock version record |
| `0xD000..0x67000` | Test 14 application, 90 verified 4 KiB sectors |
| `0x67000..0x6F000` | Additional linker space outside the Test 14 write range |
| `0x6F000..0x200000` | Protected remainder including the stock voice windows |

Program flash is 2 MiB (C8 40 15), mapped at `0x03000000`. The linker stops at
`0x0306F000`. Never write the application at offset zero. The old `first-stage`
and `candidate` targets are disabled because they overlap recovery. Larger erases
could cross the lower boundary. The factory updater's exact erase behavior is unknown.

## RAM probe

The probe runs from IRAM after a normal power-on through the HR_C7000 serial boot ROM. It starts UART0 at
115200 baud, draws red, green and blue bars, and reports keys on the same UART. The bottom strip lights
while a recognized key is held. PTT is sampled as a key, with the PA drive and modem transmit disabled.
Power-cycle the radio to return to the installed application.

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

The wiring comes from the public HD2 hardware notes, with the report's board revision still to be confirmed
on hardware. [Peripheral notes](https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/10-buses-peripherals.md),
[display notes](https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/11-display-ui-codeplug.md),
[boot notes](https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/02-boot-flash-pipeline.md).
