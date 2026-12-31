// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// The tactical themes (docs/spec/ui.md 8.1): sets of colors, four of them with camouflage, drawn as cut-corner
// panels. Included by ui_screens.c. The idea is from Capsule+ by W5ADH; the drawing, the layouts and the colors here
// are our own. The same colors as the DM-32UV's (KE0TSE/radioworks), with panels for a 160x128 display

// Contrast (tests/host/fieldThemeTest.c): the ink, soft, accent, call and warning colors on the panel and on the
// camouflage in it, and the background color as text on the accent, call and transmit bars
//   bg, panel, bar, line, accent, ink, soft, rx, tx, warn, camouflage on the screen (2), in a panel (2), camouflage?
#define F(r, g, b) RGB565(r, g, b)
static const ui_field_t field_themes[UI_FIELD_COUNT - 1] = {
	[UI_FIELD_NIGHT_VISION - 1] = { F(0, 10, 3), F(3, 26, 9), F(8, 46, 17), F(30, 100, 44), F(120, 255, 120),
		F(214, 255, 210), F(96, 190, 104), F(236, 255, 120), F(255, 150, 110), F(255, 220, 90),
		F(0, 18, 6), F(0, 18, 6), 0, 0, false },
	[UI_FIELD_RED_LIGHT - 1] = { F(8, 0, 0), F(30, 4, 4), F(54, 8, 8), F(124, 24, 20), F(255, 104, 88),
		F(255, 206, 196), F(214, 104, 92), F(255, 196, 84), F(255, 240, 236), F(255, 150, 64),
		F(18, 2, 2), F(18, 2, 2), 0, 0, false },
	[UI_FIELD_OLIVE - 1] = { F(24, 30, 14), F(42, 50, 24), F(64, 74, 38), F(116, 126, 76), F(226, 206, 140),
		F(246, 242, 222), F(196, 194, 152), F(166, 255, 132), F(255, 160, 132), F(255, 196, 92),
		F(30, 37, 17), F(30, 37, 17), 0, 0, false },
	[UI_FIELD_COYOTE - 1] = { F(20, 15, 10), F(46, 36, 25), F(72, 57, 40), F(134, 110, 80), F(232, 192, 134),
		F(250, 240, 222), F(204, 182, 150), F(150, 240, 150), F(255, 158, 130), F(255, 190, 80),
		F(28, 21, 14), F(28, 21, 14), 0, 0, false },
	[UI_FIELD_WOODLAND - 1] = { F(32, 40, 20), F(26, 32, 16), F(58, 66, 34), F(122, 124, 80), F(255, 186, 92),
		F(248, 244, 226), F(198, 194, 158), F(168, 255, 136), F(255, 160, 132), F(255, 214, 96),
		F(88, 90, 50), F(74, 50, 28), F(38, 42, 20), F(46, 32, 18), true },
	[UI_FIELD_DESERT - 1] = { F(214, 190, 144), F(226, 206, 164), F(196, 168, 118), F(120, 94, 58), F(108, 34, 2),
		F(28, 18, 6), F(76, 56, 28), F(10, 74, 28), F(124, 4, 8), F(104, 48, 0),
		F(182, 146, 98), F(232, 216, 180), F(214, 192, 148), F(234, 217, 180), true },
	[UI_FIELD_ARCTIC - 1] = { F(214, 222, 228), F(234, 239, 243), F(188, 200, 210), F(96, 112, 126), F(16, 76, 132),
		F(10, 18, 28), F(58, 72, 86), F(0, 90, 44), F(156, 6, 18), F(134, 66, 0),
		F(156, 170, 182), F(244, 247, 249), F(220, 227, 233), F(245, 248, 250), true },
	[UI_FIELD_BLACKOUT - 1] = { F(12, 13, 15), F(20, 22, 25), F(44, 48, 53), F(98, 104, 112), F(120, 200, 255),
		F(244, 247, 250), F(170, 178, 186), F(110, 240, 160), F(255, 128, 124), F(255, 196, 84),
		F(36, 39, 43), F(58, 62, 68), F(25, 28, 31), F(31, 34, 38), true },
#if UI_BLACKOUT_LIME
	// Blackout camouflage with #39FF14 lettering. Use dark fills behind labels, including the TX and RX headers.
	[UI_FIELD_BLACKOUT_LIME - 1] = { F(12, 13, 15), F(20, 22, 25), F(44, 48, 53), F(98, 104, 112), F(48, 86, 38),
		F(57, 255, 20), F(57, 255, 20), F(0, 88, 56), F(144, 32, 32), F(112, 68, 0),
		F(36, 39, 43), F(58, 62, 68), F(25, 28, 31), F(31, 34, 38), true },
#endif
	// Easy read: the strongest contrast there is, one highlight color, no pattern
	[UI_FIELD_EASY_DARK - 1] = { F(0, 0, 0), F(0, 0, 0), F(48, 48, 48), F(170, 170, 170), F(255, 224, 0),
		F(255, 255, 255), F(232, 232, 232), F(96, 255, 128), F(255, 140, 136), F(255, 176, 48),
		F(0, 0, 0), F(0, 0, 0), 0, 0, false, true },
	[UI_FIELD_EASY_LIGHT - 1] = { F(255, 255, 255), F(255, 255, 255), F(214, 214, 214), F(104, 104, 104), F(0, 40, 144),
		F(0, 0, 0), F(32, 32, 32), F(0, 80, 24), F(152, 0, 0), F(112, 48, 0),
		F(255, 255, 255), F(255, 255, 255), 0, 0, false, true },
	[UI_FIELD_EASY_YELLOW - 1] = { F(0, 0, 0), F(0, 0, 0), F(56, 48, 0), F(176, 152, 0), F(255, 255, 255),
		F(255, 232, 0), F(255, 232, 0), F(96, 255, 128), F(255, 140, 136), F(255, 176, 48),
		F(0, 0, 0), F(0, 0, 0), 0, 0, false, true },
};
#undef F

