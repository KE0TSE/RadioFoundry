<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->

# Ailunce HD2 V3 hardware

Status: **draft, unverified on a radio.** Facts below come from reading the stock application image
`AilunceHD2_Ver_3.1.9.008_App.bin` (V3.1.9, 908,048 bytes) on the spec side of the clean-room split
([CLEANROOM.md](../CLEANROOM.md)). Nothing here has been checked on hardware yet. Each pin's role is given with how
sure the reading is: **confirmed** (the use is unambiguous in the image), **probable** (strong evidence, check on the
radio) or **unknown** (driven by the stock firmware, role not identified).

Chips, from the vendor and community listings and consistent with the image: HR_C7000 SoC (C-SKY CK803S, sold by
Dahua as DH4570, the same part as the Baofeng DM-32UV), RDA1846S RF transceiver, RDA5807 broadcast FM receiver,
160 × 128 color LCD, a Bluetooth audio module (the image calls it BTA512), GPS.

## 1. SoC and start-up

| Item | Value |
|---|---|
| Application load address | **0x0300D000** (1,099 pointers in the image resolve to string starts at this base, none at 0x0300C000) |
| Bootloader area | 0x03000000 – 0x0300CFFF (52 KB, inferred from the load address; not read) |
| Update file format | The `.bin` is the raw application image: no header, first word is code |
| Initial PSR | 0x80000100 |
| Stack top | 0x00058000 |
| Vector base (VBR) | 0x00014400, the start of the RAM code copy |
| .data copy | flash 0x03092E60 → RAM 0x00010000 – 0x000143F7 |
| RAM code copy | flash 0x030C7180 → RAM 0x00014400 – 0x00031D8F (GPIO helpers, bit-banged buses, TX/RX switching run from RAM) |
| Cache controller | Same sequence and region as the DM-32UV: 0xE000F004 = 1, 0xE000F000 = 4, 0xE000F008 = 0x0300002D, enable bit 0 |

Peripheral bases used by the image match the HR_C7000 map already in RadioFoundry: GPIO A 0x14020000, GPIO B
0x14100000, GPIO C 0x14110000, I2C2 0x14080000, ADC 0x140D0000, DAC 0x140F0000, LCD controller 0x12000000, IO mux and
system registers at 0x11000000. Pin indexes below use the same scheme: 0–31 GPIO A, 32–63 GPIO B, 64–95 GPIO C.

The IO mux registers (0x11000034 / 38 / 3C) are only changed by read-modify-write in this image, not written with
fixed boot values; the exact boot values still need reading out on a running radio.

## 2. Buses

| Bus | Pins | Devices | Notes |
|---|---|---|---|
| Bit-banged I2C "A" | 0x05 clock, 0x06 data | not identified | Data line switched between input and output through DDR bit 6. Own mutex |
| Bit-banged I2C "B" | 0x07 clock, 0x08 data | **0xE2 (7-bit 0x71): RDA1846S**; **0x22 (7-bit 0x11): RDA5807** | Confirmed from the device addresses passed by the RF and broadcast FM code. Own mutex |
| I2C2 (hardware) | internal | 0xE0 (7-bit 0x70) | The internal RTC on the DM-32UV sits on this bus; probable RTC here too |
| SPI master 0 | data flash, CS on 0x12 | serial data flash | CS low = selected, as on the DM-32UV |

All four bit-bang pins are driven high at start-up (bus idle).

## 3. Pin map

