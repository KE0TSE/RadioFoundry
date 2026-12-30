<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 jonmead -->

# Ailunce HD2 V2 GPS bring-up

## Programming mode

Tested with a charged HD2 V2 GPS, V2.1.3 GPS factory loader and CH340 three-pin cable.

**RadioFoundry running** — Turn ON, connect the cable at Home and use the
[bench updater](../../../tools/hd2/README.md) with `--running`. Leave the knob ON.

**Stock or unresponsive application**

1. With the radio ON, connect the cable and start the PC listener.
2. **Wait for B LOW** on the PC. Turn OFF for **15 seconds**, then ON once without pressing keys.
3. Leave the battery and cable attached. A dark screen during ROM entry is normal.

**During either update, keep power and cable connected until the PC confirms verification.**

**Stuck after the update has stopped** — Confirm no write is active. Unplug the
cable and charger, switch OFF, remove the battery for 15 seconds, refit and start unplugged.

**Factory restore only** — With the cable disconnected, hold **PTT + Side Key 1**
while switching ON. Release both. Once the red LED stays on, connect the cable
and use the matching official GPS updater.

<details>
<summary>Host timing and recovery</summary>

The [running app](../../../tools/hd2/hd2_app.py) accepts RAM entry at 115200 8N1.
The host verifies the monitor at 262500 baud. With `--restart` the host holds
B low for five seconds after reset.

The [ROM listener](../../../tools/hd2/knob_trace.py) uses serial BREAK at 115200 8N1
to hold the CH340 TX contact B low, then releases B and answers the ROM.
The cable can partially power the radio with the battery removed. Confirm
the handshake and RAM monitor before writing. The factory updater restored
stock after a one-sector application test.

</details>

## Development order

- [x] Verify [analog FM transmit](../../../tools/hd2/FM-transmit.md) and return to receive.
- [x] Start the DMR and conventional P25 receivers on hardware and return to FM.
- [ ] Issue 1. Isolate the [persistent speaker buzz](../../../tools/hd2/README.md#issue-1-persistent-speaker-buzz).
- [ ] Verify [digital speech](../../../tools/hd2/README.md#test-19-digital-receive) on clear DMR simplex and P25 Phase 1 calls.
- [ ] Measure FM power and deviation on a calibrated bench.
- [ ] Run the web updater locally with Web Serial. Implement both entry paths,
      cancel and release BREAK cleanly, show progress and verify firmware and protected sectors.
- [ ] Add a separate codeplug workflow. Compare two backups, validate format and
      write bounds, preview changes, verify readback and test rollback. Preserve calibration.

## Bench findings

- PTB6 and PTB5 give two edges per selector click. Clockwise from above follows
  `00 → 01 → 11 → 10 → 00`. PTB12 senses OFF and PTB13 holds power.
- The [RAM probe](probe.c) ran at `0x10000` and reported all 20 controls.
  A stock CPS restart did not reliably enter the ROM.
- Test 14 received narrow FM speech on 462.6375 MHz and GPS produced a 3D fix
  over UART2 at 9600 baud.
- Test 18 passed clear FM speech to a second radio, repeated PTT and return to
  receive. Test 19 switched through DMR, P25 and FM. Digital voice remains unverified.
- The 2 MiB program flash starts at `0x03000000`. Use 4 KiB sectors.
  The exact erase behavior of the official updater is unknown.

| Flash offsets, end excluded | Purpose |
| --- | --- |
| `0..0xC000` | Preserve factory loader |
| `0xC000..0xD000` | Preserve version record |
| `0xD000..0x67000` | Test 14 application, 90 verified sectors |
| `0x67000..0x68000` | Tests 15–18 use one extra sector, 91 verified in total |
| `0x68000..0x6A000` | Test 19 extends the application to 93 verified sectors. Use `--test19` for rollback |
| `0x6A000..0x6F000` | Additional linker space outside Test 19 |
| `0x6F000..0x200000` | Preserve remainder including [stock voice windows](../../../tools/hd2/hd2_codec.py) |

The separate 64 MiB data chip contains settings and possible calibration data.
Storage is disabled by default. The experimental storage build has a write floor
of `0x03E00000`. Restore is unverified.

[Build and offline tests](../../../tools/hd2/README.md#offline-checks) ·
[Hardware references](../../../docs/spec/radios.md#retevis-ailunce-hd2-v2)
