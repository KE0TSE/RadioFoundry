// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// Modern Pro dual watch. Included by ui_screens.c inside CONFIG_DUAL_WATCH.
// Use a small fixed palette on the indexed display. Draw the background muted
// during a call instead of allocating a second frame buffer for the overlay.
// A tactical theme (ui.md 8.1) lends its own colors
// The card of one channel (docs/spec/ui.md 8.2) comes over every theme, so there it takes the theme's colors
static bool pro_themed;
#if CONFIG_FIELD_THEMES
#define PRO_COL(role, normal, themed) (ui_field != NULL ? ui_field->role : pro_themed ? ui_col.themed : normal)
#else
#define PRO_COL(role, normal, themed) (pro_themed ? ui_col.themed : normal)
#endif
// Its colors take most of the 16 entries: text without soft edges, which would come out blotched
#if CONFIG_FIELD_THEMES
#define PRO_6X12 (ui_field != NULL ? &font_6x12 : &font_aa_6x12)
#define PRO_8X16 (ui_field != NULL ? &font_8x16 : &font_aa_8x16)
#else
#define PRO_6X12 (&font_aa_6x12)
#define PRO_8X16 (&font_aa_8x16)
#endif
#define PRO_BG PRO_COL(bg, RGB565(2, 9, 22), bg)
#define PRO_PANEL PRO_COL(panel, RGB565(7, 23, 45), bg)
#define PRO_BAR PRO_COL(bar, RGB565(15, 40, 71), hint_bg)
#define PRO_LINE PRO_COL(line, RGB565(56, 83, 117), line)
#define PRO_BLUE PRO_COL(accent, RGB565(16, 155, 255), priv)
#define PRO_TEXT PRO_COL(ink, RGB565(248, 252, 255), fg)
#define PRO_SOFT PRO_COL(soft, RGB565(164, 186, 208), dim)
#define PRO_RX PRO_COL(rx, RGB565(66, 245, 161), rx)
#define PRO_TX PRO_COL(tx, RGB565(255, 106, 111), tx)

// Keep tactical patterns in the gutters, away from text and rules.
static bool pro_sharp(const ui_state_t *s)
{
#if CONFIG_FIELD_THEMES
	return s->dual.on && s->dual.pro2 && ui_field && !ui_field->easy;
#else
	return false;
#endif
}

// Single-pixel, stepped corners. Keep both vertical strokes the same
// weight even where the opposite corner is cut.
static void pro_frame(int x, int y, int w, int h, color_t edge)
{
	gfx_fill(x + 1, y + 1, w - 2, h - 2, PRO_PANEL);
	gfx_hline(x + 2, y, w - 4, edge);
	gfx_hline(x + 2, y + h - 1, w - 4, edge);
	for (int side = 0; side < 2; side++) {
		int dx = side ? w - 1 : 0;
		int inset = side ? -1 : 1;
		gfx_vline(x + dx, y + 2, h - 4, edge);
		gfx_pixel(x + dx + inset, y + 1, edge);
		gfx_pixel(x + dx + inset, y + h - 2, edge);
	}
}

static void pro_box(int x, int y, int w, int h, int r, color_t edge, color_t inside)
{
#if CONFIG_FIELD_THEMES
	if (ui_field != NULL && inside == ui_field->panel) {
		ui_field_panel(x, y, w, h, h >= 60 ? 9 : 5, edge, h >= 60 && edge != ui_field->line);
		return;
	}
#endif
	for (int i = 0; i < h; i++) {
		int n = i < h - 1 - i ? i : h - 1 - i;
		int inset = n < r ? r - n : 0;
		int width = w - 2 * inset;
		gfx_hline(x + inset, y + i, width, edge);
		if (n)
			gfx_hline(x + inset + 1, y + i, width - 2, inside);
	}
}

// Fit the complete string before resorting to the normal text shortening rule.
static void pro_text(const font_t *f, int x, int y, int w, int h, const char *s, int align, color_t c)
{
	if (w <= 0 || !s || !*s)
		return;
	const font_t *sizes[] = { ui_layout.medium, ui_layout.small, ui_layout.tiny, PRO_6X12, &font_5x8 };
	for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0] && gfx_text_width(f, s) > w; i++)
		if (sizes[i]->h <= h && sizes[i]->w < f->w)
			f = sizes[i];
	char fit[64];
	gfx_text_fit(f, s, w, fit, sizeof fit);
	int extra = w - gfx_text_width(f, fit);
	gfx_text(f, x + (align < 0 ? 0 : align ? extra : extra / 2), y + (h - f->h) / 2, fit, c);
}

static void pro_meter(int x, int y, int w, int h, int dbm, color_t c)
{
	int n = dbm < 0 ? (dbm + 130) / 6 : 0;
	for (int i = 0; i < 10; i++)
		gfx_fill(x + i * w / 10, y, w / 10 - 1, h, i < n ? c : PRO_LINE);
}

static void pro_freq(char *out, size_t len, const char *prefix, uint32_t hz)
{
	sbuf_t b;
	sb_init(&b, out, len);
	sb_str(&b, prefix);
	if (!hz) {
		sb_str(&b, "--");
		return;
	}
	sb_u32(&b, hz / 1000000u, 1);
	sb_chr(&b, '.');
	sb_u32(&b, hz / 100u % 10000u, 4);
	if (hz % 100u)
		sb_u32(&b, hz % 100u, 2);
}

