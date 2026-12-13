// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Two-tone sequential and QCII paging (radio/pager.h, docs/spec/paging.md): the QCII tone plan, the channel record,
// the decoder that watches the received audio for the two tones in order, and the two minute alert that follows.
#include <string.h>
#include "radio/pager.h"
#include "radio/pager_sine.h"
#include "config.h"

#if CONFIG_PAGER

// --- The QCII one plus one plan (docs/spec/paging.md 4) ---
//
// Eight tone groups of ten tones, in Hz x 10, from the standard Quik-Call II tables (Motorola / Midian tone signaling
// charts). Group 3's second tone is 296.5 Hz on the charts this was taken from.
static const uint16_t qcii_plan[8][10] = {
	// Reed group 1
	{ 3490, 3685, 3890, 4108, 4337, 4579, 4835, 5105, 5390, 3305 },
	// Reed group 2
	{ 6009, 6345, 6699, 7073, 7468, 7885, 8325, 8790, 9281, 5691 },
	// Reed group 3
	{ 2885, 2965, 3047, 3130, 9537, 9799, 10069, 10347, 10632, 10924 },
	// Reed group 4
	{ 3396, 3586, 3786, 3998, 4221, 4457, 4705, 4968, 5246, 3217 },
	// Reed group 5
	{ 5848, 6174, 6519, 6883, 7268, 7674, 8102, 8555, 9032, 5539 },
	// Reed group 6
	{ 11534, 11852, 12178, 12514, 12858, 13212, 13576, 13950, 14334, 11225 },
	// Reed group 10
	{ 15135, 15552, 15980, 16420, 16872, 17337, 17815, 18305, 18810, 14729 },
	// Reed group 11
	{ 19890, 20438, 20945, 21556, 22122, 22717, 23346, 24010, 24682, 19302 },
};

// A cap code's first digit picks the group tone A and the group tone B come from (Table 1 of the general encoding
// plan): 1 -> 1/1, 2 -> 2/2, 3 -> 1/2, 4 -> 4/4, 5 -> 5/5, 6 -> 2/1, 7 -> 4/5, 8 -> 5/4, 9 -> 2/4, 0 -> 4/2
static const uint8_t cap_groups[10][2] = {
	{ 4, 2 }, { 1, 1 }, { 2, 2 }, { 1, 2 }, { 4, 4 }, { 5, 5 }, { 2, 1 }, { 4, 5 }, { 5, 4 }, { 2, 4 },
};

// The row of a tone group number in qcii_plan (-1: not a group a cap code uses)
static int plan_row(unsigned group)
{
	switch (group) {
	case 1: return 0;
	case 2: return 1;
	case 3: return 2;
	case 4: return 3;
	case 5: return 4;
	case 6: return 5;
	case 10: return 6;
	case 11: return 7;
	default: return -1;
	}
}

bool pager_qcii_tones(uint16_t cap, uint16_t *a_hz10, uint16_t *b_hz10)
{
	if (cap < PAGER_CAP_MIN || cap > PAGER_CAP_MAX) {
		return false;
	}
	unsigned d = cap / 100u, t = cap / 10u % 10u, u = cap % 10u;
	// A cap code's digits are tone numbers 0-9; tone number 0 is the group's tenth tone
	unsigned ta = t == 0 ? 9u : t - 1u, tb = u == 0 ? 9u : u - 1u;
	int ra = plan_row(cap_groups[d][0]), rb = plan_row(cap_groups[d][1]);
	if (ra < 0 || rb < 0) {
		return false;
	}
	if (a_hz10 != NULL) {
		*a_hz10 = qcii_plan[ra][ta];
	}
	if (b_hz10 != NULL) {
		*b_hz10 = qcii_plan[rb][tb];
	}
	return true;
}

// --- The channel's record (paging.md 3) ---

static uint16_t rd16(const uint8_t *b)
{
	return (uint16_t)(b[0] | (uint16_t)b[1] << 8);
}

static void wr16(uint8_t *b, uint16_t v)
{
	b[0] = (uint8_t)(v & 0xFFu);
	b[1] = (uint8_t)(v >> 8);
}

// A length in PAGER_LEN_UNIT units, rounded, as long as a tone may be programmed for
static unsigned len_units(uint16_t ms)
{
	unsigned u = ((unsigned)ms + PAGER_LEN_UNIT / 2u) / PAGER_LEN_UNIT;
	unsigned max = PAGER_LEN_MAX_MS / PAGER_LEN_UNIT;
	return u > max ? max : u;
}

// The same length in the one byte an older record has for it: 25.5 s at most
static unsigned len_units_u8(uint16_t ms)
{
	unsigned u = len_units(ms);
	return u > 255u ? 255u : u;
}

