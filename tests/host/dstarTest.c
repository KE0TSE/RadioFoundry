// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// D-STAR (core/dstar): the header's FEC against a known header on air, its decoder through channel errors, the slow
// data both ways (message, header, D-PRS), D-PRS lines; then two engines on two made-up providers whose transmit
// queues feed each other's receivers: a call heard with its header, voice and slow data in order, the end pattern,
// late entry, a stalled encoder, an abort. Then a call through a modeled discriminator tap and the soft modem with
// GMSK (BT 0.5, 1200 Hz) and noise, to where it breaks.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dstar/dstar.h"
#include "dstar/dstar_engine.h"
#include "air/air_syms.h"
#include "air/air_softmodem.h"

static int failures, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t rng_state = 0xBADC0DE;
static uint32_t rng(void)
{
	rng_state ^= rng_state << 13;
	rng_state ^= rng_state >> 17;
	rng_state ^= rng_state << 5;
	return rng_state;
}

// ── Two providers, each other's far end. A chunk is 30 ms of symbols at the session's rate ──
#define CHUNK_MAX	144
#define DEPTH		4
typedef struct {
	air_event_cb_t cb;
	void *ctx;
	bool open, on, begun_ev;
	uint16_t chunk;
	air_tx_chunk_t q[DEPTH];
	uint8_t qn;
	uint32_t underruns, sent_syms, now_us;
	bool keyed;
	uint32_t keyed_violations;
} prov_t;
static prov_t prov[2];

static void ev(prov_t *p, uint8_t kind, const air_chunk_t *c)
{
	air_event_t e = { .kind = kind, .t_us = p->now_us, .chunk = c };

	if (p->cb)
		p->cb(&e, p->ctx);
}

static void deliver(prov_t *to, const uint8_t *syms, uint16_t n)
{
	int8_t soft[CHUNK_MAX];
	air_chunk_t c = { .t_us = to->now_us, .nsyms = n, .sync_at = -1, .hard = syms, .soft = soft };

	for (uint16_t i = 0; i < n; i++)
		soft[i] = (int8_t)(32 * air_sym_level(air_sym_get(syms, i)));
	if (to->open && !to->on)
		ev(to, AIR_EV_RX, &c);
}

static void step(uint8_t i)
{
	prov_t *p = &prov[i], *far = &prov[i ^ 1];

	p->now_us += 30000;
	if (!p->on) {
		if (!far->on) {
			uint8_t noise[CHUNK_MAX / 4];

			for (uint8_t k = 0; k < sizeof(noise); k++)
				noise[k] = (uint8_t)rng();
			deliver(p, noise, p->chunk);
		}
		return;
	}
	if (!p->keyed)
		p->keyed_violations++;
	if (!p->begun_ev) {
		p->begun_ev = true;
		ev(p, AIR_EV_TX_STARTED, NULL);
	}
	if (!p->qn) {
		uint8_t idle[CHUNK_MAX / 4];

		memset(idle, 0x5F, sizeof(idle));
		p->underruns++;
		deliver(far, idle, p->chunk);
		ev(p, AIR_EV_TX_UNDERRUN, NULL);
		return;
	}
	air_tx_chunk_t c = p->q[0];

	memmove(p->q, p->q + 1, (size_t)(--p->qn) * sizeof(c));
	p->sent_syms += c.nsyms;
	deliver(far, c.syms, c.nsyms);
	if (c.flags & AIR_TX_LAST) {
		p->on = false;
		ev(p, AIR_EV_TX_DONE, NULL);
	} else {
		ev(p, AIR_EV_TX_SPACE, NULL);
	}
}