// Twenty samples around the dial. No trigonometry or framebuffer allocation on the radio.
static void pro_dial(int x, int y, int radius, int percent, color_t accent)
{
	static const int8_t sine[] = {0, 31, 59, 81, 95, 100, 95, 81, 59, 31, 0, -31, -59, -81, -95, -100, -95, -81, -59, -31};
	for (int i = 0; i < 20; i++) {
		int dx = radius * sine[i] / 100, dy = radius * sine[(i + 5) % 20] / 100;
		gfx_fill(x + dx - 1, y - dy - 1, 3, 3, i * 5 < percent ? accent : PRO_LINE);
	}
}

void ui_draw_command(const radio_view_t *v, const ui_state_t *s, unsigned focus, unsigned mask, const char *grid)
{
	static const char *const names[] = {"Radio", "Scan", "Scope", "Satellite", "Logbook", "Recent", "Buddies", "GPS", "TG", "Quick"};
	int w = gfx_width(), h = gfx_height();
	bool mono = gfx_bpp() == 1, big = h >= 240 && w >= 200;
	color_t bg = mono ? 0 : PRO_BG, ink = mono ? 1 : PRO_TEXT, accent = mono ? 1 : PRO_BLUE;
	const font_t *f = big ? PRO_8X16 : &font_5x8;
	int gap = big ? 5 : 1, head = big ? 28 : 10, strip = big ? 55 : h >= 104 ? 24 : 0;
	int top = head + strip, row = (h - top) / 5, col = w / 2;
	char buf[32];
	sbuf_t b;
	gfx_clear(bg);
#if CONFIG_FIELD_THEMES
	if (ui_field != NULL)
		ui_field_backdrop(head);
#endif
	gfx_fill(0, 0, w, head, mono ? ink : PRO_BAR);
	pro_text(f, gap, 0, w - gap * 2, head, "COMMAND CENTER", 0, mono ? bg : ink);
	if (strip) {
		for (int i = 0; i < 2; i++) {
			const ui_dual_pane_t *p = &s->dual.pane[i];
			int x = col * i + gap, width = col - 2 * gap;
			bool selected = s->dual.on ? s->dual.sel == i : i == 0;
			color_t edge = mono ? ink : selected ? PRO_RX : PRO_SOFT;
			sb_init(&b, buf, sizeof buf);
			sb_str(&b, i ? "B " : "A ");
			if (s->dual.on) sb_str(&b, p->name);
			else sb_str(&b, i ? "OFF" : ui_mode_name(v->ch.mode));
			pro_text(f, x, head, width, strip / 2, buf, -1, edge);
			if (s->dual.on || !i) {
				pro_freq(buf, sizeof buf, "", s->dual.on ? p->rx_hz : v->ch.rx_hz);
				pro_text(f, x, head + strip / 2, width, strip / 2 - 1, buf, -1, ink);
			}
			gfx_hline(x, top - 1, width, edge);
		}
	}
	for (unsigned i = 0; i < 10; i++) {
		int x = (i % 2) * col + gap, y = top + (i / 2) * row + gap / 2;
		bool active = focus == i, available = (mask & (1u << i)) != 0;
		color_t fg = active ? bg : mono || available ? ink : PRO_SOFT;
		int width = col - 2 * gap, height = row - gap;
		if (mono || row < 15)
			gfx_fill(x, y, width, height, active ? accent : bg);
		else
			pro_box(x, y, width, height, big ? 5 : 2, active ? accent : PRO_LINE, active ? accent : PRO_PANEL);
		sb_init(&b, buf, sizeof buf);
		sb_chr(&b, '0' + (i + 1) % 10);
		sb_chr(&b, available ? ' ' : '-');
		sb_str(&b, i == 7 && *grid ? grid : names[i]);
		if (i == 8) {
			sb_chr(&b, ' ');
			sb_u32(&b, ui_disconnect_tg(), 1);
		}
		pro_text(f, x + 2, y, width - 4, height, buf, 0, fg);
	}
}

