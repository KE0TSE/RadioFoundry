// SPDX-License-Identifier: MIT
// Copyright (c) 2026 N2UGS
// Copyright (c) 2026 Joseph Bay (KE0TSE) (the MM ComTech changes)
// Original: N2UGS firmware, https://github.com/einsteine77/n2ugs-cps
// The APRS map's street map (docs/spec/aprs-map.md 6): format "N2MP" in the data flash, written by the Codeplug
// Editor's Map tab. Read through a callback, a few dozen bytes at a time: the map is never in RAM.
#ifndef APRS_MAP_H
#define APRS_MAP_H

#include <stdint.h>
#include <stdbool.h>

#define APRS_MAP_HEADER		256u
#define APRS_MAP_MAX		0x200000u	// 2 MiB
#define APRS_MAP_LEVELS		3u

// Line classes (the CPS's aprsmap.js CLS)
enum { APRS_MAP_MOTORWAY, APRS_MAP_TRUNK, APRS_MAP_PRIMARY, APRS_MAP_SECONDARY, APRS_MAP_TERTIARY, APRS_MAP_STREET,
	APRS_MAP_MINOR, APRS_MAP_RAIL, APRS_MAP_RIVER, APRS_MAP_STREAM, APRS_MAP_WATER, APRS_MAP_PARK, APRS_MAP_CLASSES };

// Reads len bytes at the map's offset off: false when it can't
typedef bool (*aprs_map_read_fn)(uint32_t off, void *buf, uint32_t len);

typedef struct {
	uint16_t cell;		// meters
	uint8_t shift;		// unit: 1 << shift meters
	uint16_t nx, ny;
	uint32_t index, data;	// offsets in the map
} aprs_map_level_t;

typedef struct {
	uint32_t size, crc;
	char name[24];
	int32_t lat0, lon0;	// the south-west corner, degrees x 1e7
	uint32_t kx, ky;	// meters per 1e-7 degree of longitude, latitude, x 2^32
	uint32_t width, height;	// meters
	uint8_t levels;
	aprs_map_level_t lv[APRS_MAP_LEVELS];
} aprs_map_t;

// The header read and checked for sense (not the checksum): false when there is no map, or not one this reads
bool aprs_map_open(aprs_map_t *m, aprs_map_read_fn rd);

// The checksum, a part at a time: call with *off = 0 and *crc = 0 first. Returns 0-99 (percent done), 100 when the
// map is whole, -1 when it isn't (or can't be read). budget: bytes read in this call
int aprs_map_check(const aprs_map_t *m, aprs_map_read_fn rd, uint32_t *off, uint32_t *crc, uint32_t budget);

// A position (degrees x 1e7) in the map's meters east and north of its south-west corner
void aprs_map_xy(const aprs_map_t *m, int32_t lat, int32_t lon, int32_t *x, int32_t *y);
// The other way
void aprs_map_latlon(const aprs_map_t *m, int32_t x, int32_t y, int32_t *lat, int32_t *lon);

// Every segment of level k's lines in the cells that meet the rectangle (meters, x0 < x1, y0 < y1): seg(ctx, class,
// its two ends in meters). Lines are kept whole in each cell they cross, so a segment may lie partly outside. False
// when the map can't be read or is malformed there (drawing stops)
typedef void (*aprs_map_seg_fn)(void *ctx, uint8_t cls, int32_t ax, int32_t ay, int32_t bx, int32_t by);
bool aprs_map_walk(const aprs_map_t *m, aprs_map_read_fn rd, uint8_t k, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
		   aprs_map_seg_fn seg, void *ctx);

#endif
