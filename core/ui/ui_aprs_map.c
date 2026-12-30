// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 Joseph Bay (KE0TSE) (the MM ComTech changes)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// The APRS map (CONFIG_APRS_MAP, docs/spec/aprs-map.md): the stations heard drawn where they are around our position, a
// radar with north up. On opening it asks how: 1 tracking (the radio listens on the APRS frequency until the map closes,
// aprs-map.md 4) or 2 my position (the radio stays where it is). Then 3 / SK1 zoom in, 1 / SK2 zoom out, 2 4 6 8 and the
// arrows pan, 5 centers on us again, OK steps through the stations nearest first, a long OK opens the focused one's
// page, 0 switches between tracking and my position, Back closes. PTT talks on the channel (tracking ends while it
// is held and comes back after). It opens zoomed to show every station; nothing is kept between openings, and every
// draw reads the station list again
#include "config.h"
#if CONFIG_APRS_MAP
#include <string.h>
#include "ui_nav.h"
#include "ui_svc_aprs.h"
#include "fmt.h"
#include "i18n.h"
#include "radio/radio.h"

enum { PH_CHOOSE, PH_MAP };
enum { MODE_TRACK, MODE_POS };

// The outer ring's radius at each zoom step, in meters; the inner ring is half of it
static const uint32_t scales[] = { 250u, 500u, 1000u, 2000u, 5000u, 10000u, 20000u, 50000u, 100000u, 200000u,
	500000u };
#define N_SCALES	((uint8_t)(sizeof scales / sizeof scales[0]))
#define LEGEND_MS	4000u		// the key legend after opening
#define STALE_MS	(30u * 60000u)	// a position older than this is drawn dim
#define RELISTEN_MS	1500u		// tracking dropped (PTT, a refusal): asked for again after this long idle

static struct {
	uint8_t phase, mode, pick;
	uint8_t zoom;			// index in scales
	bool listening;			// we asked the radio for the APRS frequency
	int32_t pan_e, pan_n;		// the view's center from us, meters east and north
	uint32_t open_ms;
	uint32_t rx_seen;		// aprs_view_t.rx_frames at the last notice
	uint32_t off_ms;		// tracking wanted but the radio wasn't listening since (0: listening)
	char focus[AX25_CALL_LEN + 4];	// the focused station's call ("" none)
} m;

static char notice[48];	// the toast keeps the pointer

// sin x 256 of a whole degree, from a 6 degree table
static int isin(int deg)
{
	static const uint16_t q[16] = { 0, 27, 53, 79, 104, 128, 150, 171, 190, 207, 222, 234, 243, 250, 255, 256 };
	deg %= 360;
	if (deg < 0)
		deg += 360;
	int sign = deg >= 180 ? -1 : 1;
	deg %= 180;
	if (deg > 90)
		deg = 180 - deg;
	int i = deg / 6, r = deg % 6;
	int v = q[i] + (i < 15 ? (q[i + 1] - q[i]) * r / 6 : 0);
	return sign * v;
}

static uint32_t isqrt64(uint64_t v)
{
	uint64_t r = 0, bit = 1ull << 62;
	while (bit > v)
		bit >>= 2;
	while (bit != 0) {
		if (v >= r + bit) {
			v -= r + bit;
			r = (r >> 1) + bit;
		} else {
			r >>= 1;
		}
		bit >>= 2;
	}
	return (uint32_t)r;
}

static void circle(int cx, int cy, int r, color_t c)
{
	int x = r, y = 0, e = 1 - r;
	while (x >= y) {
		gfx_pixel(cx + x, cy + y, c); gfx_pixel(cx - x, cy + y, c);
		gfx_pixel(cx + x, cy - y, c); gfx_pixel(cx - x, cy - y, c);
		gfx_pixel(cx + y, cy + x, c); gfx_pixel(cx - y, cy + x, c);
		gfx_pixel(cx + y, cy - x, c); gfx_pixel(cx - y, cy - x, c);
		y++;
		if (e < 0) {
			e += 2 * y + 1;
		} else {
			x--;
			e += 2 * (y - x) + 1;
		}
	}
}

