<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->

# Ailunce HD2 V3 hardware

Status: **draft. Section 7.9 lists what has been measured on a radio; the rest is unverified.** Facts below come from reading the stock application image
`AilunceHD2_Ver_3.1.9.008_App.bin` (V3.1.9, 908,048 bytes) on the spec side of the clean-room split
([CLEANROOM.md](../CLEANROOM.md)). Section 7 adds V3.2.1 (909,708 bytes, the version on the owner's radio). Each pin's role is given with how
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
| SPI master 0 | data flash, CS on 0x12 | Winbond W25Q512JV, 64 MiB, ID EF 40 20 (measured) | CS low = selected, as on the DM-32UV |

All four bit-bang pins are driven high at start-up (bus idle).

## 3. Pin map

| Index | Port | Function | Dir | Act / notes | Confidence |
|---|---|---|---|---|---|
| 0x05 / 0x06 | PTA5 / 6 | I2C bus A clock / data | out / in-out | idle high | confirmed (bus), device unknown |
| 0x07 / 0x08 | PTA7 / 8 | I2C bus B clock / data (RDA1846S, RDA5807) | out / in-out | idle high | confirmed |
| 0x0F | PTA15 | LCD backlight, PWM channel 0 | out | higher duty = brighter (7.3) | confirmed (role) |
| 0x12 | PTA18 | Data flash chip select | out | low = selected | confirmed |
| 0x20 / 0x21 | PTB0 / 1 | LEDs | out | high = on; driven by the TX-power and VFO code; colors to check | probable |
| 0x22 | PTB2 | Output select | out | 1 = built-in speaker, 0 = accessory output. Left alone when the sound closes (5) | confirmed (built-in speaker measured, 7.12) |
| 0x23 | PTB3 | TX PA enable (both bands) | out | high = on; set at TX start, cleared at TX end | confirmed |
| 0x24 | PTB4 | RX enable (receiver supply / LNA) | out | high = on | confirmed |
| 0x25 / 0x26 | PTB5 / 6 | Rotary encoder A / B | in | both-edge interrupts in stock. Two steps a click, resting at 00 and 11 (7.9) | measured |
| 0x27, 0x29, 0x2B | PTB7, 9, 11 | Direct key inputs (side keys, PTT) | in | low = pressed. **0x2B = PTT, 0x29 = the side button just below PTT** (measured, 7.9). 0x27 = the top programmable key beside the volume/power knob | measured |
| 0x28 | PTB8 | Bluetooth module power | out | high = on | confirmed |
| 0x2A | PTB10 | **Built-in speaker amplifier** | out | **0 = on, 1 = off** (5) | confirmed (measured, 7.12) |
| 0x2C | PTB12 | **Power switch sense** | in | **low = switch on, high = switch off** (7.4) | confirmed (role and level, from the image) |
| 0x2D | PTB13 | **Power hold** | out | **high = stay on**, low = let the radio turn off (7.4) | confirmed (role and level, from the image) |
| 0x2E | PTB14 | Accessory output amplifier | out | 0 = on, 1 = off (5) | probable (levels confirmed; heard by nobody yet) |
| 0x0B | PTA11 | GPS serial data into the SoC (UART2 RXD) | in | IO_DIPLEX0 bit 11 = 0 gives the pad to UART2 (7.17) | probable (from the image, same pad as the DB25-D) |
| 0x2F | PTB15 | GPS power | out | 1 = on, 0 = off. Stock sets it from the active channel's GPS setting (7.17) | confirmed (role and level, from the image), not yet tried on a radio |
| 0x30 | PTB16 | **Accessory detect** | in | 1 = nothing detected: use the built-in speaker. 0 = accessory: use the accessory output. Reads 1 with the programming cable in | confirmed (level measured), 0 not tried |
| 0x31 | PTB17 | **FM audio path** | out | **1 = the RF chip's analog audio** (FM receive to the speaker, FM transmit from the microphone), 0 = the HR_C7000's codec (DMR, beeps) (7.12) | confirmed (levels, from the image) |
| 0x33 | PTB19 | Band select for RX and TX | out | **1 = UHF**, 0 = VHF; split at 400 MHz (frequency > 399,999,999 Hz is UHF) | confirmed |
| 0x34 | PTB20 | Broadcast FM receiver audio / power control | out | switched with RDA5807 power-up and mute. 0 for FM sound; reads 1 if left as an input | probable |
| 0x35 | PTB21 | Output, 0 at audio start-up | out | | unknown |
| 0x36 | PTB22 | TX on (T/R switch or TX supply) | out | high = TX; set after the PA and band select, cleared with 0x23 at TX end | confirmed (timing), part unknown |
| 0x38 | PTB24 | Speaker audio to the Bluetooth module | out | high while a Bluetooth headset is connected and the speaker is open | confirmed |
| 0x39 | PTB25 | Bluetooth connected status | in | debounced over 5 reads | confirmed |
| 0x3A | PTB26 | Bluetooth module, microphone side by its use (7.22) | out | 1 on a VOX channel with Bluetooth on (7.22) | confirmed (image), its effect unmeasured |
| 0x3B | PTB27 | Bluetooth module key | out | high pulses of 500 ms and 2000 ms (short and long press) | confirmed |
| 0x3C / 0x3D | PTB28 / 29 | Two-wire serial to an unidentified audio part: 0x3C strobe/clock, 0x3D data | out | 25 ms start pulse on 0x3C, then 8 bits MSB first; commands are 0x60 + n | unknown part |
| 0x40 | PTC0 | Output, set high once at start-up | out | no later write with a fixed pin number was found | unknown |
| 0x42 | PTC2 | LCD reset | out | low = reset; pulsed low for 11 ms at display init | confirmed |
| 0x47 – 0x4A | PTC7 – 10 | Keypad sense lines (shared with LCD DB0–DB3) | in | The **lower side button** pulls 0x47 low by itself, whatever the rows do (7.9) | confirmed |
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

There are two sound outputs, each with its own amplifier control, both **on when low**. 0x30 picks between them.

| State | 0x22 | 0x2A | 0x2E |
|---|---|---|---|
| Built-in speaker on (0x30 = 1) | 1 | **0** | 1 |
| Accessory output on (0x30 = 0) | 0 | 1 | 0 |
| Closed | unchanged | 1 | 1 |

**Correction (December 28):** this section used to list the accessory row as "speaker open" and the built-in row as "closed". Code
written from it turned the wrong output on, and left the built-in amplifier on whenever it meant to be silent. A safe state is
0x2A = 1 and 0x2E = 1. With a Bluetooth headset
connected (0x39), opening the speaker instead drives 0x38 = 1 and leaves the local speaker path alone.

Audio start-up state: 0x35 = 0, 0x2E = 1, 0x2A = 1, 0x22 = 1, 0x31 = 0, 0x30 input.

## 6. Open questions for the first radio

- LED colors on 0x20 / 0x21.
- The devices on I2C bus A (0x05 / 0x06) and on the 0x3C / 0x3D two-wire link.
- What 0x35 and 0x40 do.
- That the panel shows a picture with the section 7.2 settings, and the backlight brightness steps.
- How far the bootloader erases, and whether it accepts an image of any size up to the end of the application area
  (its protocol and keys are in 7.7).
- The state the bootloader leaves the watchdog and clocks in.
- Where factory calibration lives in the data flash. On KE0TSE's radio 30 sectors are in use below 2 MiB, 2 to 8 MiB is blank,
  8 to about 28.8 MiB is full (probably the contact list) and the rest is blank (measured).

### 6.1 Storage map

The data flash as RadioFoundry uses it. The driver (`platform/hrc7000/flash_spi0.c`) writes only in the two windows marked "ours" and
checks the chip address and the extended address register right before every program and erase command.

| Chip address | Content | Address the core sees |
|---|---|---|
| 0x0000000 - 0x01FFFFF | The original firmware's data, tuning data at 0x40 (7.16). Never written | The same, read only |
| 0x0200000 - 0x06FFFFF | Ours: codeplug, settings 0x210000, journal 0x218000, satellites 0x21A000, flash image from 0x220000 with the first part of the ID database | The same |
| 0x0700000 - 0x07FFFFF | Ours: reserved for the native codeplug | 0x1700000 - 0x17FFFFF |
| 0x0800000 - 0x1FFFFFF | The original firmware's, full to about 28.8 MiB. Never read or written | None |
| 0x2000000 - 0x2FFEFFF | Ours: the ID database's second part | 0x0700000 - 0x16FEFFF |
| 0x2FFF000 - 0x2FFFFFF | The driver's marker, 16 bytes: `RFHIGH01`, then the window's address and size | None |
| 0x3000000 - 0x3FFFFFF | Not used, never read or written | None |

`openfw_end` is 0x16FF000. The ID database has 21,393,408 bytes instead of 4,620,288: 792,347 records of format N at 27 bytes, or 445,695 at
48 bytes. A read or write over 0x700000 is two operations on the chip.

The upper window is used only with its marker. Without one, the start-up reads all 16 MiB of it once, with the start screen on. If every
byte is 0xFF the marker is written and the window is in use from this start on. A cut during the check changes nothing, and one while
the marker is written leaves a part of it, which the next start completes. At 21 MHz the 16 MiB take 6.4 s on the wire. The driver polls every
byte, so expect about twice that. Not measured: Diagnostics shows the time.

The window stays closed when it holds anything else, when the chip isn't a Winbond 512 Mbit part (ID EF xx 20) or when a transfer fails.
Everything is then as before: `openfw_end` 0x700000, the native area at 0x700000, and the chip's first 16 MiB readable at their own
addresses. Nothing in the window is written. Another image that knows no upper window sees an ID database that runs past 0x700000 as none.

The chip stays on 3-byte addresses. Its extended address register (written with C5h after a write enable, read with C8h) is 2 only for
one operation on the upper window, under the driver's lock, and goes back to 0 before the lock is given. If it doesn't read back as asked, the
operation fails. If it doesn't return to 0, nothing more is sent to the chip until it does. A restart in the middle can leave it at 2, and
the next start of RadioFoundry clears it. What the bootloader or the original firmware does with it after such a restart isn't known: a power cycle clears it.

Whether the original firmware can grow its own data past 32 MiB, with a longer contact list, isn't known. The marker would then still be there.

## 7. Stock V3.2.1

Read from the stock application `AilunceHD2_Ver_3.2.1_2026_12_24App.bin`, SHA-256 starting `a51f8836`. The image was
read, not run: "stock sets" below means the image contains it. The LCD command bytes, the clock settings, the watchdog
time and the two power pins are the same in V3.1.9.

### 7.1 Clock

| Item | Value |
|---|---|
| Crystal | 24 MHz (stock's own clock table; the owner's board has a part marked BN24.0 beside the HR_C7000) |
| CPU / AHB | 168 MHz |
| APB | 84 MHz |
| CLK_MGR 0x010 | low 24 bits = 0x040712 (refdiv 1, fbdiv 28, post dividers 2 and 2). Bits 31:24 are kept as found |
| CLK_MGR 0x024 | bits 3:0 = 2, the rest kept as found |
| CLK_MGR 0x028 | 0x00030006 |
| CLK_MGR 0x02C | write 0xFFFFFFFF (all peripheral clocks on). **Reads back 0x00FF07FF** (7.9) |
| Flash divider 0x030 | 2 |
| Second PLL, 0x018 | 0x10A80C0C, written before both PLL resets (0x004 bits 0 and 1) are released. It is the modem's clock, not the CPU's or the screen's |

This is the DM-32UV's 168 MHz set-up in `clock.c`, apart from the USB field of 0x028 (3 here, 7 there). Stock always
programs it and doesn't check what the loader left. It waits for bit 31 of 0x004 (lock), clears bits 2 and 3 there,
then waits for bit 30 (switch done). A check of 0x010 or 0x024 must compare only the fields above: the other bits are
whatever the loader left.

### 7.2 LCD

Stock has one LCD start-up sequence. It never reads a panel ID and has no second panel type, so any V3 radio
showing a picture with this image, the owner's included, has a panel that accepts it. The command set is **ST7735S class**. Another maker's compatible
controller can't be ruled out, but it would have to accept the same commands.

| Item | Value |
|---|---|
| Matching RadioFoundry driver type | **`st7735` type 0** (sleep-out first, MADCTL 0xA0), `madctl_xor` 0 |
| Picture | 160 wide × 128 high, landscape |
| Column / row offset | **0 / 0**: screen coordinates go to the window commands unchanged |
| Color | RGB order (MADCTL bit 3 clear), 16 bits a pixel (COLMOD 0x05), high byte first |
| Inversion | off (command 0x20) |
| Reset 0x42 | high 11 ms, low 11 ms, high |
| After reset release | about 22 ms plus the controller start, then sleep out (0x11), then 121 ms |
| LCD controller 0x12000010 and 0x12000014 | 0x00050505 each (the DM-32UV build writes 0x00010303 to the first) |
| Bus pins | IO_DIPLEX2 bits 3–18 cleared, all other bits kept. The DM-32UV build leaves bit 8 (read strobe) as GPIO |

Values that differ from the shared type 0 table: frame rate B1 / B2 / B3 = 01 2C 2D (each group), C0 = A2 02 84, C1 = C5,
C5 (VCOM) = 03, C7 = 10 (not in the shared table), and the gamma curves E0 / E1. They set contrast, tint and flicker,
not whether there is a picture. Start with the shared table and compare on the radio.

The 22 ms before sleep out is shorter than the 120 ms the ST7735S datasheet asks for. Keep the datasheet's time.

### 7.3 Backlight

PWM channel 0 on PTA15 (IO_DIPLEX0 bit 17 clear), the DM-32UV's pin. 5 kHz: period register 16,800 at the 84 MHz APB,
repeat register 5. On-time is 10 % of the period per brightness step. Configuration bits 3 and 4 clear, bits 5, 8 and 9
set, then load (bit 2) and enable (bit 0). The 5 kHz is stock's own arithmetic: it assumes the PWM counts at 84 MHz with
bit 3 clear. The image can't show the real count rate. At 24 MHz the same values give 1.4 kHz. The brightness is the same
either way, because it depends only on the ratio. Stock stops the channel first when it starts the LCD, so the screen is dark
until it is cleared.

### 7.4 Power switch and power hold

- Stock drives **0x2D high right after the clock set-up**. Until then only the switch or the
  bootloader keeps the radio on. A new image must do this early.
- **0x2C low = switch on, high = switch off.** While running, stock reads it about every **170 ms**. A changed reading
  must be followed by three more that match it, so it shuts down about 0.5 s after the switch opens (up to 0.7 s).
- **Correction:** an earlier version of this section said stock checks the switch at every start-up, twice, 50 ms apart.
  That check is only in two special start-up screens that wait for keys. In a normal start no check was found before
  the running poll above.
- Power off, in order: speaker closed, 0x2F low, 50 ms, **0x2D low**, 0x24 low, 0x23 low, 0x33 high.

Whether the bootloader already holds the supply before the application starts is unknown.

### 7.5 Watchdog and battery

- Watchdog: same registers, keys and 24 MHz count as the DM-32UV. Stock's timeout is **10,000 ms**. It is first armed
  late in start-up, once the user interface task has checked the keypad for a start-up key. Nothing in the image was found to stop it or set its time before that (some long
  storage loops feed it). So what the bootloader leaves allows at least stock's start-up time, which isn't measured. `hrc_clock_init` stops the watchdog
  as its first step, which avoids the question.
- Battery: **ADC channel 2**. Voltage in 10 mV units = raw × 993 / 1024, averaged over 10 readings. Stock shows 100 %
  from 8.00 V (raw 825) and 0 % at 6.00 V (raw 619). The average is cut to a whole number first, then the scaled value is cut
  to a whole 10 mV step. The very first value after start-up uses one reading.
- The radio stores a battery tuning record, but the only code found using it is the factory tuning path. The battery
  reading uses the fixed numbers above. **Apply no trim.**
- ADC set-up: IO_DIPLEX2 bits 19-21 cleared (ADC0-ADC2 analog), control register pulsed to 8 and back to 0, 0x28 = 0xA20.
- ADC channel 1 is the microphone level for VOX.

### 7.6 Pin state at entry

Stock doesn't depend on the bootloader for the pins it uses, with one exception. It sets level and direction itself for
0x2D, the LCD reset and the keypad.

- **Exception:** no write was found to the mux bits of PTB12 and PTB13. Stock relies on reset or the bootloader leaving them as
  GPIO. It sets no pull on 0x2C.
- **Keypad and LCD sharing:** between scans the shared lines belong to the **LCD** (IO_DIPLEX2 bits 9-18 clear). For a scan stock
  sets bits 9-18, drives the rows (0x4B-0x4E) high, then low, reads the columns (0x47-0x4A, low = pressed), and clears
  bits 9-18 again. What the bootloader leaves there is unknown, so a new image must set it.
- **PTC0 (0x40):** driven high once, with the other GPIO set-up and before the LCD is started. What it feeds is still unknown.
  A new image should drive it high at the same point: that is the only state this radio's screen has been seen working in.

**Keypad row settling.** Stock drives one row low, waits, then reads the four columns. The wait is a counted loop of
about 380 instructions, once for the first three rows and twice for the last: at 168 MHz about 2.3 µs and 4.5 µs
(calculated from the loop, not measured). A wait of 10 µs per row is well above both.

### 7.7 Update and recovery

| Item | Value | Source |
|---|---|---|
| Entry | Radio off, hold PTT + the side key below it, power on. Screen stays dark | Owner's radio |
| Loader | HD2 IAP 1.0.03, text menu at 115200 8N1 | Owner's radio |
| Wake | ASCII `Update`, repeated until the menu prints. It reprints for each byte it doesn't know | MM ComTech CPS flasher |
| Download | Option 1, then a **YMODEM-1K** transfer (CRC-16, 1,024-byte blocks, name and size header) of the raw `.bin` | MM ComTech CPS flasher |
| Run | Option 4 | MM ComTech CPS flasher |
| Checks on the file | No signature check: a changed image was accepted and runs | Owner's radio, December 25 and 26, 2026 |

Evidence for recovery after a bad application:

- The menu's text isn't in the application image, and neither is any address in the bootloader area apart from the cache region
  set-up. So the menu belongs to the bootloader, which runs first, and a bad application can't remove it as long as
  nothing writes below 0x0300D000.
- The owner's radio completed two downloads through it with the programming cable, both starting from a working
  application.

**Not shown:** a recovery from an application that doesn't boot, what a download interrupted halfway leaves behind, and
how far the loader erases. Recovery is likely, not proven.

### 7.8 The chip's own serial loader

The HR_C7000 has a loader in its mask ROM that offers a download at every reset, before any code in flash runs. It is
described, with measured timing, in [hardware-dm32.md](hardware-dm32.md#133-rom-serial-boot-recovery-no-bootloader-needed).
On the DM-32UV it listens on UART0, 115200 baud.

- Stock V3.2.1 opens exactly two serial ports: **UART0 at 115200** and UART2 at 9600 baud (the GPS, 7.17).
  The programming cable works at 115200, so it is on UART0, the port the ROM loader uses.
- **Confirmed on the owner's radio, 2026-12-28**, with the normal programming cable: the greeting `02 24 00 03`, then the
  sign-off `00 10 00 03` 52 ms later when nothing answers. Answered, the loader took the universal stub, and the whole
  2 MiB program flash (ID C8 40 15) was read with nothing written. Writing a backup back has not been tried.
- So recovery doesn't depend on anything in the program flash, the IAP bootloader included. It also allows a full
  read of the program flash and a run of test code from RAM, with nothing erased or written.
- The supply stayed on for at least 75 s in the loader and the stub, with the switch on and 0x2D not driven.

### 7.9 Measured on a radio

The owner's US HD2 GPS, V3.2.1, 2026-12-28. Test code ran from RAM through the ROM loader and reported over the cable.
Nothing was written to flash and nothing transmitted.

| Item | Result |
|---|---|
| Clock at entry from the ROM loader | 24 MHz oscillator: CLK_MGR 0x004 = 0x0000000C, 0x010 = 0xB1080A12, 0x024 = 0x001808A2, 0x028 = 0x00020004, 0x02C = 0, UART0 divisor 13 |
| Clock after the 7.1 set-up | 0x004 = **0xC0000000**, 0x010 = 0xB1040712, 0x024 = 0x001808A2, 0x02C = **0x00FF07FF**. The cable works at the divisor for an 84 MHz APB, so the PLL runs at the right rate |
| CLK_MGR 0x004 bits 1:0 | Written 1 to release the PLL resets, **read back 0**, before and after. Don't test them |
| CLK_MGR 0x02C | Bits 31:24 and 15:11 read 0 after writing all ones. Compare only with 0x00FF07FF |
| IO mux at entry | 0x034 = 0x800FFFE0, 0x038 = 0xFFEFFFFF, 0x03C = 0x3FFFFFFB |
| LCD | The 7.2 set-up shows a picture at timing 0x050505 (owner's photo): right way up, not mirrored, all four edges of the layout in place, orange and cyan the right way round. Exact shades not judged, the photo is overexposed at full backlight |
| Backlight | Lit with PWM0 at period 16,800, on-time 6,720 (40 %), and as a GPIO held high |
| Top programmable key | 0x27, low = pressed |
| Keypad light | On in the photo, though the test code drives no separate pin for it. It may share the LCD backlight line or be on by default. Unknown |
| Front keys | MENU, up, down, EXIT, 1 to 9, `*`, 0 and `#`: 16, which fits the 4 x 4 matrix |
| Watchdog | 4 s time, fed after each frame: no restart in over 157 s |
| Battery, ADC 2 | 8.41 to 8.42 V with the 7.5 conversion. Not compared with a meter |
| Power switch | Sense reads low with the switch on. Switched off, the radio went off within 2 s with our code releasing 0x2D (the owner's observation) |
| Power hold | With the switch on, the radio stays on even with 0x2D driven low |
| PTT | 0x2B, low = pressed |
| Side button just below PTT | 0x29, low = pressed |
| Lower side button | 0x47 (column 0) low with all four rows high. Not part of the matrix: read the columns with the rows high to see it. It also holds LCD DB0 low while pressed, so a frame sent then can have wrong colors (expected, not seen yet) |
| Keypad | All 16 keys, see the table below. One key gave one position, no repeats |
| Channel knob | Turns without end stops (the owner), so only movement can be read, never a position. **Two steps a click**: it rests at 11 and at 00 in turn. To the right 0x25 changes first, then 0x26; to the left 0x26 changes first. 16 to 19 ms between the two edges in slow single clicks (3 clicks: one right, two left). One edge bounced twice within 30 µs |

Keypad, rows driven low one at a time, columns read low:

| Row | 0x47 | 0x48 | 0x49 | 0x4A |
|---|---|---|---|---|
| 0x4B | 1 | 2 | 3 | `*` |
| 0x4C | 4 | 5 | 6 | 0 |
| 0x4D | 7 | 8 | 9 | `#` |
| 0x4E | MENU | up | down | EXIT |

### 7.10 Talking to the RF chip

The bus facts are from the V3.2.1 image. **Measured on the owner's radio, 2026-12-28, from RAM:** the chip answered on every
read. Register 0x00 = **0x1846** (five reads, one of them with a 50 µs half period, the others 5 µs). Register 0x30 = 0x0000,
so the chip is off before anything sets it up. The broadcast FM chip answered too: address 0x11, register 0x00 = 0x5804,
the RDA5807 family. Both lines rest high as inputs.

| Item | Value |
|---|---|
| Bus | B: clock 0x07, data 0x08, bit-banged. Both rest high |
| Address | 7-bit 0x71 (0xE2 to write, 0xE3 to read) |
| Read | START, 0xE2, register, repeated START, 0xE3, two bytes, STOP. High byte first, ACK after the first, no ACK after the second. This is `i2c_gpio_write_read` |
| Registers 0x80 and up | Write 1 to register 0x7F, use the low 7 bits of the number, then write 0 to 0x7F |
| Shared with | The broadcast FM chip at 0x11 |
| Supply | Both chips answer with RX enable (0x24) and the TX pins at rest, so neither needs another pin switched on to be read |

A read of the ID changes no RF state. The transmitter needs 0x23, 0x36 and the drive on DAC channel 1 as well (section 4), and a
read touches none of them.

### 7.11 Receiving

From the V3.2.1 image, compared with the shared `at1846s` driver.

**Working on the owner's radio, 2026-12-28, from RAM** with the shared driver as it is (its shorter waits included): FM, 25 kHz,
the seven NOAA weather channels, four rounds, standard antenna indoors.

| Channel | Signal (0x1B high) | Noise (0x1B low) |
|---|---|---|
| 162.475 MHz | 77 to 81 | 32 to 38 |
| 162.450 MHz | 51 to 55 | 64 to 66 |
| The other five | 46 to 52 | 64 to 66 |

162.475 MHz is the National Weather Service's Colorado Springs channel (WXM56), the owner's area. The chip's set-up took 410 ms. While
receiving, 0x30 read back 0x7026 on every channel: receive on, transmit bit clear. RX enable 0x24 read high and 0x23, 0x36
and 0x33 low. Registers 0x29 and 0x2A don't read back what was written: they give a larger number that goes up in step with
the frequency. Don't check a tune by comparing them.


| Item | Stock | Shared driver |
|---|---|---|
| Reset | 0x30 = 0x0001, wait 200 ms, 0x30 = 0x0004 | Same, 50 ms wait |
| Clock mode, 0x04 | 0x0FD0 (25.6 / 26 MHz; the board has a 26 MHz can) | Same |
| Calibration | 0x30 = 0x40A4, 100 ms, 0x40A6, 100 ms, 0x4006, 200 ms | 0x40A4 and 0x40A6 with no wait between, 100 ms, 0x4006 |
| Frequency | Hz / 62.5, rounded: high part to 0x29, low 16 bits to 0x2A | Same |
| 0x05 before the frequency | 0x8763, with other values for a few listed UHF frequencies | Same default |
| Frequency offset, FM receive | Tunes 800 Hz above the channel under 400 MHz, 700 Hz above it from 400 MHz | None. The run above worked without it |
| Frequency offset, DMR receive | None | None |
| Receive on | 0x30 bit 5 set, bit 6 clear | Same |
| Transmit on | **0x30 bit 6 set** | Same |

- An earlier version of this table had the FM and DMR offsets swapped. Stock's reason for the offset is unknown.
- Board side for receive: band select 0x33 (0 = VHF, 1 = UHF), then RX enable 0x24 = 1 (section 4). No other pin was found in the
  receive path up to the chip. The speaker path isn't needed to read a signal level.
- Signal level: register 0x1B, high byte signal, low byte noise.
- **0x30 bit 6 is the chip's own transmit switch.** No receive step sets it, the calibration values included. A receive-only build can
  refuse any write to 0x30 with bit 6 set.

### 7.12 FM sound

From the V3.2.1 image, then **heard on the radio** on December 28. FM sound is **analog all the way**: the RF chip's own audio
output goes to the speaker amplifier. Setting the HR_C7000 up for FM as stock does made no difference anyone could hear, so
hearing FM needs no modem set-up.

| Step | Value |
|---|---|
| Audio source | 0x31 = **1** (RF chip). 0 while no FM channel is open |
| Codec line out | LINEOUT_CTRL (0x11000088) = 0. Stock sets it to 1 only for codec sound: beeps and DMR voice |
| Idle pins | 0x34 = 0 and 0x35 = 0, driven. Stock does this at audio start-up. Not tried without |
| Speaker on / off | Section 5, by 0x30. For the built-in speaker: 0x22 = 1, 0x2E = 1, 0x2A = 0 on, 1 off |
| RF chip mute | Register 0x30 **bit 7**: 1 = muted, 0 = sound. Never touch bit 6 with it |
| Order when a channel opens | Unmute the chip and open the speaker. When it closes: mute, speaker off |
| Volume | The knob works on the amplifier itself (measured: it set the loudness with no code reading it) |
| RF chip audio values | **0x58 = 0x8005, 0x44 = 0x0AAF, 0x41 = 0x431E, 0x33 = 0x44A5, 0x0A = 0x4380, 0x39 = 0x0B24**, written after the FM table |

Measured, built-in speaker, 162.475 MHz, KE0TSE listening:

| Setting | Heard |
|---|---|
| Codec beeps: 0x31 = 0, LINEOUT_CTRL = 1, shared modem power-on set-up, prompt FIFO (modem-hrc7000.md 8.4) | Yes |
| 0x31 = 1, the shared FM table's audio values (0x58 = 0xBC85, 0x44 = 0x06CC) | Yes, much louder |
| 0x31 = 1, stock's six values above | Yes, sounds better. **Use these** |
| The same with the modem in FM and AUDIO_CONTROL bit 6 set, as stock | Yes |
| 0x31 = 0, LINEOUT_CTRL = 1, modem in FM, AUDIO_CONTROL bit 6 set | Silent. PHASE_OUT (0x128) stayed at 0x3B433B43, so no receive audio reached the modem. Open for DMR |
| 0x2A = 1, 0x2E = 1, chip muted | Silent |

Also measured: pins 0x22, 0x2A, 0x2E and 0x31 follow the level set with no IO mux change. Register 0x1B reads the same muted
and unmuted.

### 7.13 DMR voice codec

From the V3.2.1 image. **DMR voice heard on the radio, December 28** (e04d5f8b, `HD2_CODEC_START=steps`): the owner's codec runs from the moved
addresses with moved tables. The rule stays: each radio runs the codec from its own stock firmware, and no codec bytes go in the
repository or an image. The numbers are in `boards/hd2v3/codec-3.2.1.json` (addresses, lengths, offsets and hashes only).

| Item | Value |
|---|---|
| Code | Flash 0x030CF72C, length 0x1294C, stock run address 0x0001C344. Signature words as every build |
| Tables | Flash 0x03093E1C, length 0x2CDC, stock run address 0x00010B4C: in SRAM, not the modem SRAM of the other radios |
| Entry points | decode 0, encode 0x260, decoder init 0xB4, decoder set 0x84, encoder init 0x314, encoder set 0x2E4, FEC init 0x1BF8, ECC 0x1C60: as the DM-32UV 049 build |
| Set-up and calls | Stock's own init writes the same parameters to the same state offsets and makes the same calls in the same order as [codec-dm32.md](codec-dm32.md) section C. `platform/hrc7000/vocoder.c` needs no change |
| References | 3 words point into the code (`self_refs`), 81 into the tables (`table_refs`), one of them to the tables' end. No calls or literals outside the two windows. The tables hold no pointers |

A different compile from every build in `tools/hrc7000_codec.py`. The V3.1.9 image has another code compile and the same tables.

The tables can't stay at 0x10B4C, where our own RAM is. The merge on the owner's machine moves them: it adds (0x180010B4 - 0x00010B4C)
to the 81 table words and writes a version 2 slot with table address 0x180010B4, the 3 self references in the relocation list and
stock tag 321. The host in the firmware then needs no new relocation kind. The code in this radio's slot is therefore not byte for byte stock's.

Slot: 0x156B4 bytes with header and list. Put it at **0x030D6000..0x030EC000**, inside the area the install page already writes and has
restored on the radio (0xD000 to 0xEBFFF). The other radios' slot at 0x030E8000 would pass that area's end. That leaves 823,296 bytes
for the application. RAM window: 0x1294C bytes at the top of SRAM (0x000456B4 or lower, 4 byte aligned). Tables end at 0x18003D90.

### 7.14 DMR receive

From the V3.2.1 image. Not tried with our code yet. DMR is the HR_C7000's own modem fed by the RF chip's demodulated audio (AF
receive), as on the other radios with this SoC ([modem-hrc7000.md](modem-hrc7000.md)). Stock's set-up writes the same sync words,
masks, thresholds, 0x424 = 0x551010, RF_RECV_DELAY 0x36B0 and IF words as the shared `hrc7000_power_on_init`. What differs or matters:

| Item | Stock on this radio |
|---|---|
| **Bench, December 28** | With the bias (below) and stock's RF chip words, `HD2_DMR_WORDS=stock`: calls decode, 333 voice bursts, no CRC errors, color code, slot and caller right at -67 dBm. With the shared RF table: no caller. **Stock's words are the ones to use** |
| RF_MODE (0x104) | AF receive with averaging, **AF gain 0x4C**, RX IQ inverted, two-point, bit 7 clear: 0x034C9860, or 0x034C9060 with bit 11 clear. It sets bit 11 in one of its work modes only (which one wasn't traced). The first is the RT10's word |
| RF_CONTROL (0x110) | 0x00040A09, or 0x00040F09 in the mode that sets bit 11 |
| ADC_CONTROL, DAC_CONTROL | ADC \|= 0x41C3. DAC: bit 31 set, bits 5 and 2 cleared |
| WORK_MODE (0x100) | bit 7 clear for DMR; receive start-up writes 0x6E, 0x6A, 0x16E or 0x16A |
| **Modem AF bias** | **DAC channel C = 1825 (0x0721)**, written at every receive set-up. At start-up stock clears IO_DIPLEX2 bits 27 to 29 (all three DAC channels to their pins), DAC_PD_MODE_EN = 0, all levels 0, DAC_PD_CTRL = 0. As the RT10, whose bias is 1762 to 1850. An earlier version of this page said there was no board DAC here: that was wrong. Bench, December 28, without it: strong DMR signal (-51 dBm, noise 11), PHASE_OUT pinned at -2427 with both RF tables, no sync. SIG_CENTER from a stored calibration value, shared default until that is read |
| Board pins | As FM receive: band select, RX enable 0x24 = 1. Audio source 0x31 = 0 (codec), LINEOUT_CTRL = 0 until voice plays, then 1. Speaker outputs as section 5 |

RF chip registers for a DMR channel, 12.5 kHz, written after the tune with the receiver on. No tuning offset (7.11):

| Register | DMR | FM (7.12) |
|---|---|---|
| 0x30 | 0x6026 | 0x7026 at 25 kHz |
| 0x49 / 0x48 | 0x0B14 / 0x1F3D | same, then set from the squelch level |
| 0x58 | **0xBCFD** (audio filters off) | 0x8005 |
| 0x41 | 0x470F | 0x431E |
| 0x33 | 0x45F5 | 0x44A5 |
| 0x3A | 0x0009, then \|= 0x00C0 | 0x4003 or 0x4403 |
| 0x0A | 0x4381 | 0x4380 |
| 0x39 | 0x0F24 | 0x0B24 |
| 0x44 | 0x0AD1 | 0x0AAF |

Stock's 12.5 kHz bandwidth set, used for DMR: 0x15 = 0x1100, 0x32 = 0x4495, 0x3A = 0x00C3, 0x3C = 0x0407, 0x3F = 0x28D0, 0x48 = 0x20BE,
0x59 = 0x0A50, 0x60 = 0x1BB7, 0x62 = 0x1425, 0x65 = 0x2494, 0x66 = 0xEB2E, page 1 0x06 to 0x0F as the shared driver's 12.5 kHz column. The shared
driver's `dmr_regs` differ in 0x40, 0x41, 0x42, 0x43, 0x32 and 0x44 and were tuned on a radio with an HR_C6000. Start with the shared
table; stock's words are the fallback if the modem doesn't sync.

How to tell on the radio: PHASE_OUT (0x128) swings about its center by more than a thousand counts on a DMR signal when the
audio reaches the modem. In the FM bench runs it stayed at 0x3B433B43, with the modem in FM; that says nothing about DMR.

### 7.15 The SoC's audio codec: start-up

Bench, December 28: codec beeps play when our code runs from RAM after the ROM loader (7.12). From flash, after the stock bootloader,
no build has ever beeped, by either beep path, and with DMR decoding and the voice codec found, no voice frame reaches it: `codec 321
frames 0`. FM sound, which doesn't use the codec, works.

Result with the steps below (e04d5f8b, `steps`): the PCM stream runs (371 blocks, microphone peak 7188), the amplifier opens, and DMR voice plays.
With `full` the owner heard no beep, but beeps were marginal in both, and both read SYS_SOFT_RSTN = 0x1FF, so the two may not differ.
Second PLL 0x018 read about 0x10A80C0C (photo). Voice frames had been absent for another reason too: the call wasn't for the channel's
talkgroup, and only digital monitor plays those.

Beeps are weak or missing with the speaker at rest and good while FM sound is open. Likely the amplifier or the line out needs longer than
the 40 ms lead to come up. Not measured.

Stock starts it in steps with pauses. Codec registers are the byte registers at 0x160009C0. Its set-up, in order:

| Step | Write | Then wait |
|---|---|---|
| 1 | CR_VIC (0x12) \|= 3 | |
| 2 | SYS_SOFT_RSTN bit 4 = 0 | 2 ms |
| 3 | CR_VIC bit 0 = 0 | 100 ms |
| 4 | CR_VIC bit 1 = 0. CR_CK (0x13) = 0x40. CR_MIC1 (0x0B) = 0. CR_MIC2 (0x0C) \|= 0x40. AICR_ADC (0x09) = 0xC0. CR_ADC (0x0F) bit 4 = 0 | 100 ms |
| 5 | CR_ADC bit 7 = 0. AICR_DAC (0x08) = 0xC0. CR_DAC (0x0D) bit 4 = 0 | until LINEOUT_CTRL bit 31 reads 0, polled every 10 ms |
| 6 | CR_DAC bit 7 = 0 | 100 ms |
| 7 | GCR_DACL (0x1F) = 0xB9, GCR_ADCL (0x25) = 0x8E, LINEOUT_CTRL = 0 until there is sound | |

The waits are read as milliseconds rounded up to the 10 ms tick. The first set-up at power-on also clears SYS_SOFT_RSTN bit 3, and skips step
1. At every DMR receive set-up stock writes SYS_SOFT_RSTN = 0xFFFFFFFC, so every block but the ones of bits 0 and 1 is out of reset.
The shared power-on set-up writes all codec registers at once while bit 4 is 0, with no pause, and ends at 0x190.

### 7.16 Transmit: key-up order, drive and power

From the V3.2.1 image. Step 1 below has been keyed with our code. Completes section 4.

Key-up, in order (the same for FM and DMR bursts):

| Step | Action |
|---|---|
| 1 | Receiver off: 0x24 = 0 |
| 2 | RF chip: register 0x30 with bits 5, 6 and 7 clear; tune to the transmit frequency, no offset; then 0x30 with bit 6 = 1, bits 5 and 7 = 0 |
| 3 | PA enable 0x23 = 1, then band select 0x33 (0 VHF, 1 UHF) |
| 4 | 0x36 = 1 |
| 5 | Ramp DAC channel B from 0 to the level |

Key-down: ramp B to 0, 0x36 = 0, 0x23 = 0, RF chip back to receive, band select, 0x24 = 1.

Ramp: 60 steps, step i = level x sin(pi/2 x i/60) (the table matches within one count of 2048), then the exact level. Delay a step: 8 up
and 4 down, in the unit of a RAM delay loop (not measured; the total is short). 

Level: **DAC B = percent x 4095 / 100**, percent 0 to 100, held there by a clamp. The percent comes from the TxPwr tuning table, by frequency
with a straight line between the points, no extrapolation planned for our code. Four levels a point, in this order: Low, Medium, High, 0.5 W (order of the
first three from their size; the fourth from the menu's 0.5 W switch, lowest in every row).

**Between TxPwr and DAC B there is no further correction** (V3.2.1, FM and DMR, VHF and UHF; from the code, not measured):

| Question | Finding |
|---|---|
| Interpolation | In floating point, on the transmit frequency. The result is cut to a **whole percent**, held to 100. Beyond a band's first or last point: that point's value |
| Percent to DAC B | whole number percent x 4095 / 100, cut to a whole number. One calculation for every band, no offset, minimum or factor |
| DAC B writes on transmit | only the ramp, which ends on that exact number. Nothing found that adjusts it during a transmission |
| Battery voltage | not read anywhere in this path. The battery tuning record (`TBAT`) isn't read by it either (7.5) |
| Temperature, forward power | no reading found in this path |
| Separate PA bias | none found: no second DAC channel (C is the constant 1825 of the modem) and no pin besides 0x23, 0x33 and 0x36 |
| RF chip | 0x0A is the same word on both bands, bits 5:0 = 0. The transmit tune writes only 0x40, 0x30, 0x05, 0x29 and 0x2A. 0x05 depends on the exact frequency, not on the band |
| VHF against UHF | two differences: the table rows (split at 400 MHz) and pin 0x33 (0 VHF, 1 UHF) |
| Level choice | the 0.5 W switch wins over the channel's Low, Medium or High. One exception by frequency: with an option set, the seven channels from 467.5625 to 467.7125 MHz always use **Low** |

Not covered: whether stock refuses to transmit on a low battery, and any regulation in the PA hardware itself, which the image can't show.

Default table in the image (the radio's own values replace it, from its tuning data):

| Band | Points, MHz | 0.5 W | Low | Medium | High |
|---|---|---|---|---|---|
| VHF | 136, 142, 148, 154, 161, 167, 173.8 | 13 to 11 | 16 to 12 | 30 to 22 | 44 to 36 |
| 220 to 260 | 220, 230, 240, 250, 260 | 11 | 12 | 18 to 30 | 46 to 51 |
| UHF | 401, 410, 420, 430, 440, 450, 469, 480, 490, 500, 510, 520 | 11 to 10 | 12 | 24 to 22 | 46 to 39 |

So **no level above about 51 % is ever used by stock**. A hard ceiling in our code belongs there, not at 100 %.

Tuning data on the storage chip: **0x00000040, 1,367 bytes**, checked on KE0TSE's radio by the parts' tags, with his OK. (0x0009C81E, first named here,
is stock's encryption key store: never read it.) Offsets from 0x40, each part with a 4 byte tag first: TxPwr 0 (`TPWR`), TxDev 100 (`TDEV`), FreqErr 134
(`FERR`), TxGain 150 (`ATXG`), RxBpf 490, squelch 554 (`RSQL`), RF timing 767 (`DRFT`), PA timing 783 (`DPAT`), DMR TxGain 811 (`DTXG`), DMR TxDev 1025
(`DTDE`), DMR RxGain 1101, battery 1157 (`TBAT`), VOX 1175, RxGain 1183. TxPwr after its tag: 7, 5 and 12 rows of 4 percents, in the default table's
order. FreqErr after its tag: 6 big-endian 16-bit values. **Read only, always.** A radio's own values stay out of the repository.

FreqErr is the modem's center t: a real radio's value, the same in all six, isn't the shared default of 128. It belongs in receive too: with 128 the DMR
bench showed PHASE_OUT off center by about -140 counts. Which of the six belongs to which band isn't mapped; use the value only if all six agree,
else 128.

Modem words for transmit: SIG_CENTER = (t << 24) \| (t << 16) with t from FreqErr; RF_MOD_BIAS_CTRL low bytes = the two modulation
levels from DMR TxDev, bits 25:16 = the receive DC from t. FM transmit takes the microphone through 0x31 = 1 (7.12).

RF chip words on FM transmit: stock writes **nothing to 0x0A, 0x44, 0x39 or 0x33** between FM receive and FM transmit, so they keep its FM receive values:
**0x0A = 0x4380** and 0x44 = 0x0AAF. No write of 0x7C20 to 0x0A was found anywhere in the image (its values are 0x4C20 at set-up, 0x4380 FM, 0x4381 DMR). In this chip family
0x0A bits 14 to 11 are believed to set the transmit driver's current: 8 for stock, 15 for the shared 0x7C20. **Never transmit with 0x7C20 here.** 

**Correction (December 28):** 0x41 = 0x4700, 0x57 and 0x79 = 0xDE3C, first listed here for FM voice, belong to stock's DTMF sender.

#### FM voice

What stock writes for an FM voice transmission, before the key-up steps, on top of its FM receive values:

| Register | Value | With the default table |
|---|---|---|
| 0x59 | (deviation, held to 1023) << 6, bits 5:0 kept for the sub-audio deviation | 39 and 16: 0x09D0 |
| 0x58 | the FM receive value 0x8005 with bit 7 set | 0x8085. **Without** a tone 0x840D is then written instead |
| 0x41 | bits 6:0 = microphone gain, the rest from the receive value 0x431E | 27: 0x431B |
| 0x3A | not touched: bits 14:12 stay 4 (voice from the microphone) | |
| CTCSS | 0x4A = tone in 0.01 Hz (bit 0 clear), 0x4D = 0, 0x4E bits 10:9 = 3; tail phase in bits 15:14 | |
| DCS | 0x4A = 0x4D = 0x3480, code in 0x4B and 0x4C, 0x4E bits 10:9 = 2 | |
| No tone | 0x4A = 0, 0x4D = 0, 0x4E bits 10:9 = 0 | |

So CTCSS and DCS come from the **RF chip**, not the HR_C7000. Sub-audio deviation: 0x59 bits 5:0. The microphone reaches the RF chip with pin 0x31 = 1,
both amplifiers off; no other microphone supply pin was found.

Deviation and gain come from the tuning data's TxDev part (`TDEV`, offset 100): after the tag 6 records of 5 bytes, **[microphone gain, deviation high,
deviation low, CTCSS deviation, DCS deviation]**. Stock's default is 27, 39, 16, 16 in every record. Records by band
and channel spacing; the order isn't mapped, so use the table only if all six agree, else the default. The user's microphone gain setting moves the
gain by its distance from 10. Narrow and wide use the same numbers: the chip's bandwidth sets the ratio.

**Bench, December 28 (97b09077, dummy load):** the carrier keys on 2 m and 70 cm, 0x0A reads back 0x4380 and 0x30 0x7046, and a second radio receives it on
446.050 and 146.550. The owner's meter shows about the same with stock on its 0.5 W setting, and 0.0 W on 70 cm with both.

#### DMR transmit

Stock runs the **whole key-up and key-down of 7.16 for every burst**, in a task woken by the modem's RF TX and RF RX interrupts: the scheme of
`platform/hrc7000/dmr_rfburst.h`. No step order differs from FM. RF_CONTROL 0x00040A09: RF TX interrupt 1.0 ms ahead.

| Item | Stock |
|---|---|
| Modulation | from the HR_C7000's two modulation outputs, not through the RF chip's audio: RF chip deviation is **0** (0x59 bits 15:6), pin 0x31 = 0, line out off |
| RF chip, once a transmission | its DMR receive values stay (0x0A = 0x4381, 0x44 = 0x0AD1, 0x33 = 0x45F5, 0x39 = 0x0F24, 0x3A = 0x0009 with the receive bits); 0x58 = 0xBCFD; 0x59 = 0 << 6 with the low bits kept; 0x41 = 0x4700 with the gain in bits 6:0 |
| RF chip, each burst | 0x40 = 0x30 (receive on DMR has 0x31), 0x30 with bits 7 to 5 clear, 0x05, 0x29, 0x2A for the transmit frequency, no offset, then 0x30 bit 6 = 1 with bits 7 and 5 clear (0x4046). Receive again: 0x30, frequency, 0x30 bit 5, 0x40 = 0x31 |
| RF_MODE | the receive value 0x034C9860 stays, so transmit IQ invert (bit 7) = 0 |
| 0x108 | t << 24 \| t << 16, t = FreqErr |
| 0x114 | bits 7:0 first modulation level, 15:8 second, 25:16 the receive DC as now |
| Levels | `DTDE`, offset 1025: after the tag 24 records of 3 bytes **[codec microphone gain, first level, second level]** at TxPwr's 24 frequencies, a straight line between them. Default 4, 87, 87 at 136 MHz to 4, 66, 66 at 173.8; about 29 to 22 on UHF; the two levels differ by 1 at most |
| Microphone | the codec's own input, gain register 0x160009E5 = 0x80 \| gain (0 to 63) |
| Ramp | per step a delay loop of about 7 us up and 4 us down at 168 MHz plus software floating point: **about 0.5 to 0.7 ms up, 0.3 to 0.5 ms down** (estimated from the code, not measured) |
| DAC channel C | 1825 all the time |
| `DTXG`, `DRFT`, `DPAT` | can be empty on a radio that works, so nothing depends on them |

The voice codec carved in 7.13 holds the encoder too (`encode`, `enc_init`, `enc_set`, `fec_init` in `codec-3.2.1.json`).

**Bench, December 28, FM voice (HD2_TX=fm, dummy load):** clear voice on a second radio on 146.550 and 446.050, FM and DMR receive unchanged after it, and
a press on a DMR channel refused. CTCSS and DCS on transmit not tried yet.

**Bench, December 28, DMR voice (HD2_TX=dmr a0ace801, dummy load):** a second radio plays the HD2's DMR voice on 446.200 and 144.380 MHz, and receive works
after it. 0x30 = 0x4046 and 0x0A = 0x4381 read back. One RF chip write takes **569 us**, the lead came out as 28 (2.8 ms), and full power came **3,558 to
4,175 us** after the interrupt, against 3,650 us to the first symbol: the slowest bursts ramp about 0.5 ms into the burst. None ended late.

RF chip bus: stock's half-bit wait on bus B is a loop of 139 empty instructions, **about 1 us**, five times faster than ours.

Power levels: the owner's stock menu has Low, Medium and High per channel and 0.5 W as a switch. All four come from TxPwr as above, by the transmit frequency.
Sane limits for a table: 0.5 W 5 to 20, Low 8 to 22, Medium 15 to 40, High 30 to 52, rising in that order; ceiling 52 % (2129).

First transmissions, in this order, each with the owner's word at the time and **a dummy load on the antenna socket**:

1. FM carrier without audio, 0.5 W level, one key-up of at most 2 s, on 2 m and then 70 cm. Checks: carrier on frequency, meter reading, no reset, clean key-down.
2. FM voice, 0.5 W. 3. DMR, 0.5 W: a second radio decodes it. 4. Higher levels, with a meter.

Guards for the code: own hardware timer that ends every transmission; DAC B ceiling; only inside 144 to 148 and 420 to 450 MHz; refuse below a safe battery
voltage; any RF bus fault, watchdog or crash path calls `board_rf_safe`; the receive-only build stays the default until step 1 has passed.

### 7.17 GPS

Read from the V3.2.1 image, not run and not measured on a radio. "Stock does" means the image contains it.

| Item | Value |
|---|---|
| Power | 0x2F (PTB15), output, **1 = on**. The same pin set-up as the other PTB outputs, level written after the direction |
| UART | **UART2, 0x14050000, interrupt source 11**. Stock never touches UART1 or UART3 |
| Pads | IO_DIPLEX0 (0x11000034) **bits 11 and 12 cleared**, once, when the port is opened; no other write changes them. PTA11 = RXD (as on the DB25-D). PTA12 = TXD follows from the bit order; it carries nothing |
| Format | **9600 baud, 8 data bits, no parity, 1 stop**. Divisor = APB / 16 / 9600, rounded down: 84 MHz gives 546 (0x222), 9,615 baud, 0.16 % fast |
| Registers, in order | LCR (0x0C) bit 7 = 1; divisor low byte to 0x00, high byte to 0x04; LCR bit 7 = 0; IER (0x04) = 0; LCR \|= 3; FCR (0x08) = 0x67; IER = 5 (receive and line status, no transmit interrupt) |
| Receive | by interrupt: while LSR (0x14) bit 0 is set, read 0x00 into a 1,300-byte ring. Line errors are not checked. The main loop empties the ring |
| Commands to the module | **none**. The image has a send routine for UART2, but nothing calls or points to it, and there are no `$P...` or UBX strings. The module runs on its own defaults |

**Order and delays.** The port is opened once, early in start-up, whatever the GPS setting is, and stays open. The power pin is
switched later and separately. **Stock has no delay after power-on**, no reset pin, no wait for a first sentence and no check that a
module is fitted. The only GPS delay is at power-off: 0x2F = 0, then 50 ms, then the RF pins (0x24 and 0x23 low, 0x33 high).

**When it is on.** The setting belongs to the channel: channel record byte 30, bit 2. Stock applies it when a channel becomes active,
when the setting is written, and at once from the GPS Function menu. Switching off also clears the position-valid flag. No write of
0x2F was found in the board start-up itself, so the first one is taken to come with the first active channel (probable).

**Sentences.** Two types, by the last three letters of the address, so any talker (GP, GN, BD...) is accepted:

| Sentence | Fields used |
|---|---|
| `RMC` | time (hhmmss), status, latitude, longitude, speed, course, date (ddmmyy) |
| `GGA` | time, latitude, longitude, fix quality, satellites, HDOP, altitude |

- Accepted only with `$` first, `*` within the first 83 characters, a correct XOR checksum and at least 12 fields. All others (GSA, GSV,
  VTG, GLL, TXT) are dropped. Which ones the module really sends is not known from the image.
- Position is valid on `RMC` status `A`. After a fix is lost, stock keeps the last position as valid for about 30 more `RMC` sentences
  (30 s at one a second), then clears it.

**For the shared driver** (`platform/hrc7000/gps_hrc.c`): UART2, `IRQ_UART2`, power pin 0x2F with on level 1, `rxd_mux_clear` = bit 11.
Receive only is enough, so bit 12 can stay as it is. The driver listens for 5 s and calls the module absent if it hears nothing;
stock has no such limit, so the HD2 module's time to its first sentence has to be measured.

**To check on a radio** (no transmitting): bytes on UART2 with 0x2F = 1 and silence with 0x2F = 0, time from power-on to the first valid
sentence, the sentence types and talkers, and a fix outdoors.

### 7.18 Dual watch

Source: V3.2.1 spec-side findings supplied by Joseph. No radio timing measurements.

Stock uses one AT1846S/RDA1846S for two-way reception. All RF transactions use bus B
(0x07/0x08), address 0xE2. Board photos show one package. No chip select was found.
Pin 0x33 selects VHF or UHF and 0x24 enables reception. One register pair (0x29/0x2A)
sets the frequency. There is one status register (0x1B), one modem input and one audio
path. FM and DMR each require their own tuning interval. The RDA5807 handles broadcast
FM only. Stock sets up bus A (0x05/0x06) without transferring data on it. An unused
part there remains possible, with no supporting evidence.

Stock alternates A and B while idle. About 20 passes of up to 20 ms give an estimated
400 ms per side. A signal, call, transmission or hang interval keeps the receiver on
one side. Traffic on the other side can be missed for that entire interval. The
duration of the hang interval is unspecified.

**What the port does** (host model only, not run on the radio): `board.dual_dwell_ms` = 400 and `board.dual_hold`, in the APRS
transmit trial (7.20). The receiver holds for a call or data in progress, the reply delay, PTT and the answer to our own data.
APRS uses the same receiver, and a 1200 baud packet (up to 3.4 s) lasts longer than one side's 400 ms:

| Case | Dual watch |
|---|---|
| The APRS map's tracking | Paused, and shown as paused. It continues with the same pair and selection when the tracking ends or PTT is pressed |
| A packet of ours | Stands still from the channel check before key-up until the channel is tuned again. A call, its reply delay and an answer to our data come first |
| The APRS frequency as side A or B | Not paused. A packet that starts while the receiver is there is heard to its end, one that starts on the other side's turn is lost |
| GPS | Not affected: the module has its own UART |

Our own packets need about 0.15 s or more of listening before each key-up, on the APRS frequency. Both sides are deaf then.

### 7.19 APRS receive trial

The port uses the AF input and DAC C bias from §7.14 in FM. While listening,
the AT1846S output stays unmuted even with the speaker amplifiers off. The
HR_C7000 copies 8 kHz samples in 256-sample blocks to the shared APRS
demodulator. Its FM playback stays off. Closing the listener restores normal
squelch control and releases the copy interrupt before DMR takes over.

The owner confirmed packet reception from a second radio and station plotting
on build 3e2d5df. Sensitivity and speaker leakage remain unmeasured. The trial provides
no AFSK transmit callbacks, transmit bands or DMR transmit path.

### 7.20 APRS transmit trial

**Unproven.** No packet has been sent by this radio. Stock has no APRS, so there is no factory reference for this route or its
deviation. This section describes what the port does, not what stock does. It is in one build only (`HD2_APRS_TX=on`).

**Route.** The HR_C7000's FM transmitter plays the tones from its prompt FIFO onto the two modulation outputs
([modem-hrc7000.md](modem-hrc7000.md) 8.4), as on the RT10 ([hardware-rt10.md](hardware-rt10.md) 7.2). The RF chip only
makes the carrier.

| Part | Set to | Why |
|---|---|---|
| RF chip registers | those of a DMR burst (7.16): the DMR receive set at 12.5 kHz, then 0x0A = 0x4381, 0x44, 0x33, 0x39, 0x58, 0x41 and 0x59 bits 15:6 = 0, 0x40 = 0x30, 0x30 = 0x4046 | The only set proven on this radio with modulation from the modem. In its FM set the chip takes the microphone (0x3A bits 14:12 = 4) and its own deviation. Its bandwidth filters its own audio, which is off. Whether it matters for a 25 kHz packet isn't known |
| Pins | 0x31 = 0, line out off, both amplifiers off, key-up order and 3 ms ramp of FM | as DMR and FM |
| 0x114 | the levels of `DTDE` for the frequency, receive DC from t | as DMR |
| 0x108, 0x104, DAC C | t from FreqErr, 0x034C9860, 1825 | as DMR |
| 0x100, 0x500, 0x504, 0x560 | FM, 0x5F (25 kHz) or 0x50 (12.5 kHz), limiter 0x0F, 1 while the tones play | the shared FM transmitter. The two channel widths have different deviation coefficients, so each has to be measured |
| Codec | the DAC into the record path by the mixer, the ADC's input there zeroed before the transmitter starts. Both gains 0 dB | The RT10 sent a bare carrier without the mixer. Its level was measured with 0 dB |

**Deviation.** PCM peak = level x `HD2_APRS_AMP`, level 50 to start with. On the RT10 55 gives 3.0 kHz. Both radios' DMR levels
are set for the same 4FSK deviation, so about the same is expected here, and the trial starts at 28: about 1.5 kHz, an estimate.
**It must be measured** before a 3 kHz setting (`make HD2_APRS_AMP=n`, 1 to 55). A wrong guess about the route could show as a bare
carrier, one-sided or distorted tones, or a level far off.

**Timers.** Timer 4 is the transmission's guard in every transmitting build. It ticks every millisecond from before the RF chip's
set-up to the end, and its handler counts down the transmission's limit and a DMR burst's (35 to 36 ms). Nothing else in the image starts,
stops or reloads it, or registers its interrupt. The tones' FIFO is topped up on timer 3 (`HRC_AFSK_TIMER`), which the DMR glue
registers but never arms on this board. Interrupts don't nest, so a handler that never returned would hold the guard off too.
The 4 s watchdog is the last resort for that, as before.

| Transmission | Limit |
|---|---|
| Voice, FM and DMR | 180 s |
| DMR data | 30 s |
| Packet | its tones + 700 ms. The longest buffer is 512 bytes, 4,096 symbols: 3,414 ms, so 4.1 s |

**Gates.** The packet's key-up (`hal_afsk_t.tx_key`) is called by the core's APRS job alone. It checks what voice checks (144 to 148
and 420 to 450 MHz, power table, battery, RF chip, radio switching off), and that FM is selected, PTT is up and the length is
sane. Voice still takes a fresh press of PTT, and a packet doesn't count as one.

**To measure**, on a dummy load at 0.5 W: a carrier with tones at all, then deviation at 1200 and 2200 Hz on both bands and both
channel widths, frequency error during the tones, decoding by a second radio.

**What stock shows about this route** (V3.2.1 image, not measured):

| Question | Finding |
|---|---|
| Does stock ever start the modem's FM transmitter? | No. The only write found to FM_PTT (0x560) is 0. Entering FM it sets WORK_MODE bit 7, 0x500 = 0x50 (or 0x5F at 25 kHz) and 0x504 = 0x000F1010, then replaces the lower bytes: 0x030409 at 12.5 kHz, 0x03040E at 25 kHz. The transmit coefficients 9 and 14 are therefore set but unused |
| Sound from the SoC on FM transmit? | None found. The microphone goes to the RF chip through 0x31, and DTMF comes from the RF chip's own tone generator (7.16) |
| A pad, pin or switch that opens the modulation outputs? | None found beside DMR's key-up steps. In DMR they work with 7.16's settings alone, so none is expected |
| 0x104 for FM on both outputs | Not answered by the image: 0x034C9860 is proven for DMR transmit only |
| The RF chip's bandwidth word on a carrier modulated through its reference and VCO | Not answered by the image |

If the bench shows a bare carrier, the remaining candidate is the RF chip's own tone generator, the one stock's DTMF uses. It takes register
writes at the rate of the bits (833 us each), against 569 us for one write at our present bus speed, so it isn't a drop-in replacement.

### 7.21 Automatic answers on DMR

What the port does, tested on the host model only. In the trial image (7.20) the data service's answers to what is addressed to our own
DMR ID go out by themselves, as on the other DMR radios of this firmware. Every other build refuses them, as before.

| Answer | To |
|---|---|
| ETSI response (ACK, selective ACK, NACK), then a TMS ACK for a TMS text | a text, or other confirmed data, sent to our ID. A text to a group gets none |
| Call alert acknowledgment | a call alert to our ID, if the setting is on |
| Radio check answer | a radio check to our ID, if the setting is on |

They wait for a clear channel as all data does (direct mode 120 ms, through a repeater 180 ms and 3 s after a call), for at most 3 s, and
pass the board's checks: own ID, PTT up, band, power table, battery, RF chip, 30 s limit. The core's TX inhibit stops them first. The
board lets through only the control blocks of these answers. Alarms, registration, positions in reply to a request, relayed messages and
the trunking engine's requests stay refused without their build option (boards/hd2v3/README.md).

**End of a DMR transmission.** The last burst's end leaves the RF chip receiving. The port then writes back only the words that differ
(1.1 ms in the model at 569 us a write) in place of a full tune (6.8 ms), since an acknowledgment may come 30 ms after our last burst.

**After a long idle time** no fault was found: texts, their acknowledgments and private calls work in the model after 20 and 75 minutes, past
the wrap of the microsecond clock, direct and through a repeater that has to be woken. Before this change a text to this radio was shown but
never acknowledged, so its sender tried again and reported a failure.

### 7.22 Bluetooth audio module

From the V3.2.1 image, not run and not measured. The module is the BTA512 of the board photos. **Stock drives it with five pins and nothing
else**: no serial port, no commands, no pairing list, no device name. So the module does pairing and the connection by itself.

| Pin | Direction | Use |
|---|---|---|
| 0x28 (PTB8) | out | Supply, 1 = on. 0 at start-up |
| 0x3B (PTB27) | out | The module's key. One **500 ms** high pulse right after the supply comes on, and the same pulse again from the menu's search item. A 2,000 ms pulse exists in the image but nothing uses it |
| 0x39 (PTB25) | in | 1 = a headset is connected. Taken as changed after 5 equal readings in a row. Ignored while the supply is off |
| 0x38 (PTB24) | out | Speaker sound to the module. 1 when sound opens and 0x39 is up. Then the radio's own amplifiers (0x2A, 0x2E) aren't opened. 0 when sound closes, and before each key pulse |
| 0x3A (PTB26) | out | Microphone side of the module, by its use. The one use traced: 1 while a channel with **VOX** is active and Bluetooth is on in the menu, else 0. A second function raises 0x3A and 0x38 together while a headset is connected, but no caller of it was found |

- **On:** 0x28 = 1, 0x38 = 0, key pulse of 500 ms. The status is looked at after a further wait (a count of 20 passes of the main loop's callback).
- **Off:** 0x28, 0x3A and 0x38 = 0.
- **0x30** changes with the connection: pulled input normally, driven low as an output once 0x39 has been taken as up, before any sound is moved,
  and a pulled input again after. Low on this pin is how stock sees an **accessory plugged in** (read by its input task, and at audio start-up to pick
  the output). So with a headset stock acts as if an accessory were there. Whether that line also switches something on the board, such as
  the built-in microphone, can't be read from the image.
- **The headset's microphone:** in stock for **VOX channels only**. 0x3A goes to 1 when a channel with VOX on is selected and Bluetooth is on in the menu,
  a headset connected or not, and stays there through receive and transmit until another channel is selected. The key-up of 7.16 doesn't touch it,
  so a transmission there runs with 0x3A = 1, 0x38 = 0 and the rest as 7.16. On every other channel it is 0 and PTT uses the radio's own microphone.
- **Is the radio's own microphone cut?** Not by stock's code: no other pin, codec register or RF chip register changes with 0x3A. The path after it is
  the ordinary one, 0x31 = 1 in FM and the codec's input in DMR. So either 0x3A switches microphones in hardware, or both are heard. Only a radio tells.
- **Raising both 0x3A and 0x38** exists as a command of stock's Bluetooth driver, and nothing in the image sends it. The driver gets on, off and search only.
- **IO mux:** none. The set-up of 0x28 and 0x38 to 0x3B writes the GPIO block's registers alone.
- **Volume:** none. Nothing sets a level when a headset is connected. The headset's own volume is the control.
- **PTT over Bluetooth:** none found. The headset's button doesn't reach the radio by any pin or port that stock reads for it.

To check on a radio: that 0x39 rises with a headset, that receive sound comes through with 0x38 = 1, its level, and the microphone in FM on a dummy load.
Receive sound and the connected mark need no transmitter and can come first.

**What the port does** (host model only, not run on the radio), in the APRS transmit trial (7.20) with `CONFIG_BT_AUDIO`, off until the user
turns it on. `full/bt_full.c`, in the radio task's pass every 20 ms or less. No step waits.

| Step | Pins |
|---|---|
| Start-up | 0x28, 0x38, 0x3A and 0x3B low as outputs, 0x39 input |
| On | 0x28 = 1 and 0x3B = 1. After 500 ms 0x3B = 0. After another 400 ms (stock's 20 passes, taken as 20 ms each) 0x39 is looked at |
| Headset | 0x39 every 15 to 20 ms, five readings in a row that differ make the change: 75 to 120 ms |
| Sound opens | With a headset: 0x38 = 1, and 0x22, 0x2A and 0x2E stay as they are. Else section 5. A change moves open sound within one pass, all outputs off and the source muted in between |
| Search | The sound goes to the radio's output, 0x38 = 0, then the same pulse and wait. The headset counts as gone until its status is read again |
| Transmit | 0x38 = 0 before the chip is keyed, with the amplifiers. The module keeps its supply, and a pulse goes on |
| RF fault, crash | `board_rf_safe` puts 0x38 low. The supply stays after a fault, and a restart takes it away |
| Off, power-off | 0x3B, 0x3A, 0x38 and 0x28 = 0 |

**Headset mic** (off by default; `hd2_bt_talk` and `hd2_bt_mic_off`), host model only:

| Step | Pins |
|---|---|
| A voice transmission that PTT began, FM or DMR, a headset connected | The outputs off, then 0x3A = 1, before 0x31 = 1 (FM) or the first burst (DMR). In DMR it stays over all bursts and pauses |
| With "On + accessory", a **test value to be removed once the radio has answered** | Also 0x30 = 0 as an output, for the transmission only. Stock drives it for as long as a headset is connected |
| Any end: PTT up, limit, refused, RF fault, power-off, `board_rf_safe` | 0x3A = 0, and 0x30 an input again |
| Headset gone, search, a Bluetooth setting changed | The same, and the transmission goes on with the radio's own microphone |
| APRS packets, texts, acknowledgments, answers | 0x3A = 0 |
| The microphone's line on Diagnostics is shown, idle, nothing received plays | 0x3A = 1 with either On, 0x30 not driven |

While 0x30 is driven, and for 50 ms after, the accessory reading is the one from before. Apart from this 0x30 is left alone. If a
headset connects and stays silent, that is the first thing to look at. A restart of the RF chip after a fault holds the radio task for about
0.4 s, so a pulse then can last up to about 0.9 s, still short of the 2 s one.

### 7.23 Broadcast FM, receiver sleep and the turn-off tail

From the V3.2.1 image. **None of it tried on a radio.**

**Broadcast receiver.** An RDA5807 at 0x11 on bus B, the RF chip's bus (0x07 clock, 0x08 data): one owner at a time.

| Item | Value |
|---|---|
| Reference | A 32.768 kHz crystal: stock starts it with register 0x02 = 0xC001, clock mode 0 |
| Range | 76 to 108 MHz (band 2), 100 kHz spacing: register 0x03 = channel << 6 with 0x18 |
| Starting it | Pin **0x34 = 0**, then register 0x02 bit 0 set. Off: bit 0 clear, 0x34 = 1. Stock also leaves 0x34 at 0 from start-up |
| Its sound | Analog, to the same speaker amplifier. Source pin **0x31 = 0** with the codec's line out off (LINEOUT_CTRL 0x11000088 = 0). Stock has one source type with exactly this pair besides voice (0x31 = 1) and codec sound (line out 1). That it is the broadcast one is **probable** |
| Speaker | Opened as for FM sound (section 5) |
| Volume | The knob works on the amplifier (7.12). The chip's own is 0x05 bits 3:0, 15 in stock |

**Receiver sleep.** Register 0x30 bit 2 is the RF chip's power: clear it and wait 10 ms to sleep, set it and wait 20 ms to wake. The
rest of 0x30 stays as it was. Stock has both routines, but no use of them was found.

**Turn-off tail**, at the end of an FM transmission with sub-audio, carrier still up:

| Sub-audio | Before | Then |
|---|---|---|
| DCS | 0x4A = 0x4D = 0x3480 (134.4 Hz) | 0x30 bit 11 set, 200 ms, bit 11 clear, carrier off |
| CTCSS, no phase chosen | 0x4A = 0x4D = 0x1568 (54.8 Hz) | The same |
| CTCSS, a phase shift | Nothing: the shift is 0x4E bits 15:14, one of three values (7.16) | The same |

**Not in stock:** AM. No AM receive code or text was found (the only "AM" is the clock's), and the RF chip's data sheet has FM modes
only. **Frequency counter:** none found on the RF chip, so a frequency search has to sweep.

**What the port does** (host model only, not run on the radio):

- **Broadcast FM:** the two transfers to 0x11 are in `weather.c` beside the RF chip's, on the same bus code, in the radio task, and refused
  while a transmission is on. 0x34 = 0, 5 ms, the chip's ID, then the start with the first frequency, about 65 ms. Channels are 50 kHz
  apart where stock uses 100. The RF chip stays muted on its last channel. 0x34 = 1 when it is left.
- **Sleep:** after the clear nothing waits, but a wake comes 10 ms later at the earliest, and then takes 20 ms. Whatever asks for the chip wakes it.
- **Tail:** DCS alone, for the core's 300 ms instead of stock's 200, with the microphone off since PTT. 0x4A, 0x4D and bit 11 go back if
  PTT is pressed again. The carrier is cut 400 ms after PTT at the latest, or 1,200 ms with a roger beep or an MDC-1200 burst before it. CTCSS ends at
  once: 54.8 Hz is stock's choice where no phase is set, and the core has no such choice.
