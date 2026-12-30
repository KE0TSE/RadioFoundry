// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Data flash on SPI0 (a 16 MB SPI NOR, GD25Q128, Puya PY25Q128HA or Boya class), chip select on a GPIO the board names and
// drives by hand (docs/spec/hardware-dm32.md 3.2, 10; hardware-dm1801pro.md 6.1). One mutex serializes every
// transaction once the scheduler runs. Everything below the board's write floor belongs to the radio's own firmware:
// reads only, writes and erases there are refused here, whatever the caller asks. Nothing past the probed size is read
// or written (a 3-byte address would wrap to the bottom of the chip).
//
// The high window (HRC_FLASH_HIGH_AT, board.mk): a 64 MB chip's 16 MB at HRC_FLASH_HIGH_BASE, put into the addresses the
// core sees at HRC_FLASH_HIGH_AT. What the core has from there up to HRC_FLASH_WRITE_END moves up behind it:
//   core [0, AT)                      chip, the same
//   core [AT, AT + SIZE - 4 KB)       chip [BASE, BASE + SIZE - 4 KB)
//   core AT + SIZE - 4 KB, one sector nowhere: the chip's holds the marker
//   core [AT + SIZE, SIZE + WRITE_END) chip [AT, WRITE_END)
// It is used only with the marker in its last sector, which is written once the whole window was read and is blank.
// Without it the core sees the chip's first 16 MB as they are. The chip's extended address register picks the window
// for one operation, under the lock, and is 0 outside it.
#include "platform.h"
#include "flash/spi_nor/spi_nor.h"
#include "hal_time.h"
#ifdef HRC_FLASH_HIGH_AT
#include <string.h>
#include "app/watchdog.h"
#endif
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

// The first byte past what the firmware may write or erase, on a board whose chip also holds other firmware's data
// above our area (board.mk). Not set: writes go up to the chip's end
#ifdef HRC_FLASH_WRITE_END
#define PAST_WRITE_END(addr, len)	((addr) >= HRC_FLASH_WRITE_END || (len) > HRC_FLASH_WRITE_END - (addr))
#else
#define PAST_WRITE_END(addr, len)	false
#endif

static const hrc_flash_cfg_t *cfg;
static SemaphoreHandle_t lock;
static bool ready;
static uint32_t jedec;
static TaskHandle_t holder;		// who has the lock, for the diagnostics page
static uint32_t held_since;

static void chip_select(bool active)
{
	hrc_ssi_select(SPI0_BASE, active);
	hrc_pin_write(cfg->cs_pin, !active);
}

static bool xfer(const uint8_t *tx, uint8_t *rx, uint32_t len)
{
	return hrc_ssi_xfer(SPI0_BASE, tx, rx, len);
}

static const spi_bus_t bus = { .select = chip_select, .xfer = xfer };
static spi_nor_t nor = { .bus = &bus };

static void take(void)
{
	if (lock != NULL && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
		xSemaphoreTake(lock, portMAX_DELAY);
		held_since = hal_millis();
		holder = xTaskGetCurrentTaskHandle();
	}
}

static void give(void)
{
	if (lock != NULL && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
		holder = NULL;
		xSemaphoreGive(lock);
	}
}

#ifdef HRC_FLASH_HIGH_AT
#define HIGH_AT		HRC_FLASH_HIGH_AT
#define HIGH_BASE	HRC_FLASH_HIGH_BASE
#define HIGH_SIZE	HRC_FLASH_HIGH_SIZE
#define MARK_AT		(HIGH_BASE + HIGH_SIZE - SPI_NOR_SECTOR_SIZE)
#define CORE_SIZE	(HIGH_SIZE + HRC_FLASH_WRITE_END)
#define BANK(phys)	((uint8_t)((phys) >> 24))
#define LOW24(phys)	((phys) & 0xFFFFFFu)
_Static_assert(LOW24(HIGH_BASE) == 0 && HIGH_SIZE <= 0x1000000u && HRC_FLASH_WRITE_END <= HIGH_BASE &&
	       HIGH_AT < HRC_FLASH_WRITE_END && HIGH_AT % SPI_NOR_SECTOR_SIZE == 0, "one bank, clear of the low window");