static void pro_strip(const radio_view_t *v, const ui_state_t *s, int h)
{
	int w = gfx_width();
	const font_t *f = h >= 18 ? PRO_8X16 : &font_5x8;
	if (s->locked || s->unread || s->no_battery || s->battery_pct <= 15 || v->state == RS_TX) {
		ui_draw_top(v, s, NULL, NULL);
		return;
	}
	gfx_fill(0, 0, w, h - 1, PRO_PANEL);
	if (pro_sharp(s))
		gfx_hline(0, h - 1, w, PRO_LINE);
	char buf[16];
	sbuf_t b;
	sb_init(&b, buf, sizeof buf);
	ui_position_t pos;
	if (s->gps >= UI_GPS_SEARCH && ui_svc_position(&pos) && pos.utc_hms != 0xffffffffu) {
		uint32_t mins = pos.utc_hms / 10000u * 60u + pos.utc_hms / 100u % 100u;
		bool utc = true;
#if CONFIG_W2_STYLES
		uint8_t opts = ui_svc_w2_style_extras();
		utc = (opts & 8u) != 0;
		if (!utc)
			mins = clock_local_minutes(pos.date, pos.utc_hms, s->w2_utc_off,
				(opts & 16u) ? CLOCK_DST_US : (opts & 32u) ? CLOCK_DST_EU : CLOCK_DST_NONE);
#endif
		sb_u32(&b, mins / 60u % 24u, 2);
		sb_chr(&b, ':');
		sb_u32(&b, mins % 60u, 2);
		if (utc)
			sb_chr(&b, 'Z');
	} else {
		sb_str(&b, "DUAL");
	}
	pro_text(f, 4, 0, 6 * f->w, h, buf, -1, PRO_TEXT);
	pro_text(f, 0, 0, w, h, s->dual.pro2 ? "MM PRO 2.0" : "MM COMTECH", 0, PRO_TEXT);
	sb_init(&b, buf, sizeof buf);
	sb_u32(&b, s->battery_pct, 1);
	sb_chr(&b, '%');
	int x = w - 3 - gfx_text_width(f, buf);
	pro_text(f, x, 0, w - x, h, buf, -1, PRO_TEXT);
	int bw = 2 * f->w, bh = f->h / 2 + 1;
	x -= bw + 4;
	gfx_icon_battery(x, (h - bh) / 2, bw, bh, s->battery_pct, PRO_TEXT, PRO_TEXT);
#if CONFIG_GPS
	if (s->gps != UI_GPS_NONE && h >= 18) {
		const gps_glyph_t *g = gps_glyph(bh);
		gps_icon(x - g->w - 3, (h - g->h) / 2, g, s->gps, PRO_TEXT);
	}
#endif
}

// A pane's row: the slot and color code (or the tone, the NAC) and the talk group
static void pro_row_text(const ui_dual_pane_t *p, char *out, size_t len)
{
	sbuf_t b;
	sb_init(&b, out, len);
	sb_str(&b, p->detail);
	if (p->target[0]) {
		if (p->detail[0])
			sb_chr(&b, ' ');
		sb_str(&b, p->target);
	}
}

static void pro_pane(const ui_state_t *s, int i, int y, int h, bool dim, bool tx)
{
	const ui_dual_pane_t *p = &s->dual.pane[i];
	int w = gfx_width();
	bool big = gfx_height() >= 280, sel = s->dual.sel == i;
	int margin = big ? 6 : 2, x = big ? 12 : 6, end = w - x;
	bool sharp = pro_sharp(s);
	bool wide = sharp && !big && w >= 220 && h >= 60;
	const font_t *f = big ? ui_layout.small : wide ? PRO_6X12 : &font_5x8;
	int row = big ? 20 : f->h;
	int title = big ? row : wide ? 18 : h >= 36 ? 12 : 8;
	const font_t *label = wide ? PRO_8X16 : !big && title == 12 ? PRO_6X12 : f;
	color_t ink = dim ? PRO_LINE : PRO_TEXT, blue = dim ? PRO_LINE : PRO_BLUE;
	color_t accent = dim ? PRO_LINE : tx ? PRO_TX : p->rx ? PRO_RX : sel ? PRO_BLUE : PRO_LINE;
	if (sharp)
		pro_frame(margin, y, w - 2 * margin, h, accent);
	else
		pro_box(margin, y, w - 2 * margin, h, big ? 6 : 3, accent, PRO_PANEL);
	int top = y + (big ? 4 : 2);
	int tag = big ? 24 : wide ? 16 : 10;
	if (sharp) {
		int span = end - x - (big ? 54 : 0);
		gfx_fill(x - 1, top, span + 2, title, PRO_BAR);
		gfx_hline(x, top + title + (big || h < 40 ? 0 : 1), span, PRO_LINE);
	}
	if (!sharp || sel)
		gfx_fill(x, top, tag, title, blue);
	pro_text(label, x, top, tag, title, i ? "B" : "A", 0, sharp && !sel ? ink : PRO_BG);
	const char *state = tx ? "TX" : p->rx ? "RX" : p->busy ? "BUSY" : sel ? "PTT" : "";
	char buf[48];
	dual_name(s, i, buf, sizeof buf);
	if (s->dual.pro2 && big) {
		int cx = end - 25, cy = y + h / 2;
		int signal = p->rx && p->rssi_dbm < 0 ? p->rssi_dbm : 0;
		pro_dial(cx, cy, 22, signal ? (signal + 130) * 100 / 60 : 0, dim ? PRO_LINE : PRO_RX);
		char db[12];
		sbuf_t meter;
		sb_init(&meter, db, sizeof db);
		if (signal) sb_i32(&meter, signal);
		else sb_str(&meter, state[0] ? state : "--");
		pro_text(PRO_6X12, cx - 18, cy - 7, 36, 14, db, 0, ink);
		pro_text(f, x + tag + 5, top, 50, row, dual_mode_word(p), -1, blue);
		pro_text(f, x + tag + 55, top, end - x - tag - 110, row, ui_power_name(p->power, p->tx_hz), 1, ink);
		pro_text(ui_layout.large, x, top + row, end - x - 54, h - 66, buf, -1, ink);
		pro_freq(buf, sizeof buf, "", p->rx_hz);
		pro_text(f, x, y + h - 42, end - x - 54, row, buf, -1, ink);
		pro_row_text(p, buf, sizeof buf);
		pro_text(f, x, y + h - row - 2, end - x, row, buf, -1, dim ? PRO_LINE : PRO_SOFT);
		return;
	}
	if (big) {
		int mx = x + tag + 6;
		gfx_fill(mx, top, 49, row, blue);
		pro_text(f, mx, top, 49, row, dual_mode_word(p), 0, PRO_BG);
		pro_text(f, mx + 56, top, end - mx - 94, row, ui_power_name(p->power, p->tx_hz), -1, ink);
		pro_text(f, end - 36, top, 36, row, state, 1, tx || p->rx ? accent : ink);
		pro_text(ui_layout.large, x, top + row, end - x, h - 66, buf, -1, ink);
	} else {
		int mode_w = wide ? 42 : 28, state_w = wide ? 32 : 22;
		pro_text(label, x + tag + 3, top, mode_w, title, dual_mode_word(p), -1, blue);
		pro_text(label, x + tag + mode_w + 4, top, end - x - tag - mode_w - state_w - 5, title, buf, -1, ink);
		pro_text(label, end - state_w, top, state_w, title, state, 1, ink);
	}
	int freq_h = big ? row : wide ? (w >= 288 ? 24 : 16) : h >= 38 ? 12 : row;
	const font_t *freq = wide ? (freq_h == 24 ? &font_12x24 : PRO_8X16) : !big && freq_h == 12 ? PRO_6X12 : f;
	int fy = big ? y + h - 42 : top + title + (h - 4 - title - freq_h - row) / 2;
	int half = (end - x) / 2;
	if (sharp)
		gfx_vline(x + half, fy + 1, freq_h - 2, PRO_LINE);
	pro_freq(buf, sizeof buf, "RX ", p->rx_hz);
	pro_text(freq, x, fy, half - 1, freq_h, buf, -1, ink);
	pro_freq(buf, sizeof buf, "TX ", p->tx_hz);
	pro_text(freq, x + half, fy, half, freq_h, buf, 1, dim ? PRO_LINE : PRO_TX);
	pro_row_text(p, buf, sizeof buf);
	int dy = y + h - row - 2, mw = big ? 78 : 40;
	if (s->dual.pro2 && !big) {
		pro_text(f, x, dy, end - x - 35, row, buf, -1, dim ? PRO_LINE : PRO_SOFT);
		if (p->rx && p->rssi_dbm < 0 && p->rssi_dbm != INT16_MIN) {
			sbuf_t b;
			sb_init(&b, buf, sizeof buf);
			sb_i32(&b, p->rssi_dbm);
			pro_text(f, end - 34, dy, 34, row, buf, 1, dim ? PRO_LINE : PRO_RX);
		} else
			pro_meter(end - 30, dy + row / 4, 30, row / 2, 0, PRO_LINE);
		return;
	}
	pro_text(f, x, dy, end - x - mw - 3, row, buf, -1, dim ? PRO_LINE : PRO_SOFT);
	pro_meter(end - mw, dy + row / 4, mw, row / 2, p->rx ? p->rssi_dbm : 0, dim ? PRO_LINE : PRO_RX);
}

