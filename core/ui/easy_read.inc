// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// The Easy read themes (docs/spec/ui.md 8.3): Home, dual watch and every menu in the largest text that fits, for people
// who don't see well. Only what is needed to use the channel is shown: an FM channel's name, frequencies and
// transmit tone; a digital one's name, time slot, color code and talk group. What the radio does is a word on a solid
// band, never a color alone. Included by ui_screens.c after its text helpers

#if CONFIG_DUAL_WATCH
// A string in a font stretched by halves (2: as it is, 3: half as large again, 4: twice), its soft edges left out
static void easy_big(const font_t *f, int x, int y, const char *s, int across, int down, color_t c)
{
#ifdef GFX_FIT_TRACE
	const char *all = s;
	int x0 = x;
#endif
	for (; *s; s++, x += f->w * across / 2) {
		int top, rows;
		const uint8_t *g = font_glyph(f, (uint8_t)*s, &top, &rows);
		if (g == NULL)
			continue;
		int stride = (f->w * f->bpp + 7) / 8;
		for (int r = top; r < top + rows; r++, g += stride)
			for (int i = 0; i < f->w; i++) {
				bool ink = f->bpp == 1 ? (g[i / 8] >> (7 - i % 8)) & 1u : ((g[i / 4] >> (6 - 2 * (i % 4))) & 3u) >= 2u;
				int px = i * across / 2, py = r * down / 2;
				if (ink)
					gfx_fill(x + px, y + py, (i + 1) * across / 2 - px, (r + 1) * down / 2 - py, c);
			}
	}
#ifdef GFX_FIT_TRACE
	const int clip[4] = { 0, 0, gfx_width(), gfx_height() };
	gfx_draw_trace(GFX_TRACE_TEXT, x0, y, x - x0, f->h * down / 2, clip, all);
#endif
}

static void easy_double(const font_t *f, int x, int y, const char *s, color_t c)
{
	easy_big(f, x, y, s, 4, 4, c);
}

// A Chinese name, or another the fonts don't hold: not for easy_big
static bool easy_plain(const char *s)
{
	for (; *s; s++)
		if ((uint8_t)*s >= 0x80u)
			return false;
	return true;
}

#endif
// Text; the large font of a small display has thin strokes, so there it is drawn twice, a pixel apart
static void easy_put(const font_t *f, int x, int y, const char *s, color_t c)
{
	gfx_text(f, x, y, s, c);
	if (f == ui_layout.large && f->h < 32)
		gfx_text(f, x + 1, y, s, c);
}

// Text in the largest font, from first down, in which every word is whole and its lines fit h; wrapped, and shortened
// only where even the small font runs out. Returns the rows used
static int __attribute__((noinline)) easy_text(const font_t *first, int x, int y, int w, int h, const char *s, color_t c)
{
	const ui_layout_t *L = &ui_layout;
	const font_t *f = first;
	char line[64];
	if (s[0] == 0)
		return 0;
	for (;;) {
		int lines = 0;
		bool whole = true;
		for (const char *t = s; *t && lines < 12; lines++) {
			const char *next = wrap_line(f, t, w, line, sizeof line);
			if (*next && *next != ' ' && next[-1] != ' ' && next[-1] != '\n' && next[-1] != '-')
				whole = false;
			t = next;
		}
		if ((whole && lines * f->h <= h) || f == L->small)
			break;
		f = f == L->large ? L->medium : L->small;
	}
	int max = h / f->h, n = 0;
	for (const char *t = s; *t && n < (max < 1 ? 1 : max); n++) {
		const char *next = wrap_line(f, t, w, line, sizeof line);
		if (n == max - 1 && *next)
			gfx_text_fit(f, t, w, line, sizeof line);
		easy_put(f, x, y + n * f->h, line, c);
		t = next;
	}
	return n * f->h;
}

// A message over the bottom of the screen ("Saved"), as many lines as it needs
static void __attribute__((noinline)) easy_toast(const char *text)
{
	const font_t *f = ui_layout.medium;
	char raw[64], line[64];
	bool more;
	int w = gfx_width() - 8, n = 0;
	gfx_text_alt(text, 0, raw, sizeof raw, &more);
	const char *all = key_names(raw, line, sizeof line, false);
	if (all == line)
		memcpy(raw, line, sizeof raw);
	for (const char *t = raw; *t && n < 4; n++)
		t = wrap_line(f, t, w, line, sizeof line);
	int h = n * f->h + 6, y = gfx_height() - h;
	int top = overlay_top(y);
	gfx_fill(0, top, gfx_width(), gfx_height() - top, ui_field->accent);
	int i = 0;
	for (const char *t = raw; *t && i < n; i++) {
		t = wrap_line(f, t, w, line, sizeof line);
		gfx_text(f, 4, y + 3 + i * f->h, line, ui_field->bg);
	}
}

