<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 jonmead -->
# HD2 V2 GPS physical flash reader

This RAM program is for the Windows HD2 V2 GPS bench unit on COM4. The firmware ID observed in stock operation was `HD-GPS-HD2PA-C7000-V2.1.3-GPS.bin`. The program runs from IRAM at 0x10000. It leaves the display dark, sets PA drive to zero and disables modem transmit as in the keypad probe. It does not implement flash programming, erase, arbitrary commands, or arbitrary memory reads.

## Coverage

| Image | Interface | Observed ID | Main array |
| --- | --- | --- | ---: |
| program.bin | LCSFC SSI, native select | C8 40 15 | 2 MiB |
| data.bin | SPI0, chip select PTA18 | EF 40 20 | 64 MiB |

The data chip uses the [four-byte address read instruction](https://www.mouser.com/catalog/specsheets/Winbond_W25Q512JV%20Datasheet.pdf#page=39) to reach beyond 16 MiB. The [HD2 bus notes](https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/10-buses-peripherals.md) describe the controller and pins. The program flash is read from its physical serial interface. The images contain the normal array data. They do not cover CPU-internal storage, one-time-programmable areas, separate security registers or any additional devices.

Treat the files as private. The data chip can contain contacts, radio identifiers and settings. Neither image is a package for the Retevis update tool. No restore path is implemented or tested. The backup preserves any calibration located in the two arrays as read, but does not identify or guarantee coverage of all device-specific adjustments.

## Offline verification

Run `python verify_backup.py` from a backup folder that contains the verifier. Alternatively, supply the folder path as the first argument. The verifier opens no serial port. It checks file sizes, the two expected device IDs in the metadata, SHA-256 for each image and its four quarters, and the program header and version. Store the original hashes independently if moving these files.

## Reproducing the read

Run the following from the Radio project in Windows PowerShell. The build uses the previously pinned local compiler image. Its source mount is read-only. The loader checks the reader's SHA-256 before loading it.

```powershell
.\flash_reader\build.ps1
.\.venv\Scripts\python.exe -B -m unittest test_physical_backup test_knob_trace test_knob_ram
.\.venv\Scripts\python.exe -Bu physical_backup.py
```

1. Begin at the stock home screen with a charged battery, cable attached and other serial applications closed. Use the same cable and USB port.
2. Wait for READY and B LOW. Turn the knob off for 15 seconds and back on. Keep the battery and cable attached throughout. The loader requires the observed shutdown signature, a quiet interval and an isolated startup zero. A duplicate greeting reply and delayed confirmation must both elicit the expected response.
3. The loader sends 13 blocks to RAM. The reader starts at 115200 baud, then tests a higher rate for the transfer. Keep the radio undisturbed. A dark screen is expected.
4. Files go under `%LOCALAPPDATA%\RadioFoundry\Backups` in a new timestamped folder. To stop, create an empty file named `stop` in that folder. An interrupted image retains its .partial suffix. To retry one chip while this exact reader is still running, wait five seconds after port closure and use `--attached --only data` or `--attached --only program`. Do not use attached mode on stock firmware.
5. Wait for COM4 to close. Disconnect the radio-end programming plug and any external charging source, switch off, remove the battery for 15 seconds, refit it, and power on with no cable or keys held. A knob cycle alone may leave the reader powered.

Each 8 KiB block carries a CRC-32 of the uncompressed data and a separate response CRC. A second physical read recalculates each block CRC on the radio and compares it with the saved file on the PC. The Windows host also checks for repeated halves and records SHA-256 hashes. Passing these tests detects many transport and addressing failures. It does not constitute a restore test.
