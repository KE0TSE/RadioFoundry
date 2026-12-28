# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 MM ComTech
# Isolated host checks and target objects only. No firmware, flash or release rule.
ROOT := ../..
OUT := $(ROOT)/build/hd2v3-bringup
QUAD := $(ROOT)/drivers/input/quadrature
LCD := $(ROOT)/drivers/display/st7735
KEYS := $(ROOT)/drivers/input/keymatrix
PANEL := startup.c $(ROOT)/core/ui/fonts.c display_hd2v3.c matrix_hd2v3.c $(LCD)/st7735.c $(KEYS)/keymatrix.c
RF := $(ROOT)/drivers/rf
GPS := $(ROOT)/drivers/gps
RX := radio_hd2v3.c power_hd2v3.c $(RF)/at1846s/at1846s.c $(RF)/subaudio/subaudio.c
GPS_RX := $(GPS)/gps_rx/gps_rx.c $(GPS)/nmea_line/nmea_line.c
FLAGS := -I$(ROOT)/drivers -I$(LCD) -I$(KEYS) -std=c11 -O2 -Wall -Wextra -Werror -I. -I$(ROOT)/hal -I$(ROOT)/core -I$(ROOT)/platform/hrc7000 -I$(QUAD)
INPUT := input_hd2v3.c $(QUAD)/quadrature.c
CSKY_CC ?= csky-elf-gcc
CPUFLAGS := -mcpu=ck803s -mlittle-endian -mno-high-registers -msoft-float
.PHONY: test objects
test:
	python3 -B tests/test_image_info.py
	python3 -B tests/test_recovery_check.py
	mkdir -p $(OUT)
	$(CC) $(FLAGS) board.c $(INPUT) tests/test_board.c -o $(OUT)/test_board
	$(OUT)/test_board
	$(CC) $(FLAGS) $(PANEL) $(INPUT) tests/test_panel.c -o $(OUT)/test_panel
	$(OUT)/test_panel
	$(CC) $(FLAGS) $(RX) tests/test_receive.c -o $(OUT)/test_receive
	$(OUT)/test_receive
	$(CC) $(FLAGS) $(GPS_RX) $(GPS)/gps_rx/gps_power.c tests/test_gps.c -o $(OUT)/test_gps
	$(OUT)/test_gps
	$(CC) $(FLAGS) $(GPS_RX) $(ROOT)/core/position/nmea.c tests/gps_replay.c -o $(OUT)/gps_replay
	python3 -B tests/test_replay.py $(OUT)/gps_replay
	$(CC) $(FLAGS) $(INPUT) tests/identify.c -o $(OUT)/identify
	$(OUT)/identify 0 0 A80 0 0 880 0 0 A80 | grep 'PTB9, held low'
	rc=0; $(OUT)/identify 0 0 A80 0 0 800 0 0 A80 || rc=$$?; test $$rc = 1
	rc=0; $(OUT)/identify 0 0 A80 0 0 100000000 0 0 A80 || rc=$$?; test $$rc = 2

objects:
	mkdir -p $(OUT)
	$(CSKY_CC) $(FLAGS) $(CPUFLAGS) -ffreestanding -c board.c -o $(OUT)/board.o
	$(CSKY_CC) $(FLAGS) $(CPUFLAGS) -ffreestanding -c input_hd2v3.c -o $(OUT)/input_hd2v3.o
	$(CSKY_CC) $(FLAGS) $(CPUFLAGS) -ffreestanding -c $(QUAD)/quadrature.c -o $(OUT)/quadrature.o
	set -e; for src in $(PANEL) $(RX); do \
		$(CSKY_CC) $(FLAGS) $(CPUFLAGS) -ffreestanding -c $$src -o $(OUT)/$$(basename $$src .c).o; \
	done
