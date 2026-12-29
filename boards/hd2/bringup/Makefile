# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
ROOT := ../../..
include board.mk
BUILD ?= $(ROOT)/build/hd2-bringup
CSKY_GCC_DIR ?= $(firstword $(wildcard $(HOME)/toolchains/csky-elf/bin/) $(dir $(shell command -v csky-elf-gcc 2>/dev/null)))
CROSS ?= $(CSKY_GCC_DIR)csky-elf-
CC := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
CPUFLAGS := -mcpu=ck803s -mlittle-endian -mno-high-registers -msoft-float

HRC := $(ROOT)/platform/hrc7000
RFOUNDRY_THIRD_PARTY ?= $(ROOT)/third_party
RTOS := $(RFOUNDRY_THIRD_PARTY)/FreeRTOS-Kernel
CPPFLAGS := -I.. -I$(ROOT)/hal -I$(ROOT)/core -I$(ROOT)/drivers -I$(HRC) \
	-I$(HRC)/freertos -I$(RTOS)/include -DHRC_HOST_UART=0 -DHRC_LOADER_CPU_HZ=24000000u
CFLAGS := $(CPUFLAGS) -std=gnu11 -Os -Wall -Wextra -Wshadow -Werror \
	-ffreestanding -ffunction-sections -fdata-sections
SOURCES := probe.c ../ui_io.c $(HRC)/crt0.S $(HRC)/clock.c $(HRC)/gpio.c $(HRC)/lcdc.c \
	$(HRC)/backlight.c $(HRC)/uart.c $(ROOT)/drivers/display/st7735/st7735.c \
	$(ROOT)/drivers/input/keymatrix/keymatrix.c
HEADERS := ../ui_io.h ../pins.h $(wildcard $(HRC)/*.h) $(ROOT)/drivers/display/st7735/st7735.h \
	$(ROOT)/drivers/input/keymatrix/keymatrix.h

STAGE := $(ROOT)/boot/hd2
STAGE_SRC := $(STAGE)/entry.S $(STAGE)/first_stage.c
STAGE_ELF := $(BUILD)/hd2-first-stage.elf
STAGE_RAW := $(BUILD)/hd2-first-stage.raw
STAGE_SIZE := $(shell echo $$(( $(APP_BASE) - $(HD2_FLASH_BASE) )))
ROM_HEADER := 7468640c00100003
APP_BIN := $(ROOT)/build/hd2/rfoundry_hd2.bin
APP_MAKE := $(MAKE) -C $(ROOT) BOARD=hd2 BOARD_DIR=boards/hd2/bringup CROSS=$(CROSS)

.PHONY: all app first-stage candidate
all: $(BUILD)/hd2-ram-probe.bin

# Build the application ELF for bench checks using the same core and platform as registered boards.
app:
	$(APP_MAKE) build/hd2/rfoundry_hd2.elf

$(BUILD)/hd2-ram-probe.elf: $(SOURCES) $(HEADERS) probe.ld
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -nostdlib -Wl,--gc-sections,--no-warn-rwx-segments \
		-T probe.ld -Wl,-Map,$(@:.elf=.map) -o $@ $(SOURCES) -lgcc

$(BUILD)/hd2-ram-probe.bin: $(BUILD)/hd2-ram-probe.elf
	$(OBJCOPY) -O binary -j .text -j .data $< $@

first-stage: $(STAGE_ELF)

$(STAGE_ELF): $(STAGE_SRC) $(STAGE)/first_stage.ld $(STAGE)/recovery.h board.mk Makefile $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -nostdlib -Wl,--gc-sections,--no-warn-rwx-segments \
		-T $(STAGE)/first_stage.ld -Wl,--defsym=hd2_flash_base=$(HD2_FLASH_BASE),--defsym=hd2_stage_entry=$(HD2_STAGE_ENTRY) \
		-Wl,--defsym=hd2_app_entry=$(APP_BASE),--defsym=hd2_iap_entry=$(HD2_IAP_ENTRY) \
		-Wl,--defsym=hd2_iap_base=$(HD2_IAP_BASE),--defsym=hd2_update_size=$(HD2_UPDATE_SIZE) -o $@ $(STAGE_SRC)

$(STAGE_RAW): $(STAGE_ELF) $(ROOT)/boot/pad.py
	$(OBJCOPY) -O binary --gap-fill=0xff -j .boot_header -j .text $< $@.unpad
	python3 $(ROOT)/boot/pad.py $@.unpad $@ $(STAGE_SIZE) $(ROM_HEADER)
	@rm -f $@.unpad

# Bench inspection only. The output has no vendor transport framing and stays
# out of the installer registry until the write address and recovery entry are verified.
candidate: $(STAGE_RAW)
	$(APP_MAKE) build/hd2/rfoundry_hd2.bin
	@cat $(STAGE_RAW) $(APP_BIN) > $(BUILD)/hd2-v2-gps-candidate.unpad
	python3 $(ROOT)/boot/pad.py $(BUILD)/hd2-v2-gps-candidate.unpad $(BUILD)/hd2-v2-gps-candidate.tmp \
		$(HD2_UPDATE_SIZE) $(ROM_HEADER)
	@mv $(BUILD)/hd2-v2-gps-candidate.tmp $(BUILD)/hd2-v2-gps-candidate.raw
	@rm -f $(BUILD)/hd2-v2-gps-candidate.unpad
