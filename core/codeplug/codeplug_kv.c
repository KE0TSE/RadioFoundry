// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The codeplug settings area (docs/spec/codeplug-settings.md). Reads walk the flash a few bytes at a time (no sector
// in RAM, and nothing of the area kept between calls); a write applies a batch of sets and removes to the sector in
// the storage's shared buffer and rewrites it through the journal in one step, so a power cut leaves the old area or
// the new one. The area can go on in a continuation sector (docs/spec/codeplug-settings.md 2.4): its keys come after
// the area's, and a batch that doesn't fit in the area puts the keys that don't into it
#include <string.h>
#include "codeplug.h"
#include "codeplug_kv.h"
#include "board.h"
#include "storage/storage.h"

#define ENTRY_HDR	4u	// key, length

static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }

// None while the open-firmware area holds another firmware's codeplug (codeplug_foreign): that is shown as no
// codeplug, so its bytes at 0xE000 aren't read as our keys nor written over before the user has answered
static bool area_addr(uint32_t *addr)
{
	const hal_flash_map_t *m = storage_map();
	if (m == NULL || codeplug_foreign() || board.flash->size == 0 || m->openfw_eeprom + CODEPLUG_KV_ADDR + STORAGE_SECTOR > board.flash->size) {
		return false;
	}
	*addr = m->openfw_eeprom + CODEPLUG_KV_ADDR;
	return true;
}

// The continuation's sector, linked or not
static bool cont_addr(uint32_t *addr)
{
	const hal_flash_map_t *m = storage_map();
	if (!area_addr(addr) || m->openfw_eeprom + CODEPLUG_KV_CONT + STORAGE_SECTOR > board.flash->size) {
		return false;
	}
	*addr = m->openfw_eeprom + CODEPLUG_KV_CONT;
	return true;
}

// The header's state; on CODEPLUG_KV_VALID the header length, data length and CRC it names (the entries unchecked)
static codeplug_kv_state_t header(const uint8_t h[CODEPLUG_KV_HDR], uint16_t *hdr, uint16_t *len, uint32_t *crc)
{
	if (get32(h) != CODEPLUG_KV_MAGIC) {
		for (unsigned i = 0; i < CODEPLUG_KV_HDR; i++) {
			if (h[i] != 0xFF) {
				return CODEPLUG_KV_BAD;
			}
		}
		return CODEPLUG_KV_EMPTY;
	}
	if (h[4] != CODEPLUG_KV_VERSION) {
		// No version 0 was ever written: a damaged byte, not a later firmware's area that must be left alone
		return h[4] > CODEPLUG_KV_VERSION ? CODEPLUG_KV_NEWER : CODEPLUG_KV_BAD;
	}
	*hdr = h[5];
	*len = get16(&h[6]);
	*crc = get32(&h[8]);
	return *hdr >= CODEPLUG_KV_HDR && (uint32_t)*hdr + *len <= STORAGE_SECTOR ? CODEPLUG_KV_VALID : CODEPLUG_KV_BAD;
}

// Every entry inside the data: true when the walk ends exactly at its end; *count entries
static bool walk_ok(const uint8_t *data, uint16_t len, uint16_t *count)
{
	uint32_t at = 0;
	*count = 0;
	while (at < len) {
		if (len - at < ENTRY_HDR || get16(&data[at + 2]) > len - at - ENTRY_HDR) {
			return false;
		}
		at += ENTRY_HDR + get16(&data[at + 2]);
		(*count)++;
	}
	return true;
}

