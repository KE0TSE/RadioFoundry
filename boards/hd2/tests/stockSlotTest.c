// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
// Native test only. Read the HD2 backup into process memory and test the actual platform slot loader.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "codec_slot.h"

#define APP 0xD000u
#define TABLE 0x6F5D8u
#define CODE 0x8AE20u
#define END 0x9DE1Cu
#define LENGTH 77820u
#define RAM 0x43A00u
static uint8_t flash[END], moved[LENGTH];

int main(int argc, char **argv)
{
	assert(argc == 3);
	FILE *fp = fopen(argv[1], "rb");
	assert(fp && fread(flash, 1, sizeof flash, fp) == sizeof flash);
	fclose(fp);
	fp = fopen(argv[2], "rb");
	assert(fp);
	size_t size = fread(flash + APP, 1, 0x6F000u - APP, fp);
	assert(size > 140 && fgetc(fp) == EOF);
	fclose(fp);
	uint32_t off = APP + (uint32_t)size - 140;
	uint8_t *slot = flash + off;
	const codec_windows_t win = { RAM, 0x58000, 0x18001068, 0x18003DB8 };
	uint32_t run;
	assert(codec_slot_check(slot, END - off, &win, &run) && run == RAM);
	codec_slot_t header;
	memcpy(&header, slot, sizeof header);
	assert(header.code_off + off == CODE && header.tab_off + off == TABLE);
	assert(header.code_len == LENGTH && header.tab_len == 11600 && header.rel_count == 3);
	memcpy(moved, flash + CODE, LENGTH);
	codec_slot_relocate(slot, moved, run);
	unsigned count = 0;
	for (unsigned i = 0; i < LENGTH; i += 4) {
		uint32_t a = codec_slot_word(flash + CODE + i), b = codec_slot_word(moved + i);
		if (a == b)
			continue;
		assert(b >= RAM && b < RAM + LENGTH && b - RAM == a - header.code_ram);
		count++;
	}
	assert(count == 3);
	uint32_t damage[] = { off, off + 128, TABLE, TABLE + 11599, CODE, END - 1 };
	for (unsigned i = 0; i < sizeof(damage)/sizeof(*damage); i++) {
		flash[damage[i]] ^= 1;
		assert(!codec_slot_check(slot, END - off, &win, &run));
		flash[damage[i]] ^= 1;
	}
	assert(!codec_slot_check(slot, END - off - 1, &win, &run));
	puts("Stock voice slot accepted, three relocated words verified, corrupt and short inputs rejected");
	return 0;
}