// A length the record leaves empty: tone A and B take the standard, and tones C and D run tone B's (paging.md 3.1),
// so a page of three or four tones reads as one pair's timing until the operator sets their own
void pager_lengths(pager_cfg_t *cfg)
{
	if (cfg->a_ms == 0 && cfg->a_hz10 != 0) {
		cfg->a_ms = PAGER_STD_A_MS;
	}
	if (cfg->b_ms == 0) {
		cfg->b_ms = PAGER_STD_B_MS;
	}
	if (cfg->c_ms == 0) {
		cfg->c_ms = cfg->b_ms;
	}
	if (cfg->d_ms == 0) {
		cfg->d_ms = cfg->b_ms;
	}
}

bool pager_rec_decode(const uint8_t *v, int len, pager_cfg_t *cfg)
{
	memset(cfg, 0, sizeof *cfg);
	if (v == NULL || len < 1) {
		return false;
	}
	uint8_t b[PAGER_REC_LEN] = { 0 };
	unsigned have = (unsigned)len < PAGER_REC_LEN ? (unsigned)len : PAGER_REC_LEN;
	memcpy(b, v, have);
	unsigned kind = (b[0] >> 1) & 0x03u;
	cfg->kind = (uint8_t)kind;
	cfg->cap = rd16(&b[2]);
	cfg->a_hz10 = rd16(&b[4]);
	cfg->b_hz10 = rd16(&b[6]);
	cfg->a_ms = (uint16_t)(b[8] * PAGER_LEN_UNIT);
	cfg->b_ms = (uint16_t)(b[9] * PAGER_LEN_UNIT);
	// A version 1 record is ten bytes: its bytes 10-13 are not there, so a page it names has two tones, as it did
	unsigned extra = (unsigned)(b[1] & 0x03u);	// 0: A,B; 1: A,B,C; 2: A,B,C,D
	if (extra > 2) {
		return false;
	}
	if (extra >= 1) {
		cfg->c_hz10 = rd16(&b[10]);
	}
	if (extra >= 2) {
		cfg->d_hz10 = rd16(&b[12]);
	}
	// A version 3 record carries each length in sixteen bits, so a tone may run the full PAGER_LEN_MAX_MS: a zero keeps
	// what the older bytes said (or the standard), which is how a record the editor writes still reads on older firmware
	// A version 4 record names the tones the page is sent with, where they differ from the ones it listens for:
	// 0 is the decoder's pair, so every older record pages as it always did
	if (have >= PAGER_REC_LEN) {
		cfg->ea_hz10 = rd16(&b[22]);
		cfg->eb_hz10 = rd16(&b[24]);
		if ((cfg->ea_hz10 != 0 && (cfg->ea_hz10 < PAGER_HZ10_MIN || cfg->ea_hz10 > PAGER_HZ10_MAX)) ||
		    (cfg->eb_hz10 != 0 && (cfg->eb_hz10 < PAGER_HZ10_MIN || cfg->eb_hz10 > PAGER_HZ10_MAX))) {
			return false;		// a tone off the band: not a record this firmware pages with
		}
	}
	if (have >= PAGER_REC_V3_LEN) {
		const uint16_t len16[4] = { rd16(&b[14]), rd16(&b[16]), rd16(&b[18]), rd16(&b[20]) };
		for (int i = 0; i < 4; i++) {
			if (len16[i] > PAGER_LEN_MAX_MS / PAGER_LEN_UNIT) {
				return false;		// longer than a tone may be programmed: not a record this firmware plays
			}
		}
		if (len16[0] != 0) {
			cfg->a_ms = (uint16_t)(len16[0] * PAGER_LEN_UNIT);
		}
		if (len16[1] != 0) {
			cfg->b_ms = (uint16_t)(len16[1] * PAGER_LEN_UNIT);
		}
		cfg->c_ms = (uint16_t)(len16[2] * PAGER_LEN_UNIT);
		cfg->d_ms = (uint16_t)(len16[3] * PAGER_LEN_UNIT);
	}
	if ((b[0] & 0x01u) == 0 || kind == PAGER_OFF) {
		cfg->kind = PAGER_OFF;		// a channel with no pager, or one the CPS switched off
		return true;
	}
	if (kind >= PAGER_KINDS) {
		return false;
	}
	// A cap code belongs to a QCII page: the plan picks that page's two tones. On a two-tone page it is a leftover (the
	// editor's own default, which picking Two-tone used to leave in the record), so the record's tones win and the cap is
	// dropped: throwing the pager away over it leaves the channel deaf, a fault that looks like a radio that can't decode
	if (kind == PAGER_QCII) {
		if (cfg->cap != PAGER_CAP_NONE && !pager_qcii_tones(cfg->cap, &cfg->a_hz10, &cfg->b_hz10)) {
			return false;
		}
	} else {
		cfg->cap = PAGER_CAP_NONE;
	}
	const uint16_t hz[4] = { cfg->a_hz10, cfg->b_hz10, cfg->c_hz10, cfg->d_hz10 };
	for (int i = 0; i < 4; i++) {
		if (hz[i] != 0 && (hz[i] < PAGER_HZ10_MIN || hz[i] > PAGER_HZ10_MAX)) {
			return false;
		}
	}
	// A page's tones come in order: no tone A means tone B alone (a group call), and then nothing follows it
	if (extra >= 1 && (cfg->c_hz10 == 0 || cfg->b_hz10 == 0)) {
		return false;			// it says three or four tones and hasn't got them
	}
	if (extra >= 2 && cfg->d_hz10 == 0) {
		return false;
	}
	if (cfg->a_hz10 == 0 && (cfg->c_hz10 != 0 || cfg->d_hz10 != 0)) {
		return false;			// B alone, or A first: a page's tones are contiguous
	}
	pager_lengths(cfg);
	if (cfg->a_hz10 == 0 && cfg->cap == PAGER_CAP_NONE) {
		cfg->a_ms = 0;			// a group call: tone B alone, and whatever length B has
	}
	if (cfg->b_hz10 == 0) {
		return false;			// nothing to hear
	}
	return true;
}