// A sector at a in flash, checked (magic, version, bounds, CRC, every entry inside the data). On CODEPLUG_KV_VALID:
// where the data starts, its length and its CRC, and in *link the header's continuation address. Under storage_lock
static codeplug_kv_state_t check_at(uint32_t a, uint32_t *data, uint16_t *len, uint16_t *count, uint32_t *crc,
				    uint32_t *link)
{
	uint8_t b[CODEPLUG_KV_HDR];	// small chunks: no RAM of its own, little stack (the debug link's view runs deep)
	uint16_t hdr;
	*count = 0;
	if (!board.flash->read(a, b, CODEPLUG_KV_HDR)) {
		return CODEPLUG_KV_EMPTY;
	}
	codeplug_kv_state_t s = header(b, &hdr, len, crc);
	if (s != CODEPLUG_KV_VALID) {
		return s;
	}
	*link = get32(&b[CODEPLUG_KV_LINK]);
	*data = a + hdr;
	uint32_t c = 0, at = 0, entry = 0;
	while (at < *len) {
		uint32_t n = *len - at < sizeof(b) ? *len - at : sizeof(b);
		if (!board.flash->read(*data + at, b, n)) {
			return CODEPLUG_KV_BAD;
		}
		c = storage_crc32(c, b, n);
		at += n;
	}
	if (c != *crc) {
		return CODEPLUG_KV_BAD;
	}
	while (entry < *len) {	// the entries' framing, a header at a time
		if (*len - entry < ENTRY_HDR || !board.flash->read(*data + entry, b, ENTRY_HDR) ||
		    get16(&b[2]) > *len - entry - ENTRY_HDR) {
			return CODEPLUG_KV_BAD;
		}
		entry += ENTRY_HDR + get16(&b[2]);
		(*count)++;
	}
	return CODEPLUG_KV_VALID;
}

// The area (sec 0) or its continuation (sec 1) in flash, checked. The continuation counts only while the area is valid
// and names it; it is CODEPLUG_KV_EMPTY otherwise. Under storage_lock
static codeplug_kv_state_t check_flash(uint8_t sec, uint32_t *data, uint16_t *len, uint16_t *count, uint32_t *crc)
{
	uint32_t a, link = 0, d0, c0;
	uint16_t l0, n0;
	*count = 0;
	if (!area_addr(&a)) {
		return CODEPLUG_KV_EMPTY;
	}
	if (sec == 0) {
		return check_at(a, data, len, count, crc, &link);
	}
	if (check_at(a, &d0, &l0, &n0, &c0, &link) != CODEPLUG_KV_VALID || link != CODEPLUG_KV_CONT || !cont_addr(&a)) {
		return CODEPLUG_KV_EMPTY;
	}
	return check_at(a, data, len, count, crc, &link);
}

codeplug_kv_state_t codeplug_kv_check(const uint8_t *sector)
{
	uint16_t hdr, len, count;
	uint32_t crc;
	codeplug_kv_state_t s = header(sector, &hdr, &len, &crc);
	if (s != CODEPLUG_KV_VALID) {
		return s;
	}
	return storage_crc32(0, &sector[hdr], len) == crc && walk_ok(&sector[hdr], len, &count) ? CODEPLUG_KV_VALID :
												 CODEPLUG_KV_BAD;
}

void codeplug_kv_begin(codeplug_kv_cursor_t *c, uint16_t lo, uint16_t hi)
{
	memset(c, 0, sizeof(*c));
	c->lo = lo != 0 ? lo : 1u;		// 0x0000 and 0xFFFF are no keys
	c->hi = hi != 0xFFFFu ? hi : 0xFFFEu;
	c->first = CODEPLUG_KV_NONE;
	c->done = c->lo > c->hi;
}

// The sector's address for a walk: the area or the continuation
static bool sec_addr(uint8_t sec, uint32_t *a)
{
	return sec == 0 ? area_addr(a) : cont_addr(a);
}

// Where sector sec's data starts: both sectors checked whole at the first call, their headers compared at each later
// one (a rewrite gives a new CRC or length), so a walk never reads entries at offsets of an area that is gone. Under
// storage_lock
// Sector i's header as the walk checked it (its own frame: off the deep path through check_at)
static __attribute__((noinline)) bool same_header(const codeplug_kv_cursor_t *c, uint8_t i)
{
	uint8_t h[CODEPLUG_KV_HDR];
	uint32_t a, crc;
	uint16_t len, hdr;
	return sec_addr(i, &a) && board.flash->read(a, h, sizeof(h)) && header(h, &hdr, &len, &crc) == CODEPLUG_KV_VALID &&
	       hdr == c->hdr[i] && len == c->len[i] && crc == c->crc[i];
}