static void disc(int cx, int cy, int r, color_t c)
{
	int dx = r;
	for (int dy = 0; dy <= r; dy++) {
		while (dx * dx + dy * dy > r * r + r)
			dx--;
		gfx_hline(cx - dx, cy + dy, 2 * dx + 1, c);
		gfx_hline(cx - dx, cy - dy, 2 * dx + 1, c);
	}
}

static bool light_bg(void)
{
	return ((ui_col.bg >> 5) & 0x3Fu) > 0x20u;
}

// Stations magenta, us red (aprs-map.md 5); the text color where there are no colors (a monochrome panel, night red)
static bool colored(void)
{
	return CONFIG_UI_COLOR && gfx_bpp() != 1 && ui_theme_get() != UI_THEME_NIGHT;
}

static color_t station_color(void)
{
	return !colored() ? ui_col.fg : light_bg() ? RGB565(0xB0, 0x00, 0xB0) : RGB565(0xFF, 0x50, 0xFF);
}

static color_t us_color(void)
{
	return !colored() ? ui_col.fg : RGB565(0xE8, 0x20, 0x20);
}

// A station's offset from us in meters (east, north); false: it or we have no position
static bool station_en(const aprs_station_t *s, int32_t *e, int32_t *n, uint32_t *dist, uint16_t *deg)
{
	uint32_t d;
	uint16_t b;
	if (!ui_svc_aprs_range(s, &d, &b))
		return false;
	if (d > 2000000u)
		d = 2000000u;	// past the widest view anyway; keeps the products below in 32 bits
	*e = (int32_t)d * isin(b) / 256;
	*n = (int32_t)d * isin(b + 90) / 256;
	if (dist != NULL)
		*dist = d;
	if (deg != NULL)
		*deg = b;
	return true;
}

// The zoom that shows every station with a position (the widest when one is farther), 10 km when there is none
static uint8_t fit_zoom(void)
{
	uint32_t far = 0;
	aprs_station_t s;
	uint32_t d;
	uint16_t b;
	for (uint8_t i = 0; ui_svc_aprs_station(i, &s); i++) {
		if (ui_svc_aprs_range(&s, &d, &b) && d > far)
			far = d;
	}
	if (far == 0)
		return 5;
	for (uint8_t z = 0; z < N_SCALES; z++) {
		if (scales[z] >= far + far / 8u)
			return z;
	}
	return N_SCALES - 1u;
}

// --- Tracking (aprs-map.md 4) ---

static uint32_t aprs_hz(uint8_t *bw)
{
	aprs_cfg_t c;
	aprs_view_t v;
	ui_svc_aprs_cfg(&c);
	*bw = c.narrow ? RADIO_BW_12K5 : RADIO_BW_25K;
	return ui_svc_aprs_view(&v) ? v.freq_hz : 0;	// the frequency the configuration selects
}

static void listen(bool on)
{
	uint8_t bw = RADIO_BW_25K;
	uint32_t hz = on ? aprs_hz(&bw) : 0;
	if (on && hz == 0) {
		ui_toast(TR(APRS_MAP_TOAST_NO_FREQ, "No APRS frequency: Settings > APRS"));
		m.mode = MODE_POS;
		on = false;
	}
	if (on || m.listening)
		radio_req_aprs_listen(hz, bw);
	m.listening = on;
	m.off_ms = 0;
}

static void start(uint8_t mode)
{
	m.mode = mode;
	m.phase = PH_MAP;
	m.open_ms = ui_st.now_ms;
	listen(mode == MODE_TRACK);
	ui_dirty();
}

// --- Drawing ---

static void sb_scale(sbuf_t *b, uint32_t meters)
{
	if (meters < 1000u) {
		sb_u32(b, meters, 1);
		sb_str(b, " m");
	} else {
		sb_u32(b, meters / 1000u, 1);
		sb_str(b, " km");
	}
	// ... and in miles, to a tenth below 10
	uint32_t tenths = (meters * 10u + 804u) / 1609u;
	sb_str(b, " / ");
	if (tenths < 100u) {
		sb_u32(b, tenths / 10u, 1);
		sb_chr(b, '.');
		sb_u32(b, tenths % 10u, 1);
	} else {
		sb_u32(b, (tenths + 5u) / 10u, 1);
	}
	sb_str(b, " mi");
}