// The band at the top of every screen: what the radio does as a word, or the title (the mode on Home), and the
// battery. Returns its height
static int __attribute__((noinline)) easy_top(const radio_view_t *v, const ui_state_t *s, const char *title, const char *mode)
{
	const ui_field_t *t = ui_field;
	const font_t *f = ui_layout.medium;
	int w = gfx_width(), h = f->h + (f->h >= 24 ? 4 : 2), x = 4;
	bool rx = v->state == RS_RX || (v->state == RS_IDLE && v->monitor && v->ch.mode != RADIO_MODE_DMR);
	bool tx = v->state == RS_TX, no = v->state == RS_TX_DENIED;
#if CONFIG_DUAL_WATCH
	rx = rx || (v->state == RS_IDLE && s->dual.on && s->dual.rx != UI_DUAL_NONE);
#endif
	color_t bg = tx ? t->tx : rx ? t->rx : no ? t->warn : t->bar, fg = tx || rx || no ? t->bg : t->ink;
	const char *state = tx ? "TX" : rx ? "RX" : "NO TX";
	ui_strip_draws++;
	gfx_fill(0, 0, w, h, bg);
	char buf[24];
	sbuf_t b;
	int right = w - 4;
	sb_init(&b, buf, sizeof buf);
	if (tx && mode != NULL)
		sb_mmss(&b, v->tx_elapsed_ms / 1000u);
	else if (mode == NULL && (tx || rx || no))
		sb_str(&b, state);
	else if (!s->no_battery) {
		sb_u32(&b, s->battery_pct, 1);
		sb_chr(&b, '%');
	}
	right -= gfx_text_width(f, buf);
	uint8_t low = s->low_batt_pct ? s->low_batt_pct : 15;
	bool warn = !tx && !rx && !no && !s->no_battery && s->battery_pct <= low;
	if (warn)
		gfx_fill(right - 4, 0, w - right + 4, h, t->warn);
	gfx_text(f, right, (h - f->h) / 2, buf, warn ? t->bg : fg);
	right -= f->w;
	if (s->locked || s->unread) {	// a word, not an icon
		const char *word = s->locked ? "LOCK" : "MSG";
		int ww = gfx_text_width(f, word);
		if (mode != NULL && !tx && !rx && right - ww > x + 4 * f->w) {
			gfx_text(f, right - ww, (h - f->h) / 2, word, no ? t->bg : t->accent);
			right -= ww + f->w;
		}
	}
	const char *word = title;
	if (mode != NULL)
		word = tx ? "TRANSMIT" : rx ? "RECEIVE" : no ? "NO TX" : s->scanning ? "SCAN" : mode;
	char fit[40];
	gfx_text_fit(f, word, right - x, fit, sizeof fit);
	gfx_text(f, x, (h - f->h) / 2, fit, fg);
	return h;
}

#if CONFIG_DUAL_WATCH
// The transmit tone of an FM pane from its details ("T100.0 25k"): "100.0", "D023N", or none
static void easy_tone(const ui_dual_pane_t *p, char *out, size_t len)
{
	if (!p->am && p->no_tx_tone) {
		str_copy(out, len, "none");
		return;
	}
	str_copy(out, len, p->detail + (!p->am && p->detail[0] == 'T' ? 1 : 0));
	char *end = p->am ? NULL : strrchr(out, ' ');
	if (end != NULL)
		*end = 0;	// the channel width
}

static bool easy_fm(const ui_dual_pane_t *p) { return p->mode == RADIO_MODE_FM; }

// "RX", then its value in the large font at one place on every row
static void easy_row(int x, int y, int w, const char *name, const char *value, color_t c, color_t vc)
{
	const ui_layout_t *L = &ui_layout;
	const font_t *f = L->large;
	int at = x + 4 * L->medium->w + (L->medium->w >= 12 ? 10 : 6);
	if (gfx_text_width(f, value) > x + w - at)
		at = x + 5 * L->medium->w / 2;
	if (gfx_text_width(f, value) > x + w - at)
		f = L->medium;
	gfx_text(L->medium, x, y + L->large->h - L->medium->h, name, c);
	char fit[24];
	gfx_text_fit(f, value, x + w - at, fit, sizeof fit);
	easy_put(f, at, y + L->large->h - f->h, fit, vc);
}

