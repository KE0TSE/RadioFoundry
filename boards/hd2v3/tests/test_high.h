// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The data flash's high window (platform/hrc7000/flash_spi0.c, docs/spec/hardware-hd2v3.md 6) on the 64 MiB chip model of
// test_full.c, which stops the test on any program or erase outside the two windows. Then a DMR ID database of each format
// across the edge, and the fast codeplug protocol there. In a copy of the test: nothing of it stays.
#include "codeplug/codeplug.h"
#include "codeplug/codeplug_kv.h"
#include "codeplug/dmr_iddb.h"
#include "cps/cps_fast.h"
#include "cps/cps_openfw.h"
#include "storage/storage.h"

enum { EDGE = 0x700000, IDS_END = 0x16ff000, NATIVE = 0x1700000, CORE_END = 0x1800000, MARK = 0x2fff000 };

static unsigned splashes, feeds;
void ui_boot_splash(void)
{
	assert(!chip_high && sent && !splashes);	// the panel is on, and no operation is open
	splashes++;
}
void hal_watchdog_feed(void) { feeds++; }

// What the storage and codeplug code around the tested files needs
void storage_lock(void) {}
void storage_unlock(void) {}
static uint32_t cp_serial = 1;
uint32_t codeplug_serial(void) { return cp_serial; }
codeplug_source_t codeplug_written(void)
{
	cp_serial++;
	return (codeplug_source_t)0;
}
void cps_openfw_vfo_overlay(uint32_t addr, uint8_t *buf, uint32_t len) { (void)addr; (void)buf; (void)len; }
void cps_openfw_vfo_written(uint32_t addr, const uint8_t *data, uint32_t now_ms) { (void)addr; (void)data; (void)now_ms; }
bool codeplug_kv_commit(uint32_t addr, const uint8_t *data) { return storage_sector_write(addr, data); }

static uint32_t on_chip(uint32_t at)	// this test's own idea of the map
{
	return at < EDGE ? at : at < NATIVE ? at - EDGE + HIGH_PHYS : at - NATIVE + EDGE;
}

static void set_mark(void)
{
	static const uint8_t bytes[16] = {'R', 'F', 'H', 'I', 'G', 'H', '0', '1', 0, 0, 0, 2, 0, 0, 0, 1};
	memcpy(chip + MARK, bytes, 16);
}

static bool mark_there(void)
{
	return !memcmp(chip + MARK, "RFHIGH01\0\0\0\2\0\0\0\1", 16);
}

static void blank_high(void) { memset(chip + HIGH_PHYS, 0xff, HIGH_PHYS_END - HIGH_PHYS); }

static bool high_on(void)
{
	uint32_t ms;
	return hrc_flash_spi0_high(&ms) == HRC_FLASH_HIGH_ON;
}

