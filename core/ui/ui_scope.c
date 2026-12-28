// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// Tools > Spectrum scope (docs/spec/radio-features.md 2.3): the receiver's level across the frequencies around the
// channel, one column a bin, swept by the radio core while the receiver is idle (radio/scope.h). Everything is
// adjustable from the keys:
//   Up / Down   zoom: the step between bins, so the span (bins x step)
//   4 / 6       the center down / up a quarter of the span; 5 back on the channel (the center follows it again)
//   2 / 8       the reference level (the top of the graph) up / down 10 dB
//   1 / 3       the range shown, fewer / more dB
//   7 / 9       the dwell at each point, shorter (faster sweeps) / longer (steadier levels)
//   0           listen: back on the channel between batches, and the sweep pauses while a signal is heard there
//   OK          peak hold on / off
#include "config.h"
#if CONFIG_SPECTRUM_SCOPE
#include <string.h>
#include "ui_nav.h"
#include "ui_svc.h"
#include "fmt.h"

static const uint32_t steps_hz[] = { 1000, 2500, 5000, 6250, 10000, 12500, 25000, 50000, 100000, 250000, 500000,
				     1000000 };
#define STEP_DEFAULT	5u	// 12.5 kHz
// The receiver's level needs about 50 ms to settle at each point (scope.h): shorter dwells read the last point's level
static const uint16_t dwells_ms[] = { 40, 50, 80, 120, 200 };
#define DWELL_DEFAULT	1u	// SCOPE_DWELL_DEFAULT_MS
// At most this many columns of frequencies, so a sweep at the default dwell takes about 3 s
#define GRAPH_BINS_MAX	64
static const uint8_t ranges_db[] = { 30, 50, 70, 90, 110 };
#define RANGE_DEFAULT	3u	// 90 dB: -40 down to -130, the receiver's floor on screen
#define REF_MAX		(-20)
#define REF_MIN		(-100)
#define REF_DEFAULT	(-40)
#define N_OF(a)		((uint8_t)(sizeof(a) / sizeof((a)[0])))

static uint8_t step_i = STEP_DEFAULT, dwell_i = DWELL_DEFAULT, range_i = RANGE_DEFAULT;
static int16_t ref_dbm = REF_DEFAULT;
static bool listen, hold;
static uint32_t center_hz;	// 0: the channel's receive frequency
static uint32_t channel_hz;	// the channel's, as last seen
static uint8_t peak[SCOPE_BINS_MAX];
static uint16_t seen_seq;

// The graph's box: the dB scale on its left, then the bins
static void graph_box(int y, int *left, int *right, int *top, int *bottom)
{
	const font_t *font = ui_layout.small, *tick = ui_layout.tiny;
	*left = gfx_text_width(tick, "-160") + 3;
	*right = gfx_width() - 1;
	*top = y + font->h + 4;
	*bottom = ui_layout.hint_y - tick->h - 3;
}

// Pixel columns a bin: one, or more on a panel wider than GRAPH_BINS_MAX columns, so the bins fill the width
static int graph_ppb(void)
{
	int left, right, top, bottom;
	graph_box(0, &left, &right, &top, &bottom);
	int cols = right - left;
	return cols > GRAPH_BINS_MAX ? (cols + GRAPH_BINS_MAX - 1) / GRAPH_BINS_MAX : 1;
}

static uint8_t graph_bins(void)
{
	int left, right, top, bottom;
	graph_box(0, &left, &right, &top, &bottom);
	int n = (right - left) / graph_ppb();
	return (uint8_t)(n < (int)SCOPE_BINS_MIN ? (int)SCOPE_BINS_MIN : n > GRAPH_BINS_MAX ? GRAPH_BINS_MAX : n);
}

// What the radio core is to sweep from its next sweep on; a new band clears the peaks
static void want_update(void)
{
	volatile scope_cfg_t *w = ui_svc_scope_want();
	uint32_t c = center_hz != 0 ? center_hz : channel_hz;
	if (w->center_hz != c || w->step_hz != steps_hz[step_i] || w->bins != graph_bins())
		memset(peak, 0, sizeof peak);
	w->center_hz = c;
	w->step_hz = steps_hz[step_i];
	w->bins = graph_bins();
	w->dwell_ms = dwells_ms[dwell_i];
	w->listen = listen ? 1u : 0u;
}

void ui_scope_tick(const radio_view_t *v)
{
	if (v->ch.rx_hz != channel_hz) {
		channel_hz = v->ch.rx_hz;
		if (center_hz == 0)
			want_update();
	}
	const scope_t *s = ui_svc_scope_data();
	if (s->seq != seen_seq) {
		seen_seq = s->seq;
		ui_dirty();
	}
}