// The board's answer: a 4800 symbols/s profile, receive and transmit
static uint32_t p_fit(const air_profile_t *pr)
{
	return pr->sym_rate == 4800 ? AIR_FIT_RX | AIR_FIT_TX | AIR_FIT_SOFT : 0;
}
static bool p_open(uint8_t i, const air_profile_t *pr, air_event_cb_t cb, void *ctx)
{
	memset(&prov[i], 0, sizeof(prov[i]));
	prov[i].cb = cb;
	prov[i].ctx = ctx;
	prov[i].open = true;
	prov[i].chunk = (uint16_t)(pr->sym_rate * 3 / 100);
	return true;
}
static void p_close(uint8_t i) { prov[i].open = prov[i].on = false; prov[i].cb = NULL; }
static bool p_begin(uint8_t i) { if (!prov[i].qn) return false; prov[i].on = true; prov[i].begun_ev = false; return true; }
static bool p_queue(uint8_t i, const air_tx_chunk_t *c)
{
	if (prov[i].qn == DEPTH)
		return false;
	prov[i].q[prov[i].qn++] = *c;
	return true;
}
static void p_end(uint8_t i) { if (prov[i].qn) prov[i].q[prov[i].qn - 1].flags |= AIR_TX_LAST; }
static void p_abort(uint8_t i) { prov[i].qn = 0; prov[i].on = false; ev(&prov[i], AIR_EV_TX_DONE, NULL); }

#define PROVIDER(i) \
	static bool open##i(const air_profile_t *pr, air_event_cb_t cb, void *ctx) { return p_open(i, pr, cb, ctx); } \
	static void close##i(void) { p_close(i); } \
	static void restart##i(void) { } \
	static bool begin##i(void) { return p_begin(i); } \
	static bool queue##i(const air_tx_chunk_t *c) { return p_queue(i, c); } \
	static uint8_t space##i(void) { return (uint8_t)(DEPTH - prov[i].qn); } \
	static void end##i(void) { p_end(i); } \
	static void abort##i(void) { p_abort(i); } \
	static uint32_t now##i(void) { return prov[i].now_us; } \
	static hal_air_t air##i = { p_fit, open##i, close##i, restart##i, begin##i, queue##i, space##i, end##i, abort##i, \
				    now##i, NULL, NULL, NULL, NULL, 72, DEPTH, 60, 100 };
PROVIDER(0)
PROVIDER(1)


static double gauss(void)
{
	double u = (rng() % 1000000 + 1) / 1000001.0, w = (rng() % 1000000) / 1000000.0;

	return sqrt(-2 * log(u)) * cos(2 * M_PI * w);
}

static void hex_to(const char *hex, uint8_t *out, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		unsigned v;
		sscanf(hex + 2 * i, "%2x", &v);
		out[i] = (uint8_t)v;
	}
}

static dstar_header_t test_header(void)
{
	dstar_header_t h;

	memset(&h, 0, sizeof h);
	h.flag[0] = DSTAR_FLAG1_REPEATER;
	dstar_call_set(h.rpt2, 8, "KE0TSE G");
	dstar_call_set(h.rpt1, 8, "KE0TSE B");
	dstar_call_set(h.ur, 8, "REF030CL");
	dstar_call_set(h.my, 8, "ke0tse");
	dstar_call_set(h.suffix, 4, "D75");
	return h;
}