// A channel's name at twice the medium font's size, on one line or two with its words whole. False: it doesn't fit
static bool easy_name(int x, int y, int w, int h, const char *s, color_t c)
{
	const font_t *f = ui_layout.medium;
	size_t room = (size_t)(w / (2 * f->w)), n = strlen(s), cut = n;
	char line[16];
	if (n > room) {
		for (cut = room < n ? room : n; cut > 0 && s[cut] != ' '; cut--)
			;
		if (cut == 0 || n - cut - 1 > room || h < 4 * f->h)
			return false;
	}
	if (h < 2 * f->h || room >= sizeof line)
		return false;
	if (!easy_plain(s))
		return false;
	memcpy(line, s, cut);
	line[cut] = 0;
	easy_double(f, x, y, line, c);
	if (cut < n)
		easy_double(f, x, y + 2 * f->h, s + cut + 1, c);
	return true;
}

// One channel over the whole screen
static void __attribute__((noinline)) easy_channel(const ui_state_t *s, const ui_dual_pane_t *p, int y)
{
	const ui_field_t *t = ui_field;
	const ui_layout_t *L = &ui_layout;
	bool tall = gfx_height() >= 240 && L->large->h >= 32;
	int x = 4, w = gfx_width() - 8, bottom = gfx_height() - 2, lh = L->large->h;
	char buf[48];
	if (p->vfo && s->entry)
		home_entry_text(s, buf, sizeof buf);
	else if (p->vfo)
		str_copy(buf, sizeof buf, "VFO");
	else
		str_copy(buf, sizeof buf, p->name);
	bool fm = easy_fm(p), dmr = p->mode == RADIO_MODE_DMR;
	int gap = tall ? 8 : 0;
	int slots = dmr && tall ? 2 * lh + 8 : lh;	// the slot and color code's row
	int need = fm ? 3 * (lh + gap) : slots + gap + (tall ? 2 * lh : p->target[0] ? 2 * L->medium->h : 0);
	y += tall ? 6 : 1;
	int room = bottom - need - y - gap;
	if (!tall || !easy_name(x, y, w, room, buf, t->accent))
		easy_text(L->large, x, y, w, room, buf, t->accent);
	y = bottom - need;
	if (tall)
		gfx_fill(x, y - gap / 2 - 3, w, 2, t->line);
	if (fm) {
		pro_freq(buf, sizeof buf, "", p->rx_hz);
		easy_row(x, y, w, "RX", buf, t->soft, t->ink);
		y += lh + gap;
		pro_freq(buf, sizeof buf, "", p->tx_hz);
		easy_row(x, y, w, "TX", buf, t->soft, t->ink);
		y += lh + gap;
		easy_tone(p, buf, sizeof buf);
		easy_row(x, y, w, "TONE", buf, t->soft, t->ink);
		return;
	}
	const char *cc = dmr ? strstr(p->detail, " CC") : NULL;
	if (cc != NULL && tall) {	// "TS1 CC1": two boxes, the numbers twice the large font's size
		int bw = (w - 6) / 2;
		for (int i = 0; i < 2; i++) {
			int bx = x + i * (bw + 6);
			const char *n = i ? cc + 3 : p->detail + 2;
			char num[4] = { n[0], i && n[1] ? n[1] : 0, 0, 0 };
			gfx_rect(bx, y, bw, slots, t->line);
			gfx_rect(bx + 1, y + 1, bw - 2, slots - 2, t->line);
			gfx_text(L->medium, bx + 6, y + (slots - L->medium->h) / 2, i ? "CC" : "TS", t->soft);
			int nw = 2 * L->large->w * (int)strlen(num), at = bx + 6 + 2 * L->medium->w;
			easy_double(L->large, at + (bx + bw - 3 - at - nw) / 2, y + (slots - 2 * lh) / 2, num, t->ink);
		}
	} else if (cc != NULL) {
		str_copy(buf, sizeof buf, p->detail);
		buf[cc - p->detail] = 0;
		easy_put(L->large, x, y, buf, t->ink);
		easy_put(L->large, x + w - gfx_text_width(L->large, cc + 1), y, cc + 1, t->ink);
	} else {
		easy_text(L->large, x, y, w, slots, p->detail, t->ink);
	}
	y += slots + gap;
	easy_text(L->large, x, y, w, bottom - y, p->target, t->ink);
}