static void test_edges(void)
{
	const hal_flash_t *f = board.flash;
	uint8_t b[600], back[600];
	assert(f->init() && high_on() && f->size == CORE_END && f->map->openfw_end == IDS_END && f->map->native_addr == NATIVE);

	static const uint32_t at[][2] = {
		{0, 0}, {OURS, OURS}, {EDGE - 1, EDGE - 1}, {EDGE, 0x2000000}, {EDGE + 1, 0x2000001}, {0x800000, 0x2100000},
		{0xffffff, 0x28fffff}, {0x1000000, 0x2900000}, {IDS_END - 1, 0x2ffefff}, {NATIVE, 0x700000}, {CORE_END - 1, 0x7fffff}
	};
	any_read = true;
	for (unsigned i = 0; i < sizeof at / sizeof at[0]; ++i) {
		uint8_t was = chip[at[i][1]];
		chip[at[i][1]] = 0xa0 + i;
		assert(on_chip(at[i][0]) == at[i][1] && f->read(at[i][0], back, 1) && back[0] == 0xa0 + i && !chip_high);
		chip[at[i][1]] = was;
	}
	any_read = false;

	// Refused before any command: what the core has no place for, or a range with a byte of it
	unsigned c = commands;
	static const uint32_t none[] = {IDS_END, IDS_END + 1, NATIVE - 1, CORE_END, 0x1ffffff, 0x2000000, 0x2700000, 0x2fff000, 0x3000000,
					0x3ffffff, 0x4000000, 0x80700000, 0xffffffff};
	for (unsigned i = 0; i < sizeof none / sizeof none[0]; ++i)
		assert(!f->read(none[i], back, 1) && !f->write(none[i], b, 1) && !f->erase(none[i]));
	static const uint32_t over[][2] = {{IDS_END - 1, 2}, {IDS_END - 300, 600}, {NATIVE - 1, 2}, {CORE_END - 1, 2}, {EDGE - 1, 0x1000001},
					   {EDGE, 0xffffffff}, {OURS, 0xffffffff}, {EDGE - 1, 0xffffffff}, {CORE_END - 1, 0xffffffff}};
	for (unsigned i = 0; i < sizeof over / sizeof over[0]; ++i)
		assert(!f->read(over[i][0], back, over[i][1]) && !f->write(over[i][0], b, over[i][1]));
	assert(!f->write(OURS - 1, b, 2) && !f->write(0, b, 1) && !f->erase(OURS - 1));
	assert(commands == c && !lock_depth);

	// An operation over the edge is two on the chip
	for (unsigned i = 0; i < sizeof b; ++i)
		b[i] = i * 11 + 3;
	for (unsigned head = 0; head <= 600; head += 50) {
		uint32_t from = EDGE - head;
		assert(f->erase(EDGE - 1) && f->erase(EDGE) && !chip_high);
		assert(f->write(from, b, 600) && !chip_high && f->read(from, back, 600) && !chip_high && !memcmp(b, back, 600));
		assert(!memcmp(chip + from, b, head) && !memcmp(chip + HIGH_PHYS, b + head, 600 - head));
		assert(chip[EDGE - 601] == 0xff || head == 600);
	}
	assert(f->erase(EDGE + 4095) && f->read(EDGE, back, 1) && back[0] == 0xff && !chip_high);
	static const uint32_t good[] = {OURS, IDS_END - 600, NATIVE, CORE_END - 600, 0xffff00};
	for (unsigned i = 0; i < 5; ++i) {
		uint32_t phys = on_chip(good[i]);
		assert(f->erase(good[i]) && f->erase(good[i] + 599) && f->write(good[i], b, 600) && f->read(good[i], back, 600));
		assert(!memcmp(b, back, 600) && !memcmp(chip + phys, b, 600) && !chip_high);
		assert(f->erase(good[i]) && f->erase(good[i] + 599));
	}
	assert(mark_there());
}

static void test_failures(void)
{
	const hal_flash_t *f = board.flash;
	uint8_t b[600], back[600];
	for (unsigned i = 0; i < sizeof b; ++i)
		b[i] = i * 5 + 1;
	const uint32_t from = EDGE - 100;
	assert(f->erase(EDGE - 1) && f->erase(EDGE));
	unsigned c = commands;
	assert(f->write(from, b, 600));
	c = commands - c;
	assert(c > 20);
	// Every command of it failing in turn, alone and with all after it
	for (unsigned n = 0; n < c; ++n)
		for (unsigned all = 0; all < 2; ++all) {
			assert(f->erase(EDGE - 1) && f->erase(EDGE));
			fault_in = n + 1;
			fault_len = all ? 1000000 : 1;
			faulty = true;
			bool ok = f->write(from, b, 600);
			assert(!lock_depth && (!all || !ok));
			if (all)	// while the chip doesn't answer nothing is written, wherever the register is
				assert(!f->write(OURS + 0x3000, b, 4) && !f->read(OURS, back, 1) && !f->erase(EDGE));
			fault_in = fault_len = 0;
			assert(ok == !memcmp(chip + EDGE - 100, b, 100) || !ok);
			assert(!ok || !memcmp(chip + HIGH_PHYS, b + 100, 500));
			assert(all || !chip_high);		// one failed command: back at 0 before the lock is given
			assert(f->read(OURS, back, 1) && !chip_high && back[0] == chip[OURS]);
			faulty = false;
		}
	// The register doesn't take: nothing written there, and nothing read
	unsigned p = programs, e = erases;
	faulty = true;
	for (unsigned stuck = 0; stuck < 3; ++stuck) {		// never moves, moves to stock's 16 to 32 MB instead, or slips there later
		bank_ignore = stuck == 0 ? 1000 : 0;
		bank_wrong = stuck == 1;
		bank_slip = stuck == 2;
		assert(!f->write(EDGE + 0x2000, b, 1));
		bank_slip = stuck == 2;
		assert(!f->erase(EDGE + 0x2000));
		bank_slip = 0;
		assert(stuck == 2 || !f->read(EDGE + 0x2000, back, 1));
		bank_ignore = 0;
		bank_wrong = false;
		assert(p == programs && e == erases && f->read(EDGE, back, 1) && !chip_high);
	}
	// It doesn't go back: nothing more anywhere until it does
	bank_hold = true;
	assert(!f->read(EDGE + 0x2000, back, 1) && chip_high == 2);
	assert(!f->read(OURS, back, 1) && !f->write(OURS + 0x3000, b, 1) && !f->erase(OURS + 0x3000) && !f->write(EDGE + 0x2000, b, 1));
	assert(p == programs && e == erases);
	bank_hold = false;
	assert(f->read(OURS, back, 1) && back[0] == chip[OURS] && !chip_high);
	// A program that never ends, over the edge: the register comes back once the chip is free
	chip_hang = true;
	assert(!f->write(EDGE + 0x2000, b, 300) && programs == p + 1 && chip_high == 2);
	assert(!f->write(OURS + 0x3000, b, 1) && programs == p + 1);
	chip_hang = false;
	chip_busy = 0;
	assert(f->read(OURS, back, 1) && back[0] == chip[OURS] && !chip_high);
	faulty = false;
	assert(f->erase(EDGE) && f->erase(EDGE - 1) && f->erase(EDGE + 0x2000));
}