static void draw_choose(int y)
{
	const font_t *f = ui_layout.small;
	static const tr_id_t names[2] = { TRN(APRS_MAP_VALUE_TRACKING, "1 APRS tracking"),
		TRN(APRS_MAP_VALUE_MY_POSITION, "2 My position") };
	static const tr_id_t notes[2] = { TRN(APRS_MAP_BODY_TRACKING, "Listens on APRS"),
		TRN(APRS_MAP_BODY_MY_POSITION, "Stays on this channel") };
	int w = gfx_width();
	// A short panel: the two choices on a line each, without the question and the notes
	bool full = ui_layout.hint_y - y >= f->h + 6 + 2 * (2 * f->h + 10);
	if (full) {
		gfx_text(f, 0, y, TR(APRS_MAP_BODY_HOW, "Open the map with"), ui_col.dim);
		y += f->h + 6;
	}
	for (uint8_t i = 0; i < 2; i++) {
		int h = full ? f->h * 2 + 6 : f->h + 2;
		bool sel = m.pick == i;
		if (sel)
			gfx_round_fill(0, y, w, h, ui_col.focus);
		gfx_text(f, 4, y + 1, tr(names[i]), sel ? ui_col.focus_fg : ui_col.fg);
		if (full)
			gfx_text(ui_layout.tiny, 4, y + 4 + f->h, tr(notes[i]), sel ? ui_col.focus_fg : ui_col.dim);
		y += h + (full ? 4 : 1);
	}
}

static void label_at(int x, int y, int dot, const char *s, color_t c, int w)
{
	const font_t *t = ui_layout.tiny;
	int lw = gfx_text_width(t, s);
	int lx = x + dot + 2;
	if (lx + lw > w)
		lx = x - dot - 2 - lw;
	gfx_text(t, lx, y - t->h / 2, s, c);
}