// The sectors as the last full check found them (check_at reads every byte of the data and every entry's header: about
// 290 flash reads on a 2 KB area). A later walk that finds the same headers, with the same codeplug_kv_serial, takes
// that check instead of making it again: a rewrite gives a new length or CRC in the header, and the writers bump the
// serial. Without this every value read (each channel's tag, at every scan step) checked the whole area again, which
// kept the DM-32UV's radio task busy for seconds scanning a zone of tagged channels (KE0TSE, Dec 2026). Under
// storage_lock, as every walk
static struct {
	bool ok;
	uint8_t serial, secs;		// codeplug_kv_serial() then; sectors checked: 1, or 2 with the continuation
	uint8_t head[2][CODEPLUG_KV_HDR];
	uint8_t hdr[2];
	uint16_t len[2];
	uint32_t crc[2];
} kv_checked;

static __attribute__((noinline)) bool checked_before(codeplug_kv_cursor_t *c)
{
	uint8_t h[CODEPLUG_KV_HDR];
	uint32_t a;
	if (!kv_checked.ok || kv_checked.serial != codeplug_kv_serial()) {
		return false;
	}
	for (uint8_t i = 0; i < kv_checked.secs; i++) {
		if (!sec_addr(i, &a) || !board.flash->read(a, h, sizeof(h)) || memcmp(h, kv_checked.head[i], sizeof(h)) != 0) {
			return false;
		}
		c->hdr[i] = kv_checked.hdr[i];
		c->len[i] = kv_checked.len[i];
		c->crc[i] = kv_checked.crc[i];
	}
	if (kv_checked.secs == 1) {
		c->hdr[1] = 0;	// no continuation
	}
	return true;
}

static __attribute__((noinline)) void remember_check(const codeplug_kv_cursor_t *c)
{
	uint32_t a;
	kv_checked.ok = false;
	kv_checked.secs = c->hdr[1] != 0 ? 2u : 1u;
	for (uint8_t i = 0; i < kv_checked.secs; i++) {
		if (!sec_addr(i, &a) || !board.flash->read(a, kv_checked.head[i], CODEPLUG_KV_HDR)) {
			return;
		}
		kv_checked.hdr[i] = c->hdr[i];
		kv_checked.len[i] = c->len[i];
		kv_checked.crc[i] = c->crc[i];
	}
	kv_checked.serial = codeplug_kv_serial();
	kv_checked.ok = true;
}

static bool walk_data(codeplug_kv_cursor_t *c, uint8_t sec, uint32_t *data)
{
	uint32_t a, crc, link = 0;
	uint16_t len, hdr;
	if (c->hdr[0] == 0 && checked_before(c)) {
		// as checked before: the headers are as they were (below)
	} else if (c->hdr[0] == 0) {
		// check_at straight, not through check_flash: a frame less on the deepest stacks (the UI's home screen)
		for (uint8_t i = 0; i < 2; i++) {
			if (!sec_addr(i, &a) || (i == 1 && link != CODEPLUG_KV_CONT) ||
			    check_at(a, data, &len, &hdr, &crc, &link) != CODEPLUG_KV_VALID) {
				if (i == 0) {
					return false;
				}
				c->hdr[1] = 0;	// no continuation
				break;
			}
			c->crc[i] = crc;
			c->len[i] = len;
			c->hdr[i] = (uint8_t)(*data - a);
		}
		remember_check(c);
	} else {
		for (uint8_t i = 0; i <= sec; i++) {
			if (!same_header(c, i)) {
				return false;
			}
		}
	}
	if ((sec == 1 && c->hdr[1] == 0) || !sec_addr(sec, &a)) {
		return false;
	}
	*data = a + c->hdr[sec];
	return true;
}

// Whether an entry from offset from up to the one at end has key k (a walk's duplicate check, in flash)
static bool seen_flash(uint32_t data, uint32_t from, uint32_t end, uint16_t k)
{
	uint8_t e[ENTRY_HDR];
	for (uint32_t at = from; at < end; at += ENTRY_HDR + get16(&e[2])) {
		if (!board.flash->read(data + at, e, ENTRY_HDR) || get16(e) == k) {
			return true;	// a read that fails: skip the entry rather than give a value that may not count
		}
	}
	return false;
}