| Index | Port | Function | Dir | Act / notes | Confidence |
|---|---|---|---|---|---|
| 0x05 / 0x06 | PTA5 / 6 | I2C bus A clock / data | out / in-out | idle high | confirmed (bus), device unknown |
| 0x07 / 0x08 | PTA7 / 8 | I2C bus B clock / data (RDA1846S, RDA5807) | out / in-out | idle high | confirmed |
| 0x12 | PTA18 | Data flash chip select | out | low = selected | confirmed |
| 0x20 / 0x21 | PTB0 / 1 | LEDs | out | high = on; driven by the TX-power and VFO code; colors to check | probable |
| 0x22 | PTB2 | Speaker path control 1 | out | speaker on = 0, off = 1 | confirmed (role), exact part unknown |
| 0x23 | PTB3 | TX PA enable (both bands) | out | high = on; set at TX start, cleared at TX end | confirmed |
| 0x24 | PTB4 | RX enable (receiver supply / LNA) | out | high = on | confirmed |
| 0x25 / 0x26 | PTB5 / 6 | Rotary encoder A / B | in | both-edge interrupts, each with its own callback | probable |
| 0x27, 0x29, 0x2B | PTB7, 9, 11 | Direct key inputs (side keys, PTT) | in | read by the key scan from one table; which one is PTT is not yet tied down (0x2B on the DM-32UV) | probable |
| 0x28 | PTB8 | Bluetooth module power | out | high = on | confirmed |
| 0x2A | PTB10 | Speaker path control 2 | out | speaker on = 1, off = 0 | confirmed (role) |
| 0x2C | PTB12 | Input, read right after 0x2D is driven high | in | | unknown |
| 0x2D | PTB13 | Output, driven high before reading 0x2C, then low | out | sense enable for 0x2C? | unknown |
| 0x2E | PTB14 | Speaker path control 3 | out | speaker on = 0, off = 1 | confirmed (role) |
| 0x2F | PTB15 | Output switched on/off around RF shutdown | out | | unknown |
| 0x30 | PTB16 | Input with interrupt (accessory / earphone detect?) | in | | unknown |
| 0x31 | PTB17 | Microphone path mute | out | toggled by the "Mic Path Mute" code | probable |
| 0x33 | PTB19 | Band select for RX and TX | out | **1 = UHF**, 0 = VHF; split at 400 MHz (frequency > 399,999,999 Hz is UHF) | confirmed |
| 0x34 | PTB20 | Broadcast FM receiver audio / power control | out | switched with RDA5807 power-up and mute | probable |
| 0x35 | PTB21 | Output, 0 at audio start-up | out | | unknown |
| 0x36 | PTB22 | TX on (T/R switch or TX supply) | out | high = TX; set after the PA and band select, cleared with 0x23 at TX end | confirmed (timing), part unknown |
| 0x38 | PTB24 | Speaker audio to the Bluetooth module | out | high while a Bluetooth headset is connected and the speaker is open | confirmed |
| 0x39 | PTB25 | Bluetooth connected status | in | debounced over 5 reads | confirmed |
| 0x3A | PTB26 | Bluetooth module control | out | | probable |
| 0x3B | PTB27 | Bluetooth module key | out | high pulses of 500 ms and 2000 ms (short and long press) | confirmed |
| 0x3C / 0x3D | PTB28 / 29 | Two-wire serial to an unidentified audio part: 0x3C strobe/clock, 0x3D data | out | 25 ms start pulse on 0x3C, then 8 bits MSB first; commands are 0x60 + n | unknown part |
| 0x40 | PTC0 | Output, set high at start-up | out | | unknown |
| 0x42 | PTC2 | LCD reset | out | low = reset; pulsed low for 11 ms at display init | confirmed |
| 0x47 – 0x4A | PTC7 – 10 | Keypad sense lines (shared with LCD DB0–DB3) | in | | confirmed |
| 0x4B – 0x4E | PTC11 – 14 | Keypad drive lines (shared with LCD DB4–DB7) | out | IO_DIPLEX2 bits are switched to GPIO for each scan, as on the DM-32UV | confirmed |

## 4. Transmit and receive switching

Receiver on (frequency f): RX enable 0x24 = 1; band select 0x33 = 1 if f is UHF, 0 if VHF. Receiver off: 0x24 = 0.

Transmit start, in order:

1. Receiver off (0x24 = 0).
2. Program the RDA1846S for the TX frequency.
3. PA enable 0x23 = 1; band select 0x33 by band.
4. TX on 0x36 = 1.
5. Ramp the PA drive up on **DAC channel 1** (the same DAC channel as the DM-32UV's PA drive) through a 60-step table, with a per-step delay held in RAM.

Transmit end: ramp DAC channel 1 down through the same table in reverse, then 0x36 = 0 and 0x23 = 0.

Safe state for `board_rf_safe`: 0x23, 0x36 low and DAC channel 1 at 0.

## 5. Audio path

Speaker open: 0x22 = 0, 0x2E = 0, 0x2A = 1. Speaker closed: 0x22 = 1, 0x2E = 1, 0x2A = 0. With a Bluetooth headset
connected (0x39), opening the speaker instead drives 0x38 = 1 and leaves the local speaker path alone.

Audio start-up state: 0x35 = 0, 0x2E = 1, 0x2A = 1, 0x22 = 1, 0x31 = 0, 0x30 input.

## 6. Open questions for the first radio

- Which of 0x27 / 0x29 / 0x2B is PTT, and which side key is which.
- LED colors on 0x20 / 0x21.
- The devices on I2C bus A (0x05 / 0x06) and on the 0x3C / 0x3D two-wire link.
- What 0x2C / 0x2D, 0x2F, 0x30, 0x35 and 0x40 do.
- The LCD controller and its init sequence (160 × 128, i8080 bus as on the DM-32UV).
- The bootloader's update protocol and key combination, and whether it accepts an image of any size up to the end
  of the application area.
- Where factory calibration lives in the data flash.
