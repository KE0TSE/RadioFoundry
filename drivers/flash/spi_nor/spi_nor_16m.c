// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The address mode of a Winbond part over 16 MB (W25Q256 / W25Q512 datasheets), in a file of its own: no other board
// links it.
#include <stddef.h>
#include "spi_nor.h"

enum {
	CMD_WRITE_ENABLE	= 0x06,
	CMD_WRITE_EXT_ADDR	= 0xC5,
	CMD_READ_EXT_ADDR	= 0xC8,
	CMD_EXIT_4BYTE		= 0xE9,
	STATUS3_ADS		= 0x01,	// in 4-byte address mode
};

static bool send(const spi_nor_t *nor, const uint8_t *cmd, uint32_t len, uint8_t *answer)
{
	nor->bus->select(true);
	bool ok = nor->bus->xfer(cmd, NULL, len) && (answer == NULL || nor->bus->xfer(NULL, answer, 1));
	nor->bus->select(false);
	return ok;
}

bool spi_nor_low_16m(const spi_nor_t *nor)
{
	static const uint8_t leave = CMD_EXIT_4BYTE, enable = CMD_WRITE_ENABLE, get = CMD_READ_EXT_ADDR;
	static const uint8_t clear[2] = { CMD_WRITE_EXT_ADDR, 0 };
	uint8_t st = 0xFF, high = 0xFF;
	if (!send(nor, &leave, 1, NULL) || !spi_nor_status(nor, 3, &st) || (st & STATUS3_ADS) != 0 ||
	    !send(nor, &get, 1, &high)) {
		return false;
	}
	return high == 0 || (send(nor, &enable, 1, NULL) && send(nor, clear, sizeof(clear), NULL) &&
			     send(nor, &get, 1, &high) && high == 0);
}