// The walk's next entry in range, its value from skip bytes on: the entry's length from there (at most max bytes
// copied to buf), -1 at the end. The area's entries, then the continuation's: one there whose key the area has, or an
// entry before it in the continuation, is skipped (spec 2.4)
static int kv_next_at(codeplug_kv_cursor_t *c, uint16_t *key, void *buf, uint16_t max, uint16_t skip)
{
	uint32_t data, data0 = 0;
	int found = -1;
	storage_lock();
	bool ok = !c->done && walk_data(c, c->sec, &data);
	if (ok && c->sec == 1) {
		ok = walk_data(c, 0, &data0);
	}
	while (ok && found < 0) {
		uint8_t e[ENTRY_HDR];
		if (c->at >= c->len[c->sec]) {
			if (c->sec != 0 || c->hdr[1] == 0) {
				break;
			}
			data0 = data;
			c->sec = 1;
			c->at = 0;
			c->first = CODEPLUG_KV_NONE;
			if (!walk_data(c, 1, &data)) {
				break;
			}
			continue;
		}
		if (!board.flash->read(data + c->at, e, ENTRY_HDR)) {
			break;
		}
		uint16_t k = get16(e), n = get16(&e[2]);
		uint32_t at = c->at;
		c->at = (uint16_t)(at + ENTRY_HDR + n);
		if (k < c->lo || k > c->hi) {
			continue;
		}
		if (c->first == CODEPLUG_KV_NONE) {
			c->first = (uint16_t)at;
		} else if (seen_flash(data, c->first, at, k)) {
			continue;	// a later entry of a key: no reader takes it (docs/spec/codeplug-settings.md 4)
		}
		if (c->sec == 0) {
			c->any0 = 1;
		} else if (c->any0 && seen_flash(data0, 0, c->len[0], k)) {
			continue;	// the area's entry counts
		}
		uint16_t from = skip < n ? skip : n, left = (uint16_t)(n - from);
		if (max != 0 && left != 0 && !board.flash->read(data + at + ENTRY_HDR + from, buf, left < max ? left : max)) {
			break;
		}
		*key = k;
		found = left;
	}
	c->done = found < 0;
	storage_unlock();
	return found;
}

int codeplug_kv_next(codeplug_kv_cursor_t *c, uint16_t *key, void *buf, uint16_t max)
{
	return kv_next_at(c, key, buf, max, 0);
}

static uint8_t kv_serial;	// codeplug_kv_serial(): one byte, only compared for a change

uint8_t codeplug_kv_serial(void)
{
	return (uint8_t)(kv_serial + codeplug_serial());	// both only go up: the sum moves when either does
}

int codeplug_kv_get(uint16_t key, void *buf, uint16_t max)
{
	codeplug_kv_cursor_t c;
	uint16_t k;
	codeplug_kv_begin(&c, key, key);
	return codeplug_kv_next(&c, &k, buf, max);
}

// W2WFP (docs/spec/w2wfp.md 18.2): a long value read in pieces, for a scan list the radio walks a chunk at a time
// instead of holding whole. The same check of the area per call as codeplug_kv_get
int codeplug_kv_get_at(uint16_t key, uint16_t offset, void *buf, uint16_t max)
{
	codeplug_kv_cursor_t c;
	uint16_t k;
	codeplug_kv_begin(&c, key, key);
	return kv_next_at(&c, &k, buf, max, offset);
}

bool codeplug_kv_get_id(uint16_t key, uint32_t *id)
{
	uint8_t v[CODEPLUG_KV_SCALAR];
	return codeplug_kv_id(v, codeplug_kv_get(key, v, sizeof(v)), id);
}

codeplug_kv_state_t codeplug_kv_info(uint16_t *length, uint16_t *entries)
{
	uint32_t data, crc;
	uint16_t len = 0, count = 0, len1 = 0, count1 = 0;
	storage_lock();
	codeplug_kv_state_t s = check_flash(0, &data, &len, &count, &crc);
	if (s == CODEPLUG_KV_VALID && check_flash(1, &data, &len1, &count1, &crc) == CODEPLUG_KV_VALID) {
		len = (uint16_t)(len + len1);	// the continuation's too
		count = (uint16_t)(count + count1);
	}
	storage_unlock();
	*length = s == CODEPLUG_KV_VALID ? len : 0;
	*entries = s == CODEPLUG_KV_VALID ? count : 0;
	return s;
}

