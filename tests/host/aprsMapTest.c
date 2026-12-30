// SPDX-License-Identifier: MIT
// Copyright (c) 2026 MM ComTech
// The street map reader (core/aprs/aprs_map.c, docs/spec/aprs-map.md 6) on a map made by the Codeplug Editor's builder
// (site/static/js/codeplug/aprsmap.js on the fork's main branch): tests/data/street_map_town.n2map, a town at 33.7 N 84.1 W
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aprs/aprs_map.h"

static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("%s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static uint8_t data[0x20000];
static uint32_t len, reads;
static bool rd(uint32_t off, void *buf, uint32_t n)
{
	reads++;
	if (off > len || n > len - off)
		return false;
	memcpy(buf, data + off, n);
	return true;
}

static uint32_t segs[APRS_MAP_CLASSES + 1], far_off;
static int32_t bx0, by0, bx1, by1;
static void seg(void *ctx, uint8_t cls, int32_t ax, int32_t ay, int32_t bx, int32_t by)
{
	(void)ctx;
	segs[cls < APRS_MAP_CLASSES ? cls : APRS_MAP_CLASSES]++;
	// no farther out than the cells that meet the rectangle, plus the segment that leaves one
	if (ax < bx0 - 32768 || ax > bx1 + 32768 || ay < by0 - 32768 || ay > by1 + 32768 || abs(ax - bx) > 32768 || abs(ay - by) > 32768)
		far_off++;
}
static bool walk(const aprs_map_t *m, uint8_t k, int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
	memset(segs, 0, sizeof segs);
	bx0 = x0; by0 = y0; bx1 = x1; by1 = y1;
	return aprs_map_walk(m, rd, k, x0, y0, x1, y1, seg, NULL);
}
static uint32_t total(void)
{
	uint32_t n = 0;
	for (unsigned i = 0; i <= APRS_MAP_CLASSES; i++)
		n += segs[i];
	return n;
}
static int check_all(const aprs_map_t *m, uint32_t budget)
{
	uint32_t off = 0, crc = 0;
	int p, last = 0;
	while ((p = aprs_map_check(m, rd, &off, &crc, budget)) >= 0 && p < 100) {
		CHECK(p >= last);
		last = p;
	}
	return p;
}

int main(void)
{
	FILE *f = fopen("../data/street_map_town.n2map", "rb");
	if (f == NULL)
		return 1;
	len = (uint32_t)fread(data, 1, sizeof data, f);
	fclose(f);
	aprs_map_t m;
	CHECK(aprs_map_open(&m, rd) && m.size == len && !strcmp(m.name, "Test Town") && m.levels == 3);
	CHECK(check_all(&m, 8192) == 100 && check_all(&m, 100) == 100);
	int32_t x, y, la, lo;
	aprs_map_xy(&m, 337000000, -841000000, &x, &y);	// its middle
	CHECK(abs(x - 30000) < 40 && abs(y - 30000) < 40);
	aprs_map_latlon(&m, x, y, &la, &lo);
	CHECK(abs(la - 337000000) < 200 && abs(lo + 841000000) < 200);
	aprs_map_xy(&m, -450000000, 1700000000, &x, &y);	// the other side of the world: far out, and on the right side
	CHECK(x > 20000000 && y < -8000000);
	CHECK(walk(&m, 2, x - 500, y - 500, x + 500, y + 500) && total() == 0);
	CHECK(walk(&m, 2, -900, -900, -100, -100) && total() == 0);
	CHECK(walk(&m, 2, 29000, 29000, 31000, 31000) && segs[APRS_MAP_STREET] > 20 && segs[APRS_MAP_PRIMARY] > 0 && far_off == 0);
	CHECK(walk(&m, 1, 0, 0, 60000, 60000) && segs[APRS_MAP_STREET] == 0 && segs[APRS_MAP_RAIL] > 0 && segs[APRS_MAP_MOTORWAY] > 0);
	CHECK(walk(&m, 0, 0, 0, 60000, 60000) && segs[APRS_MAP_SECONDARY] == 0 && segs[APRS_MAP_RIVER] > 0 && far_off == 0);
	CHECK(!walk(&m, 3, 0, 0, 1, 1));
	// Any one byte changed: refused, or its checksum fails; nothing reads past the map
	for (uint32_t i = 0; i < 112; i++) {
		data[i] ^= 0x5A;
		aprs_map_t b;
		if (aprs_map_open(&b, rd))
			(void)walk(&b, 0, 0, 0, 60000, 60000);
		data[i] ^= 0x5A;
	}
	srand(1);
	for (int i = 0; i < 300; i++) {
		uint32_t at = APRS_MAP_HEADER + (uint32_t)rand() % (len - APRS_MAP_HEADER);
		uint8_t was = data[at];
		data[at] ^= (uint8_t)(1 + rand() % 255);
		CHECK(check_all(&m, 8192) == -1);
		(void)walk(&m, (uint8_t)(i % 3), 0, 0, 60000, 60000);	// ends, whatever the bytes say
		data[at] = was;
	}
	memset(data, 0xFF, sizeof data);
	CHECK(!aprs_map_open(&m, rd));
	len = 0;
	CHECK(!aprs_map_open(&m, rd));
	printf("# aprsMapTest: %d checks, %s\n", checks, failed ? "FAILED" : "PASSED");
	return failed != 0;
}