// Who is calling, or who called last, over the whole screen: the callsign as large as it goes, the name, the talk group
static void __attribute__((noinline)) easy_caller(const ui_dual_t *d, const ui_dual_pane_t *p, int y)
{
	const ui_field_t *t = ui_field;
	const ui_layout_t *L = &ui_layout;
	bool tall = gfx_height() >= 240 && L->large->h >= 32;
	int x = 4, w = gfx_width() - 8, bottom = gfx_height() - 2;
	char who[48];
	bool more;
	if (!d->live) {
		gfx_fill(0, y, gfx_width(), L->medium->h + 2, t->accent);
		gfx_text(L->medium, x, y + 1, "LAST CALL", t->bg);
		y += L->medium->h + 2;
	}
	gfx_text_alt(p->caller, 0, who, sizeof who, &more);
	char *first = d->src ? strchr(who, ' ') : NULL;
	if (first != NULL)
		*first++ = 0;
	if (first != NULL && !strncmp(first, "TG ", 3))
		first = NULL;	// an ID without a name: the talk group has its own line
	if (who[0] == 0)
		str_copy(who, sizeof who, dual_mode_word(p));
	y += tall ? 6 : 1;
	int foot = p->target[0] ? tall ? 2 * L->large->h : L->medium->h : 0;
	int chan = L->medium->h;
	if (2 * gfx_text_width(L->large, who) <= w && y + 2 * L->large->h + L->medium->h + foot + chan <= bottom) {
		easy_double(L->large, x, y, who, t->ink);
		y += 2 * L->large->h;
	} else {
		y += easy_text(L->large, x, y, w, 2 * L->large->h, who, t->ink);
	}
	int end = bottom - foot - chan;
	if (first != NULL && *first && end - y >= L->medium->h)
		y += easy_text(L->large, x, y, w, end - y, first, t->accent);
	if (tall && d->extra[0] && end - y >= L->medium->h)
		easy_text(L->medium, x, y, w, end - y, d->extra, t->soft);
	gfx_fill(x, end - 2, w, 2, t->line);
	if (foot)
		easy_text(L->large, x, end, w, foot, p->target, t->ink);
	easy_text(L->medium, x, bottom - chan, w, chan, p->name, t->accent);
}

// A channel's name in dual watch, on one line taller than everything under it: as wide as it fits
static void __attribute__((noinline)) easy_pane_name(int x, int y, int w, int h, const char *s, bool tall, color_t c)
{
	const font_t *m = ui_layout.medium, *l = ui_layout.large;
	int n = (int)strlen(s);
	if (!easy_plain(s) || n * m->w > w)
		easy_text(l, x, y, w, h, s, c);
	else if (!tall && n * l->w <= w)
		easy_put(l, x, y, s, c);
	else if (!tall)
		easy_big(m, x, y, s, 2, 3, c);		// 8x24
	else if (n * m->w * 3 / 2 <= w)
		easy_big(m, x, y, s, n * m->w * 2 <= w ? 4 : 3, 4, c);	// 24x48, 18x48
	else if (n * l->w <= w)
		easy_big(l, x, y, s, 2, 3, c);		// 16x48
	else
		easy_big(m, x, y, s, 2, 4, c);		// 12x48
}