bool codeplug_kv_keep(uint32_t addr, const uint8_t *sector)
{
	uint32_t a, c, data, crc, link;
	uint16_t len, count;
	if (!area_addr(&a)) {
		return false;	// a foreign codeplug's bytes: written as they come
	}
	if (addr == a) {
		storage_lock();
		codeplug_kv_state_t s = check_flash(0, &data, &len, &count, &crc);
		storage_unlock();
		return s == CODEPLUG_KV_NEWER || (s == CODEPLUG_KV_VALID && codeplug_kv_check(sector) != CODEPLUG_KV_VALID);
	}
	if (cont_addr(&c) && addr == c) {
		// The continuation, linked or not: a newer one stays, and a valid one isn't replaced by bytes that are no
		// area (an erased sector is: a file whose area needs none clears it)
		storage_lock();
		codeplug_kv_state_t s = check_at(c, &data, &len, &count, &crc, &link);
		storage_unlock();
		return s == CODEPLUG_KV_NEWER || (s == CODEPLUG_KV_VALID && codeplug_kv_check(sector) == CODEPLUG_KV_BAD);
	}
	return false;	// another sector
}

bool codeplug_kv_commit(uint32_t addr, const uint8_t *sector)
{
	return codeplug_kv_keep(addr, sector) || storage_sector_write(addr, sector);
}

// Whether an entry before the one at end has key k
static bool seen(const uint8_t *d, uint32_t end, uint16_t k)
{
	for (uint32_t at = 0; at < end; at += ENTRY_HDR + get16(&d[at + 2])) {
		if (get16(&d[at]) == k) {
			return true;
		}
	}
	return false;
}

// Take out the entry at at, which ends at next: the entries after it close the gap
static uint32_t cut(uint8_t *d, uint32_t len, uint32_t at, uint32_t next)
{
	memmove(&d[at], &d[next], len - next);
	return len - (next - at);
}

// One op on the entries d[0..*len): a set replaces the key's first entry in place or appends one (with
// CODEPLUG_KV_HEAD only its first bytes, the stored value's later ones kept), a remove takes out every entry of the
// key. *changed when a byte changed. False if a set doesn't fit in room
static bool apply(uint8_t *d, uint16_t *len, uint32_t room, const codeplug_kv_op_t *o, bool *changed)
{
	uint32_t l = *len, at = 0;
	codeplug_kv_op_t set = *o;
	const codeplug_kv_op_t *op = &set;
	bool head = set.len != CODEPLUG_KV_REMOVE && (set.len & CODEPLUG_KV_HEAD) != 0;
	if (head) {
		set.len &= (uint16_t)~CODEPLUG_KV_HEAD;
	}
	while (at < l && get16(&d[at]) != op->key) {
		at += ENTRY_HDR + get16(&d[at + 2]);
	}
	if (op->len == CODEPLUG_KV_REMOVE) {
		while (at < l) {
			uint32_t next = at + ENTRY_HDR + get16(&d[at + 2]);
			if (get16(&d[at]) == op->key) {
				l = cut(d, l, at, next);
				*changed = true;
			} else {
				at = next;
			}
		}
	} else if (at < l) {
		uint16_t n = get16(&d[at + 2]);
		uint32_t next = at + ENTRY_HDR + n;
		if (head && n > op->len) {	// the fields this writer knows; the later ones stay
			if (op->len != 0 && memcmp(&d[at + ENTRY_HDR], op->value, op->len) != 0) {
				memcpy(&d[at + ENTRY_HDR], op->value, op->len);
				*changed = true;
			}
		} else if (n != op->len || (n != 0 && memcmp(&d[at + ENTRY_HDR], op->value, n) != 0)) {
			if (l - n + op->len > room) {
				return false;
			}
			memmove(&d[at + ENTRY_HDR + op->len], &d[next], l - next);
			put16(&d[at + 2], op->len);
			if (op->len != 0) {
				memcpy(&d[at + ENTRY_HDR], op->value, op->len);
			}
			l = l - n + op->len;
			*changed = true;
		}
	} else {
		if (l + ENTRY_HDR + op->len > room) {
			return false;
		}
		put16(&d[l], op->key);
		put16(&d[l + 2], op->len);
		if (op->len != 0) {
			memcpy(&d[l + ENTRY_HDR], op->value, op->len);
		}
		l += ENTRY_HDR + op->len;
		*changed = true;
	}
	*len = (uint16_t)l;
	return true;
}

