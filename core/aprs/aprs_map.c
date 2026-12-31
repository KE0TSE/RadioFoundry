// SPDX-License-Identifier: MIT
// Copyright (c) 2026 N2UGS
// Copyright (c) 2026 Joseph Bay (KE0TSE) (the MM ComTech changes)
// Original: N2UGS firmware, https://github.com/einsteine77/n2ugs-cps
// The APRS Map's street map reader (aprs_map.h, docs/spec/aprs-map.md)
#include "aprs_map.h"
#include <string.h>

#define MAGIC	0x504D324Eu	// "N2MP"
#define VERSION	1u

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

bool aprs_map_open(aprs_map_t *m, aprs_map_read_fn rd)
{
	uint8_t h[112];
	memset(m, 0, sizeof *m);
	if (!rd(0, h, sizeof h) || le32(h) != MAGIC || h[4] != VERSION || le16(h + 6) != APRS_MAP_HEADER)
		return false;
	m->size = le32(h + 8);
	m->crc = le32(h + 12);
	memcpy(m->name, h + 16, sizeof m->name);
	m->name[sizeof m->name - 1] = 0;
	m->lat0 = (int32_t)le32(h + 40);
	m->lon0 = (int32_t)le32(h + 44);
	m->kx = le32(h + 48);
	m->ky = le32(h + 52);
	m->width = le32(h + 56);
	m->height = le32(h + 60);
	m->levels = h[5];
	if (m->size < APRS_MAP_HEADER || m->size > APRS_MAP_MAX || m->levels == 0 || m->levels > APRS_MAP_LEVELS ||
	    m->kx == 0 || m->ky == 0 || m->width == 0 || m->height == 0 || m->width > 1000000u || m->height > 1000000u)
		return false;
	for (uint8_t k = 0; k < m->levels; k++) {
		const uint8_t *p = h + 64 + k * 16;
		aprs_map_level_t *L = &m->lv[k];
		L->cell = le16(p);
		L->shift = p[2];
		L->nx = le16(p + 4);
		L->ny = le16(p + 6);
		L->index = le32(p + 8);
		L->data = le32(p + 12);
		uint32_t cells = (uint32_t)L->nx * L->ny;
		if (L->cell < 64 || L->shift > 8 || cells == 0 || cells > 0x40000u || L->index < APRS_MAP_HEADER ||
		    L->index + (cells + 1u) * 4u > m->size || L->data < L->index + (cells + 1u) * 4u || L->data > m->size)
			return false;
	}
	return true;
}

int aprs_map_check(const aprs_map_t *m, aprs_map_read_fn rd, uint32_t *off, uint32_t *crc, uint32_t budget)
{
	uint8_t buf[64];
	uint32_t c = *off == 0 ? 0xFFFFFFFFu : *crc;
	uint32_t o = *off == 0 ? APRS_MAP_HEADER : *off;
	while (o < m->size && budget > 0) {
		uint32_t n = m->size - o < sizeof buf ? m->size - o : sizeof buf;
		if (!rd(o, buf, n))
			return -1;
		for (uint32_t i = 0; i < n; i++) {
			c ^= buf[i];
			for (int b = 0; b < 8; b++)
				c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));	// bitwise: no table in flash
		}
		o += n;
		budget = budget > n ? budget - n : 0;
	}
	*off = o;
	*crc = c;
	if (o < m->size)
		return (int)((uint64_t)(o - APRS_MAP_HEADER) * 100u / (m->size - APRS_MAP_HEADER + 1u));
	return (c ^ 0xFFFFFFFFu) == m->crc ? 100 : -1;
}

void aprs_map_xy(const aprs_map_t *m, int32_t lat, int32_t lon, int32_t *x, int32_t *y)
{
	// the difference in 64 bits: half way around the world is past 32
	*x = (int32_t)((((int64_t)lon - m->lon0) * (int64_t)m->kx) >> 32);
	*y = (int32_t)((((int64_t)lat - m->lat0) * (int64_t)m->ky) >> 32);
}

void aprs_map_latlon(const aprs_map_t *m, int32_t x, int32_t y, int32_t *lat, int32_t *lon)
{
	*lon = m->lon0 + (int32_t)(((int64_t)x << 32) / m->kx);
	*lat = m->lat0 + (int32_t)(((int64_t)y << 32) / m->ky);
}

// A cell's bytes, read 64 at a time
typedef struct {
	aprs_map_read_fn rd;
	uint32_t at, end;
	uint8_t buf[64];
	uint8_t n, i;
	bool bad;
} stream_t;

static uint8_t get8(stream_t *s)
{
	if (s->i >= s->n) {
		uint32_t left = s->end - s->at;
		if (left == 0) {
			s->bad = true;
			return 0;
		}
		s->n = (uint8_t)(left < sizeof s->buf ? left : sizeof s->buf);
		if (!s->rd(s->at, s->buf, s->n)) {
			s->bad = true;
			s->n = 0;
			return 0;
		}
		s->at += s->n;
		s->i = 0;
	}
	return s->buf[s->i++];
}

static int16_t get16(stream_t *s)
{
	uint8_t lo = get8(s);
	return (int16_t)(lo | get8(s) << 8);
}

static bool more(const stream_t *s) { return s->i < s->n || s->at < s->end; }

bool aprs_map_walk(const aprs_map_t *m, aprs_map_read_fn rd, uint8_t k, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
		   aprs_map_seg_fn seg, void *ctx)
{
	if (k >= m->levels)
		return false;
	const aprs_map_level_t *L = &m->lv[k];
	if (x1 < 0 || y1 < 0)
		return true;	// all of it west or south of the map
	int32_t cx0 = x0 / L->cell, cy0 = y0 / L->cell, cx1 = x1 / L->cell, cy1 = y1 / L->cell;
	if (cx0 < 0) cx0 = 0;
	if (cy0 < 0) cy0 = 0;
	if (cx1 >= L->nx) cx1 = L->nx - 1;
	if (cy1 >= L->ny) cy1 = L->ny - 1;
	int32_t unit = 1 << L->shift;
	static stream_t s;	// static: the UI task's stack is tight (stack check)
	for (int32_t cy = cy0; cy <= cy1; cy++) {
		for (int32_t cx = cx0; cx <= cx1; cx++) {
			uint8_t ix[8];
			uint32_t c = (uint32_t)cy * L->nx + (uint32_t)cx;
			if (!rd(L->index + c * 4u, ix, sizeof ix))
				return false;
			uint32_t a = L->data + le32(ix), b = L->data + le32(ix + 4);
			if (b < a || b > m->size)
				return false;
			memset(&s, 0, sizeof s);
			s.rd = rd;
			s.at = a;
			s.end = b;
			int32_t ox = cx * L->cell, oy = cy * L->cell;
			while (more(&s)) {
				uint8_t cls = get8(&s), n = get8(&s);
				int32_t x = get16(&s), y = get16(&s);
				for (uint8_t p = 1; p < n && !s.bad; p++) {
					int32_t nx2, ny2;
					uint8_t d = get8(&s);
					if (d == 0x80) {
						nx2 = x + get16(&s);
						ny2 = y + get16(&s);
					} else {
						nx2 = x + (int8_t)d;
						ny2 = y + (int8_t)get8(&s);
					}
					seg(ctx, cls, ox + x * unit, oy + y * unit, ox + nx2 * unit, oy + ny2 * unit);
					x = nx2;
					y = ny2;
				}
				if (s.bad || n < 2)
					return false;
			}
		}
	}
	return true;
}