void pager_rec_encode(const pager_cfg_t *cfg, uint8_t out[PAGER_REC_LEN])
{
	memset(out, 0, PAGER_REC_LEN);
	if (cfg->kind != PAGER_OFF && cfg->kind < PAGER_KINDS) {
		out[0] = (uint8_t)(0x01u | (cfg->kind & 0x03u) << 1);
	}
	// How many tones past A (paging.md 3): 0 for two, 1 for three, 2 for four
	out[1] = (uint8_t)(cfg->d_hz10 != 0 ? 2u : cfg->c_hz10 != 0 ? 1u : 0u);
	// Only a QCII page carries a cap code: a two-tone page's record leaves it 0, so what this writes never leaves the
	// radio a cap code it has to ignore
	out[2] = (uint8_t)(cfg->kind == PAGER_QCII ? cfg->cap & 0xFFu : 0u);
	out[3] = (uint8_t)(cfg->kind == PAGER_QCII ? cfg->cap >> 8 : 0u);
	out[4] = (uint8_t)(cfg->a_hz10 & 0xFFu);
	out[5] = (uint8_t)(cfg->a_hz10 >> 8);
	out[6] = (uint8_t)(cfg->b_hz10 & 0xFFu);
	out[7] = (uint8_t)(cfg->b_hz10 >> 8);
	// The standard lengths are stored as 0, so a record made by hand and one made by the editor read the same; the
	// bytes 8 and 9 hold what an older firmware can (25.5 s at most), and the sixteen bit lengths past them hold the rest
	out[8] = (uint8_t)len_units_u8(cfg->a_ms == PAGER_STD_A_MS || cfg->a_hz10 == 0 ? 0 : cfg->a_ms);
	out[9] = (uint8_t)len_units_u8(cfg->b_ms == PAGER_STD_B_MS ? 0 : cfg->b_ms);
	// The third and fourth tones, only when the record says the page has them (out[1])
	if (out[1] >= 1u) {
		out[10] = (uint8_t)(cfg->c_hz10 & 0xFFu);
		out[11] = (uint8_t)(cfg->c_hz10 >> 8);
	}
	if (out[1] >= 2u) {
		out[12] = (uint8_t)(cfg->d_hz10 & 0xFFu);
		out[13] = (uint8_t)(cfg->d_hz10 >> 8);
	}
	// The four lengths as version 3 holds them: tone A and B keep 0 for the standard, as bytes 8 and 9 do, and tones C
	// and D 0 for tone B's length
	wr16(&out[14], (uint16_t)(cfg->a_ms == PAGER_STD_A_MS || cfg->a_hz10 == 0 ? 0 : len_units(cfg->a_ms)));
	wr16(&out[16], (uint16_t)(cfg->b_ms == PAGER_STD_B_MS ? 0 : len_units(cfg->b_ms)));
	wr16(&out[18], cfg->c_hz10 != 0 ? (uint16_t)len_units(cfg->c_ms) : 0u);
	wr16(&out[20], cfg->d_hz10 != 0 ? (uint16_t)len_units(cfg->d_ms) : 0u);
	// The tones the page is sent with, when the record gives its own (version 4): 0, the decoder's pair
	wr16(&out[22], cfg->ea_hz10);
	wr16(&out[24], cfg->eb_hz10);
}