static void pro_history(const ui_state_t *s, int y, int bottom, bool dim)
{
	int w = gfx_width(), left = 6;
	bool big = bottom - y >= 70;
	const font_t *f = big ? PRO_8X16 : &font_5x8;
	color_t ink = dim ? PRO_LINE : PRO_TEXT;
	if (big) {
		gfx_fill(left, y, w - 2 * left, 18, PRO_BAR);
		pro_text(f, 12, y, w - 24, 18, "LAST HEARD", -1, ink);
		y += 18;
	}
	const ui_dual_t *d = &s->dual;
	int row = (bottom - y) / 3;
	if (row < 8)
		return;
#if CONFIG_FIELD_THEMES
	if (d->calls && pro_sharp(s))
		gfx_fill(2, y, w - 4, bottom - y, PRO_PANEL);
	if (!d->calls && pro_sharp(s)) {
		int height = bottom - y;
		pro_frame(2, y, w - 4, height, PRO_LINE);
		pro_text(f, left, y, w - left * 2, height, TR(EMPTY_NO_CALLS_HEARD, "No calls heard yet"), 0, PRO_SOFT);
		return;
	}
	if (!d->calls && ui_field != NULL)
		gfx_fill(left, y, w - left * 2, row, PRO_PANEL);	// over the camouflage
#endif
	if (!d->calls)
		pro_text(f, left, y, w - left * 2, row, TR(EMPTY_NO_CALLS_HEARD, "No calls heard yet"), 0, PRO_SOFT);
	for (int i = 0; i < d->calls && i < 3; i++, y += row) {
		int tw = big ? 16 : 9;
		gfx_fill(left, y, w - left * 2, row, PRO_PANEL);
		if (row > f->h)
			gfx_hline(left, y + row - 1, w - left * 2, PRO_LINE);
		gfx_fill(left + 2, y + (row - f->h) / 2, tw, f->h, dim ? PRO_LINE : PRO_BLUE);
		pro_text(f, left + 2, y, tw, row, d->hist[i].pane ? "B" : "A", 0, PRO_BG);
		int x = left + tw + 7, end = w - left - 3;
		char age[16];
		sbuf_t b;
		sb_init(&b, age, sizeof age);
		sb_age_long(&b, s->now_ms - d->hist[i].ms);
		const char *name = d->hist[i].caller;
		int aw = gfx_text_width(f, age);
		if (gfx_text_width(f, name) + aw + 2 * f->w <= end - x) {
			pro_text(f, end - aw, y, aw, row, age, 1, dim ? PRO_LINE : PRO_SOFT);
			end -= aw + f->w;
		}
		pro_text(f, x, y, end - x, row, name, -1, ink);
	}
}