typedef enum { OP_READ, OP_PROGRAM, OP_ERASE } op_t;

static const uint8_t mark[16] = {
	'R', 'F', 'H', 'I', 'G', 'H', '0', '1',
	(uint8_t)HIGH_BASE, (uint8_t)(HIGH_BASE >> 8), (uint8_t)(HIGH_BASE >> 16), (uint8_t)(HIGH_BASE >> 24),
	(uint8_t)HIGH_SIZE, (uint8_t)(HIGH_SIZE >> 8), (uint8_t)(HIGH_SIZE >> 16), (uint8_t)(HIGH_SIZE >> 24),
};
static hrc_flash_high_t high;
static uint32_t check_ms;
static bool high_open;		// the window is ours: marked, or found blank and about to be
static bool stray;		// the register may not be 0, or the chip busy: nothing is sent until it is known to be fine

static bool idle(void)
{
	uint8_t st;
	return spi_nor_status(&nor, 1, &st) && (st & 1u) == 0;	// a busy chip answers nothing but its status
}

// The register back to 0 after an operation that failed, which may have left the chip busy
static bool recover(void)
{
	for (unsigned i = 0; i < 3u; i++) {
		if (idle() && spi_nor_low_16m(&nor)) {
			stray = false;
			return true;
		}
		hal_delay_ms(10);
	}
	return false;
}

// The chip's bytes this firmware may change, and no others
static bool in_window(uint32_t phys, uint32_t len)
{
	if (phys >= cfg->write_floor && phys < HRC_FLASH_WRITE_END) {
		return len <= HRC_FLASH_WRITE_END - phys;
	}
	return high_open && phys >= HIGH_BASE && phys - HIGH_BASE < HIGH_SIZE && len <= HIGH_SIZE - (phys - HIGH_BASE);
}

// The last check before each program or erase command: the window again, and the register as the chip has it
static bool gate(uint32_t phys, uint32_t len)
{
	uint8_t bank;
	return in_window(phys, len) && idle() && spi_nor_bank(&nor, &bank) && bank == BANK(phys);
}

// One operation at a chip address, in one bank. With the lock
static bool chip_op(op_t op, uint32_t phys, uint8_t *rx, const uint8_t *tx, uint32_t len)
{
	if (stray && !recover()) {
		return false;
	}
	bool ok = true;
	if (BANK(phys) != 0) {
		stray = true;
		ok = spi_nor_set_bank(&nor, BANK(phys));
	}
	if (op == OP_READ) {
		ok = ok && spi_nor_read(&nor, LOW24(phys), rx, len);
	} else if (op == OP_ERASE) {
		phys &= ~(SPI_NOR_SECTOR_SIZE - 1u);
		ok = ok && gate(phys, SPI_NOR_SECTOR_SIZE) && spi_nor_erase_sector(&nor, LOW24(phys));
	} else {
		while (ok && len > 0) {
			uint32_t n = SPI_NOR_PAGE_SIZE - phys % SPI_NOR_PAGE_SIZE;
			n = n < len ? n : len;
			ok = gate(phys, n) && spi_nor_program(&nor, LOW24(phys), tx, n);
			phys += n;
			tx += n;
			len -= n;
		}
	}
	if (ok && (!stray || spi_nor_set_bank(&nor, 0))) {
		stray = false;
		return true;
	}
	stray = true;		// in the low window too: the chip may still be busy, and would answer a read with nothing
	return recover() && ok;
}

// Where the chip has a core address: the bytes that lie together from there on, 0 if it has none
static uint32_t place(uint32_t addr, uint32_t *phys)
{
	*phys = addr;
	if (high != HRC_FLASH_HIGH_ON) {
		return addr < nor.size ? nor.size - addr : 0;
	}
	if (addr < HIGH_AT) {
		return HIGH_AT - addr;
	}
	if (addr - HIGH_AT < HIGH_SIZE) {
		*phys = HIGH_BASE + (addr - HIGH_AT);
		return *phys < MARK_AT ? MARK_AT - *phys : 0;
	}
	*phys = addr - HIGH_SIZE;
	return addr < CORE_SIZE ? CORE_SIZE - addr : 0;
}