bool pager_resolve(pager_cfg_t *cfg)
{
	if (cfg->kind == PAGER_OFF || cfg->kind >= PAGER_KINDS) {
		return false;
	}
	if (cfg->kind == PAGER_QCII && cfg->cap != PAGER_CAP_NONE) {
		if (!pager_qcii_tones(cfg->cap, &cfg->a_hz10, &cfg->b_hz10)) {
			return false;
		}
	}
	pager_lengths(cfg);
	if (cfg->a_hz10 == 0) {
		cfg->a_ms = 0;
	}
	if (cfg->b_hz10 < PAGER_HZ10_MIN || cfg->b_hz10 > PAGER_HZ10_MAX) {
		return false;
	}
	if (cfg->a_hz10 != 0 && (cfg->a_hz10 < PAGER_HZ10_MIN || cfg->a_hz10 > PAGER_HZ10_MAX)) {
		return false;
	}
	if (cfg->c_hz10 != 0 && (cfg->c_hz10 < PAGER_HZ10_MIN || cfg->c_hz10 > PAGER_HZ10_MAX)) {
		return false;
	}
	if (cfg->d_hz10 != 0 && (cfg->d_hz10 < PAGER_HZ10_MIN || cfg->d_hz10 > PAGER_HZ10_MAX)) {
		return false;
	}
	if ((cfg->c_hz10 != 0 && cfg->a_hz10 == 0) || (cfg->d_hz10 != 0 && (cfg->c_hz10 == 0 || cfg->a_hz10 == 0))) {
		return false;			// a page's tones are contiguous, A first
	}
	return true;
}

// --- The steps a page is sent with, and the alert's beeps (paging.md 3, 5) ---

uint8_t pager_page_steps(const pager_cfg_t *cfg, uint16_t gap_ms, uint16_t delay_ms, beep_seg_t out[PAGER_STEPS_MAX])
{
	pager_cfg_t c = *cfg;
	if (!pager_resolve(&c)) {
		return 0;
	}
	// What a page sends is its first two tones, as the encode section of a Kenwood's page sends: tone A for the 1st tone
	// duration, a gap if one is set, then tone B (the single tone, for a group call) (paging.md 3)
	uint8_t m = 0;
	// What goes out is the page's encode pair where the record gives one (a Kenwood's Encode tones), else the pair it
	// listens for: a page that sends its own tones still opens on the ones it is decoded by
	const uint16_t ea = c.ea_hz10 != 0 ? c.ea_hz10 : c.a_hz10;
	const uint16_t eb = c.eb_hz10 != 0 ? c.eb_hz10 : c.b_hz10;
	if (delay_ms != 0) {
		out[m].hz = 0;			// the lead-in: the far pager's decoder has to open on silence
		out[m].ms = delay_ms;
		m++;
	}
	if (ea != 0 && c.a_ms != 0) {
		out[m].hz = ea / 10u;
		out[m].ms = c.a_ms;
		m++;
		if (gap_ms != 0) {
			out[m].hz = 0;
			out[m].ms = gap_ms;
			m++;
		}
	}
	out[m].hz = eb / 10u;
	out[m].ms = c.b_ms;
	m++;
	return m;
}

// The sound the operator programmed (PAGER_ALERT_TONES tones, 0: the build's own), and the steps it plays as
static beep_seg_t g_alert_snd[PAGER_ALERT_TONES];
static uint8_t g_alert_n;

// --- The page as PCM, for the board's FM transmit path (hal_afsk.h tx_gen_start) ---
//
// The tones go out as samples rather than through the modem's tone generator (hal_radio.h tx_tone) because a page's
// tones are voice band, 288.5 Hz to 2468.2 Hz, and that generator's deviation field tops out near 1.5 kHz: a pager,
// and this radio's own decoder on a second radio, want the 2.5 to 3 kHz an FM page is normally sent at. The same path
// APRS and the MDC burst use carries it, so a board that sends those sends a page.

// sin(2 pi ph / 2^32) in Q15, from the quarter table
static int32_t sine_q15(uint32_t ph)
{
	uint32_t i = ph >> 24;		// 0..255: 256 steps to the cycle, so the top 8 bits index the quarter table
	uint32_t q = i & 63u;
	int32_t v;
	switch (i >> 6) {
	case 0: v = pager_sin_q15[q]; break;			// 0 to 90 degrees
	case 1: v = pager_sin_q15[64u - q]; break;		// 90 to 180
	case 2: v = -pager_sin_q15[q]; break;			// 180 to 270
	default: v = -pager_sin_q15[64u - q]; break;		// 270 to 360
	}
	return v;
}

static void gen_step(pager_gen_t *g, uint8_t i)
{
	g->i = i;
	g->pos = 0;
	g->step_n = (uint32_t)g->seg[i].ms * g->fs / 1000u;
	// The phase carries over the step boundary: two tones that meet join without a click
	g->dp = g->seg[i].hz == 0 ? 0u : (uint32_t)(((uint64_t)g->seg[i].hz << 32) / g->fs);
}

void pager_gen_begin(pager_gen_t *g, const beep_seg_t *segs, uint8_t n, uint32_t fs_hz, int16_t amp)
{
	memset(g, 0, sizeof *g);
	g->seg = segs;
	g->n = n;
	g->fs = fs_hz != 0 ? fs_hz : 8000u;
	g->amp = amp;
	if (n == 0 || segs == NULL) {
		return;
	}
	gen_step(g, 0);
	g->running = true;
}

