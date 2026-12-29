<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->

# Ailunce HD2 V2 GPS bring-up

## RadioFoundry application

Build the application ELF with the repository's C-SKY toolchain and pinned submodules.

```sh
make -C boards/hd2/bringup app
```

The build produces `build/hd2/rfoundry_hd2.elf`. It links the normal RadioFoundry core with the ST7735
display, keypad, UART0 debug link at 115200 baud, and UART2 GPS at 9600 baud. RF, battery and power-latch
control, and persistent storage are pending. The GPS pinout is specific to the GPS variant.

The ELF starts at `0x0300D000`. Keep it for application debugging.

## First-stage candidate

```sh
make -C boards/hd2/bringup first-stage candidate
```

This builds `build/hd2-bringup/hd2-first-stage.elf` and a 614400-byte raw candidate under
`build/hd2-bringup/hd2-v2-gps-candidate.raw`. The raw candidate is for offline inspection. The web
flasher expects vendor transport framing, and the board has no registered install target.

| Candidate address | Purpose |
| --- | --- |
| `0x03000000` | HR_C7000 ROM header pointing to the first stage |
| `0x03001000` | First-stage entry observed in the stock radio's ROM startup trace |
| `0x0300D000` | RadioFoundry application |
| `0x03096000` | End of the candidate image, exclusive |
| `0x03200000` | Reported factory IAP region, with entry at `0x03201000` |

The stage sets the PA drive to zero. With PTT and SK1 both held it jumps to the reported IAP entry.
It also selects IAP if the application starts with an erased or zero word. Otherwise it jumps to
RadioFoundry. The host test checks key selection and verifies that the recovery chord works without
reading the application.

The candidate assumes that the vendor updater places file offset zero at `0x03000000`, as reported
in the [HD2 boot notes](https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/02-boot-flash-pipeline.md).
The decoded GPS V2.1.3 rollback payload lacks the expected ROM header at its start, so that file alone
does not establish the write address. Confirm the installed flash range with a readback and verify that
the stage can reach the factory IAP before using the candidate on the radio.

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

The image is linked at `0x10000` for the RAM loader. The vendor updater writes persistent program flash
and cannot run the RAM probe. The stock GPS V2.1.3 updater and codeplug backup are the rollback for this
bench unit.

On the GPS V2 used for bring-up, holding PTT and Side Key 1 at power-on lit the red LED and printed the
vendor IAP menu at 57600 baud once the cable was connected. The stock GPS V2.1.3 image was restored
through that menu and booted. The RAM probe uses the earlier power-on ROM handshake at 115200 baud.
The ROM greeting was observed on one attempt, but the probe transfer did not complete.

The wiring comes from the public HD2 hardware notes, with the report's board revision still to be confirmed
on hardware. [Peripheral notes](https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/10-buses-peripherals.md),
[display notes](https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/11-display-ui-codeplug.md),
[boot notes](https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/02-boot-flash-pipeline.md).