static void draw_map(int y)
{
	int w = gfx_width();
	const font_t *sm = ui_layout.small;
	int info_h = 2 * (sm->h + 1) + 2;
	int area = ui_layout.hint_y - y - info_h;
	int r = (area < w ? area : w) / 2 - 2;
	bool plot = r >= 16;	// a panel too small for the radar: the lines under it only, at the top
	if (!plot) {
		area = 0;
		r = 1;
	}
	int cx = w / 2, cy = y + area / 2;
	uint32_t scale = scales[m.zoom];
	aprs_view_t av;
	bool have_view = ui_svc_aprs_view(&av);
	bool us = have_view && av.pos_valid;
	color_t st_c = station_color();
	if (plot) {
		gfx_clip(0, y, w, area);
		circle(cx, cy, r, ui_col.line);
		circle(cx, cy, r / 2, ui_col.line);
		gfx_hline(cx - r, cy, 2 * r + 1, ui_col.line);
		gfx_vline(cx, cy - r, 2 * r + 1, ui_col.line);
		gfx_text(ui_layout.tiny, cx + 3, cy - r, "N", ui_col.dim);
	}
	uint8_t n_pos = 0, n_all = 0;
	aprs_station_t s;
	bool focused = false;
	uint32_t f_dist = 0;
	uint16_t f_deg = 0;
	for (uint8_t i = 0; ui_svc_aprs_station(i, &s); i++) {
		n_all++;
		int32_t e, n;
		uint32_t d;
		uint16_t b;
		if (!us || !station_en(&s, &e, &n, &d, &b))
			continue;
		n_pos++;
		int64_t dx = (int64_t)(e - m.pan_e) * r / (int64_t)scale, dy = (int64_t)(n - m.pan_n) * r / (int64_t)scale;
		bool out = dx * dx + dy * dy > (int64_t)r * r;
		if (out) {	// on the ring, hollow: which way it is
			int64_t len = (int64_t)isqrt64((uint64_t)(dx * dx + dy * dy));
			dx = dx * (r - 3) / len;
			dy = dy * (r - 3) / len;
		}
		int px = cx + (int)dx, py = cy - (int)dy;
		bool stale = (uint32_t)(ui_st.now_ms - s.pos_ms) > STALE_MS;
		color_t c = stale ? ui_col.dim : st_c;
		bool is_focus = m.focus[0] && strcmp(m.focus, s.call) == 0;
		if (!plot) {
		} else if (out) {
			circle(px, py, 3, c);
		} else {
			disc(px, py, 3, c);
			label_at(px, py, 3, s.call, c, w);
		}
		if (is_focus) {
			if (plot)
				circle(px, py, 6, ui_col.fg);
			focused = true;
			f_dist = d;
			f_deg = b;
		}
	}
	if (us && plot) {	// us: a red dot, a white rim and a cross
		int64_t dx = -(int64_t)m.pan_e * r / (int64_t)scale, dy = -(int64_t)m.pan_n * r / (int64_t)scale;
		if (dx * dx + dy * dy <= (int64_t)r * r) {
			int px = cx + (int)dx, py = cy - (int)dy;
			disc(px, py, 5, light_bg() ? ui_col.fg : RGB565(0xFF, 0xFF, 0xFF));
			disc(px, py, 4, us_color());
			gfx_hline(px - 7, py, 15, ui_col.fg);
			gfx_vline(px, py - 7, 15, ui_col.fg);
		}
	}
	gfx_clip_off();
	// Under the map: the ring's size and the count, then the focused station or what tracking listens to
	char buf[48];
	sbuf_t b;
	int iy = y + area + 2;
	sb_init(&b, buf, sizeof buf);
	sb_str(&b, TR(APRS_MAP_LABEL_RING, "Ring "));
	sb_scale(&b, scale);
	gfx_text(sm, 0, iy, buf, ui_col.fg);
	sb_init(&b, buf, sizeof buf);
	sb_u32(&b, n_pos, 1);
	if (n_all != n_pos) {
		sb_chr(&b, '/');
		sb_u32(&b, n_all, 1);
	}
	gfx_text(sm, w - gfx_text_width(sm, buf), iy, buf, ui_col.dim);
	iy += sm->h + 1;
	sb_init(&b, buf, sizeof buf);
	color_t c2 = ui_col.dim;
	if (focused) {
		sb_str(&b, m.focus);
		sb_chr(&b, ' ');
		sb_range(&b, f_dist, f_deg);
		c2 = ui_col.fg;
	} else if (m.mode == MODE_TRACK) {
		aprs_cfg_t cfg;
		ui_svc_aprs_cfg(&cfg);
		if (!cfg.rx_on) {
			sb_str(&b, TR(APRS_MAP_WARN_RX_OFF, "APRS receive is off"));
			c2 = ui_col.warn;
		} else {
			uint32_t hz = have_view ? av.freq_hz : 0;
			sb_u32(&b, hz / 1000000u, 1);
			sb_chr(&b, '.');
			sb_u32(&b, hz / 1000u % 1000u, 3);
			sb_str(&b, " MHz");
			if (!ui_view()->aprs_listen)
				sb_str(&b, TR(APRS_MAP_BODY_WAITING, " (waiting)"));
#if CONFIG_SCAN && CONFIG_DUAL_WATCH
			else if (ui_view()->dual_paused)
				sb_str(&b, TR(APRS_MAP_BODY_DUAL_PAUSED, " (A/B paused)"));
#endif
		}
	} else {
		sb_str(&b, TR(APRS_MAP_BODY_ON_THIS_CHANNEL, "On this channel"));
	}
	gfx_text(sm, 0, iy, buf, c2);
	// The keys, for a few seconds after opening
	if (plot && (uint32_t)(ui_st.now_ms - m.open_ms) < LEGEND_MS) {
		const font_t *t = ui_layout.tiny;
		static const tr_id_t lines[] = { TRN(APRS_MAP_LEGEND_ZOOM, "SK1/3 in, SK2/1 out"),
			TRN(APRS_MAP_LEGEND_PAN, "2468 pan, 5 center"),
			TRN(APRS_MAP_LEGEND_OK, "OK station, hold: page"),
			TRN(APRS_MAP_LEGEND_MODE, "0 tracking on / off") };
		int lh = t->h + 2, bh = 4 * lh + 6, by = y + 2;
		gfx_round_fill(4, by, w - 8, bh, ui_col.hint_bg);
		gfx_rect(4, by, w - 8, bh, ui_col.line);
		for (uint8_t i = 0; i < 4; i++)
			gfx_text(t, 8, by + 3 + i * lh, tr(lines[i]), ui_col.fg);
	}
	// Without our own position nothing can be placed: why, under the center (over the legend, which may cover it)
	if (!us) {
		const char *l1 = TR(APRS_MAP_EMPTY_NO_POSITION, "No position yet");
		const char *l2 = TR(APRS_MAP_FIX_POSITION, "Settings > Location");
		const font_t *t = ui_layout.tiny;
		int ty = plot ? cy + 6 : iy + sm->h + 1;
		gfx_fill(0, ty - 1, w, sm->h + t->h + 4, ui_col.bg);
		gfx_text(sm, (w - gfx_text_width(sm, l1)) / 2, ty, l1, ui_col.warn);
		gfx_text(t, (w - gfx_text_width(t, l2)) / 2, ty + sm->h + 2, l2, ui_col.dim);
	}
}