// ── The header on air ──
static void testHeader(void)
{
	// This header's bytes and its 660 bits on air, from an independent implementation that works with Icom radios
	static const char *raw_hex = "4000004B453054534520474B45305453452042524546303330434C4B4530545345202044373520D342";
	static const char *air_hex = "9CA5FB84CAFA2B105A476D3412F28567226EA0CCD30289229B931BD2230881B30C6FE4643D295FC0926D4E86514A5B21"
				     "A2B46FF50CAE8AFCFB231F5EB364F175EF38123705373E11B4DB9FF00A371E364BA908";
	uint8_t want_raw[41], want_air[83], raw[41], air[83];
	dstar_header_t h = test_header(), g;
	uint16_t errs = 0;

	hex_to(raw_hex, want_raw, sizeof want_raw);
	hex_to(air_hex, want_air, sizeof want_air);
	dstar_header_bytes(&h, raw);
	CHECK(!memcmp(raw, want_raw, sizeof raw), "header bytes and check");
	dstar_header_encode(&h, air);
	CHECK(!memcmp(air, want_air, sizeof air), "header on air");
	CHECK(dstar_header_from_bytes(raw, &g) && !memcmp(&g, &h, sizeof h), "bytes back");
	raw[20] ^= 1;
	CHECK(!dstar_header_from_bytes(raw, &g), "a bad check is caught");

	// Through channel errors: every 23rd bit flipped (29 of 660), and soft values with noise
	int8_t soft[DSTAR_HEADER_BITS];
	for (int i = 0; i < DSTAR_HEADER_BITS; i++)
		soft[i] = ((air[i / 8] >> (i % 8)) & 1) ? 60 : -60;
	for (int i = 0; i < DSTAR_HEADER_BITS; i += 23)
		soft[i] = (int8_t)-soft[i];
	CHECK(dstar_header_decode(soft, &g, &errs) && !memcmp(&g, &h, sizeof h) && errs == 29, "29 bits wrong: corrected %u", errs);
	unsigned ok = 0;
	for (int trial = 0; trial < 200; trial++) {
		for (int i = 0; i < DSTAR_HEADER_BITS; i++) {
			double v = (((air[i / 8] >> (i % 8)) & 1) ? 40 : -40) + 20 * gauss();
			soft[i] = (int8_t)(v > 127 ? 127 : v < -127 ? -127 : v);
		}
		ok += dstar_header_decode(soft, &g, NULL) && !memcmp(&g, &h, sizeof h);
	}
	printf("  header at Eb/N0 about 9 dB (soft, 2.3 %% of the bits wrong): %u of 200 decoded\n", ok);
	CHECK(ok >= 195, "soft decoding at 9 dB: %u of 200", ok);

	// Callsigns
	char t[9];
	dstar_call_get(h.my, 8, t);
	CHECK(!strcmp(t, "KE0TSE") && dstar_call_valid(h.my), "MY as text, a callsign");
	char f[8];
	dstar_call_set(f, 8, "Baofeng");
	CHECK(!dstar_call_valid(f), "a radio name is not a callsign");
	dstar_call_set(f, 8, "N0CALL");
	CHECK(dstar_call_valid(f), "N0CALL is");

	// The opening: bit sync, frame sync, the header
	uint8_t open[120];
	uint16_t n = dstar_opening(&h, 64, open, sizeof open);
	CHECK(n == 64 + 15 + 660 && open[0] == 0x55 && open[7] == 0x55 && open[8] == 0x37 && open[9] == 0x05, "opening");
}

// ── Slow data ──
static void testSlowData(void)
{
	dstar_header_t h = test_header();
	dstar_sd_tx_t t;
	dstar_sd_rx_t r;
	dstar_sd_tx_cfg_t cfg;
	char line[100];
	uint8_t data[3];
	size_t n;

	n = dstar_dprs_build("KE0TSE", "!3944.35N/10454.00W[", line, sizeof line);
	CHECK(n > 0 && !strcmp(line, "$$CRCB015,KE0TSE>APRS,DSTAR*:!3944.35N/10454.00W[\r"), "D-PRS line: %s", line);
	const char *src, *info;
	size_t src_len, info_len;
	CHECK(dstar_dprs_parse(line, n - 1, &src, &src_len, &info, &info_len) && src_len == 6 && !memcmp(src, "KE0TSE", 6) &&
	      info_len == 20 && !memcmp(info, "!3944.35N", 9), "D-PRS parsed");
	line[20] ^= 1;
	CHECK(!dstar_dprs_parse(line, n - 1, &src, &src_len, &info, &info_len), "a bad D-PRS check is caught");
	line[20] ^= 1;

	memset(&cfg, 0, sizeof cfg);
	strcpy(cfg.message, "Hello from Denver");
	cfg.gps = line;
	cfg.gps_len = (uint16_t)n;
	dstar_sd_tx_init(&t, &h, &cfg);
	dstar_sd_rx_init(&r);
	bool msg = false, hdr = false, gps = false;
	for (int f = 0; f < 21 * 8; f++) {
		dstar_sd_tx_next(&t, data);
		bool sync = f % 21 == 0;
		if (sync)
			CHECK(!memcmp(data, dstar_data_sync, 3), "frame %d: the sync", f);
		dstar_sd_rx_frame(&r, data, sync);
		if (!msg && r.message_blocks == 15)
			msg = !strcmp(r.message, "Hello from Denver   ");
		if (!hdr && r.header_ok)
			hdr = !memcmp(&r.header, &h, sizeof h);
		if (!gps && r.gps_lines)
			gps = !strncmp(r.gps, line, n - 1) && strlen(r.gps) == n - 1;
	}
	CHECK(msg && hdr && gps, "slow data: message %d header %d D-PRS %d", msg, hdr, gps);
	CHECK(r.gps_lines >= 1, "D-PRS lines %u", r.gps_lines);
	// The first data frame after the sync: the message's first block (0x40 'H' 'e', scrambled)
	dstar_sd_tx_init(&t, &h, &cfg);
	dstar_sd_tx_next(&t, data);
	dstar_sd_tx_next(&t, data);
	CHECK(data[0] == (0x40 ^ 0x70) && data[1] == ('H' ^ 0x4F) && data[2] == ('e' ^ 0x93), "the message's first block");
}