uint16_t pager_gen_samples(pager_gen_t *g, int16_t *out, uint16_t max)
{
	if (!g->running || out == NULL) {
		return 0;
	}
	// 2 ms of ramp at each tone's edges (beep.c's RAMP_SAMPLES at 8 kHz): a page starts and stops without a click
	uint32_t ramp = g->fs / 500u;
	uint16_t k = 0;
	while (k < max) {
		if (g->pos >= g->step_n) {
			if ((uint8_t)(g->i + 1u) >= g->n) {
				g->running = false;
				break;
			}
			gen_step(g, (uint8_t)(g->i + 1u));
		}
		int32_t a = g->amp;
		if (g->seg[g->i].hz != 0 && ramp != 0) {
			uint32_t left = g->step_n - g->pos;
			if (g->pos < ramp) {
				a = (int32_t)((int64_t)g->amp * g->pos / ramp);
			} else if (left < ramp) {
				a = (int32_t)((int64_t)g->amp * left / ramp);
			}
		}
		out[k++] = (int16_t)(g->seg[g->i].hz == 0 ? 0 : (int32_t)(((int64_t)sine_q15(g->ph) * a) >> 15));
		g->ph += g->dp;
		g->pos++;
	}
	return k;
}

bool pager_alert_rec_decode(const uint8_t *v, int len, beep_seg_t out[PAGER_ALERT_TONES], uint8_t *n)
{
	uint8_t b[PAGER_ALERT_REC_LEN];
	if (len < 1) {
		return false;
	}
	memset(b, 0, sizeof b);
	memcpy(b, v, (unsigned)len < PAGER_ALERT_REC_LEN ? (unsigned)len : PAGER_ALERT_REC_LEN);
	uint8_t count = b[0];
	if (count < 1 || count > PAGER_ALERT_TONES) {
		return false;
	}
	uint32_t total = 0;
	for (uint8_t i = 0; i < count; i++) {
		const uint8_t *f = &b[1u + 4u * i];
		uint16_t hz = (uint16_t)(f[0] | f[1] << 8);
		uint16_t ms = (uint16_t)(f[2] | f[3] << 8);
		if (hz < PAGER_ALERT_HZ_MIN || hz > PAGER_ALERT_HZ_MAX || ms < PAGER_ALERT_MS_MIN || ms > PAGER_ALERT_MS_MAX) {
			return false;
		}
		total += ms;
		out[i].hz = hz;
		out[i].ms = ms;
	}
	if (total > PAGER_ALERT_TOTAL_MS) {
		return false;
	}
	*n = count;
	return true;
}

void pager_alert_sound_set(const beep_seg_t *segs, uint8_t n)
{
	if (segs == NULL || n == 0 || n > PAGER_ALERT_TONES) {
		g_alert_n = 0;
		return;
	}
	memcpy(g_alert_snd, segs, (unsigned)n * sizeof g_alert_snd[0]);
	g_alert_n = n;
}

uint8_t pager_alert_steps(beep_seg_t out[PAGER_ALERT_STEPS])
{
	if (g_alert_n != 0) {
		memcpy(out, g_alert_snd, (unsigned)g_alert_n * sizeof out[0]);
		return g_alert_n;
	}
	// The build's own: three beeps, the Minitor's beep alert, short and repeated while the screen flashes
	static const beep_seg_t beeps[PAGER_ALERT_STEPS] = {
		{ 1000, 180 }, { 0, 120 }, { 1000, 180 }, { 0, 120 }, { 1000, 180 }, { 0, 400 },
	};
	memcpy(out, beeps, sizeof beeps);
	return PAGER_ALERT_STEPS;
}

// --- The decoder ---

#define PAGER_SHARE_Q16		26214	// 30% of the window's energy in the tone bin: a page is a loud single tone
#define PAGER_MIN_RMS		24	// a quieter window is noise, never a tone

// The highest level and the best tone share seen since the pager was last armed: what the Diagnostics screen's probe
// line reads back (pager_probe). The highest, not the last window's, because the screen is read after the page
static uint16_t probe_peak, probe_share;

// The share of a window's energy in one bin: 2 |X|^2 / (n E). energy is the window's sum of x^2 / 1024
static int32_t tone_share(int32_t s1, int32_t s2, int32_t coef, uint32_t n, uint32_t energy)
{
	if (energy == 0 || n == 0) {
		return 0;
	}
	// The power is past what an integer product holds at full scale, so the share is taken in floating point: one
	// division a window, off the per-sample path
	double a = (double)s1, b = (double)s2;
	double p = a * a + b * b - (double)coef / 32768.0 * a * b;
	if (p <= 0.0) {
		return 0;
	}
	double share = 2.0 * p / ((double)n * (double)energy * 1024.0);
	if (share >= 1.0) {
		return 65536;
	}
	return (int32_t)(share * 65536.0);
}