static void pro_pair(int x, int y, int width, int h, const char *label, const char *value, color_t fg)
{
	const font_t *f = h >= 16 ? PRO_8X16 : h == 12 ? PRO_6X12 : &font_5x8;
	int offset = gfx_text_width(f, label) + f->w;
	pro_text(f, x, y, offset, h, label, -1, fg);
	pro_text(f, x + offset, y, width - offset, h, value, 1, fg);
}

// The temporary volume overlay can be taller than the Modern Pro status strip.
static int pro_volume_height(const ui_state_t *s)
{
	if (s->volbar >= 0)
		return RFOUNDRY_VOLUME_B && s->volbar_b >= 0 ? gfx_height() - ui_volume_bars_y() : ui_layout.strip_h;
	return 0;
}

// The channel or the repeater isn't ours yet: nothing said now goes out
#if CONFIG_DMR
#define PRO_TX_WAITS(v) ((v)->ch.mode == RADIO_MODE_DMR && (v)->dmr.active && (v)->dmr.state == RDMR_TX_WAIT)
#else
#define PRO_TX_WAITS(v) false
#endif

// The compact panel can devote all 128 rows to the call. Other boards
// keep the inset layout. Leave temporary notifications their own space.
static bool pro_full_card(const ui_state_t *s)
{
#if defined(UI_FULL_CALLER) && UI_FULL_CALLER
	// 160x128, less the columns and the row that a bezel hides
	return gfx_width() >= 156 && gfx_width() <= 160 && gfx_height() >= 127 && gfx_height() <= 128 && gfx_bpp() != 1 &&
	       !s->toast && s->banner.kind == UI_BANNER_NONE;
#else
	return false;
#endif
}

#if CONFIG_MIC_METER
// The microphone while it is encoded (docs/spec/ui.md 8.2). FM's voice stays in the RF chip: no meter
bool ui_mic_meter_shown(const radio_view_t *v)
{
	return v->state == RS_TX && !v->tx_auto && v->ch.mode != RADIO_MODE_FM && !v->aprs_tx && !PRO_TX_WAITS(v) && !sending_data(v);
}

// Ten segments, -40 to -3 dBFS: receive color to -14, amber to -6, transmit color above
static void pro_mic(const font_t *f, int x, int y, int w, int h, color_t ink)
{
	static const uint16_t at[10] = { 328, 583, 1036, 1641, 2601, 4122, 6533, 10362, 16422, 23197 };
	uint16_t level = ui_svc_mic_level();
	int label = 3 * f->w + 4;
	pro_text(f, x, y, label, h, "MIC", -1, ink);
	for (int i = 0; i < 10; i++) {
		int left = x + label + i * (w - label) / 10;
		color_t on = i < 7 ? PRO_RX : i < 9 ? PRO_COL(warn, RGB565(255, 185, 45), warn) : PRO_TX;
		gfx_fill(left, y + h / 4, (w - label) / 10 - 1, h - h / 2, level >= at[i] ? on : PRO_LINE);
	}
}
#endif

/* Use the cached directory label. Its optional suffix can be a surname,
 * city, state or country, so wrap it without guessing the field boundaries. */