// ── Two radios ──
#define VMAX	400
typedef struct {
	dstar_engine_t e;
	uint8_t starts, updates, ends;
	dstar_call_t call;
	uint8_t voice[VMAX][DSTAR_VOICE_BYTES];
	uint16_t nvoice;
	uint8_t enc[VMAX][DSTAR_VOICE_BYTES];
	uint16_t enc_made, enc_taken;
} radio_t;
static radio_t r[2];

static void h_start(const dstar_call_t *c, void *ctx) { radio_t *x = ctx; x->starts++; x->call = *c; }
static void h_update(const dstar_call_t *c, void *ctx) { radio_t *x = ctx; x->updates++; x->call = *c; }
static void h_end(void *ctx) { radio_t *x = ctx; x->ends++; }
static void h_voice(const uint8_t v[DSTAR_VOICE_BYTES], void *ctx)
{
	radio_t *x = ctx;

	if (x->nvoice < VMAX)
		memcpy(x->voice[x->nvoice++], v, DSTAR_VOICE_BYTES);
}
static bool h_tx_voice(uint8_t v[DSTAR_VOICE_BYTES], void *ctx)
{
	radio_t *x = ctx;

	if (x->enc_taken == x->enc_made)
		return false;
	memcpy(v, x->enc[x->enc_taken++], DSTAR_VOICE_BYTES);
	return true;
}
static const dstar_engine_hooks_t hooks = { h_start, h_update, h_voice, h_end, h_tx_voice };

static void encode(radio_t *x, uint8_t n)
{
	while (n-- && x->enc_made < VMAX) {
		for (uint8_t k = 0; k < DSTAR_VOICE_BYTES; k++)
			x->enc[x->enc_made][k] = (uint8_t)rng();
		x->enc_made++;
	}
}

static dstar_engine_cfg_t base_cfg(void)
{
	dstar_engine_cfg_t c;

	memset(&c, 0, sizeof c);
	c.tx_header = test_header();
	strcpy(c.message, "Hello from Denver");
	c.preamble_bits = 128;
	return c;
}

static void begin(uint8_t i, const dstar_engine_cfg_t *cfg)
{
	hal_air_t *air = i ? &air1 : &air0;

	memset(&r[i], 0, sizeof(r[i]));
	air->tx_chunk_syms = 144;
	CHECK(dstar_engine_begin(&r[i].e, air, cfg, &hooks, &r[i]), "radio %u begins", i);
}

static void steps(uint16_t n)
{
	while (n--) {
		step(0);
		step(1);
	}
}

// Radio 0 transmits for n_key periods of 30 ms (the encoder makes 3 frames per 2 periods, none in stall_from..to)
static uint16_t over(uint16_t n_key, uint16_t stall_from, uint16_t stall_to, uint16_t rx_from)
{
	uint16_t n = 0;

	CHECK(dstar_engine_tx_prepare(&r[0].e), "the opening is queued");
	CHECK(dstar_engine_tx_state(&r[0].e) == AIR_TX_PRIMING && !prov[0].on, "primed, not sending");
	prov[0].keyed = true;
	CHECK(dstar_engine_tx_go(&r[0].e), "go");
	for (; n < 900; n++) {
		if (rx_from && n == rx_from) {
			dstar_engine_cfg_t cfg = base_cfg();
			begin(1, &cfg);
		}
		if (n == n_key)
			dstar_engine_tx_stop(&r[0].e);
		if (n < n_key && !(n >= stall_from && n < stall_to))
			encode(&r[0], (uint8_t)(1 + (n & 1)));
		steps(1);
		if (dstar_engine_tx_state(&r[0].e) == AIR_TX_DONE) {
			prov[0].keyed = false;
			dstar_engine_tx_clear(&r[0].e);
			break;
		}
	}
	steps(20);
	return n;
}

