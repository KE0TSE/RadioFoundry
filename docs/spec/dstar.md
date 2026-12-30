<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->

# D-STAR DV

Digital voice in D-STAR's DV mode: the header, the voice and slow data frames, the radio core's channel mode, and
the voice through the 2400 bit/s MBE codec ([mbe-2400.md](mbe-2400.md)) on the MCU. Switch: `CONFIG_DSTAR` (needs
`DMR`, `P25` and a PCM path; derives `MBE2400`). Code: `core/dstar`, `core/radio/radio_dstar.c`.

D-STAR is a registered trademark of Icom Incorporated. RadioFoundry is not affiliated with or endorsed by Icom.

This is an independent implementation under MIT. It was checked against another implementation used only as a test
oracle (the header's bits on air, the opening, and a whole transmission decoded by it); no code was taken from it.

| Part | State |
|---|---|
| Header: CRC, rate 1/2 K=3 code, interleave, scrambler; Viterbi with soft values | written, host tested |
| Voice and data frames, data sync, end pattern, late entry | written, host tested |
| Slow data: text message, header, D-PRS (GPS) lines | written, host tested |
| Engine on the air interface, receive through the soft modem's GMSK template | written, host tested |
| Radio core: channel mode, PTT, view, codec voice path | written, host tested; untested on air |

## 1. On air

GMSK, 4800 bit/s, BT 0.5, 1200 Hz deviation; a 1 is the upper level. The air profile (`dstar_air_mode`): two levels,
`AIR_SHAPE_GAUSS` 50, continuous timing, 12.5 kHz.

A transmission: bit sync (1010..., 128 bits by default), the 15-bit frame sync 0x0537 (sent LSB first), the 660-bit
header, then voice frames of 96 bits (72 voice, 24 data), the data sync 0x55 0x2D 0x16 in the data field of every
21st frame, and the end pattern 0x55 0x55 0x55 0x55 0xC8 0x7A.

## 2. Header

41 bytes: three flag bytes, RPT2, RPT1, UR, MY (8 characters each), MY's suffix (4), and the CRC-CCITT (reflected
polynomial 0x8408, start 0xFFFF, inverted, low byte first). Coded rate 1/2 with g1 = 1 + D + D², g2 = 1 + D² and two
tail bits (660 bits), interleaved into 24 columns (the first 12 of 28 rows, the rest of 27) read row by row, and
scrambled with x⁷ + x⁴ + 1 from all ones. Flag 1 bit 6: through a repeater (RPT1 and RPT2 name it).

## 3. Slow data

The data fields of a superframe's frames other than the sync, XORed with 0x70 0x4F 0x93, in 6-byte blocks over two
frames; the first byte gives the type: 0x4n the text message's block n (5 characters), 0x5n header bytes, 0x3n GPS
characters, 0x66 filler. A transmission sends its message in the first superframes, a D-PRS line when one is set
(`$$CRCxxxx,CALL>APRS,DSTAR*:info\r`, the CRC as the header's over everything after the comma), and the header
otherwise, so a late entry learns MY.

## 4. The engine (`dstar_engine.h`)

As the NXDN engine: the radio core begins it on a D-STAR channel and the provider's task runs it. Receive: the
opening sync (the bit sync's last nine bits and the frame sync) starts a call with its header; a data sync without
one starts a late call. A frame's voice goes to the voice hook, its data to slow data; the end pattern or 43 frames
lost end the call. Transmit: the opening, then a voice frame each 20 ms (silence when the encoder has none in time),
up to `DSTAR_STOP_FRAMES` after PTT is let go, then the end pattern.

Receive on a provider whose own demodulator can't take the profile goes through the soft modem on a sample tap: its
sync search fits a template with a Gaussian pulse's intersymbol interference (the main symbol 8, each neighbor 1).

## 5. The radio core

`RADIO_MODE_DSTAR`, run with the board in its digital mode, one air mode at a time, in shared engine memory. On boards where P25 borrows the DMR codec state,
D-STAR shares a separate block with NXDN and YSF. Elsewhere it uses idle P25 memory.
D-STAR has no squelch of its own: a call heard plays. The view (`radio_dstar_view_t`) holds the caller, their
suffix, UR, RPT1 and the text message; Home shows "MY/suffix → UR" and the message. A radio without a callsign
receives only.

## 6. Voice

`core/dstar/dstarVoice.c`, as P25's software voice path: frames queued and decoded per 20 ms audio block (playback
after 3 frames and one more block), the mic encoded while transmitting, the mic gain P25's.

## 7. Codeplug

Channel kind 9 ([channel-modes.md](channel-modes.md)): URCALL, RPT1 and RPT2 in the tag's parameters, eight
characters each, space padded (empty: CQCQCQ, direct). MY is the radio's callsign; its suffix is key 0x000B (4
characters) and the text message key 0x0A09 (20 characters). The Codeplug Editor offers the kind where the radio
reports `DSTAR`.