// The board's flash set up in a copy of the test on the same chip, cut at its Nth command (0: not). Whether it ended
static bool start_cut(unsigned at)
{
	fflush(NULL);
	pid_t copy = fork();
	assert(copy >= 0);
	if (!copy) {
		cut_in = at;
		assert(board.flash->init());
		_exit(0);
	}
	int st;
	assert(waitpid(copy, &st, 0) == copy && WIFEXITED(st) && (WEXITSTATUS(st) == 0 || WEXITSTATUS(st) == 42));
	return WEXITSTATUS(st) == 0;
}

static void expect_line(const char *text)	// on the second Diagnostics page
{
#if CONFIG_DIAG
	char line[40];
	assert(board.diag_line(5 + HRC_DMR_DIAG_LINES, line, sizeof line) && strlen(line) <= 36);
	assert(!strncmp(line, text, strlen(text)));
#else
	(void)text;
#endif
}

static void expect_low(hrc_flash_high_t why, const char *line)
{
	const hal_flash_t *f = board.flash;
	uint32_t ms;
	uint8_t b = 0;
	assert(hrc_flash_spi0_high(&ms) == why && f->size == 16u << 20 && !chip_high && !lock_depth);
	assert(f->map->openfw_end == EDGE && f->map->native_addr == EDGE && f->map->native_size == 0x100000);
	unsigned c = commands;
	assert(!f->write(0x800000, &b, 1) && !f->erase(0x800000) && !f->write(0x1000000, &b, 1) && !f->read(0x1000000, &b, 1) &&
	       !f->write(HIGH_PHYS, &b, 1) && !f->erase(HIGH_PHYS) && commands == c);
	assert(f->erase(0x7ff000) && f->write(0x7ff000, &b, 1) && !chip[0x7ff000] && f->erase(0x7ff000));	// as before
	expect_line(line);
}