// The heard frames against the made ones, in order, silence between them filler. Returns how many are wrong
static uint16_t check_order(const radio_t *rx, const radio_t *tx, uint16_t *first)
{
	uint16_t bad = 0, k = 0, i = 0;

	while (i < rx->nvoice && !memcmp(rx->voice[i], dstar_voice_silence, DSTAR_VOICE_BYTES))
		i++;
	while (k < tx->enc_made && i < rx->nvoice && memcmp(rx->voice[i], tx->enc[k], DSTAR_VOICE_BYTES))
		k++;
	*first = k;
	for (; i < rx->nvoice; i++) {
		if (!memcmp(rx->voice[i], dstar_voice_silence, DSTAR_VOICE_BYTES))
			continue;
		if (k >= tx->enc_made || memcmp(rx->voice[i], tx->enc[k++], DSTAR_VOICE_BYTES))
			bad++;
	}
	return bad;
}

static void testCall(void)
{
	dstar_engine_cfg_t cfg = base_cfg();
	dstar_engine_view_t v;
	uint16_t n, first, bad;
	char t[9];

	CHECK(dstar_engine_fit(&air0) == (AIR_FIT_RX | AIR_FIT_TX | AIR_FIT_SOFT) && dstar_engine_fit(NULL) == 0, "fit");
	begin(0, &cfg);
	begin(1, &cfg);
	steps(20);
	CHECK(r[0].starts == 0 && r[1].starts == 0, "noise starts no call");

	n = over(100, 0, 0, 0);
	CHECK(n > 100 && n < 110, "the over ended %u periods after 100", n);
	CHECK(prov[0].underruns == 0 && prov[0].keyed_violations == 0 && r[0].e.session.stats.tx_underruns == 0,
	      "underruns %u, keyed outside permission %u", prov[0].underruns, prov[0].keyed_violations);
	dstar_engine_view(&r[0].e, &v);
	CHECK(v.tx == AIR_TX_IDLE && v.tx_calls == 1 && v.tx_filler <= 4, "sender's view: tx %u calls %u filler %u", v.tx,
	      v.tx_calls, v.tx_filler);
	dstar_call_get(r[1].call.header.my, 8, t);
	CHECK(r[1].starts == 1 && r[1].ends == 1 && !r[1].call.late && r[1].call.header_ok && !strcmp(t, "KE0TSE") &&
	      !memcmp(r[1].call.header.ur, "REF030CL", 8), "heard: starts %u ends %u MY %s", r[1].starts, r[1].ends, t);
	CHECK(!strcmp(r[1].call.message, "Hello from Denver   ") && r[1].call.message_blocks == 15, "message: '%s'",
	      r[1].call.message);
	bad = check_order(&r[1], &r[0], &first);
	if (getenv("DBG")) {
		for (uint16_t i = 0; i < r[1].nvoice; i++) {
			int k = -1;
			for (uint16_t j = 0; j < r[0].enc_made; j++)
				if (!memcmp(r[1].voice[i], r[0].enc[j], 9))
					k = j;
			printf("%d ", k);
		}
		printf("\n");
	}
	CHECK(bad == 0 && first == 0 && r[0].enc_taken == r[0].enc_made && r[1].nvoice >= r[0].enc_made &&
	      r[1].nvoice <= r[0].enc_made + 2 + v.tx_filler, "frames made %u heard %u, %u wrong", r[0].enc_made, r[1].nvoice, bad);
	dstar_engine_view(&r[1].e, &v);
	CHECK(!v.rx_active && v.rx_calls == 1 && v.headers == 1 && v.ends == 1, "receiver's view: active %u calls %u headers %u ends %u",
	      v.rx_active, v.rx_calls, v.headers, v.ends);
	CHECK(r[0].starts == 0, "the sender did not hear itself");
	printf("  call: %u voice frames sent, %u heard, over ended %u periods after the key\n", r[0].enc_made, r[1].nvoice, n - 100);

	// The encoder stalls for 300 ms: silence fills in, the air never runs dry
	r[1].starts = r[1].ends = 0;
	r[1].nvoice = 0;
	r[0].enc_made = r[0].enc_taken = 0;
	over(60, 20, 30, 0);
	dstar_engine_view(&r[0].e, &v);
	CHECK(prov[0].underruns == 0 && v.tx_filler >= 10 && v.tx_filler <= 25, "stall: underruns %u filler %u",
	      prov[0].underruns, v.tx_filler);
	CHECK(r[1].starts == 1 && r[1].ends == 1 && check_order(&r[1], &r[0], &first) == 0, "stall: starts %u ends %u",
	      r[1].starts, r[1].ends);

	// Late entry: radio 1 opens 1 s into the over. It joins at a data sync and learns MY from the slow data
	dstar_engine_end(&r[1].e);
	r[0].enc_made = r[0].enc_taken = 0;
	over(150, 0, 0, 33);
	bad = check_order(&r[1], &r[0], &first);
	dstar_call_get(r[1].call.header.my, 8, t);
	printf("  late entry at 990 ms: first frame heard %u of %u, %u wrong, MY %s from the slow data\n", first, r[0].enc_made,
	       bad, t);
	CHECK(r[1].starts == 1 && r[1].call.late && r[1].ends == 1 && bad == 0 && first >= 40 && first <= 40 + 21 + 5 &&
	      r[1].call.header_ok && !strcmp(t, "KE0TSE"), "late entry: starts %u late %u first %u header %u", r[1].starts,
	      r[1].call.late, first, r[1].call.header_ok);

	// An abort: the air stops at once, the far end's call ends when the signal is lost
	r[1].starts = r[1].ends = 0;
	CHECK(dstar_engine_tx_prepare(&r[0].e), "prime");
	prov[0].keyed = true;
	CHECK(dstar_engine_tx_go(&r[0].e), "go");
	for (n = 0; n < 40; n++) {
		encode(&r[0], 2);
		steps(1);
	}
	dstar_engine_tx_abort(&r[0].e);
	CHECK(dstar_engine_tx_state(&r[0].e) == AIR_TX_DONE, "aborted");
	prov[0].keyed = false;
	dstar_engine_tx_clear(&r[0].e);
	steps(80);
	CHECK(r[1].starts == 1 && r[1].ends == 1, "abort: the far end's call starts %u ends %u", r[1].starts, r[1].ends);

	// No callsign: the engine sends what it is given; the radio core refuses PTT first (radio_dstar.c)
	cfg.tx_inhibit = true;
	dstar_engine_set(&r[0].e, &cfg);
	CHECK(!dstar_engine_tx_prepare(&r[0].e), "inhibit refuses");
	dstar_engine_end(&r[0].e);
	dstar_engine_end(&r[1].e);
}