static void map_draw(void)
{
	gfx_clear(ui_col.bg);
	const char *sub = m.phase == PH_CHOOSE ? TR(APRS_MAP_TITLE_MAP, "Map") :
		m.mode == MODE_TRACK ? TR(APRS_MAP_TITLE_TRACKING, "Tracking") : TR(APRS_MAP_TITLE_MY_POSITION, "My position");
	int y = ui_draw_top(ui_view(), &ui_st, "APRS", sub) + 2;
	if (m.phase == PH_CHOOSE)
		draw_choose(y);
	else
		draw_map(y);
	ui_draw_bottom(&ui_st, m.phase == PH_CHOOSE ? TR(APRS_MAP_HINT_CHOOSE, "1 2 pick  OK  Back") :
		TR(APRS_MAP_HINT, "SK1 SK2 zoom  5 center  Back"));
	ui_draw_banner(&ui_st);
}

// --- Keys ---

// The next station nearest first after the focused one (none after the farthest)
static void focus_next(void)
{
	aprs_station_t s;
	uint32_t cur = 0, best = UINT32_MAX;
	bool have_cur = false;
	char best_call[sizeof m.focus] = "";
	int32_t e, n;
	uint32_t d;
	if (m.focus[0] && ui_svc_aprs_station_find(m.focus, &s) && station_en(&s, &e, &n, &cur, NULL))
		have_cur = true;
	for (uint8_t i = 0; ui_svc_aprs_station(i, &s); i++) {
		if (!station_en(&s, &e, &n, &d, NULL))
			continue;
		bool after = !have_cur || d > cur || (d == cur && strcmp(s.call, m.focus) > 0);
		if (after && d < best) {
			best = d;
			str_copy(best_call, sizeof best_call, s.call);
		}
	}
	str_copy(m.focus, sizeof m.focus, best_call);
	if (!m.focus[0] && !have_cur)
		ui_toast(TR(APRS_MAP_TOAST_NO_STATIONS, "No stations with a position"));
}

static void zoom(int dir)
{
	int z = (int)m.zoom + dir;
	if (z < 0 || z >= (int)N_SCALES)
		return;		// past either end: nothing (aprs-map.md 3)
	m.zoom = (uint8_t)z;
}