// Every part of it checked before the first command, so a refused range does nothing at all
static bool core_op(op_t op, uint32_t addr, uint8_t *rx, const uint8_t *tx, uint32_t len)
{
	uint32_t phys, n;
	if (!ready) {
		return false;
	}
	for (uint32_t a = addr, left = len;; a += n, left -= n) {
		n = place(a, &phys);
		if (n == 0 || (op != OP_READ && !in_window(phys, left < n ? left : n))) {
			return false;
		}
		if (left <= n) {
			break;
		}
	}
	bool ok = true;
	take();
	while (ok && len > 0) {
		n = place(addr, &phys);
		n = n < len ? n : len;
		ok = chip_op(op, phys, rx, tx, n);
		addr += n;
		len -= n;
		rx = rx != NULL ? rx + n : NULL;
		tx = tx != NULL ? tx + n : NULL;
	}
	give();
	return ok;
}

// Whether the whole window is erased. The first bytes of the marker's sector may also be a marker cut while it was
// written: some of its 0 bits, and no others. Reads 512 bytes of every 64 KB, then the next 512, so data of any size
// is met early
static hrc_flash_high_t check_blank(void)
{
	enum { STEP = 512, STRIDE = 0x10000 };
	uint8_t b[STEP];
	for (uint32_t off = 0; off < STRIDE; off += STEP) {
		for (uint32_t at = HIGH_BASE + off; at < HIGH_BASE + HIGH_SIZE; at += STRIDE) {
			if (!chip_op(OP_READ, at, b, NULL, STEP)) {
				return HRC_FLASH_HIGH_FAILED;
			}
			for (unsigned i = 0; i < STEP; i++) {
				uint8_t want = at == MARK_AT && i < sizeof(mark) ? mark[i] : 0xFF;
				if ((b[i] & want) != want) {
					return HRC_FLASH_HIGH_NOT_BLANK;
				}
			}
		}
		watchdog_kick(hal_millis());	// feed hardware and refresh the tick interrupt's hang check
	}
	return HRC_FLASH_HIGH_ON;
}

static bool marked(uint8_t *b, bool *ours)
{
	bool ok = chip_op(OP_READ, MARK_AT, b, NULL, sizeof(mark));
	*ours = ok && memcmp(b, mark, sizeof(mark)) == 0;
	return ok;
}

// A cut anywhere in here leaves a blank window, or one with a part of the marker, and the next start does it again
static hrc_flash_high_t open_high(void)
{
	uint8_t b[sizeof(mark)];
	bool ours;
	if (cfg->high_map == NULL || nor.manufacturer != 0xEF || (nor.device & 0xFFu) != 0x20u) {
		return HRC_FLASH_HIGH_CHIP;	// Winbond, 512 Mbit
	}
	if (!marked(b, &ours)) {
		return HRC_FLASH_HIGH_FAILED;
	}
	if (!ours) {
		if (cfg->first_start != NULL) {
			cfg->first_start();
		}
		uint32_t from = hal_millis();
		hrc_flash_high_t r = check_blank();
		check_ms = hal_millis() - from;
		if (r != HRC_FLASH_HIGH_ON) {
			return r;
		}
		high_open = true;
		if (!chip_op(OP_PROGRAM, MARK_AT, NULL, mark, sizeof(mark)) || !marked(b, &ours) || !ours) {
			high_open = false;
			return HRC_FLASH_HIGH_FAILED;
		}
	}
	high_open = true;
	return HRC_FLASH_HIGH_ON;
}

hrc_flash_high_t hrc_flash_spi0_high(uint32_t *ms)
{
	*ms = check_ms;
	return high;
}
#endif