static void test_starts(void)
{
	const hal_flash_t *f = board.flash;
	uint8_t *was = malloc(HIGH_PHYS);
	assert(was);
	for (uint32_t i = 0; i < 0x500000; i += 7)
		chip[OURS + i] = (uint8_t)(i >> 8 ^ i);	// what the radio has stored before the update
	memset(chip + 0x2ffff00 + 0x100, 0x5a, 0x1000);	// and something right behind the window
	memcpy(was, chip, HIGH_PHYS);

	// The first start: read whole, the start screen meanwhile, then the marker. The second only reads the marker
	blank_high();
	splashes = feeds = 0;
	unsigned p = programs, e = erases;
	// The panel delays let idle run before the scan. The tick checks software time even if hardware was fed.
	uint32_t start = hal_millis();
	watchdog_idle(start);
	timed_scan = true;
	uint64_t r = high_read;
	assert(f->init() && high_on() && mark_there() && programs == p + 1 && erases == e && !chip_high);
	timed_scan = false;
	assert(hal_millis() - start >= 8000u && watchdog_state()->feeds == 1);
	assert(high_read - r >= 16u << 20 && splashes == 1 && feeds >= 100);
	expect_line("store 2-8 + 32-48");
	unsigned c = commands;
	r = high_read;
	assert(f->init() && high_on() && programs == p + 1 && high_read - r == 16 && commands - c < 30 && splashes == 1);
	for (uint32_t i = HIGH_PHYS; i < HIGH_PHYS_END; ++i)
		assert(chip[i] == 0xff || (i >= MARK && i < MARK + 16));

	// Cut in the check, and at every command around the marker's. Then the next start does it
	blank_high();
	splashes = 0;
	fflush(NULL);
	c = commands;
	assert(f->init() && high_on());
	c = commands - c;
	unsigned cuts = 0;
	for (unsigned n = 1; n <= c; n += n < 4 || n >= c - 24 ? 1 : n + 60000 < c - 24 ? 60000 : c - 24 - n) {
		blank_high();
		splashes = 0;
		assert(!start_cut(n));
		assert(!memcmp(was, chip, HIGH_PHYS));
		chip_high = n & 1 ? 2 : 0;	// the chip kept its power: only the radio started again
		splashes = 0;
		assert(f->init() && high_on() && mark_there() && !chip_high);
		cuts++;
	}
	assert(cuts > 24);
	// A marker cut at any of its bytes, some bits short
	for (unsigned n = 0; n < 16; ++n) {
		blank_high();
		set_mark();
		memset(chip + MARK + n, 0xff, 16 - n);
		chip[MARK + n] = (uint8_t)("RFHIGH01\0\0\0\2\0\0\0\1"[n] | 0x55);
		splashes = 0;
		if (n == 0 || n == 15 || n == 8)
			assert(f->init() && high_on() && mark_there());
	}

	// Data that isn't ours, at both ends and in between, whatever its size: left as it is, and today's map
	static const uint32_t foreign[] = {HIGH_PHYS, HIGH_PHYS + 0x812345, MARK - 1, MARK, MARK + 15, MARK + 16, HIGH_PHYS_END - 1};
	for (unsigned i = 0; i < sizeof foreign / sizeof foreign[0]; ++i) {
		blank_high();
		chip[foreign[i]] = 0x20;	// a bit clear that the marker has set, or outside it
		splashes = 0;
		p = programs;
		assert(f->init() && programs == p);
		expect_low(HRC_FLASH_HIGH_NOT_BLANK, "store 2-8, 32-48 not blank");
		assert(chip[foreign[i]] == 0x20);
	}
	// Another chip
	blank_high();
	static const uint8_t others[][3] = {{0xef, 0x40, 0x19}, {0xc8, 0x40, 0x20}, {0xef, 0x40, 0x21}, {0xef, 0x40, 0x18}};
	for (unsigned i = 0; i < 4; ++i) {
		memcpy(chip_id, others[i], 3);
		assert(f->init());
		expect_low(HRC_FLASH_HIGH_CHIP, "store 2-8, not 64M chip");
	}
	memcpy(chip_id, (uint8_t[]){0xef, 0x40, 0x20}, 3);
	// A read that fails on the way: no decision, and the next start makes it
	fault_in = 5000;
	fault_len = 1;
	faulty = true;
	splashes = 0;
	assert(f->init());
	expect_low(HRC_FLASH_HIGH_FAILED, "store 2-8, 32-48 failed");
	assert(!mark_there());
	splashes = 0;
	assert(f->init() && high_on());
	faulty = false;
	assert(!memcmp(was + 0x800000, chip + 0x800000, HIGH_PHYS - 0x800000) && !memcmp(was, chip, 0x7ff000));
	for (unsigned i = 0; i < 0x1000; ++i)
		assert(chip[HIGH_PHYS_END + i] == 0x5a);
	// What was stored before reads the same through the new map
	uint8_t b[4096];
	for (uint32_t at = OURS; at < EDGE; at += sizeof b)
		assert(f->read(at, b, sizeof b) && !memcmp(b, was + at, sizeof b));
	free(was);
}

// --- A DMR ID database across the edge ----------------------------------------------------------------------------------

enum { AREA1 = 0x250000, AREA2 = 0x2d8000, AREA1_SIZE = 0x40000, ROOM = AREA1_SIZE + (IDS_END - AREA2), EDGE_OFF = AREA1_SIZE + EDGE - AREA2 };