const ui_field_t *ui_field;

void ui_field_set(uint8_t theme)
{
	if (!CONFIG_UI_COLOR || gfx_bpp() == 1 || gfx_width() < 150 || gfx_height() < 119 || theme >= UI_FIELD_COUNT)
		theme = UI_FIELD_OFF;
	ui_field = theme == UI_FIELD_OFF ? NULL : &field_themes[theme - 1];
#if UI_BLACKOUT_LIME
	gfx_set_text_ink(theme == UI_FIELD_BLACKOUT_LIME ? ui_field->ink : 0);
#endif
	ui_theme_set(ui_theme_get());
}

// Every color of the theme gets its place in a 16-color screen's palette before the text's soft edges can take it
void ui_field_colors(ui_colors_t *c)
{
	const ui_field_t *t = ui_field;
	c->bg = c->focus_fg = c->pill_fg = c->pill_dark_fg = c->strip_warn = t->bg;
	c->fg = c->idle_fg = t->ink;
	c->dim = t->soft;
	c->line = t->line;
	c->idle = c->hint_bg = t->bar;
	c->tx = t->tx;
	c->rx = t->rx;
	c->warn = t->warn;
	c->focus = c->chnum = c->strip_bg = c->priv = t->accent;
}

static unsigned field_hash(int x, int y)
{
	uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
	h = (h ^ (h >> 13)) * 1274126177u;
	return (h >> 16) & 0xFFu;
}

// Which of the three camouflage colors a block of the screen has: clumps from a coarse grid, their edges from a fine one
static int field_tone(int x, int y)
{
	unsigned v = field_hash((x + (y & 1)) / 4, y / 3) * 5u + field_hash(x / 2 + 91, y + 17) * 3u;	// 0..2040
	return v < 700u ? 1 : v > 1360u ? 2 : 0;
}