// "12.5k", "1M": a frequency difference, short
static void sb_khz(sbuf_t *b, uint32_t hz)
{
	uint32_t unit = hz >= 1000000u ? 1000000u : 1000u;
	sb_u32(b, hz / unit, 1);
	uint32_t frac = hz % unit * 1000u / unit;	// three decimals, the trailing zeros dropped
	if (frac != 0) {
		int digits = 3;
		while (frac % 10u == 0) {
			frac /= 10u;
			digits--;
		}
		sb_chr(b, '.');
		sb_u32(b, frac, digits);
	}
	sb_chr(b, unit == 1000000u ? 'M' : 'k');
}

static void draw_value(const font_t *font, int x, int y, int value, color_t color)
{
	char text[8];
	sbuf_t b;
	sb_init(&b, text, sizeof text);
	sb_i32(&b, value);
	gfx_text(font, x, y, text, color);
}

static int level_y(uint8_t level, int lo, int hi, int top, int bottom)
{
	int dbm = (int)level - SCOPE_DBM_OFFSET;
	return dbm <= lo ? bottom : dbm >= hi ? top : top + (hi - dbm) * (bottom - top) / (hi - lo);
}

static void scope_draw(void)
{
	const radio_view_t *v = ui_view();
	const scope_t *s = ui_svc_scope_data();
	const font_t *font = ui_layout.small, *tick = ui_layout.tiny;
	char text[24];
	sbuf_t b;

	sb_init(&b, text, sizeof text);
	sb_khz(&b, steps_hz[step_i]);
	gfx_clear(ui_col.bg);
	int y = ui_draw_top(v, &ui_st, TR(SCOPE_TITLE, "Spectrum scope"), text) + 2;
	int w = gfx_width();

	uint32_t c = center_hz != 0 ? center_hz : channel_hz;
	sb_init(&b, text, sizeof text);
	sb_freq(&b, c);
	gfx_text(font, 0, y, text, center_hz != 0 ? ui_col.fg : ui_col.rx);	// the channel's color while it follows it
	int cw = gfx_text_width(font, text);

	uint8_t bins = graph_bins();
	uint32_t step_hz = steps_hz[step_i];
	bool current = scope_matches(&s->cfg, c, step_hz, bins);
	bool have = current && (s->sweeps || s->next);
	uint8_t pk = scope_peak_bin(s);
	sb_init(&b, text, sizeof text);
	if (have && s->level[pk] != 0) {
		sb_freq(&b, scope_bin_hz(&s->cfg, pk));
		sb_chr(&b, ' ');
		sb_i32(&b, (int)s->level[pk] - SCOPE_DBM_OFFSET);
	} else {
		sb_str(&b, "--");
	}
	int tw = gfx_text_width(font, text);
	if (cw + tw + 6 > w) {	// a narrow panel: the peak's level alone
		sb_init(&b, text, sizeof text);
		if (have && s->level[pk] != 0)
			sb_i32(&b, (int)s->level[pk] - SCOPE_DBM_OFFSET);
		else
			sb_str(&b, "--");
		sb_str(&b, " dBm");
		tw = gfx_text_width(font, text);
	}
	gfx_text(font, w - tw, y, text, ui_col.fg);

	int left, right, top, bottom;
	graph_box(y, &left, &right, &top, &bottom);
	if (bottom > top + 2 && right > left) {
		int hi = ref_dbm, lo = ref_dbm - ranges_db[range_i];
		int mid = (top + bottom) / 2;
		gfx_hline(left, top, right - left + 1, ui_col.line);
		gfx_hline(left, mid, right - left + 1, ui_col.line);
		gfx_hline(left, bottom, right - left + 1, ui_col.line);
		draw_value(tick, 0, top, hi, ui_col.dim);
		if (bottom - top >= 3 * tick->h + 2)
			draw_value(tick, 0, mid - tick->h / 2, (lo + hi) / 2, ui_col.dim);
		draw_value(tick, 0, bottom - tick->h, lo, ui_col.dim);

		int ppb = graph_ppb();
		int cx = left + 1 + (int)(bins / 2u) * ppb + ppb / 2;
		if (cx <= right)
			gfx_vline(cx, top, bottom - top + 1, ui_col.line);	// the center
		for (uint8_t i = 0; current && i < bins && left + 1 + (i + 1) * ppb - 1 <= right; i++) {
			int x = left + 1 + i * ppb;
			if (hold && s->level[i] > peak[i])
				peak[i] = s->level[i];
			if (s->level[i] != 0) {
				int ly = level_y(s->level[i], lo, hi, top, bottom);
				if (ly < bottom)
					gfx_fill(x, ly, ppb, bottom - ly, ui_col.rx);
			}
			if (hold && peak[i] != 0) {
				int py = level_y(peak[i], lo, hi, top, bottom);
				if (py < bottom)
					gfx_hline(x, py, ppb, ui_col.warn);
			}
		}
		// The span's ends against the center
		char lo_text[12], on_text[24];
		sb_init(&b, lo_text, sizeof lo_text);
		sb_chr(&b, '-');
		sb_khz(&b, scope_span_hz(bins, step_hz, false));
		sb_init(&b, text, sizeof text);
		sb_chr(&b, '+');
		sb_khz(&b, scope_span_hz(bins, step_hz, true));
		int gap_hi = w - gfx_text_width(tick, text);
		gfx_text(tick, gap_hi, bottom + 1, text, ui_col.dim);
		// What is on (peak hold, listen): between the span's labels, or in place of the lower one where it doesn't fit
		sb_init(&b, on_text, sizeof on_text);
		if (hold)
			sb_str(&b, TR(SCOPE_VALUE_HOLD, "Hold"));
		if (hold && listen)
			sb_chr(&b, ' ');
		if (listen)
			sb_str(&b, TR(SCOPE_VALUE_LISTEN, "Listen"));
		int gap_lo = left + gfx_text_width(tick, lo_text);
		int sw = gfx_text_width(tick, on_text);
		color_t on_col = listen ? ui_col.rx : ui_col.warn;
		if (on_text[0] == 0 || sw + 4 <= gap_hi - gap_lo) {
			gfx_text(tick, left, bottom + 1, lo_text, ui_col.dim);
			if (on_text[0] != 0)
				gfx_text(tick, gap_lo + (gap_hi - gap_lo - sw) / 2, bottom + 1, on_text, on_col);
		} else if (left + sw + 4 <= gap_hi) {
			gfx_text(tick, left, bottom + 1, on_text, on_col);
		}
	}
	ui_draw_bottom(&ui_st, TR(SCOPE_HINT, "Up/Dn Zoom  OK Hold"));
	ui_draw_banner(&ui_st);
}

