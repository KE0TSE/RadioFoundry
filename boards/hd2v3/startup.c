// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#include "startup.h"
#include "board.h"
#include "ui/font.h"

_Static_assert(sizeof(hd2_startup_t) <= 10304, "HD2 startup workspace exceeds budget");

// Each text color has three coverage levels for the shared anti-aliased fonts.
enum { NAVY, WHITE, ORANGE = 4, CYAN = 7, LINE = 10 };
static const uint16_t palette[16] = {
	0x0863, 0x52AC, 0xAD76, 0xFFFF, 0x59A4, 0xB2A5, 0xFC06,
	0x0A8B, 0x1514, 0x37FF, 0x2228
};

static void pixel(hd2_startup_t *s, unsigned x, unsigned y, unsigned color)
{
	if (x >= HD2_WIDTH || y >= HD2_HEIGHT)
		return;
	uint8_t *p = &s->frame[(y * HD2_WIDTH + x) / 2];
	*p = x & 1 ? (*p & 0xF0) | color : (*p & 15) | (color << 4);
}

static void label(hd2_startup_t *s, unsigned x, unsigned y, const font_t *font,
		  unsigned color, const char *text)
{
	unsigned stride = (font->w * font->bpp + 7) / 8;
	for (; *text; text++, x += font->w) {
		int top, rows;
		const uint8_t *g = font_glyph(font, *text, &top, &rows);
		if (!g)
			continue;
		for (int r = 0; r < rows; r++, g += stride) {
			for (unsigned c = 0; c < font->w; c++) {
				unsigned bit = c * font->bpp;
				unsigned v = (g[bit / 8] >> (8 - font->bpp - bit % 8)) &
					     ((1u << font->bpp) - 1);
				if (v)
					pixel(s, x+c, y+top+r, color + (font->bpp == 1 ? 2 : v-1));
			}
		}
	}
}

static void decimal3(char *out, unsigned value)
{
	for (int k = 2; k >= 0; --k) {
		out[k] = '0' + value % 10;
		value /= 10;
	}
}

static void draw(hd2_startup_t *s)
{
	for (unsigned i = 0; i < sizeof s->frame; i++)
		s->frame[i] = NAVY;
	const font_t *small = &font_6x12;
	label(s, 8, 5, small, CYAN, "HD2");
	const char *hex = "0123456789ABCDEF";
	char id[] = "RF ----";
	if (s->rf_id_ok)
		for (unsigned i = 0; i < 4; i++)
			id[6-i] = hex[(s->rf_id >> (4*i)) & 15];
	label(s, 50, 5, small, WHITE, s->rf_id_read && !s->rf_id_ok ? "RF FAIL" : id);
	label(s, 116, 5, small, ORANGE, "TX OFF");
	for (unsigned i = 8; i < 152; i++) {
		pixel(s, i, 21, LINE);
		pixel(s, i, 104, LINE);
	}
	if (s->rx_failed) {
		label(s, 38, 40, &font_12x24, ORANGE, "RX FAIL");
	} else if (s->listening) {
		unsigned i = s->channel;
		char freq[] = "WX1 162.400";
		char level[] = "SIG ---  NOISE ---";
		freq[2] += i;
		decimal3(freq + 8, 400 + 25 * i);
		if (s->valid & (1u << i)) {
			decimal3(level + 4, s->signal[i]);
			decimal3(level + 15, s->noise[i]);
		}
		label(s, 14, 26, &font_12x24, WHITE, freq);
		label(s, 26, 55, small, CYAN, level);
		label(s, 23, 70, small, s->sound_on ? WHITE : ORANGE,
		      s->sound_on ? "SOUND ON" : "SOUND OFF");
		label(s, 89, 70, small, s->squelch_open ? WHITE : CYAN,
		      s->squelch_open ? "SQL OPEN" : "SQL SHUT");
	} else {
		// Symmetric radio waveform.
		static const uint8_t heights[] = {1, 3, 6, 3, 1, 4, 9, 15, 7, 3, 1};
		for (int i = -10; i <= 10; i++) {
			int h = heights[10 - (i < 0 ? -i : i)];
			for (int y = 42-h; y <= 42+h; y++)
				for (int x = 79+i*5; x <= 80+i*5; x++)
					pixel(s, x, y, i < -4 || i > 4 ? CYAN+2 : ORANGE+2);
		}
		label(s, 20, 61, &font_12x24, WHITE, "MM");
		label(s, 56, 61, &font_12x24, ORANGE, "COMTECH");
	}
	char status[] = "-------- -.-- V";
	if (s->inputs.ptt) {
		status[0] = 'P';
		status[1] = status[2] = 'T';
	}
	if (s->inputs.upper)
		status[4] = 'U';
	if (s->lower_seen)
		status[5] = 'L';
	if (s->inputs.top)
		status[7] = 'T';
	unsigned mv = s->battery_mv;
	if (mv) {
		status[9] = '0' + mv / 1000;
		status[11] = '0' + mv / 100 % 10;
		status[12] = '0' + mv / 10 % 10;
	}
	label(s, 35, 86, small, CYAN, status);
	char bits[] = "0000";
	for (unsigned i = 0; i < 4; i++)
		bits[3-i] = hex[(s->keys >> (4*i)) & 15];
	label(s, 8, 110, small, WHITE, hd2_key_name(s->keys));
	label(s, 38, 110, small, CYAN, bits);
	const quad_dec_t *q = &s->inputs.encoder;
	char clicks[] = "+000";
	int32_t delta = q->detents;
	if (delta < 0)
		clicks[0] = '-';
	unsigned count = (delta < 0 ? 0u - (unsigned)delta : (unsigned)delta) % 1000u;
	for (int i = 2; i >= 0; i--) {
		clicks[i+1] = '0' + count % 10u;
		count /= 10u;
	}
	label(s, 76, 110, small, WHITE, "DIAL");
	label(s, 103, 110, small, CYAN, clicks);
	label(s, 130, 110, small, CYAN, q->illegal ? "ERR" :
	      q->last_step > 0 ? "AB+" : q->last_step < 0 ? "AB-" : "---");
	hd2_display.flush_indexed(s->frame, palette, 0, HD2_HEIGHT);
}

static hd2_startup_t *owner;

void hd2_stop(hd2_startup_t *s)
{
	board_rf_safe();
	hd2_display.set_backlight(0);
	hd2_bind_panel(NULL, NULL);
	if (owner)
		owner->active = owner->speaker_open = false;
	owner = NULL;
	if (s)
		s->active = s->speaker_open = false;
}

bool hd2_start(hd2_startup_t *s, const st7735_t *candidate, void (*light)(uint8_t))
{
	hd2_stop(s);
	if (!s || !hd2_bind_panel(candidate, light))
		return false;
	s->inputs = (hd2_inputs_t){0};
	s->keys = 0;
	s->battery_mv = 0;
	s->rf_id_read = s->rf_id_ok = false;
	s->valid = s->channel = 0;
	s->listening = s->rx_failed = false;
	s->sound_on = s->squelch_open = false;
	s->lower_seen = false;
	light(0);
	hd2_display.init();
	draw(s);
	hd2_display.set_backlight(35);
	owner = s;
	s->active = true;
	return true;
}

bool hd2_observe(hd2_startup_t *s, const hd2_sample_t *sample,
		 const hd2_scan_t *idle, const hd2_scan_t rows[4])
{
	if (!s || owner != s || !s->active || !sample || !idle || !rows ||
	    !hd2_matrix(idle, rows, &s->keys) || !hd2_track(&s->inputs, sample)) {
		hd2_stop(s);
		return false;
	}
	draw(s);
	return true;
}