// ── A call through a modeled discriminator tap and the soft modem (as nxdnEngineTest's channel model) ──
#define FS		240000
#define SPAN		8
#define LEAD		2000
#define LPF_HALF	120
#define SYMS_MAX	12000
#define TRIALS		8
#define WAVE_MAX	(SYMS_MAX * 100 + 2 * LEAD)
static double wave[WAVE_MAX];
static uint32_t wave_n;
static int16_t tap[WAVE_MAX / 10];
static uint32_t tap_n;
static uint8_t air[SYMS_MAX];
static uint32_t air_n;


// The transmit pulse: GMSK's frequency pulse, a symbol-long rectangle through a Gaussian filter of BT
// shape_param / 100, DC gain 1
static void modulate(const air_profile_t *p)
{
	static double h[2 * SPAN * 100 + 1];
	int osr = FS / p->sym_rate, n = 2 * SPAN * osr + 1;
	double bt = p->shape_param / 100.0, sigma = sqrt(log(2.0)) / (2 * M_PI * bt), sum = 0;

	for (int i = 0; i < n; i++) {
		double t = (double)(i - SPAN * osr) / osr;	// in symbols
		// rect(-1/2..1/2) convolved with a Gaussian of sigma symbols: the difference of two error functions
		double v = 0.5 * (erf((t + 0.5) / (sqrt(2.0) * sigma)) - erf((t - 0.5) / (sqrt(2.0) * sigma)));
		h[i] = v;
		sum += v;
	}
	for (int i = 0; i < n; i++)
		h[i] *= osr / sum;
	wave_n = LEAD + air_n * (uint32_t)osr + LEAD;
	memset(wave, 0, wave_n * sizeof(double));
	for (uint32_t k = 0; k < air_n; k++) {
		long at = LEAD + (long)k * osr - SPAN * osr;
		double lv = air_sym_level(air[k]) * (p->dev_outer_hz / 3.0);

		for (int i = 0; i < n; i++)
			if (at + i >= 0 && at + i < (long)wave_n)
				wave[at + i] += lv * h[i];
	}
}

