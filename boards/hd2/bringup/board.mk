# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
# Bench build for the Ailunce HD2 V2 GPS, HR_C7000.
PLATFORM := hrc7000
# Link at the proposed stock application entry. Physical erase behavior is unverified.
override APP_BASE := 0x0300D000
ifneq ($(strip $(BOOT_STAGE)),)
$(error The HD2 bench build must preserve the factory bootloader)
endif
LDSCRIPT := boards/hd2/bringup/memory.ld
BOARD_DIRS := boards/hd2 drivers/display/st7735 drivers/input/keymatrix drivers/input/quadrature
BOARD_DIRS += drivers/bus/i2c_gpio drivers/rf/at1846s drivers/rf/subaudio drivers/modem/hrc7000
BOARD_INC := boards/hd2
# Reinitialize the clock after the stock handoff.
MCU_DEFS := -DHRC_LOADER_CPU_HZ=72000000u -DHRC_ENCODER_TICK=1
HD2_DMR_UHF_RX_OFFSET_HZ ?= 0
MCU_DEFS += -DHD2_DMR_UHF_RX_OFFSET_HZ=$(HD2_DMR_UHF_RX_OFFSET_HZ)
HD2_PCM_LINEOUT ?= 1
MCU_DEFS += -DHD2_PCM_LINEOUT=$(HD2_PCM_LINEOUT)
ifneq ($(word 2,$(filter y,$(HD2_TEST15) $(HD2_TEST16) $(HD2_TEST17) $(HD2_TEST18) $(HD2_TEST19))),)
$(error Select one HD2 bench build)
endif
ifeq ($(HD2_TEST19),y)
override HD2_TX_BENCH := y
MCU_DEFS += -DHD2_TEST19=1 -DBUILTIN_SESSION_POWER=1
MCU_DEFS += -DDEFAULT_P25_RX_NAC=P25_NAC_ANY -DDMR_MONITOR_ON_ENTRY=1
ifneq ($(filter y,$(HD2_DMR_TX) $(HD2_DMR_TX_BENCH)),)
ifeq ($(HD2_DMR_TX)$(HD2_DMR_TX_BENCH),yy)
$(error Select either normal HD2 DMR transmit or the single-channel bench build)
endif
HD2_DMR_BENCH_ID ?= 0
HD2_DMR_UHF_TX_OFFSET_HZ ?= 0
MCU_DEFS += -DHD2_DMR_TX=1 -DRADIO_AIR_RX_ONLY=1 -DHD2_DMR_UHF_TX_OFFSET_HZ=$(HD2_DMR_UHF_TX_OFFSET_HZ)
ifneq ($(HD2_DMR_BENCH_ID),0)
MCU_DEFS += -DBUILTIN_DMR_ID=$(HD2_DMR_BENCH_ID)
endif
ifeq ($(HD2_DMR_TX_BENCH),y)
MCU_DEFS += -DHD2_DMR_TX_BENCH=1 -DRADIO_TOT_DEFAULT_S=3
endif
else
MCU_DEFS += -DRADIO_DIGITAL_RX_ONLY=1 -DRADIO_TOT_DEFAULT_S=0
endif
ifeq ($(HD2_DMR_AF_TEST),y)
MCU_DEFS += -DHD2_DMR_AF_TEST=1
endif
else ifeq ($(HD2_DMR_AF_TEST),y)
$(error HD2_DMR_AF_TEST requires HD2_TEST19=y)
else ifneq ($(filter y,$(HD2_DMR_TX) $(HD2_DMR_TX_BENCH)),)
$(error HD2 DMR transmit requires HD2_TEST19=y)
endif
ifeq ($(HD2_TEST18),y)
override HD2_TX_BENCH := y
MCU_DEFS += -DHD2_TEST18=1 -DBUILTIN_SESSION_POWER=1 -DRADIO_TOT_DEFAULT_S=0
endif
ifeq ($(HD2_TEST17),y)
override HD2_TX_BENCH := y
MCU_DEFS += -DHD2_TEST17=1 -DRADIO_TOT_DEFAULT_S=0
endif
ifeq ($(HD2_TEST16),y)
override HD2_TX_BENCH := y
MCU_DEFS += -DHD2_TEST16=1
endif
ifeq ($(HD2_TEST15),y)
override HD2_TX_BENCH := y
MCU_DEFS += -DHD2_TEST15=1
endif
ifeq ($(HD2_TX_BENCH),y)
ifeq ($(HD2_STORAGE),y)
$(error The single-channel bench build uses the built-in channel)
endif
MCU_DEFS += -DHD2_TX_BENCH=1 -DBUILTIN_FM_TOT_S=$(if $(filter y,$(HD2_TEST17) $(HD2_TEST18) $(HD2_TEST19)),0,3)
else
MCU_DEFS += -DBUILTIN_FM_TOT_S=75
endif
# On this HD2 the first quiet level was 6 (open below 49). Close sooner
# than the original 52 threshold, but retain a 1 dB dead band.
MCU_DEFS += -DRADIO_SQUELCH_DEFAULT=1 -DRADIO_SQL_OPEN_L1=49 -DRADIO_SQL_DB_PER_STEP=2 -DRADIO_SQL_HYST_DB=1
# Provisional value; the bench build has APRS disabled.
APRS_TOCALL_ID := X
# Only for a separate storage build after checking the owner's external flash backup.
ifeq ($(HD2_STORAGE),y)
BOARD_DIRS += drivers/flash/spi_nor
MCU_DEFS += -DHD2_STORAGE=1 -DCODEPLUG_OPENFW_EEPROM_BASE=0x3E00000u -DCODEPLUG_OPENFW_FLASH_BASE=0x3E20000u
else
MCU_DEFS += -DBUILTIN_FM_HZ=462637500u -DBUILTIN_FM_LABEL='"FM 462.6375"'
MCU_DEFS += -DDEFAULT_VFO_STEP_HZ=2500u -DDEFAULT_BACKLIGHT_S=20 -DDEFAULT_BEEPS=0 -DDEFAULT_VOLUME_STEP=10
endif
