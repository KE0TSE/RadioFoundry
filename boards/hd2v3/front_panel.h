// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#ifndef HD2_FRONT_PANEL_H
#define HD2_FRONT_PANEL_H

#include "hal_display.h"
#include "st7735.h"

enum { HD2_WIDTH = 160, HD2_HEIGHT = 128 };

// No default bus. Bind only before initialization, with exclusive access.
// The caller owns pin sharing, bus timing and reset. An invalid binding disarms the display.
bool hd2_bind_panel(const st7735_t *candidate, void (*backlight)(uint8_t percent));
extern const hal_display_t hd2_display;

// Raw position mask is retained even when multiple positions are active.
const char *hd2_key_name(uint16_t mask);

// Offline port C samples from one scan, in any row order. Require GPIO mode on
// all eight shared lines. No live scanning or key actions.
typedef struct {
	uint32_t mux, direction, levels;
} hd2_scan_t;

bool hd2_matrix(const hd2_scan_t *idle, const hd2_scan_t rows[4],
		uint16_t *positions);

#endif