// Where each op of a batch goes (codeplug_kv_write): bit i of to1 set, op i's set goes to the continuation, and it is
// removed from the area. A remove goes to both
#define OPS_BITS	32u	// bytes: 256 ops, a uint8_t's count
static bool to1_has(const uint8_t *to1, uint8_t i) { return (to1[i / 8u] & (1u << (i % 8u))) != 0; }
static void to1_set(uint8_t *to1, uint8_t i) { to1[i / 8u] |= (uint8_t)(1u << (i % 8u)); }

// Apply the ops for sector sec (0 the area, 1 the continuation; to1 says which) to the sector in b; fresh: b's bytes
// don't count (a continuation not yet linked) and a new area starts. With *changed, b is the new sector: later entries
// of any key dropped (no reader sees them), the rest 0xFF, the header and CRC made. *full: an op didn't fit (its index
// in *at). False if an op doesn't fit or the sector is a newer version
static bool edit(uint8_t *b, bool fresh, uint8_t sec, const codeplug_kv_op_t *ops, uint8_t n, const uint8_t *to1,
		 bool *changed, uint8_t *at_op)
{
	uint16_t hdr = CODEPLUG_KV_HDR, len = 0;
	uint32_t crc;
	codeplug_kv_state_t s = fresh ? CODEPLUG_KV_EMPTY : codeplug_kv_check(b);
	if (s == CODEPLUG_KV_NEWER) {
		return false;	// a later firmware's area: never ours to rewrite
	}
	if (s == CODEPLUG_KV_VALID) {
		header(b, &hdr, &len, &crc);
	} else {
		memset(b, 0, CODEPLUG_KV_HDR);	// nothing in it could be read: start over
		*changed = sec == 1;		// a continuation is written to be linked, empty or not
	}
	uint8_t *d = &b[hdr];
	uint32_t room = STORAGE_SECTOR - hdr;
	for (uint8_t i = 0; i < n; i++) {
		codeplug_kv_op_t op = ops[i];
		bool here = op.len == CODEPLUG_KV_REMOVE || (to1_has(to1, i) ? sec == 1 : sec == 0);
		if (!here) {
			op.len = CODEPLUG_KV_REMOVE;	// a set that goes to the other sector: none left in this one
			op.value = NULL;
			if (sec == 1) {
				continue;	// the area's keys are left in the continuation; the area's entry counts
			}
		}
		if (!apply(d, &len, room, &op, changed)) {
			*at_op = i;
			return false;
		}
	}
	if (!*changed) {
		return true;
	}
	for (uint32_t at = 0; at < len; ) {
		uint32_t next = at + ENTRY_HDR + get16(&d[at + 2]);
		if (seen(d, at, get16(&d[at]))) {
			len = (uint16_t)cut(d, len, at, next);
		} else {
			at = next;
		}
	}
	memset(&d[len], 0xFF, room - len);	// erased, as the sector after the data
	put32(&b[0], CODEPLUG_KV_MAGIC);
	b[4] = CODEPLUG_KV_VERSION;
	b[5] = (uint8_t)hdr;
	put16(&b[6], len);
	put32(&b[8], storage_crc32(0, d, len));
	// bytes 12 up to hdr stay as found (spec 2.4: the continuation, a later version's header fields); a new area's are 0
	return true;
}

// Whether key k is in the continuation's data (in flash)
static bool in_cont(uint32_t data, uint16_t len, uint16_t k)
{
	return len != 0 && seen_flash(data, 0, len, k);
}