// cos(x) for any x, without libm (as drivers/rf/subaudio/subaudio_rx.c does for its own bins): the argument reduced
// into [-pi, pi], then the Taylor series, which converges to well under a Hz of bin error at sixteen terms
static double pager_cos(double x)
{
	const double two_pi = 6.283185307179586;
	while (x > 3.141592653589793) {
		x -= two_pi;
	}
	while (x < -3.141592653589793) {
		x += two_pi;
	}
	double x2 = x * x, term = 1.0, sum = 1.0;
	for (int i = 1; i < 16; i++) {
		term *= -x2 / ((double)(2 * i - 1) * (double)(2 * i));
		sum += term;
	}
	return sum;
}

static int32_t coef_q15(double hz, uint32_t fs)
{
	double w = 6.283185307179586 * hz / (double)fs;
	double c = 2.0 * pager_cos(w) * 32768.0;
	if (c > 32767.0 * 2.0) {
		c = 32767.0 * 2.0;
	}
	if (c < -32767.0 * 2.0) {
		c = -32767.0 * 2.0;
	}
	return (int32_t)(c < 0 ? c - 0.5 : c + 0.5);
}

static void tone_window_reset(pager_rx_t *r, uint8_t k)
{
	r->n[k] = 0;
	r->energy[k] = 0;
	for (uint8_t b = 0; b < PAGER_BINS; b++) {
		r->s1[k][b] = r->s2[k][b] = 0;
	}
}

void pager_rx_reset(pager_rx_t *r)
{
	r->state = PAGER_RX_IDLE;
	r->idx = 0;
	r->hit = 0;
	for (uint8_t k = 0; k < PAGER_TONES_MAX; k++) {
		tone_window_reset(r, k);
	}
	r->tn = 0;
	r->wpeak = 0;
	r->ms = 0;
	r->quiet_ms = 0;
	r->at_ms = 0;
}

void pager_rx_start(pager_rx_t *r, const pager_cfg_t *cfg, uint32_t fs_hz)
{
	memset(r, 0, sizeof *r);
	probe_peak = 0;
	probe_share = 0;
	r->fs = fs_hz != 0 ? fs_hz : 8000u;
	if (cfg == NULL) {
		return;
	}
	pager_cfg_t c = *cfg;
	if (!pager_resolve(&c)) {
		return;
	}
	// The tones in the order they come, with the length each must run: tone A for its own, the rest for tone B's
	uint16_t hz[PAGER_TONES_MAX], need[PAGER_TONES_MAX];
	uint8_t n = 0;
	if (c.a_hz10 != 0 && c.a_ms != 0) {
		hz[n] = c.a_hz10;
		need[n] = c.a_ms;
		n++;
	}
	hz[n] = c.b_hz10;
	need[n] = c.b_ms;
	n++;
	if (c.c_hz10 != 0) {
		hz[n] = c.c_hz10;
		need[n] = c.c_ms;
		n++;
	}
	if (c.d_hz10 != 0) {
		hz[n] = c.d_hz10;
		need[n] = c.d_ms;
		n++;
	}
	r->tones = n;
	for (uint8_t i = 0; i < n; i++) {
		r->hz10[i] = hz[i];
		uint16_t half = (uint16_t)(need[i] / 2u);
		r->need_ms[i] = half > PAGER_MIN_TONE_MS ? half : PAGER_MIN_TONE_MS;
		double f = hz[i] / 10.0, d = f * (double)PAGER_SPREAD_PPM / 1e6;
		r->coef[i][0] = coef_q15(f - d, r->fs);
		r->coef[i][1] = coef_q15(f, r->fs);
		r->coef[i][2] = coef_q15(f + d, r->fs);
		uint32_t w = (uint32_t)((double)r->fs * PAGER_CYCLES / f + 0.5);
		r->win[i] = (uint16_t)(w < 16u ? 16u : w > 2000u ? 2000u : w);	// 2000: the energy's sum stays in 32 bits
	}
	r->tick = (uint16_t)(r->fs * PAGER_TICK_MS / 1000u);
	if (r->tick == 0) {
		r->tick = 1;
	}
	pager_rx_reset(r);
}

bool pager_rx_armed(const pager_rx_t *r)
{
	return r->tones != 0 && r->tick != 0;
}

// Tone k's window is full: does it hold the tone (any of its three bins)?
static void tone_window_decide(pager_rx_t *r, uint8_t k)
{
	uint32_t n = r->n[k];
	int32_t best = 0;
	for (uint8_t b = 0; b < PAGER_BINS; b++) {
		int32_t sh = tone_share(r->s1[k][b], r->s2[k][b], r->coef[k][b], n, r->energy[k]);
		if (sh > best) {
			best = sh;
		}
	}
	// The floor: PAGER_MIN_RMS over the window, in the energy's x^2 / 1024 units
	uint32_t floor_e = (uint32_t)((uint64_t)n * PAGER_MIN_RMS * PAGER_MIN_RMS / 1024u);
	bool on = r->energy[k] > floor_e && best >= PAGER_SHARE_Q16;
	r->hit = (uint8_t)(on ? r->hit | (1u << k) : r->hit & ~(1u << k));
	uint16_t pct = (uint16_t)((uint32_t)best * 100u / 65536u);
	if (r->energy[k] > floor_e && pct > probe_share) {
		probe_share = pct;	// the nearest any window came to one of the page's tones
	}
	tone_window_reset(r, k);
}

