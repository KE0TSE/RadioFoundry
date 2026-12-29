// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
// W25Q512JV dedicated four-byte opcodes. No hardware or firmware images.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "flash/spi_nor/spi_nor.h"

static bool selected;
static uint8_t op;
static unsigned commands, programs;
static uint32_t address;
static uint8_t id[] = {0xEF, 0x40, 0x20};

void hal_delay_ms(uint32_t ms) { (void)ms; }

static void cs(bool active)
{
	assert(active != selected);
	selected = active;
	op = 0;
}

static bool transfer(const uint8_t *tx, uint8_t *rx, uint32_t len)
{
	assert(selected);
	if (!op) {
		assert(tx && len);
		op = tx[0];
		commands++;
		switch (op) {
		case 0x13:
		case 0x12:
		case 0x21:
			assert(len == 5);
			address = ((uint32_t)tx[1] << 24) | ((uint32_t)tx[2] << 16) | ((uint32_t)tx[3] << 8) | tx[4];
			assert(address >= 0x03E00000 && address < 0x04000000);
			return true;
		case 0x06:
		case 0x05:
		case 0x9F:
			return len == 1;
		default: return false;
		}
	}
	switch (op) {
	case 0x9F: assert(len == 3); memcpy(rx, id, 3); break;
	case 0x05: assert(len == 1); *rx = 2; break;
	case 0x12:
		assert(tx && len == 2 && address == 0x03E100FEu + 2 * programs);
		programs++;
		break;
	case 0x13: memset(rx, 0xFF, len); break;
	default: return false;
	}
	return true;
}

int main(void)
{
	const spi_bus_t bus = { .select = cs, .xfer = transfer };
	spi_nor_t nor = { .bus = &bus };
	uint8_t data[4];
	assert(spi_nor_probe(&nor) && nor.size == SPI_NOR_MAX_SIZE);
	assert(!spi_nor_read(&nor, 0x03E00000, data, 4));
	assert(spi_nor_w25q512(&nor) && nor.size == 0x04000000);
	assert(spi_nor_read(&nor, 0x03FFFFFC, data, 4) && address == 0x03FFFFFC);
	assert(spi_nor_program(&nor, 0x03E100FE, data, 4) && programs == 2);
	assert(spi_nor_erase_sector(&nor, 0x03FFF010) && address == 0x03FFF000);
	unsigned total = commands;
	assert(!spi_nor_read(&nor, 0x03FFFFFE, data, 4));
	assert(!spi_nor_program(&nor, 0x03FFFFFF, data, 4));
	assert(!spi_nor_erase_sector(&nor, 0x04000000));
	assert(!spi_nor_program(&nor, 0xFFFFFFFC, data, 8));
	assert(total == commands);
	id[0] = 0xC8;
	assert(spi_nor_probe(&nor) && !spi_nor_w25q512(&nor));
	assert(nor.size == SPI_NOR_MAX_SIZE);
	puts("W25Q512 addresses, bounds, page split and ID checks passed");
	return 0;
}
