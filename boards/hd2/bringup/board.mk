# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Bench build for the Ailunce HD2 V2 GPS, HR_C7000.
PLATFORM := hrc7000
APP_BASE := 0x0300D000
# Candidate mapping from the live ROM trace and the HD2 boot notes.
HD2_FLASH_BASE := 0x03000000
HD2_STAGE_ENTRY := 0x03001000
HD2_IAP_BASE := 0x03200000
HD2_IAP_ENTRY := 0x03201000
HD2_UPDATE_SIZE := 0x96000
LDSCRIPT := boards/hd2/bringup/memory.ld
BOARD_DIRS := boards/hd2 drivers/display/st7735 drivers/input/keymatrix
BOARD_INC := boards/hd2
# Reinitialize the clock for either stock handoff or a future first stage.
MCU_DEFS := -DHRC_LOADER_CPU_HZ=72000000u
# Provisional value; the bench build has APRS disabled.
APRS_TOCALL_ID := X