bool codeplug_kv_write(const codeplug_kv_op_t *ops, uint8_t n)
{
	uint32_t a, c, data1 = 0, crc;
	uint16_t len1 = 0, count;
	uint8_t to1[OPS_BITS];
	for (uint8_t i = 0; i < n; i++) {
		uint16_t len = ops[i].len != CODEPLUG_KV_REMOVE ? (uint16_t)(ops[i].len & ~CODEPLUG_KV_HEAD) : 0;
		if (ops[i].key == 0 || ops[i].key == 0xFFFFu || (len != 0 && ops[i].value == NULL)) {
			return false;
		}
	}
	if (!area_addr(&a)) {
		return false;
	}
	bool has_cont = cont_addr(&c);
	storage_lock();
	uint8_t *b = storage_buffer_acquire();
	bool linked = has_cont && check_flash(1, &data1, &len1, &count, &crc) == CODEPLUG_KV_VALID;
	// Where the sets go: a key only the continuation holds stays there; the rest to the area, and a set that doesn't
	// fit there to the continuation (tried on the area in the buffer, op by op, until the batch fits)
	memset(to1, 0, sizeof(to1));
	bool any1 = false;
	for (uint8_t i = 0; i < n; i++) {
		if (ops[i].len != CODEPLUG_KV_REMOVE && linked && in_cont(data1, len1, ops[i].key)) {
			to1_set(to1, i);
			any1 = true;
		}
	}
	bool ok = b != NULL, changed = false;
	for (unsigned tries = 0; ok && tries <= n; tries++) {
		uint8_t at_op = 0;
		changed = false;
		ok = board.flash->read(a, b, STORAGE_SECTOR);
		if (ok && edit(b, false, 0, ops, n, to1, &changed, &at_op)) {
			break;
		}
		// The op that didn't fit: to the continuation, unless there is none, the op is a remove (never grows) or it
		// already went there
		if (!ok || !has_cont || ops[at_op].len == CODEPLUG_KV_REMOVE || to1_has(to1, at_op) ||
		    codeplug_kv_check(b) == CODEPLUG_KV_NEWER) {
			ok = false;
			break;
		}
		to1_set(to1, at_op);
		any1 = true;
	}
	// The continuation first: a power cut after it leaves the area as it was (a key that moved is still the area's,
	// which counts), then the area, linked to it
	if (ok && (any1 || (linked && n != 0))) {
		bool changed1 = false;
		uint8_t at_op = 0;
		ok = board.flash->read(c, b, STORAGE_SECTOR) && edit(b, !linked, 1, ops, n, to1, &changed1, &at_op) &&
		     (!changed1 || storage_sector_write(c, b));
		if (ok && changed1) {
			changed = true;
		}
	}
	if (ok) {
		bool changed0 = false;
		uint8_t at_op = 0;
		ok = board.flash->read(a, b, STORAGE_SECTOR) && edit(b, false, 0, ops, n, to1, &changed0, &at_op);
		bool link = any1 || linked;
		if (ok && link && get32(&b[CODEPLUG_KV_LINK]) != CODEPLUG_KV_CONT) {
			if (codeplug_kv_check(b) != CODEPLUG_KV_VALID) {
				// an area with nothing in it yet: an empty one, to carry the link
				memset(b, 0, CODEPLUG_KV_HDR);
				memset(&b[CODEPLUG_KV_HDR], 0xFF, STORAGE_SECTOR - CODEPLUG_KV_HDR);
				put32(&b[0], CODEPLUG_KV_MAGIC);
				b[4] = CODEPLUG_KV_VERSION;
				b[5] = CODEPLUG_KV_HDR;
				put16(&b[6], 0);
				put32(&b[8], storage_crc32(0, &b[CODEPLUG_KV_HDR], 0));
			}
			put32(&b[CODEPLUG_KV_LINK], CODEPLUG_KV_CONT);	// not in the CRC: the entries only
			changed0 = true;
		}
		ok = ok && (!changed0 || storage_sector_write(a, b));
		changed = changed || changed0;
	}
	if (b != NULL) {
		storage_buffer_release();
	}
	if (ok && changed) {
		kv_serial++;	// the radio core takes the new values when it sees it move: no codeplug reload
	}
	storage_unlock();
	return ok;
}

bool codeplug_kv_set(uint16_t key, const void *value, uint16_t len)
{
	codeplug_kv_op_t op = { key, len, value };
	return len != CODEPLUG_KV_REMOVE && codeplug_kv_write(&op, 1);
}

bool codeplug_kv_set_u32(uint16_t key, uint32_t value)
{
	uint8_t v[4];
	put32(v, value);
	return codeplug_kv_set(key, v, sizeof(v));
}

bool codeplug_kv_remove(uint16_t key)
{
	codeplug_kv_op_t op = { key, CODEPLUG_KV_REMOVE, NULL };
	return codeplug_kv_write(&op, 1);
}