static void pro_identity(const ui_dual_t *d, const ui_dual_pane_t *p, const char *call,
			 const char *first, color_t accent, char *buf, size_t len)
{
	int w = gfx_width() - 8;	// 4 from both sides
	sbuf_t b;
	sb_init(&b, buf, len);
	sb_u32(&b, d->src, 1);
	bool numeric = !strcmp(call, buf);
	bool wrap = gfx_text_width(PRO_8X16, d->extra) > w;
	const char *person = numeric ? "DMR ID" : first && *first ? first : p->name;
	const font_t *large = &font_12x24;
	pro_text(gfx_text_width(large, call) <= w ? large : PRO_8X16, 4, 18, w, 24, call, 0, PRO_TEXT);
	pro_text(!wrap && gfx_text_width(large, person) <= w ? large : PRO_8X16,
		 4, 42, w, wrap ? 16 : 24, person, 0, accent);
	sb_init(&b, buf, len);
	if (numeric) {
		sb_str(&b, p->name);
	} else {
		sb_str(&b, "DMR ID ");
		sb_u32(&b, d->src, 1);
	}
	pro_text(PRO_8X16, 4, wrap ? 58 : 66, w, 16, buf, 0, PRO_TEXT);
	if (wrap) {
		str_copy(buf, len, d->extra);
		char *split = NULL;
		int best = 0;
		for (char *s = buf; *s; s++) {
			if (*s != ' ')
				continue;
			*s = 0;
			int left = gfx_text_width(PRO_6X12, buf);
			int right = gfx_text_width(PRO_6X12, s + 1);
			*s = ' ';
			int widest = left > right ? left : right;
			if (left && right && (!split || widest < best)) {
				best = widest;
				split = s;
			}
		}
		if (split) {
			*split++ = 0;
			pro_text(PRO_6X12, 4, 75, w, 12, buf, 0, PRO_TEXT);
			pro_text(PRO_6X12, 4, 87, w, 12, split, 0, PRO_TEXT);
		} else
			pro_text(PRO_6X12, 4, 75, w, 24, buf, 0, PRO_TEXT);
	} else
		pro_text(PRO_8X16, 4, 82, w, 18, d->extra, 0, PRO_TEXT);

	gfx_hline(4, 100, w, PRO_LINE);
	sb_init(&b, buf, len);
	if (d->dst) {
		sb_str(&b, d->group ? "TG " : "PC ");
		sb_u32(&b, d->dst, 1);
		size_t n = strlen(buf);
		if (d->group && !strncmp(p->target, buf, n) && p->target[n] == ' ' &&
		    gfx_text_width(PRO_6X12, p->target) <= 72)
			str_copy(buf, len, p->target);
	} else
		sb_str(&b, "DMR");
	pro_text(PRO_6X12, 4, 101, 72, 12, buf, -1, PRO_TEXT);
	pro_text(PRO_6X12, 78, 101, w - 74, 12, p->detail, 1, PRO_TEXT);
	if (d->signal < 0 && d->signal != INT16_MIN) {
		sb_init(&b, buf, len);
		sb_i32(&b, d->signal);
		sb_str(&b, " dBm");
		pro_meter(4, 116, 50, 7, d->signal, accent);
		pro_text(PRO_6X12, 56, 113, 50, 12, buf, 1, PRO_TEXT);
	}
	sb_init(&b, buf, len);
	sb_mmss(&b, d->seconds);
	pro_text(PRO_6X12, w - 44, 113, 48, 12, buf, 1, PRO_TEXT);
}

