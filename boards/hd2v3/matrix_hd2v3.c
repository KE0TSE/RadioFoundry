// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#include <stddef.h>
#include "front_panel.h"
#include "keymatrix.h"

// hardware-hd2v3.md section 3: PTC7-10 are LCD DB0-3 / columns, PTC11-14
// are DB4-7 / rows. Measured active-low map in section 7.9.
#define SENSE (0xFu << 7)
#define DRIVE (0xFu << 11)
#define MUX_LINES (0xFFu << 9)

static const uint8_t positions_map[16] = {
	0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
};
static const keymatrix_t matrix = { .rows = 4, .cols = 4, .map = positions_map };

const char *hd2_key_name(uint16_t mask)
{
	static const char *const names[16] = {
		"1", "2", "3", "*", "4", "5", "6", "0",
		"7", "8", "9", "#", "MENU", "UP", "DOWN", "EXIT"
	};
	if (!mask)
		return "KEYS";
	if (mask & (mask - 1u))
		return "MULT";
	unsigned i = 0;
	while (mask >>= 1)
		i++;
	return names[i];
}

bool hd2_matrix(const hd2_scan_t *idle, const hd2_scan_t rows[4],
		uint16_t *positions)
{
	if (!positions)
		return false;
	*positions = 0;
	if (!idle || !rows ||
	    (idle->mux & MUX_LINES) != MUX_LINES || (idle->direction & SENSE) ||
	    (idle->levels & DRIVE) != DRIVE)
		return false;
	uint8_t seen = 0, low[4] = {0};
	for (unsigned i = 0; i < 4; i++) {
		const hd2_scan_t *s = &rows[i];
		if ((s->mux & MUX_LINES) != MUX_LINES || (s->direction & SENSE))
			return false;
		uint32_t active = ~s->levels & DRIVE;
		if (!active || (active & (active - 1)) || !(s->direction & active))
			return false;
		unsigned r = 0;
		while ((1u << (11 + r)) != active)
			r++;
		if (seen & (1u << r))
			return false;
		seen |= 1u << r;
		low[r] = (uint8_t)((~s->levels & SENSE) >> 7);
	}
	*positions = (uint16_t)keymatrix_decode(&matrix, (uint8_t)((~idle->levels & SENSE) >> 7), low);
	return true;
}
