// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// Candidate ST7735-class panel only. No bus is bound on hardware. The HD2 V3 draft
// gives the visible dimensions but not the panel type, origin, rotation or color order.
#include <stddef.h>
#include "front_panel.h"

static st7735_bus_t bus;
static void (*light)(uint8_t);
static bool ready;
static st7735_t panel;

bool hd2_bind_panel(const st7735_t *candidate, void (*backlight)(uint8_t))
{
	ready = false;
	light = NULL;
	if (!candidate || candidate->type > 3 || candidate->width != HD2_WIDTH ||
	    candidate->height != HD2_HEIGHT || candidate->col_offset > UINT16_MAX - HD2_WIDTH ||
	    candidate->row_offset > UINT16_MAX - HD2_HEIGHT)
		return false;
	const st7735_bus_t *b = candidate->bus;
	if (!b || !b->begin || !b->end || !b->cmd || !b->data || !b->pixels ||
	    !b->reset || !b->delay_ms || !backlight)
		return false;
	bus = *b;
	panel = *candidate;
	panel.bus = &bus;
	light = backlight;
	return true;
}

static void init(void)
{
	if (!light || ready)
		return;
	st7735_init(&panel);
	ready = true;
}

static void flush(const void *fb, const uint16_t *palette, uint16_t first, uint16_t end)
{
	if (ready && fb && palette)
		st7735_write_rows_indexed(&panel, fb, palette, first, end);
}

static void backlight(uint8_t percent)
{
	if (ready)
		light(percent > 100 ? 100 : percent);
}

const hal_display_t hd2_display = {
	.width = HD2_WIDTH,
	.height = HD2_HEIGHT,
	.bpp = 4,
	.init = init,
	.flush_indexed = flush,
	.set_backlight = backlight,
};
