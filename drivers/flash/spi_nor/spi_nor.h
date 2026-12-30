// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Generic SPI NOR flash (W25Q / GD25Q class, 3-byte addresses). The board supplies the bus (chip select and a
// full-duplex transfer) and any locking; the driver only builds the command sequences.
#ifndef SPI_NOR_H
#define SPI_NOR_H

#include <stdint.h>
#include <stdbool.h>
#include "bus/spi_bus.h"

typedef struct {
	const spi_bus_t *bus;
	uint8_t manufacturer;	// JEDEC manufacturer ID (0xEF Winbond, 0xC8 GigaDevice, ...)
	uint16_t device;	// memory type << 8 | capacity code
	uint32_t size;		// bytes, from the capacity code (0 if unknown)
} spi_nor_t;

#define SPI_NOR_PAGE_SIZE	256u
#define SPI_NOR_SECTOR_SIZE	4096u
#define SPI_NOR_MAX_SIZE	0x1000000u	// what 3-byte addresses reach: a larger part is used as 16 MB

// Read the JEDEC ID (0x9F) and fill in manufacturer, device and size (at most SPI_NOR_MAX_SIZE). False if the bus fails
// or nothing answers
bool spi_nor_probe(spi_nor_t *nor);
bool spi_nor_read(const spi_nor_t *nor, uint32_t addr, void *buf, uint32_t len);
// Program already erased bytes; split at page boundaries, waits for each page
bool spi_nor_program(const spi_nor_t *nor, uint32_t addr, const void *buf, uint32_t len);
// Erase the 4 KB sector holding addr; waits until done
bool spi_nor_erase_sector(const spi_nor_t *nor, uint32_t addr);
// Read security register bytes (0x48). addr is the register address as the chip defines it (W25Q: reg << 12 | offset)
bool spi_nor_read_security(const spi_nor_t *nor, uint32_t addr, void *buf, uint32_t len);
// The chip's unique ID (0x4B, four dummy bytes): 128 bits on the GD25Q and Puya PY25Q parts; a part with a 64-bit ID
// (W25Q) sends it in the first 8 bytes
#define SPI_NOR_UID_LEN		16u
bool spi_nor_read_uid(const spi_nor_t *nor, uint8_t id[SPI_NOR_UID_LEN]);
// A Winbond part over 16 MB (W25Q256 / W25Q512) put on 3-byte addresses to its first 16 MB, which is what this driver
// sends: 4-byte address mode left (0xE9) and the extended address register cleared (0xC5), each read back. False when the
// chip doesn't confirm both, and then no address is safe to use. Volatile settings only
bool spi_nor_low_16m(const spi_nor_t *nor);
// The 16 MB of such a part that 3-byte addresses reach: its extended address register, set (0xC5) and read back (0xC8).
// False when it doesn't read back as asked. A busy chip ignores both commands. Every other function here works in
// whichever bank is set, so whoever sets one puts 0 back before anyone else uses the chip
bool spi_nor_set_bank(const spi_nor_t *nor, uint8_t bank);
bool spi_nor_bank(const spi_nor_t *nor, uint8_t *bank);
// Status register 1..3 (0x05 / 0x35 / 0x15)
bool spi_nor_status(const spi_nor_t *nor, uint8_t which, uint8_t *out);

#endif