static bool init(void)
{
	if (cfg == NULL) {
		return false;
	}
	if (lock == NULL) {
		lock = xSemaphoreCreateMutex();
	}
	hrc_pin_out(cfg->cs_pin, true);
	hrc_ssi_init(SPI0_BASE, 4u);	// APB / 4 = 21 MHz (42 MHz is within the chip's rating; slower is safer)
	hal_delay_us(200);		// 160 us from power-up to the first command
	take();
	bool ok = spi_nor_probe(&nor) && nor.size != 0;
#ifdef HRC_FLASH_OVER_16M
	ok = ok && spi_nor_low_16m(&nor);	// other firmware may have left it elsewhere: refuse it rather than write there
#endif
	uint8_t id[SPI_NOR_UID_LEN];
	if (ok && spi_nor_read_uid(&nor, id)) {
		hrc_chip_set_uid(id, sizeof(id));
	}
#ifdef HRC_FLASH_HIGH_AT
	high = HRC_FLASH_HIGH_FAILED;
	high_open = false;
	stray = false;		// spi_nor_low_16m has just read it back
	check_ms = 0;
	if (ok) {
		high = open_high();
		ok = !stray;
	}
#endif
	give();
	jedec = (uint32_t)nor.manufacturer << 16 | nor.device;
	// Any vendor whose capacity code the driver knows: GD25Q128 C8 40 18, Puya 85 20 18, Boya 68 40 18
	ready = ok;
	hrc_flash_spi0.size = ok ? nor.size : 0;
	// The board's map assumes its chip's size: on a smaller part the core gets no areas and stores nothing, rather
	// than areas that end past the chip. A chip that didn't answer keeps the map with size 0 (the debug link tells
	// "didn't start" from "too small" by it)
	hrc_flash_spi0.map = !ok ? cfg->map : hal_flash_map_for(cfg->map, NULL, nor.size, SPI_NOR_SECTOR_SIZE);
#ifdef HRC_FLASH_HIGH_AT
	if (ok && high == HRC_FLASH_HIGH_ON) {
		hrc_flash_spi0.size = CORE_SIZE;
		hrc_flash_spi0.map = hal_flash_map_for(cfg->high_map, NULL, CORE_SIZE, SPI_NOR_SECTOR_SIZE);
	}
#endif
	return ok;
}

#ifdef HRC_FLASH_HIGH_AT
static bool rd(uint32_t addr, void *buf, uint32_t len)
{
	return core_op(OP_READ, addr, buf, NULL, len);
}

static bool wr(uint32_t addr, const void *buf, uint32_t len)
{
	return core_op(OP_PROGRAM, addr, NULL, buf, len);
}

static bool er(uint32_t addr)
{
	return core_op(OP_ERASE, addr, NULL, NULL, 1);
}
#else
static bool in_range(uint32_t addr, uint32_t len)
{
	return ready && addr < nor.size && len <= nor.size - addr;
}

static bool rd(uint32_t addr, void *buf, uint32_t len)
{
	if (!in_range(addr, len)) {
		return false;
	}
	take();
	bool ok = spi_nor_read(&nor, addr, buf, len);
	give();
	return ok;
}

static bool wr(uint32_t addr, const void *buf, uint32_t len)
{
	if (!in_range(addr, len) || addr < cfg->write_floor || PAST_WRITE_END(addr, len)) {
		return false;
	}
	take();
	bool ok = spi_nor_program(&nor, addr, buf, len);
	give();
	return ok;
}

static bool er(uint32_t addr)
{
	if (!in_range(addr, 1) || addr < cfg->write_floor || PAST_WRITE_END(addr, 1u)) {
		return false;
	}
	take();
	bool ok = spi_nor_erase_sector(&nor, addr);
	give();
	return ok;
}
#endif

hal_flash_t hrc_flash_spi0 = {
	.init = init,
	.size = 0,
	.erase_size = SPI_NOR_SECTOR_SIZE,
	.read = rd,
	.write = wr,
	.erase = er,
	.jedec = hrc_flash_spi0_jedec,
};

void hrc_flash_spi0_configure(const hrc_flash_cfg_t *c)
{
	cfg = c;
}

uint32_t hrc_flash_spi0_jedec(void)
{
	return jedec;
}

const char *hrc_flash_spi0_holder(uint32_t *held_ms)
{
	TaskHandle_t h = holder;
	*held_ms = h != NULL ? hal_millis() - held_since : 0;
	return h != NULL ? pcTaskGetName(h) : "-";
}
