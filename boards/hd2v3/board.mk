# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 MM ComTech
# Ailunce HD2 V3: HR_C7000 SoC + RDA1846S (AT1846S driver) + ST7735S-class 160x128 on i8080. FM and DMR
# receive, and transmit with HD2_TX=on (config.mk). The bring-up checks stay in this directory's Makefile
PLATFORM   := hrc7000
# Outside the registry: no board.toml, so no release, flasher, site or CI list has this board (tools/boards.py board_dirs)
BOARD_UNLISTED := y
# No transmitter by default (HD2_TX in config.mk): the shared modem glue refuses every transmission, and neither its transmit code nor a voice encoder is
# linked
BOARD_RX_ONLY := y
# Behind the stock bootloader (docs/spec/hardware-hd2v3.md 1), 2 MB program flash (7.8)
APP_BASE   := 0x0300D000
MCU_DEFS   := -DHRC_XIP_FLASH_SIZE=0x200000u
# The PLL is set up whatever the bootloader left: a rate other than ours takes that path in clock.c. The bootloader's
# real rate is not known
MCU_DEFS   += -DHRC_LOADER_CPU_HZ=72000000u
# weather.c is shared with the RAM diagnostic: this selects its part for the full image
MCU_DEFS   += -DHD2_FULL_BUILD=1
# Storage only in 0x200000..0x7FFFFF of the data flash, which is blank on the radio (section 6). The driver refuses a
# write or erase past the end as it does below the floor (board_full.c), and keeps a part over 16 MB on 3-byte addresses
MCU_DEFS   += -DHRC_FLASH_WRITE_END=0x800000u -DHRC_FLASH_OVER_16M=1
# And 0x2000000..0x2FFFFFF once it was found blank (section 6), for the ID database: at 0x700000 of the addresses the core sees
# (platform/hrc7000/flash_spi0.c)
MCU_DEFS   += -DHRC_FLASH_HIGH_AT=0x700000u -DHRC_FLASH_HIGH_BASE=0x2000000u -DHRC_FLASH_HIGH_SIZE=0x1000000u
MCU_DEFS   += -DCODEPLUG_OPENFW_EEPROM_BASE=0x200000u -DCODEPLUG_OPENFW_FLASH_BASE=0x220000u
BOARD_DIRS := boards/hd2v3/full drivers/rf/at1846s drivers/rf/subaudio drivers/modem/hrc7000 drivers/display/st7735 \
	drivers/flash/spi_nor drivers/input/keymatrix drivers/input/quadrature drivers/bus/i2c_gpio
# The files tested on the radio from RAM (this directory's Makefile), without the diagnostic's own
BOARD_CORE_FILES := $(addprefix boards/hd2v3/,board.c input_hd2v3.c matrix_hd2v3.c radio_hd2v3.c rf_id.c weather.c) drivers/bcast/rda5807m/rda5807m.c
# The 160x128 panel in 16 colors: a 4 bit frame buffer of 10,240 B
MCU_DEFS   += -DGFX_INDEXED=1 -DGFX_FB_BYTES=10240u -DGFX_MAX_ROWS=128u
# The tested files name these headers without their directory
BOARD_INC  := drivers/input/quadrature drivers/input/keymatrix drivers/display/st7735
# The owner's start screen image, the same one as on the MD-UV380 family (boards/mduv380/board.mk)
MCU_DEFS   += -DBOOT_IMAGE=1