// wave[] through the tap: a low-pass at hi_hz, sampled at rate, counts_per_khz, an offset, noise of sigma counts
static void sample_tap(uint32_t rate, double hi_hz, double counts_per_khz, double off, double sigma)
{
	static double lpf[2 * LPF_HALF + 1];
	uint32_t dec = FS / rate;
	double sum = 0;

	for (int i = -LPF_HALF; i <= LPF_HALF; i++) {
		double x = 2 * M_PI * hi_hz / FS * i, w = 0.54 + 0.46 * cos(M_PI * i / LPF_HALF);

		lpf[i + LPF_HALF] = (i ? sin(x) / x : 1) * w;
		sum += lpf[i + LPF_HALF];
	}
	tap_n = 0;
	for (uint32_t j = 7 + LPF_HALF; j + LPF_HALF < wave_n; j += dec) {
		double v = 0;

		for (int i = -LPF_HALF; i <= LPF_HALF; i++)
			v += wave[j + (uint32_t)i] * lpf[i + LPF_HALF];
		v = v / sum / 1000 * counts_per_khz + off + sigma * gauss();
		tap[tap_n++] = (int16_t)lround(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
	}
}


static struct {
	uint32_t starts, ends, voice, voice_bits_bad;
	bool late, header;
} sm;
static uint8_t sm_sent[64][DSTAR_VOICE_BYTES];

static void sm_start(const dstar_call_t *c, void *ctx) { (void)ctx; sm.starts++; sm.late = c->late; sm.header = c->header_ok; }
static void sm_end(void *ctx) { (void)ctx; sm.ends++; }
static void sm_voice(const uint8_t v[DSTAR_VOICE_BYTES], void *ctx)
{
	(void)ctx;
	uint32_t best = 72;

	for (uint8_t k = 0; k < 64; k++) {
		uint32_t d = 0;

		for (uint8_t b = 0; b < DSTAR_VOICE_BYTES; b++)
			d += (uint32_t)__builtin_popcount(v[b] ^ sm_sent[k][b]);
		if (d < best)
			best = d;
	}
	sm.voice++;
	sm.voice_bits_bad += best;
}

static void out_chunk(const air_chunk_t *c, void *ctx)
{
	air_framer_rx(ctx, c);
}

// An FM copy tap as an HR_C6000 board gives it: 8 kHz, the low-pass near 3 kHz
#define TAP_HI		3000

static void put_bits(const uint8_t *b, uint16_t n)
{
	for (uint16_t i = 0; i < n; i++)
		air[air_n++] = ((b[i / 8] >> (i % 8)) & 1) ? 1 : 3;
}

static void testSoftModem(void)
{
	static const double sigmas[] = { 0, 200, 400, 600, 800, 1000, 1200, 1400 };
	static dstar_engine_t e;	// its receive side only: hooks and the framer, without a session
	const air_profile_t *p = &dstar_air_mode.profile;
	dstar_header_t h = test_header();
	static const dstar_engine_hooks_t smh = { sm_start, NULL, sm_voice, sm_end, NULL };
	int last_whole = -1, last_found = -1;
	const int frames = 63;

	// The call: noise ahead, the opening, 63 voice frames with slow data, the end pattern
	air_n = 0;
	for (uint8_t i = 0; i < 64; i++)
		for (uint8_t b = 0; b < DSTAR_VOICE_BYTES; b++)
			sm_sent[i][b] = (uint8_t)rng();
	static uint8_t open[200];
	uint16_t n = dstar_opening(&h, 128, open, sizeof open);
	put_bits(open, n);
	dstar_sd_tx_t sd;
	dstar_sd_tx_cfg_t sdc;
	memset(&sdc, 0, sizeof sdc);
	strcpy(sdc.message, "Soft modem");
	dstar_sd_tx_init(&sd, &h, &sdc);
	for (int f = 0; f < frames; f++) {
		uint8_t data[3];
		dstar_sd_tx_next(&sd, data);
		put_bits(sm_sent[f], 72);
		put_bits(data, 24);
	}
	put_bits(dstar_end_pattern, 48);
	for (uint16_t i = 0; i < 64; i++)
		air[air_n++] = (i & 1) ? 3 : 1;
	modulate(p);
	printf("  soft modem, GMSK 4800 bit/s at 1200 Hz, 8 kHz tap = 2400 counts:\n");
	for (uint8_t si = 0; si < sizeof(sigmas) / sizeof(sigmas[0]); si++) {
		uint32_t whole = 0, found = 0, late = 0, voice = 0, bad = 0, hdr = 0;

		for (uint8_t trial = 0; trial < TRIALS; trial++) {
			static int16_t all[WAVE_MAX / 30 + 20000];
			air_softmodem_t m;
			uint32_t k = 0;

			sample_tap(8000, TAP_HI, 2000, 300, sigmas[si]);
			for (uint32_t j = 0; j < 8000; j++)
				all[k++] = (int16_t)lround(300 + 5000 * gauss());
			for (uint32_t j = 0; j < tap_n; j++)
				all[k++] = tap[j];
			for (uint32_t j = 0; j < 4000; j++)
				all[k++] = (int16_t)lround(300 + 5000 * gauss());
			memset(&sm, 0, sizeof sm);
			memset(&e, 0, sizeof e);
			e.hooks = smh;
			dstar_sd_rx_init(&e.sd);
			air_framer_init(&e.session.fr, &dstar_air_mode, &e, e.frame, e.soft, DSTAR_OPEN_UNIT);
			CHECK(air_softmodem_rx_open(&m, p, 8000, 0, 0, out_chunk, &e.session.fr), "open");
			for (uint32_t from = 0; from < k; from += 256)
				air_softmodem_rx(&m, all + from, (uint16_t)(k - from < 256 ? k - from : 256), 0x10000000u + from * 125u);
			whole += sm.starts == 1 && !sm.late && sm.header && sm.voice >= (uint32_t)frames && sm.ends == 1;
			found += sm.starts >= 1;
			late += sm.starts >= 1 && sm.late;
			hdr += sm.header;
			voice += sm.voice;
			bad += sm.voice_bits_bad;
			if (si < 2)
				CHECK(sm.starts == 1 && !sm.late && sm.header && sm.ends == 1 && sm.voice >= (uint32_t)frames &&
				      sm.voice_bits_bad == 0, "noise %.0f: starts %u header %u voice %u bad bits %u ends %u", sigmas[si],
				      sm.starts, sm.header, sm.voice, sm.voice_bits_bad, sm.ends);
		}
		printf("    noise %4.0f counts: calls whole %u/%u, found %u (%u late), headers %u, voice %3u%% of frames, voice bit errors %5.2f %%\n",
		       sigmas[si], whole, TRIALS, found, late, hdr, voice * 100 / (frames * TRIALS),
		       voice ? 100.0 * bad / (72.0 * voice) : 0.0);
		if (whole == TRIALS && last_whole == si - 1)
			last_whole = si;
		if (found == TRIALS && last_found == si - 1)
			last_found = si;
	}
	printf("    break points: every call whole up to %.0f counts, every call found up to %.0f counts\n",
	       last_whole >= 0 ? sigmas[last_whole] : -1.0, last_found >= 0 ? sigmas[last_found] : -1.0);
	CHECK(last_whole >= 2, "whole calls up to noise %.0f", last_whole >= 0 ? sigmas[last_whole] : -1.0);
}

int main(void)
{
	testHeader();
	testSlowData();
	testCall();
	testSoftModem();
	printf("dstarTest: %d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