static bool step(uint8_t *i, uint8_t n, bool up)
{
	if (up && *i + 1u < n) {
		(*i)++;
		return true;
	}
	if (!up && *i > 0) {
		(*i)--;
		return true;
	}
	return false;
}

static bool scope_key(const input_event_t *ev)
{
	if (ev->gesture != GESTURE_PRESS && ev->gesture != GESTURE_REPEAT)
		return false;
	uint32_t c = center_hz != 0 ? center_hz : channel_hz;
	uint32_t quarter = (uint32_t)(graph_bins() / 4u) * steps_hz[step_i];
	switch (ev->action) {
	case ACT_NAV_UP: step(&step_i, N_OF(steps_hz), true); break;	// wider
	case ACT_NAV_DOWN: step(&step_i, N_OF(steps_hz), false); break;
	case ACT_DIGIT_4: center_hz = c > quarter ? c - quarter : c; break;
	case ACT_DIGIT_6: center_hz = c + quarter; break;
	case ACT_DIGIT_5: center_hz = 0; break;
	case ACT_DIGIT_2: ref_dbm = (int16_t)(ref_dbm + 10 > REF_MAX ? REF_MAX : ref_dbm + 10); break;
	case ACT_DIGIT_8: ref_dbm = (int16_t)(ref_dbm - 10 < REF_MIN ? REF_MIN : ref_dbm - 10); break;
	case ACT_DIGIT_1: step(&range_i, N_OF(ranges_db), false); break;
	case ACT_DIGIT_3: step(&range_i, N_OF(ranges_db), true); break;
	case ACT_DIGIT_7: step(&dwell_i, N_OF(dwells_ms), false); break;
	case ACT_DIGIT_9: step(&dwell_i, N_OF(dwells_ms), true); break;
	case ACT_DIGIT_0:
		if (ev->gesture != GESTURE_PRESS)
			return true;
		listen = !listen;
		ui_toast(listen ? TR(SCOPE_TOAST_LISTEN_ON, "The scope pauses when the channel is busy")
				: TR(SCOPE_TOAST_LISTEN_OFF, "The scope sweeps without listening"));
		break;
	case ACT_SELECT:
		if (ev->gesture != GESTURE_PRESS)
			return true;
		hold = !hold;
		memset(peak, 0, sizeof peak);
		break;
	default:
		return false;
	}
	want_update();
	ui_dirty();
	return true;
}

static void scope_enter(void)
{
	if (!ui_svc_scope_available())
		return;		// Tools doesn't open it then (ui_menus.c)
	channel_hz = ui_view()->ch.rx_hz;
	center_hz = 0;
	memset(peak, 0, sizeof peak);
	want_update();
	ui_svc_scope(true);
	seen_seq = ui_svc_scope_data()->seq;
}

static void scope_leave(void)
{
	ui_svc_scope(false);
}

void ui_scope_reset(void)
{
	step_i = STEP_DEFAULT;
	dwell_i = DWELL_DEFAULT;
	range_i = RANGE_DEFAULT;
	ref_dbm = REF_DEFAULT;
	listen = hold = false;
	center_hz = 0;
}

const ui_scr_def_t ui_scope_screen = {
	.name = "scope", .flags = SF_FIELD, .prefix = TRN(SCOPE_TITLE, "Spectrum scope"),
	.draw = scope_draw, .key = scope_key, .enter = scope_enter, .leave = scope_leave,
};
#endif