// One of the two channels of dual watch
static void __attribute__((noinline)) easy_pane(const ui_state_t *s, int i, int y, int h)
{
	const ui_field_t *t = ui_field;
	const ui_layout_t *L = &ui_layout;
	const ui_dual_pane_t *p = &s->dual.pane[i];
	bool sel = s->dual.sel == i, tall = h >= 110;
	int tag = L->large->w + (tall ? 6 : 4), x = tag + (tall ? 4 : 3), w = gfx_width() - x - 2;
	color_t side = p->rx ? t->rx : p->busy ? t->warn : sel ? t->accent : t->bar;
	gfx_fill(0, y, tag, h, side);
	gfx_text(L->large, (tag - L->large->w) / 2, y + (h - L->large->h) / 2, i ? "B" : "A",
		 p->rx || p->busy || sel ? t->bg : t->ink);
	if (sel) {	// the channel PTT uses: framed, and its tag filled
		gfx_rect(0, y, gfx_width(), h, side);
		if (tall)
			gfx_rect(1, y + 1, gfx_width() - 2, h - 2, side);
	}
	char buf[48];
	dual_name(s, i, buf, sizeof buf);
	int in = tall ? 3 : 1, end = y + h - in, mh = L->medium->h, lh = tall ? L->large->h : mh;
	const font_t *f = tall ? L->large : L->medium;
	y += in;
	if (easy_fm(p)) {
		lh -= tall ? 2 : 1;	// the digits' cells have room to spare
		int need = tall ? 2 * lh + mh : 2 * lh;
		easy_pane_name(x, y, w, end - need - y, buf, tall, sel ? t->accent : t->ink);
		y = end - need;
		pro_freq(buf, sizeof buf, "RX ", p->rx_hz);
		pro_text(f, x, y, w, lh, buf, -1, t->ink);
		y += lh;
		pro_freq(buf, sizeof buf, "TX ", p->tx_hz);
		char tone[24];
		easy_tone(p, tone, sizeof tone);
		if (tall) {
			pro_text(f, x, y, w, lh, buf, -1, t->ink);
			str_copy(buf, sizeof buf, "TONE ");
			str_copy(buf + 5, sizeof buf - 5, tone);
			pro_text(L->medium, x, y + lh, w, mh, buf, -1, t->ink);
			return;
		}
		int tw = strcmp(tone, "none") != 0 ? gfx_text_width(f, tone) : 0;
		if (tw)
			gfx_text(f, x + w - tw, y, tone, t->accent);
		pro_text(f, x, y, w - tw - (tw ? 4 : 0), lh, buf, -1, t->ink);
		return;
	}
	int foot = p->target[0] ? tall ? 2 * mh : mh : 0;
	int near = tall ? 0 : 1;	// a small display's rows a pixel closer, for the name
	int need = lh + foot - 2 * near;
	easy_pane_name(x, y, w, end - need - y, buf, tall, sel ? t->accent : t->ink);
	y = end - need;
	easy_text(f, x, y, w, lh, p->detail, t->ink);
	easy_text(L->large, x, y + lh - near, w, foot, p->target, t->ink);
}

// Home and dual watch. False: not an Easy read theme, or a state that keeps the screen it has (a refused transmission's
// reason, a beacon, a text being sent, the hotspot)
static bool __attribute__((noinline)) easy_home(const radio_view_t *v, const ui_state_t *s)
{
	if (!UI_EASY || v->state == RS_TX_DENIED || v->aprs_tx || v->hotspot || sending_data(v))
		return false;
	const ui_dual_t *d = &s->dual;
	bool tx = v->state == RS_TX, dual = d->on && d->sel < 2;
	bool card = !tx && d->hold != 2 && d->card && !d->dismissed && !s->entry && (!dual || d->source_pane < 2);
	if (!d->on && !tx && !d->card)
		ui_dual_show_single();
	unsigned at = !dual ? 0 : card ? d->source_pane : d->sel;
	const ui_dual_pane_t *p = &d->pane[at];
	gfx_clear(ui_field->bg);
	int y = easy_top(v, s, NULL, dual && !tx && !card ? "DUAL" : dual_mode_word(p));
	if (card) {
		easy_caller(d, p, y);
	} else if (dual && !tx) {
		int gap = gfx_height() >= 240 ? 2 : 0, h = (gfx_height() - y - 2 * gap) / 2;
		for (int i = 0; i < 2; i++)
			easy_pane(s, i, y + gap + i * (h + gap), h);
	} else {
		easy_channel(s, p, y);
	}
	if (s->banner.kind != UI_BANNER_NONE)
		gfx_fill(0, ui_layout.hint_y, gfx_width(), gfx_height() - ui_layout.hint_y, ui_col.hint_bg);
	ui_draw_banner(s);
	if (s->toast != NULL)
		easy_toast(s->toast);
	return true;
}
#endif

// --- Menus: every row in the medium font. A value that doesn't fit beside its label goes on a line of its own, and a
// long label takes a second line, so the text never gets smaller to fit ---

static int easy_item(const ui_list_t *l, uint16_t i, ui_item_t *it, char *val, size_t len, int w, bool *two)
{
	const font_t *f = ui_layout.medium;
	memset(it, 0, sizeof *it);
	l->item(i, it);
	val[0] = 0;
	if (it->value[0]) {
		sbuf_t b;
		sb_init(&b, val, len);
		if (it->flags & UI_ITEM_EDIT)
			sb_chr(&b, '<');
		sb_str(&b, it->value);
		if (it->flags & UI_ITEM_EDIT)
			sb_chr(&b, '>');
	}
	int lw = gfx_text_width(f, it->label), vw = val[0] ? gfx_text_width(f, val) + f->w : 0;
	*two = lw + vw > w && (val[0] != 0 || !(it->flags & UI_ITEM_PREVIEW));
	int lines = !*two ? 1 : (lw > w ? 2 : 1) + (val[0] ? 1 : 0);
	return lines * f->h + (f->h >= 24 ? 8 : 4);
}