// Every PAGER_TICK_MS: the sequence, from each tone's last window
static void tick_decide(pager_rx_t *r)
{
	uint32_t ms = PAGER_TICK_MS;
	bool any = r->hit != 0;
	if (r->wpeak > probe_peak) {
		probe_peak = r->wpeak;		// the loudest sample the decoder has been fed since it was armed
	}
	r->wpeak = 0;
	if (any) {
		r->quiet_ms = 0;
	} else {
		r->quiet_ms = (uint16_t)(r->quiet_ms + ms);
		// A page's tones may be up to PAGER_AB_WINDOW_MS apart once the first has run (a console's Delay, this radio's
		// own gap key); a tone that stops for PAGER_RESET_MS with nothing heard yet restarts the sequence
		bool ran = r->state != PAGER_RX_IDLE && r->ms >= r->need_ms[r->idx];
		uint32_t reset = ran ? PAGER_AB_WINDOW_MS : PAGER_RESET_MS;
		if (r->quiet_ms > reset) {
			r->state = PAGER_RX_IDLE;
			r->idx = 0;
			r->ms = 0;
		}
	}
	bool h0 = (r->hit & 1u) != 0;
	switch (r->state) {
	case PAGER_RX_IDLE:
		if (h0) {
			r->idx = 0;
			r->ms = ms;
			r->state = r->tones > 1 ? PAGER_RX_A : PAGER_RX_B;
		}
		break;
	case PAGER_RX_A:
	case PAGER_RX_B: {
		bool here = (r->hit & (1u << r->idx)) != 0;
		// A tone keeps running through a dropout shorter than PAGER_RESET_MS: a digital voice path rebuilds a tone
		// from its vocoder's harmonics, and the pitch it lands on wanders a few percent frame to frame, so a P25 or
		// DMR page's tone is in its bin only part of the time (paging.md 2.1). Counting only the windows it was in
		// left a 3 s tone B short of its 1.5 s and the page unheard
		if (here || (!any && r->quiet_ms < PAGER_RESET_MS)) {
			r->ms += ms;
		}
		// The tone being run is long enough: the next one, or (on the last) the page heard. The next tone's window is
		// the one that names it, so the sequence is the order the tones come in, not the length of the first alone
		if (r->ms >= r->need_ms[r->idx]) {
			if (r->idx + 1u < r->tones) {
				if (r->hit & (1u << (r->idx + 1u))) {
					r->idx++;
					r->ms = ms;
					r->state = r->idx + 1u < r->tones ? PAGER_RX_A : PAGER_RX_B;
				}
			} else if (here) {
				r->state = PAGER_RX_HEARD;
				r->at_ms = (uint32_t)((uint64_t)r->samples * 1000u / r->fs);
			}
		}
		break;
	}
	default:
		break;
	}
}

void pager_rx_feed(pager_rx_t *r, const int16_t *pcm, int n)
{
	if (!pager_rx_armed(r) || pcm == NULL) {
		return;
	}
	if (r->state == PAGER_RX_HEARD) {
		r->samples += (uint32_t)n;	// held until pager_rx_take: only the time goes on
		return;
	}
	for (int i = 0; i < n; i++) {
		int32_t x = pcm[i];
		int32_t ax = x < 0 ? -x : x;
		if (ax > r->wpeak) {
			r->wpeak = (uint16_t)(ax > 0xFFFF ? 0xFFFF : ax);	// the diagnostics' level line
		}
		uint32_t e = (uint32_t)(x * x) >> 10;
		for (uint8_t k = 0; k < r->tones && k < PAGER_TONES_MAX; k++) {
			for (uint8_t b = 0; b < PAGER_BINS; b++) {
				int32_t s = x + (int32_t)(((int64_t)r->coef[k][b] * r->s1[k][b]) >> 15) - r->s2[k][b];
				r->s2[k][b] = r->s1[k][b];
				r->s1[k][b] = s;
			}
			r->energy[k] += e;
			if (++r->n[k] >= r->win[k]) {
				tone_window_decide(r, k);
			}
		}
		r->samples++;
		if (++r->tn >= r->tick) {
			r->tn = 0;
			tick_decide(r);
			if (r->state == PAGER_RX_HEARD) {
				r->samples += (uint32_t)(n - 1 - i);
				return;
			}
		}
	}
}

bool pager_rx_take(pager_rx_t *r)
{
	if (r->state != PAGER_RX_HEARD) {
		return false;
	}
	pager_rx_reset(r);
	return true;
}

pager_rx_state_t pager_rx_state(const pager_rx_t *r)
{
	return (pager_rx_state_t)r->state;
}

// --- The radio's pager bank ---
// The channel's codes (up to PAGER_CODES_MAX), each decoded off the same audio: one decoder per code, because the codes
// of a dispatch channel are the department's several stations and any of them may come (paging.md 3.1). A matched code
// costs nothing more: pager_rx_feed leaves a HEARD decoder alone until the radio task takes the page

