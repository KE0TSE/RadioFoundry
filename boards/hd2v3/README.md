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