static void pack6(uint8_t *out, const char *t, unsigned chars)	// zeroed before
{
	for (unsigned i = 0; i < chars; ++i) {
		char c = i < strlen(t) ? t[i] : ' ';
		unsigned v = c == ' ' ? 0 : c == '.' ? 63 : c <= '9' ? 1 + c - '0' : c <= 'Z' ? 11 + c - 'A' : 37 + c - 'a';
		for (unsigned k = 0; k < 6; ++k)
			if (v >> (5 - k) & 1)
				out[(6 * i + k) / 8] |= 0x80 >> (6 * i + k) % 8;
	}
}

static void put(uint8_t *p, uint32_t v, unsigned n)
{
	while (n--) {
		*p++ = (uint8_t)v;
		v >>= 8;
	}
}

// Written through the driver, a sector at a time
static void store_db(const uint8_t *db, uint32_t size)
{
	uint32_t area2 = size > AREA1_SIZE ? size - AREA1_SIZE : 0;
	for (uint32_t off = 0; off < size; off += 4096) {
		uint32_t at = off < AREA1_SIZE ? AREA1 + off : AREA2 + off - AREA1_SIZE, n = size - off < 4096 ? size - off : 4096;
		assert(board.flash->erase(at) && board.flash->write(at, db + off, n));
	}
	assert(!memcmp(chip + AREA1, db, size < AREA1_SIZE ? size : AREA1_SIZE));
	if (area2 > EDGE - AREA2)
		assert(!memcmp(chip + AREA2, db + AREA1_SIZE, EDGE - AREA2) && !memcmp(chip + HIGH_PHYS, db + EDGE_OFF, size - EDGE_OFF));
	cp_serial++;
}

static uint64_t most_bytes;	// on the flash's bus for one lookup
static bool look(uint32_t id, char *text)
{
	uint64_t was = bus_bytes;
	bool ok = dmr_iddb_lookup(id, text, 49);
	most_bytes = bus_bytes - was > most_bytes ? bus_bytes - was : most_bytes;
	assert(!chip_high && !lock_depth);
	return ok;
}

static void test_iddb_n(void)
{
	enum { REC = 27, PER1 = (AREA1_SIZE - 12) / REC, COUNT = PER1 + (IDS_END - AREA2) / REC };
	uint8_t *db = malloc(ROOM + 4096);
	assert(db);
	memset(db, 0xff, ROOM + 4096);
	memcpy(db, "IdN\0" "001\0", 8);
	db[3] = REC + 0x4a;
	put(db + 8, COUNT, 4);
	char want[40], got[49];
	for (uint32_t i = 0; i < COUNT; ++i) {
		uint8_t *r = i < PER1 ? db + 12 + i * REC : db + AREA1_SIZE + (i - PER1) * REC;
		memset(r, 0, REC);
		put(r, 1000001 + 3 * i, 3);
		snprintf(want, sizeof want, "K%u Name %u", i, i % 977);
		pack6(r + 3, want, 32);
	}
	store_db(db, ROOM);
	assert(dmr_iddb_count() == COUNT && dmr_iddb_format() == 'N');
	uint32_t edge = PER1 + (EDGE - AREA2) / REC;	// the record that lies over the edge
	assert((EDGE - AREA2) % REC);
	const uint32_t some[] = {0, 1, PER1 - 1, PER1, edge - 1, edge, edge + 1, edge + 2, COUNT / 2, COUNT - 2, COUNT - 1};
	most_bytes = 0;
	for (unsigned i = 0; i < 2011; ++i) {
		uint32_t n = i < 11 ? some[i] : (uint64_t)COUNT * (i - 11) / 2000;
		snprintf(want, sizeof want, "K%u Name %u", n, n % 977);
		assert(look(1000001 + 3 * n, got) && !strcmp(got, want) && !look(1000002 + 3 * n, got));
	}
	assert(!look(1000000, got) && !look(16000000, got));
	printf("ID database N: %u records in %u bytes, at most %u bytes on the bus for a lookup\n", COUNT, ROOM, (unsigned)most_bytes);
	// One more record than there is room for is no database
	put(db + 8, COUNT + 1, 4);
	assert(board.flash->erase(AREA1) && board.flash->write(AREA1, db, 4096));
	cp_serial++;
	assert(!dmr_iddb_count());
	free(db);
}

static unsigned literal(uint8_t *p, const char *t)
{
	unsigned n = strlen(t), bytes = (6 * n + 7) / 8;
	*p = 0xc0 + n;
	memset(p + 1, 0, bytes);
	pack6(p + 1, t, n);
	return 1 + bytes;
}

