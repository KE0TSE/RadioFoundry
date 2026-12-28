<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 MM ComTech -->

# MM ComTech HD2 V3 board experiments

This directory builds Linux host checks and optional CK803S object files only.
The owner confirmed a standard US-marked Retevis HD2 GPS with upgraded firmware.
The Version screen shows **V3.2.1** and the date **2026-12-24**. The version
identifies the installed software, not the PCB revision. The PCB revision and
exact installed image remain unconfirmed. GPS wiring and operation under this
port have not been tested.

The [CPS V3.2.1 compatibility notes](https://github.com/KE0TSE/ailunce-hd2-cps/blob/86a852472006a85659ede3c2b7dec76b769e29d4/MASSIOS.md)
report a working 32-channel modification on one unit. A stock-based patch retains
the vendor startup and drivers, so that test does not establish that an independent
image will boot. Keep V3.1.9 and V3.2.1 image layouts separate.

The [V3.1.9 hardware draft](../../docs/spec/hardware-hd2v3.md) supplies the pin candidates.
They are unverified. The board has no release registry entry, flash target or transmit path.
Never load another board's image to test these pins.

From the repository root run `make -C boards/hd2v3 test` on Linux.
The tests use anonymous process memory for the register pages. They exercise the
[reset hook](../../docs/spec/crash-log.md) and check raw inputs with the shared quadrature decoder.
They cannot verify pad multiplexing, electrical levels or RF shutdown on the board.
Use `make -C boards/hd2v3 objects` with the repository's C-SKY compiler to check the target objects.

## V3.2.1 reference package

The supplied December 24 archive contains a changelog and one application file,
`AilunceHD2_Ver_3.2.1_2026_12_24App.bin` (909,708 bytes). The changelog lists
December RTC and UTF-16 Talker Alias fixes. It does not identify a PCB revision.
Keep the original package outside the repository.

From the repository root run
`python3 boards/hd2v3/tests/image_info.py /path/to/package.zip` or supply a local
`.bin`. Exit codes are 0 for an exact reference match, 1 for an unknown file
and 2 for input errors. Neither a filename nor an exact match establishes the
image installed on a radio or permission to flash.

The reference has 168 distinct aligned pointer values targeting the starts of
NUL-bounded printable ASCII runs of at least 12 characters at a candidate base
of `0x0300D000`. The next candidate, `0x0300E000`, has 39 across the same
4 KiB grid in the first MiB of the program window. This supports the earlier
base estimate. The implied exclusive file end is `0x030EB18C`. Neither address
defines safe erase limits or establishes bootloader behavior. The classifier
uses size and SHA-256 only. The address ranking is diagnostic.

## Read existing samples

The offline tool compares three sets of hexadecimal register values, each in the order
IO_DIPLEX1, GPIO B direction, GPIO B external levels. Supply idle, held, then released.
For example, these synthetic values exercise a single active-low transition.

```sh
build/hd2v3-bringup/identify 0 0 A80 0 0 880 0 0 A80
```

The example reports PTB9. This does not assign a key. A matching return to idle,
stable mux and input directions are required. The program accepts no serial connection
and cannot obtain samples from a CPS backup. Do not key a live transmitter to collect data.

## Before integration

Confirm the exact hardware revision and GPS variant. Establish a recovery path and verify
the application boundary, calibration locations, boot pin multiplexing, clock and power
hold before building a bootable target. Verify the PA and TX switch stay inactive under
reset and fault conditions on an isolated bench. Leave flash writes disabled.
Identify side keys, encoder phase and LCD controller independently.
Do not derive the V3 wiring or updater from a V2 image.
