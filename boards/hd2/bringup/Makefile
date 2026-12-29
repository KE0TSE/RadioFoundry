# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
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

APP_ELF := build/hd2/rfoundry_hd2.elf
APP_MAKE := $(MAKE) -C $(ROOT) BOARD=hd2 BOARD_DIR=boards/hd2/bringup CROSS=$(CROSS)

.PHONY: all app first-stage candidate check-layout
all: $(BUILD)/hd2-ram-probe.bin

# Build the application ELF for bench checks using the same core and platform as registered boards.
app:
	$(APP_MAKE) $(APP_ELF)
	python3 check_layout.py $(ROOT)/$(APP_ELF)

check-layout: app
	python3 -m unittest test_layout

$(BUILD)/hd2-ram-probe.elf: $(SOURCES) $(HEADERS) probe.ld
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -nostdlib -Wl,--gc-sections,--no-warn-rwx-segments \
		-T probe.ld -Wl,-Map,$(@:.elf=.map) -o $@ $(SOURCES) -lgcc

$(BUILD)/hd2-ram-probe.bin: $(BUILD)/hd2-ram-probe.elf
	$(OBJCOPY) -O binary -j .text -j .data $< $@

# Fail explicitly even when an old archive contains the legacy artifacts.
first-stage candidate:
	$(error Disabled because the old image overlaps factory recovery. Use make check-layout for offline inspection)