// The index over the edge or the dictionary behind it, and the record pages from the last one down, so low IDs lie high up
static void test_iddb_c(bool index_over)
{
	enum { PAGES = ROOM / 4096, FRONT = 2 * 7 + 2 };
	uint32_t at = EDGE_OFF / 4096 - (index_over ? 2 : 9);	// the section's first page. The edge is inside the index, or right behind it
	uint8_t *db = malloc(ROOM);
	char want[60], got[49];
	assert(db);
	memset(db, 0xff, ROOM);
	uint32_t index = at * 4096, table = index + 9 * 4096, strings = table + 4096;
	uint32_t taken = at + 11, pages = 0, count = 0, id = 1000;
	static uint32_t first[PAGES], records[PAGES];
	static const char *const words[] = {"", "Joe Ann", "Colorado Springs", "Denver"};
	uint8_t *s = db + strings;
	for (unsigned i = 0; i < 4; ++i) {
		put(db + table + 3 * i, s - (db + strings), 3);
		if (i)
			s += literal(s, words[i]);
		else
			*s++ = 1, *s++ = 0;
		if (i)
			db[strings + (db[table + 3 * i] | db[table + 3 * i + 1] << 8)] -= 0xc0;	// a string's length, not a token
	}
	for (uint32_t page = PAGES - 1; page > 0; --page) {
		if (page >= at && page < taken)
			continue;
		uint8_t *from = db + page * 4096, *p = from + 2;
		unsigned n = 0;
		first[pages] = id;
		for (; p < from + 3686; ++n, id += 3) {
			uint32_t v = n ? 3 : id;
			do {
				*p++ = (v & 127) | (v > 127 ? 128 : 0);
				v >>= 7;
			} while (v);
			snprintf(want, sizeof want, "K%u", id);
			p += literal(p, want);
			*p++ = 1 + id % 3;
			*p++ = 0xc0;
		}
		put(from, n, 2);
		put(db + index + 5 * pages, first[pages], 3);
		put(db + index + 5 * pages + 3, page, 2);
		records[pages++] = n;
		count += n;
	}
	assert(5 * pages <= 9 * 4096 && id < 0xffffff);
	memcpy(db, "IdC\0\1\60", 6);
	put(db + 6, 1, 2);
	put(db + 8, count, 4);
	put(db + 12, PAGES * 4096, 4);
	put(db + 16, index, 4);
	put(db + 20, pages, 2);
	put(db + 22, 4, 2);
	put(db + 24, table, 4);
	put(db + 28, strings, 4);
	store_db(db, PAGES * 4096);
	assert(dmr_iddb_count() == count && dmr_iddb_format() == 'C');
	most_bytes = 0;
	for (uint32_t k = 0; k < pages; k += k < 30 || k > pages - 30 ? 1 : 13)
		for (unsigned i = 0; i < 3; ++i) {
			uint32_t who = first[k] + 3 * (i == 0 ? 0 : i == 1 ? records[k] / 2 : records[k] - 1);
			snprintf(want, sizeof want, "K%u %s", who, words[1 + who % 3]);
			assert(look(who, got) && !strcmp(got, want) && !look(who + 1, got));
		}
	assert(!look(999, got) && !look(id, got));
	printf("ID database C: %u records in %u bytes, at most %u bytes on the bus for a lookup\n", count, PAGES * 4096, (unsigned)most_bytes);
	put(db + 12, PAGES * 4096 + 4096, 4);
	assert(board.flash->erase(AREA1) && board.flash->write(AREA1, db, 4096));
	cp_serial++;
	assert(!dmr_iddb_count());
	free(db);
}

// --- The fast codeplug protocol over the larger area ----------------------------------------------------------------------

#if CONFIG_CPS_FAST
static size_t cps(uint8_t op, const uint8_t *arg, unsigned len, uint8_t *out)
{
	uint8_t req[64] = {op};
	memcpy(req + 1, arg, len);
	size_t n = cps_fast_cmd(req, 1 + len, out, 1100, 0);
	assert(!chip_high && !lock_depth);
	return n;
}