static void __attribute__((noinline)) pro_card(const radio_view_t *v, const ui_state_t *s, bool tx)
{
	const ui_dual_t *d = &s->dual;
	unsigned pane = !d->on ? 0 : tx ? d->sel : d->source_pane;	// off: the one channel, in pane 0 (docs/spec/ui.md 8.2)
	const ui_dual_pane_t *p = &d->pane[pane];
	int w = gfx_width(), h = gfx_height();
	bool big = h >= 280, mono = gfx_bpp() == 1;
	bool full = pro_full_card(s);
#if CONFIG_MIC_METER
	bool meter = full && tx && ui_mic_meter_shown(v);
#endif
	int pad = full ? 0 : big ? 12 : mono ? 1 : 5, x = pad + (big ? 11 : 4), width = w - 2 * x;
	int height = big ? 218 : mono ? 62 : 106, y = (h - height) / 2;
	int bars = pro_volume_height(s);
	if (full) {
		height = h;
		y = 0;
	} else if (!d->on && !mono) {		// one channel: under the status strip
		y = ui_layout.strip_h + (h - ui_layout.strip_h - height) / 2;
		if (big)
			y -= (h - ui_layout.hint_y) / 2;
	}
	if (bars > y && bars + height <= h)
		y = bars;
	color_t accent = mono ? 1 : tx ? PRO_TX : d->live ? PRO_RX : PRO_BLUE;
	color_t frame = accent;
#if CONFIG_FIELD_THEMES && UI_BLACKOUT_LIME
	// Use the charcoal camouflage shade for the card. Keep the indicator and meter colors.
	if ((tx || d->live) && ui_field == &field_themes[UI_FIELD_BLACKOUT_LIME - 1])
		frame = ui_field->camo2;
#endif
	color_t ink = mono ? 1 : PRO_TEXT, paper = mono ? 0 : PRO_BG;
	if (full) {
		gfx_fill(0, 0, w, h, frame);
		gfx_fill(1, 18, w - 2, h - 19, PRO_PANEL);
	} else if (pro_sharp(s))
		pro_frame(pad, y, w - 2 * pad, height, frame);
	else
		pro_box(pad, y, w - 2 * pad, height, big ? 7 : 2, frame, mono ? 0 : PRO_PANEL);
	int head = full ? 16 : big ? 25 : mono ? 9 : 13;
	const font_t *f = big ? PRO_8X16 : &font_5x8;
	const font_t *header = full ? PRO_8X16 : f;
	if (full)
		f = PRO_6X12;
	// A temporary volume overlay replaces the call header.
	if ((!mono && !full) || bars <= y + 2) {
		int hy = y + (full ? 1 : 2);
		if (!full)
			gfx_fill(pad + 2, hy, w - 2 * pad - 4, head, frame);
		pro_text(big ? ui_layout.medium : header, x, hy, width - (big ? 55 : full ? 44 : 32), head,
			 tx ? PRO_TX_WAITS(v) ? "WAITING" : "TRANSMITTING" : d->buddy ? "BUDDY" : d->live ? "RECEIVING" : "LAST CALL", -1, paper);
		pro_text(header, w - x - 5 * header->w, hy, 5 * header->w, head, !d->on ? dual_mode_word(p) : pane ? "VFO B" : "VFO A", 1, paper);
	}
	y += full ? 18 : head + 3;
	char name[48], value[48];
	bool more;
	gfx_text_alt(tx ? p->name : p->caller, 0, name, sizeof name, &more);
	char *first = !tx && d->src ? strchr(name, ' ') : NULL;
	if (first)
		*first++ = 0;
	if (!name[0])
		str_copy(name, sizeof name, dual_mode_word(p));
	if (full && !tx && d->src && p->mode == RADIO_MODE_DMR) {
		pro_identity(d, p, name, first, accent, value, sizeof value);
		return;
	}
	// Keep the location when present. Otherwise give those rows to the
	// callsign or channel. TX already lists the mode in the details.
	bool location = full && !tx && d->extra[0];
	int title = full ? (location ? 16 : 26) : big ? 40 : mono ? 9 : 18;
	bool timer = d->pro2 && tx && big && v->tot_s && !mono;
	if (timer) {
		unsigned used = v->tx_elapsed_ms / 1000u;
		unsigned left = used < v->tot_s ? v->tot_s - used : 0;
		pro_dial(x + width - 21, y + title / 2, 17, (int)(100u * left / v->tot_s), PRO_TX);
		char text[8];
		sbuf_t t;
		sb_init(&t, text, sizeof text);
		sb_u32(&t, left, 1);
		pro_text(&font_5x8, x + width - 34, y, 26, title, text, 0, ink);
	}
	const font_t *primary = big ? ui_layout.large : mono ? f : PRO_8X16;
	if (full && !location && gfx_text_width(&font_12x24, name) <= width)
		primary = &font_12x24;
	pro_text(primary, x, y, width - (timer ? 43 : 0), title, name, 0, ink);
	y += title;
	int sub = full ? (location ? 16 : 18) : big ? 24 : mono ? 8 : 12;
	pro_text(full ? PRO_8X16 : big ? ui_layout.medium : mono ? f : PRO_6X12, x, y, width, sub,
		 first && *first ? first : tx ? p->target : p->name, 0, accent);
	y += sub;
	if (full) {
		if (location)
			pro_text(f, x, y, width, 12, d->extra, 0, PRO_SOFT);
		gfx_hline(x, 63, width, PRO_LINE);
		y = h - 62;	// five 12-pixel rows, then a gap and the bottom border
	} else if (!mono) {
		int loc = big ? 20 : 9;
#if CONFIG_MIC_METER
		if (tx && ui_mic_meter_shown(v))
			pro_mic(f, x, y, width, loc, ink);	// the mode is in the header or the details too
		else
#endif
			pro_text(f, x, y, width, loc, tx ? dual_mode_word(p) : d->extra, 0, PRO_SOFT);
		y += loc;
		gfx_hline(x, y, width, PRO_LINE);
		y += big ? 3 : 1;
	}
	int row = full ? 12 : big ? 20 : mono ? 8 : 9;
	sbuf_t b;
	sb_init(&b, value, sizeof value);
	if (!tx && d->src) {
		sb_u32(&b, d->src, 1);
		pro_pair(x, y, width, row, p->mode == RADIO_MODE_DMR ? "DMR ID" : "Radio ID", value, ink);
	} else {
		pro_freq(value, sizeof value, "", tx ? p->tx_hz : p->rx_hz);
		pro_pair(x, y, width, row, tx ? "TX MHz" : "RX MHz", value, ink);
	}
	y += row;
	if ((!tx || !d->on) && d->dst) {
		sb_init(&b, value, sizeof value);
		sb_u32(&b, d->dst, 1);
		if (p->target[0] && !strncmp(p->target, "TG ", 3)) {
			size_t n = strlen(value);
			if (!strncmp(p->target + 3, value, n) && p->target[3 + n] == ' ')
				sb_str(&b, p->target + 3 + n);
		}
		pro_pair(x, y, width, row, d->group ? "Talkgroup" : "Private", value, ink);
	} else {
		pro_pair(x, y, width, row, "Mode", dual_mode_word(p), ink);
	}
	y += row;
	if (!mono) {
		pro_pair(x, y, width, row, p->mode == RADIO_MODE_DMR ? "Slot / Color" : "Channel", p->detail[0] ? p->detail : p->name, ink);
		y += row;
	}
	if (!tx && d->signal < 0 && d->signal != INT16_MIN) {
		sb_init(&b, value, sizeof value);
		sb_i32(&b, d->signal);
		sb_str(&b, " dBm");
		int mw = width - 9 * f->w;
		pro_meter(x, y + row / 4, mw, row / 2, d->signal, accent);
		pro_text(f, x + mw, y, width - mw, row, value, 1, ink);
	}
#if CONFIG_MIC_METER
	else if (meter)
		pro_mic(f, x, y, width, row, ink);	// the power goes beside the time
#endif
	else
		pro_pair(x, y, width, row, tx ? "Power" : "Signal", tx ? ui_power_name(v->power, p->tx_hz) : "--", ink);
	y += row;
	sb_init(&b, value, sizeof value);
	sb_mmss(&b, tx ? v->tx_elapsed_ms / 1000u : d->seconds);
#if CONFIG_MIC_METER
	if (meter) {
		sb_init(&b, name, sizeof name);
		sb_str(&b, "Power ");
		sb_str(&b, ui_power_name(v->power, p->tx_hz));
		pro_pair(x, y, width, row, name, value, ink);
		return;
	}
#endif
	pro_pair(x, y, width, row, "Call duration", value, ink);
}