static bool map_key(const input_event_t *ev)
{
	bool press = ev->gesture == GESTURE_PRESS, rep = ev->gesture == GESTURE_REPEAT;
	if (m.phase == PH_CHOOSE) {
		if (!press && !rep)
			return false;
		switch (ev->action) {
		case ACT_DIGIT_1: start(MODE_TRACK); return true;
		case ACT_DIGIT_2: start(MODE_POS); return true;
		case ACT_SELECT: start(m.pick ? MODE_POS : MODE_TRACK); return true;
		case ACT_NAV_UP: case ACT_NAV_DOWN: m.pick ^= 1u; ui_dirty(); return true;
		default: return false;
		}
	}
	if (ev->action == ACT_SELECT && ev->gesture == GESTURE_LONG) {
		if (m.focus[0])
			ui_aprs_open_station(m.focus);
		return true;
	}
	if (!press && !rep)
		return false;
	int32_t step = (int32_t)(scales[m.zoom] / 4u);
	switch (ev->action) {
	case ACT_DIGIT_3: zoom(-1); break;
	case ACT_DIGIT_1: zoom(1); break;
	case ACT_DIGIT_2: case ACT_NAV_UP: m.pan_n += step; break;
	case ACT_DIGIT_8: case ACT_NAV_DOWN: m.pan_n -= step; break;
	case ACT_DIGIT_4: case ACT_NAV_LEFT: m.pan_e -= step; break;
	case ACT_DIGIT_6: case ACT_NAV_RIGHT: m.pan_e += step; break;
	case ACT_DIGIT_5: m.pan_e = m.pan_n = 0; break;
	case ACT_SELECT:
		if (!press)
			return true;
		focus_next();
		break;
	case ACT_DIGIT_0:
		if (!press)
			return true;
		m.mode = m.mode == MODE_TRACK ? MODE_POS : MODE_TRACK;
		listen(m.mode == MODE_TRACK);
		ui_toast(m.mode == MODE_TRACK ? TR(APRS_MAP_TITLE_TRACKING, "Tracking") :
			 TR(APRS_MAP_TITLE_MY_POSITION, "My position"));
		break;
	default:
		return false;
	}
	ui_dirty();
	return true;
}

static void map_enter(void)
{
	m.phase = PH_CHOOSE;
	m.pick = 0;
	m.pan_e = m.pan_n = 0;
	m.focus[0] = 0;
	m.listening = false;
	m.off_ms = 0;
	m.zoom = fit_zoom();
	aprs_view_t v;
	m.rx_seen = ui_svc_aprs_view(&v) ? v.rx_frames : 0;
}

static void map_leave(void)
{
	if (m.listening)
		listen(false);
	m.phase = PH_CHOOSE;
	ui_svc_side_keys_zoom(false);
}

// Every UI tick (ui_app.c): the side keys zoom while the map is on top; tracking asked for again after PTT; a notice for
// each packet heard while the map shows
void ui_aprs_map_tick(const radio_view_t *v)
{
	bool top = ui_frame()->scr == SCR_APRS_MAP && m.phase == PH_MAP;
	ui_svc_side_keys_zoom(top);
	if (m.phase != PH_MAP)
		return;
	if (m.listening) {
		if (v->aprs_listen || v->state == RS_TX) {
			m.off_ms = 0;
		} else if (m.off_ms == 0) {
			m.off_ms = ui_st.now_ms | 1u;
		} else if ((uint32_t)(ui_st.now_ms - m.off_ms) >= RELISTEN_MS) {
			listen(true);	// PTT talked on the channel, or the radio was busy: back on the APRS frequency
			m.off_ms = ui_st.now_ms | 1u;
		}
	}
	aprs_view_t av;
	if (!ui_svc_aprs_view(&av) || av.rx_frames == m.rx_seen)
		return;
	m.rx_seen = av.rx_frames;
	if (!top)
		return;
	aprs_station_t s, last;
	bool any = false;
	for (uint8_t i = 0; ui_svc_aprs_station(i, &s); i++) {
		if (!any || (int32_t)(s.heard_ms - last.heard_ms) > 0) {
			last = s;
			any = true;
		}
	}
	if (!any)
		return;
	sbuf_t b;
	sb_init(&b, notice, sizeof notice);
	sb_str(&b, "APRS ");
	sb_str(&b, last.call);
	uint32_t d;
	uint16_t deg;
	if (ui_svc_aprs_range(&last, &d, &deg)) {
		sb_chr(&b, ' ');
		sb_range(&b, d, deg);
	}
	ui_toast(notice);
	ui_dirty();
}

const ui_scr_def_t ui_aprs_map_screen = {
	.name = "aprs-map", .flags = SF_FIELD, .key = map_key, .draw = map_draw, .enter = map_enter, .leave = map_leave,
};
#endif