static void test_cps(void)
{
	enum { END = IDS_END - OURS };
	uint8_t out[1100], a[16], zero[4096] = {0};
	assert(storage_init());
	assert(cps(CPSF_OP_INFO, NULL, 0, out) == 27 && !out[0]);
	assert((out[13] | out[14] << 8 | out[15] << 16) == 0x20000);
	assert((out[17] | out[18] << 8 | out[19] << 16 | (uint32_t)out[20] << 24) == END);
	const struct {
		uint32_t at;
		bool ok;
	} blocks[] = {{EDGE - OURS - 4096, true}, {EDGE - OURS, true}, {0x1000000, true}, {END - 4096, true},
		      {END, false}, {END + 4096, false}, {CORE_END - OURS, false}, {HIGH_PHYS - OURS, false}, {0xfffff000, false}};
	assert(cps(CPSF_OP_BEGIN, (uint8_t[]){CPSF_MODE_DIRECT}, 1, out) == 3 && !out[0]);
	for (unsigned i = 0; i < sizeof blocks / sizeof blocks[0]; ++i) {
		uint32_t at = blocks[i].at, phys = on_chip(at + OURS);
		put(a, at, 4);
		a[4] = 1;
		assert(!cps(CPSF_OP_SUMS, a, 5, out) == false && !out[0] == blocks[i].ok);
		if (blocks[i].ok)
			memcpy(chip + phys, zero, 4096);
		a[4] = CPSF_FMT_BLANK;
		put(a + 5, 0, 2);
		memset(out, 0xff, 1);
		uint8_t ff[4096];
		memset(ff, 0xff, sizeof ff);
		put(a + 7, storage_crc32(0, ff, sizeof ff), 4);
		cps(CPSF_OP_BLOCK, a, 11, out);
		assert(!out[0] == blocks[i].ok);
		if (blocks[i].ok) {
			assert(cps(CPSF_OP_END, NULL, 0, out) == 1 && !out[0] && !memcmp(chip + phys, ff, 4096));
			put(a + 4, 0, 2);
			assert(cps(CPSF_OP_READ, a, 6, out) == 15 && !out[0] && out[5] == CPSF_FMT_BLANK);
		}
	}
	assert(cps(CPSF_OP_COMMIT, NULL, 0, out) == 1 && !out[0] && mark_there());
}
#endif

// A sector over the edge rewritten through the journal, cut at every command, then finished by the next start
static void test_journal(void)
{
	static uint8_t old[4096], new[4096];
	memset(old, 0x11, sizeof old);
	memset(new, 0x22, sizeof new);
	assert(storage_init());
	assert(storage_sector_write(EDGE, old));
	for (unsigned n = 1;; n += 7) {
		assert(storage_sector_write(EDGE, old) && !memcmp(chip + HIGH_PHYS, old, 4096));
		fflush(NULL);
		pid_t copy = fork();
		assert(copy >= 0);
		if (!copy) {
			cut_in = n;
			assert(storage_sector_write(EDGE, new));
			_exit(0);
		}
		int st;
		assert(waitpid(copy, &st, 0) == copy && WIFEXITED(st));
		assert(board.flash->init() && high_on() && storage_init());
		assert(!memcmp(chip + HIGH_PHYS, old, 4096) || !memcmp(chip + HIGH_PHYS, new, 4096));
		if (!WEXITSTATUS(st))
			break;
		assert(WEXITSTATUS(st) == 42);
	}
	assert(!memcmp(chip + HIGH_PHYS, new, 4096));
}

static void test_high(void)
{
	fflush(NULL);
	pid_t copy = fork();
	assert(copy >= 0);
	if (!copy) {
		// Shared with this copy's own copies, which are cut and leave the chip behind
		uint8_t *own = mmap(NULL, CHIP_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
		assert(own != MAP_FAILED);
		memset(own + OURS, 0xff, OURS_END - OURS);
		memset(own + 0x800000, 0x00, HIGH_PHYS - 0x800000);	// stock's, and nothing may change it
		chip = own;
		test_starts();
		test_edges();
		test_failures();
		memset(chip + OURS, 0xff, OURS_END - OURS);
		test_iddb_n();
		test_iddb_c(true);
		test_iddb_c(false);
		test_journal();
#if CONFIG_CPS_FAST
		test_cps();
#endif
		for (uint32_t i = 0x800000; i < HIGH_PHYS; ++i)
			assert(!chip[i]);
		puts("Data flash: high window's map, edges, failures, starts, cuts, and an ID database of each format over the edge");
		fflush(NULL);
		_exit(0);
	}
	int st;
	assert(waitpid(copy, &st, 0) == copy && WIFEXITED(st) && !WEXITSTATUS(st));
}