#define FIELD_BLOCK_W	6
#define FIELD_BLOCK_H	4

// The camouflage over a rectangle filled with its base color: blocks fixed to the screen, so panels and the screen
// behind them share one pattern
static void field_camo(int x, int y, int w, int h, color_t one, color_t two)
{
	int x1 = x + w, y1 = y + h;
	for (int by = y / FIELD_BLOCK_H; by * FIELD_BLOCK_H < y1; by++) {
		int top = by * FIELD_BLOCK_H, end = top + FIELD_BLOCK_H;
		if (top < y)
			top = y;
		if (end > y1)
			end = y1;
		int start = x / FIELD_BLOCK_W, tone = field_tone(start, by);
		for (int bx = start + 1;; bx++) {
			bool last = bx * FIELD_BLOCK_W >= x1;
			int next = last ? -1 : field_tone(bx, by);
			if (next == tone)
				continue;
			int l = start * FIELD_BLOCK_W, r = last ? x1 : bx * FIELD_BLOCK_W;
			if (l < x)
				l = x;
			if (tone != 0)
				gfx_fill(l, top, r - l, end - top, tone == 1 ? one : two);
			if (last)
				break;
			start = bx;
			tone = next;
		}
	}
}

static void ui_field_backdrop(int y)
{
	const ui_field_t *t = ui_field;
	if (t->easy) {
		gfx_fill(0, y, gfx_width(), gfx_height() - y, t->bg);
		return;
	}
	if (t->camo) {
		field_camo(0, y, gfx_width(), gfx_height() - y, t->camo1, t->camo2);
		return;
	}
	// Plain themes: a fine grid, as on a plotting board
	for (int gy = y; gy < gfx_height(); gy += 12)
		gfx_hline(0, gy, gfx_width(), t->camo1);
	for (int gx = 6; gx < gfx_width(); gx += 12)
		gfx_vline(gx, y, gfx_height() - y, t->camo1);
}

// A cut-corner shape: the top right and bottom left corners cut by cut pixels, the other two by a third of it, with a
// line n pixels wide round it
static void field_shape(int x, int y, int w, int h, int cut, int n, color_t edge, color_t fill)
{
	int small = cut / 3;
	for (int i = 0; i < h; i++) {
		int up = i, down = h - 1 - i;
		int l = up < small ? small - up : 0, r = up < cut ? cut - up : 0;
		if (down < cut && cut - down > l)
			l = cut - down;
		if (down < small && small - down > r)
			r = small - down;
		if (up < n || down < n) {
			gfx_hline(x + l, y + i, w - l - r, edge);
			continue;
		}
		int in = l + r ? n + 1 : n;
		gfx_hline(x + l, y + i, in, edge);
		gfx_hline(x + l + in, y + i, w - l - r - 2 * in, fill);
		gfx_hline(x + w - r - in, y + i, in, edge);
	}
}

// A panel with the camouflage quietly in it. active: the one in use, a line twice as wide and a bracket in its corner
void ui_field_panel(int x, int y, int w, int h, int cut, color_t edge, bool active)
{
	const ui_field_t *t = ui_field;
	int n = active ? 2 : 1;
	field_shape(x, y, w, h, cut, n, edge, t->panel);
	if (t->camo) {
		field_camo(x + n, y + cut, w - 2 * n, h - 2 * cut, t->panel1, t->panel2);
		if (h > 4 * cut) {	// the cut ends keep clear of their corners
			field_camo(x + cut + n, y + n, w - 2 * cut - 2 * n, cut - n, t->panel1, t->panel2);
			field_camo(x + cut + n, y + h - cut, w - 2 * cut - 2 * n, cut - n, t->panel1, t->panel2);
		}
	}
	if (active)
		gfx_fill(x + cut / 3 + 3, y + 3, 9, 1, edge);
}