static bool __attribute__((noinline)) easy_list(const radio_view_t *v, const ui_state_t *s, const ui_list_t *l)
{
	if (!UI_EASY)
		return false;
	static uint16_t own_top;
	const ui_layout_t *L = &ui_layout;
	const font_t *f = L->medium;
	int w = gfx_width(), x = 4, in = w - 8, y_end = list_bottom(s);
	ui_item_t it;
	char val[48];
	bool two;
	gfx_clear(ui_col.bg);
	int y = easy_top(v, s, l->name != NULL ? l->name : l->prefix != NULL ? l->prefix : "MENU", NULL) + 1;
	if (l->header != NULL)
		y += easy_text(f, x, y, in, f->h, l->header, ui_col.warn);
	if (l->body != NULL) {
		int end = list_body_end(l, y, y_end);
		y += easy_text(f, x, y, in, end - y, l->body, ui_col.fg) + 2;
		if (l->count) {
			gfx_fill(0, y, w, 2, ui_col.line);
			y += 3;
		}
	}
	if (l->count == 0 && l->empty != NULL)
		easy_text(f, x, y + 2, in, y_end - y, l->empty, ui_col.fg);
	// The first row shown: the focused row whole, reached from below it a row at a time
	uint16_t *keep = l->top != NULL ? l->top : &own_top, top = *keep;
	if (top > l->focus)
		top = l->focus;
	if (l->count) {
		int room = y_end - y - easy_item(l, l->focus, &it, val, sizeof val, in, &two);
		uint16_t first = l->focus;
		while (first > top && first > 0) {
			room -= easy_item(l, (uint16_t)(first - 1), &it, val, sizeof val, in, &two);
			if (room < 0)
				break;
			first--;
		}
		top = first;
	}
	*keep = top;
	int start = y;
	uint16_t i = top;
	for (; i < l->count; i++) {
		int h = easy_item(l, i, &it, val, sizeof val, in, &two);
		if (y + h > y_end && i > top)
			break;
		bool focus = i == l->focus && !(it.flags & UI_ITEM_INFO);
		color_t fg = (it.flags & UI_ITEM_DIM) ? ui_col.line : (it.flags & UI_ITEM_WARN) ? ui_col.warn : ui_col.fg;
		color_t vfg = (it.flags & UI_ITEM_DIM) ? ui_col.line : (it.flags & UI_ITEM_TEMP) ? ui_col.warn : ui_field->accent;
		if (focus) {
			gfx_fill(0, y, w, h, (it.flags & UI_ITEM_EDIT) ? ui_col.warn : ui_col.focus);
			fg = vfg = ui_col.focus_fg;
		} else {
			gfx_hline(x, y + h - 1, in, ui_field->bar);
		}
		int ty = y + (f->h >= 24 ? 4 : 2);
		if (two && val[0]) {
			easy_text(f, x, ty, in, gfx_text_width(f, it.label) > in ? 2 * f->h : f->h, it.label, fg);
#if CONFIG_DUAL_WATCH
			pro_text(f, x, y + h - f->h - (f->h >= 24 ? 4 : 2), in, f->h, val, 1, vfg);
#else
			easy_text(f, x, y + h - f->h - (f->h >= 24 ? 4 : 2), in, f->h, val, vfg);
#endif
		} else if (two) {
			easy_text(f, x, ty, in, 2 * f->h, it.label, fg);
		} else {
			if (val[0]) {
				gfx_text(f, x, ty, it.label, fg);
				gfx_text(f, w - 4 - gfx_text_width(f, val), ty, val, vfg);
			} else {	// the start of a longer text is shortened
				gfx_text_fit(f, it.label, in, val, sizeof val);
				gfx_text(f, x, ty, val, fg);
			}
		}
		y += h;
	}
	if (top > 0)	// more above, more below
		gfx_fill(w - 6, start, 6, 4, ui_col.fg);
	if (i < l->count)
		gfx_fill(w - 6, y_end - 5, 6, 4, ui_col.fg);
	ui_draw_banner(s);
	if (s->toast != NULL)
		easy_toast(s->toast);
	else
		ui_draw_bottom(s, l->hint);
	return true;
}
