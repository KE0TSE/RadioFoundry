# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 MM ComTech
# Isolated host checks and target objects only. No firmware, flash or release rule.
ROOT := ../..
OUT := $(ROOT)/build/hd2v3-bringup
QUAD := $(ROOT)/drivers/input/quadrature
LCD := $(ROOT)/drivers/display/st7735
KEYS := $(ROOT)/drivers/input/keymatrix
PANEL := display_hd2v3.c matrix_hd2v3.c $(LCD)/st7735.c $(KEYS)/keymatrix.c
FLAGS := -I$(LCD) -I$(KEYS) -std=c11 -O2 -Wall -Wextra -Werror -I. -I$(ROOT)/hal -I$(ROOT)/core -I$(ROOT)/platform/hrc7000 -I$(QUAD)
INPUT := input_hd2v3.c $(QUAD)/quadrature.c
CSKY_CC ?= csky-elf-gcc
CPUFLAGS := -mcpu=ck803s -mlittle-endian -mno-high-registers -msoft-float
.PHONY: test objects
test:
	python3 -B tests/test_image_info.py
	mkdir -p $(OUT)
	$(CC) $(FLAGS) board.c $(INPUT) tests/test_board.c -o $(OUT)/test_board
	$(OUT)/test_board
	$(CC) $(FLAGS) $(PANEL) tests/test_panel.c -o $(OUT)/test_panel
	$(OUT)/test_panel
	$(CC) $(FLAGS) $(INPUT) tests/identify.c -o $(OUT)/identify
	$(OUT)/identify 0 0 A80 0 0 880 0 0 A80 | grep 'PTB9, held low'
	rc=0; $(OUT)/identify 0 0 A80 0 0 800 0 0 A80 || rc=$$?; test $$rc = 1
	rc=0; $(OUT)/identify 0 0 A80 0 0 100000000 0 0 A80 || rc=$$?; test $$rc = 2

objects:
	mkdir -p $(OUT)
	$(CSKY_CC) $(FLAGS) $(CPUFLAGS) -ffreestanding -c board.c -o $(OUT)/board.o
	$(CSKY_CC) $(FLAGS) $(CPUFLAGS) -ffreestanding -c input_hd2v3.c -o $(OUT)/input_hd2v3.o
	$(CSKY_CC) $(FLAGS) $(CPUFLAGS) -ffreestanding -c $(QUAD)/quadrature.c -o $(OUT)/quadrature.o
	set -e; for src in $(PANEL); do \
		$(CSKY_CC) $(FLAGS) $(CPUFLAGS) -ffreestanding -c $$src -o $(OUT)/$$(basename $$src .c).o; \
	done