static pager_rx_t g_rx[PAGER_CODES_MAX];
static pager_cfg_t g_cfg[PAGER_CODES_MAX];
static uint8_t g_code[PAGER_CODES_MAX];	// the codeplug pager index each code was read from
static uint8_t g_n;			// codes in the bank
static uint8_t g_hit;			// the code the page heard last came on
static bool g_armed;
static bool g_alert;
static bool g_have_page;
static uint32_t g_page_at;
static uint32_t g_alert_from;
static uint32_t g_heard, g_alerts, g_blocks, g_dropped;

void pager_use_codes(const pager_cfg_t *cfgs, const uint8_t *codes, uint8_t n, uint32_t fs_hz)
{
	pager_alert_dismiss();
	g_armed = false;
	g_have_page = false;
	g_hit = 0;
	g_n = 0;
	if (n > PAGER_CODES_MAX) {
		n = PAGER_CODES_MAX;
	}
	if (cfgs == NULL || n == 0) {
		pager_rx_start(&g_rx[0], NULL, fs_hz);
		return;
	}
	for (uint8_t i = 0; i < n; i++) {
		pager_cfg_t c = cfgs[i];
		if (!pager_resolve(&c)) {
			continue;		// a code this firmware can't use pages nobody
		}
		pager_rx_start(&g_rx[g_n], &c, fs_hz);
		if (!pager_rx_armed(&g_rx[g_n])) {
			continue;
		}
		g_cfg[g_n] = c;
		g_code[g_n] = codes != NULL ? codes[i] : g_n;
		g_n++;
	}
	g_armed = g_n != 0;
}

void pager_use(const pager_cfg_t *cfg, uint32_t fs_hz)
{
	pager_use_codes(cfg, NULL, cfg != NULL ? 1u : 0u, fs_hz);
}

bool pager_on(void)
{
	return g_armed;
}

bool pager_audio(const int16_t *pcm, int n)
{
	bool heard = false;
	if (!g_armed) {
		return false;
	}
	g_blocks++;
	for (uint8_t i = 0; i < g_n; i++) {
		pager_rx_state_t was = pager_rx_state(&g_rx[i]);
		pager_rx_feed(&g_rx[i], pcm, n);
		heard = heard || (was != PAGER_RX_HEARD && pager_rx_state(&g_rx[i]) == PAGER_RX_HEARD);
	}
	return heard;
}

bool pager_poll(uint32_t now_ms)
{
	bool changed = false;
	bool got = false;
	// Every code that matched: the first names the page, the rest are pages heard while the screen is already
	// flashing (pager_stats' dropped)
	for (uint8_t i = 0; i < g_n; i++) {
		if (!pager_rx_take(&g_rx[i])) {
			continue;
		}
		if (!got) {
			got = true;
			g_hit = i;
		} else {
			g_dropped++;
		}
	}
	if (got) {
		g_heard++;
		g_have_page = true;
		g_page_at = now_ms;
		if (!g_alert) {
			g_alert = true;
			g_alert_from = now_ms != 0 ? now_ms : 1;
			g_alerts++;
		} else {
			g_dropped++;		// a page heard while the alert is already up: the screen is already flashing
		}
		changed = true;
	}
	if (g_alert && (uint32_t)(now_ms - g_alert_from) >= PAGER_ALERT_MS) {
		g_alert = false;
		changed = true;
	}
	return changed;
}

bool pager_alert_active(void)
{
	return g_alert;
}

uint32_t pager_alert_left_ms(uint32_t now_ms)
{
	if (!g_alert) {
		return 0;
	}
	uint32_t run = now_ms - g_alert_from;
	return run >= PAGER_ALERT_MS ? 0 : PAGER_ALERT_MS - run;
}

void pager_alert_dismiss(void)
{
	g_alert = false;
}

bool pager_last_page(pager_cfg_t *cfg, uint32_t *now_ms, uint8_t *code)
{
	if (!g_have_page) {
		return false;
	}
	if (cfg != NULL) {
		*cfg = g_cfg[g_hit];
	}
	if (now_ms != NULL) {
		*now_ms = g_page_at;
	}
	if (code != NULL) {
		*code = g_code[g_hit];
	}
	return true;
}

void pager_probe(uint32_t *peak, uint32_t *share)
{
	if (peak != NULL) {
		*peak = probe_peak;
	}
	if (share != NULL) {
		*share = probe_share;
	}
}

void pager_stats(uint32_t *heard, uint32_t *alerts, uint32_t *blocks, uint32_t *dropped)
{
	if (heard != NULL) {
		*heard = g_heard;
	}
	if (alerts != NULL) {
		*alerts = g_alerts;
	}
	if (blocks != NULL) {
		*blocks = g_blocks;
	}
	if (dropped != NULL) {
		*dropped = g_dropped;
	}
}

#endif