static bool pro_home(const radio_view_t *v, const ui_state_t *s)
{
	const ui_dual_t *d = &s->dual;
	if (s->large_text || s->entry || ui_theme != UI_THEME_DARK || v->state == RS_TX_DENIED ||
	    v->aprs_tx || d->sel >= 2)
		return false;
	bool tx = v->state == RS_TX;
	bool show = d->hold != 2 && (tx || (d->card && !d->dismissed && d->source_pane < 2));
	int w = gfx_width(), h = gfx_height();
	bool big = h >= 280 && w >= 220;
	if (gfx_bpp() == 1) {
		if (!show || w < 128 || h < 64 || s->toast)
			return false;
		gfx_clear(0);
		pro_card(v, s, tx);
		return true;
	}
	// gfx dimensions exclude the TYT bezel (two columns, one row).
	if (!big && (h < 119 || w < (pro_sharp(s) ? 150 : 158)))
		return false;
	if (show && pro_full_card(s)) {
		gfx_clear(PRO_BG);
		pro_card(v, s, tx);
		return true;
	}
	if (d->classic) {
		if (!show || s->toast)
			return false;
		dual_classic(v, s);
		pro_card(v, s, tx);
		return true;
	}
	gfx_clear(PRO_BG);
#if CONFIG_FIELD_THEMES
	if (ui_field != NULL)
		ui_field_backdrop(0);
#endif
	int top = big ? 23 : 13, gap = big ? 5 : 2;
	// The panes keep the full height whatever shows at the bottom: the key lock, talk back, a toast and a banner draw
	// over the last heard list. Reserving room for them shrank the panes below their minimum, so Home went back to
	// the classic layout every time one appeared.
	bool banner = s->banner.kind != UI_BANNER_NONE;
	bool status = s->toast || banner || (s->hints && (s->locked || d->back_to != UI_DUAL_NONE));
	int ph = (h - top - (big ? 86 : 25) - 2 * gap) / 2;
	if (ph < (big ? 90 : 28))
		return false;
	int bars = pro_volume_height(s);
	// Do not paint pane text behind the opaque card. Leave room for
	// the status strip only when it clears the top of the card.
	if (show && pro_sharp(s)) {
		if (top <= (h - (big ? 218 : 106)) / 2 && bars < top)
			pro_strip(v, s, top - 1);
	} else {
		if (!status && bars >= top) {
			// Keep the pane fonts and use space from the history while the bars cover the strip.
			top = bars + 1;
		} else {
			pro_strip(v, s, top - 1);
		}
		for (int i = 0; i < 2; i++)
			pro_pane(s, i, top + i * (ph + gap), ph, show, tx && i == d->sel);
		pro_history(s, top + 2 * (ph + gap), h - 1, show);
	}
	if (show)
		pro_card(v, s, tx);
	if (status)
		ui_draw_bottom(s, dual_hint(v, s));
	if (banner)
		ui_draw_banner(s);
	return true;
}

// One channel (dual watch off): the call heard or our own transmission on the same card (docs/spec/ui.md 8.2). False: Home as it is.
// Typed digits, a toast, a banner, large text and a refused transmission keep their own screens
static bool pro_single(const radio_view_t *v, const ui_state_t *s)
{
	const ui_dual_t *d = &s->dual;
	bool tx = v->state == RS_TX;
	if (d->hold == 2 || !(tx || (d->card && !d->dismissed)) || s->entry || s->large_text || s->toast != NULL ||
	    s->banner.kind != UI_BANNER_NONE || v->state == RS_TX_DENIED || v->aprs_tx || v->hotspot || sending_data(v))
		return false;
	int w = gfx_width(), h = gfx_height();
	bool mono = gfx_bpp() == 1, big = h >= 280 && w >= 220;
	if (mono ? w < 128 || h < 64 : !big && (h < 119 || w < 158))
		return false;
	pro_themed = !mono && ui_theme != UI_THEME_DARK;
	gfx_clear(mono ? 0 : PRO_BG);
	if (!mono && !pro_full_card(s)) {
#if CONFIG_FIELD_THEMES
		if (ui_field != NULL)
			ui_field_backdrop(ui_layout.strip_h);
#endif
		ui_draw_top(v, s, NULL, NULL);
	}
	if (big) {	// room for the zone over the card and the hint row under it
		const font_t *f = ui_layout.small;
		int y = ui_layout.strip_h, room = (ui_layout.hint_y - y - 218) / 2;
		pro_box(12, y + (room - f->h) / 2 - 2, w - 24, f->h + 4, 2, PRO_LINE, PRO_BAR);
		pro_text(f, 20, y, w - 40, room, v->vfo ? "VFO" : v->zone_name, 0, PRO_TEXT);
		if (tx)
			ui_draw_bottom(s, TR(CALL_HINT_RELEASE_PTT, "Release PTT to stop"));
		else if (v->ch.mode == RADIO_MODE_DMR)
			ui_draw_bottom(s, TR(HINT_PTT_REPLIES, "PTT replies"));
	}
	pro_card(v, s, tx);
	pro_themed = false;
	return true;
}
