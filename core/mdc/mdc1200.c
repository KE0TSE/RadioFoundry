// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// MDC-1200 (mdc1200.h, docs/spec/mdc1200.md). No libm and no table of the whole waveform: the sine is 64 points and
// the two tone phases are fixed point, so this runs on the radio's own core as happily as on the host.
#include "mdc1200.h"

#include <string.h>

// The sync word, 0x07092A446F, most significant bit first
static const uint8_t sync[5] = { 0x07, 0x09, 0x2A, 0x44, 0x6F };

// sin(2 pi i / 64) x 32767: the burst's carrier table
static const int16_t sine[64] = {
	0, 3212, 6393, 9512, 12539, 15446, 18204, 20787,
	23170, 25329, 27245, 28898, 30273, 31356, 32137, 32609,
	32767, 32609, 32137, 31356, 30273, 28898, 27245, 25329,
	23170, 20787, 18204, 15446, 12539, 9512, 6393, 3212,
	0, -3212, -6393, -9512, -12539, -15446, -18204, -20787,
	-23170, -25329, -27245, -28898, -30273, -31356, -32137, -32609,
	-32767, -32609, -32137, -31356, -30273, -28898, -27245, -25329,
	-23170, -20787, -18204, -15446, -12539, -9512, -6393, -3212,
};

// A byte's bits in the other order: the CRC works on the reversed byte, as a shift register on the wire would see it
static uint8_t flip8(uint8_t v)
{
	uint8_t r = 0;
	for (int i = 0; i < 8; i++) {
		r = (uint8_t)((r << 1) | ((v >> i) & 1u));
	}
	return r;
}

uint16_t mdc_crc(const uint8_t *v, int len)
{
	uint16_t crc = 0;
	for (int i = 0; i < len; i++) {
		uint8_t c = flip8(v[i]);
		for (uint8_t j = 0x80; j; j >>= 1) {
			bool bit = (crc & 0x8000u) != 0;
			crc = (uint16_t)(crc << 1);
			if (c & j) {
				bit = !bit;
			}
			if (bit) {
				crc ^= 0x1021u;
			}
		}
	}
	// Out in the other order, and inverted
	uint16_t r = 0;
	for (int i = 0; i < 16; i++) {
		r = (uint16_t)((r << 1) | ((crc >> i) & 1u));
	}
	return (uint16_t)(r ^ 0xFFFFu);
}

void mdc_codeword(const mdc_msg_t *msg, uint8_t out[MDC_CODE_BYTES])
{
	uint8_t hdr[4] = { msg->op, msg->arg, (uint8_t)(msg->id >> 8), (uint8_t)(msg->id & 0xFFu) };
	uint16_t crc = mdc_crc(hdr, 4);
	uint8_t info[7] = { hdr[0], hdr[1], hdr[2], hdr[3], (uint8_t)(crc & 0xFFu), (uint8_t)(crc >> 8), 0 };

	// The rate 1/2 code: a 7 stage shift register whose parity is taps 0, 2, 5 and 6 (the generator 1 + x^2 + x^5 + x^6).
	// Each information byte's eight bits, least significant first, become one parity byte, so the codeword is the seven
	// information bytes followed by their seven parity bytes
	uint8_t code[MDC_CODE_BYTES];
	memcpy(code, info, 7);
	uint8_t sr = 0;
	for (int i = 0; i < 7; i++) {
		uint8_t p = 0;
		for (int j = 0; j < 8; j++) {
			sr = (uint8_t)((sr << 1) | ((info[i] >> j) & 1u));
			uint8_t b = (uint8_t)(((sr >> 6) ^ (sr >> 5) ^ (sr >> 2) ^ sr) & 1u);
			p |= (uint8_t)(b << j);
		}
		code[7 + i] = p;
	}

	// The interleaver: bit n of the information goes to bit (n % 7) * 16 + (n / 7) of the 112 transmitted bits, which
	// spreads a burst of errors over the code's own bits instead of over one byte. The bits leave most significant first
	uint8_t bits[MDC_CODE_BYTES];
	memset(bits, 0, sizeof(bits));
	for (int n = 0; n < 112; n++) {
		uint8_t b = (uint8_t)((code[n / 8] >> (n % 8)) & 1u);
		int k = (n % 7) * 16 + (n / 7);
		if (b) {
			bits[k / 8] |= (uint8_t)(0x80u >> (k % 8));
		}
	}
	memcpy(out, bits, MDC_CODE_BYTES);
}

void mdc_burst_bits(const mdc_msg_t *msg, uint8_t out[MDC_BURST_BITS])
{
	uint8_t code[MDC_CODE_BYTES];
	mdc_codeword(msg, code);

	// Preamble: alternate ones and zeros. Seven bytes of 0x55 give the receiver's clock recovery a run to lock to
	int n = 0;
	for (int i = 0; i < (int)MDC_PREAMBLE_BITS / 8; i++) {
		for (int j = 7; j >= 0; j--) {
			out[n++] = (uint8_t)((0x55u >> j) & 1u);
		}
	}
	// The sync word, then the codeword, most significant bit first
	for (int i = 0; i < 5; i++) {
		for (int j = 7; j >= 0; j--) {
			out[n++] = (uint8_t)((sync[i] >> j) & 1u);
		}
	}
	for (int i = 0; i < (int)MDC_CODE_BYTES; i++) {
		for (int j = 7; j >= 0; j--) {
			out[n++] = (uint8_t)((code[i] >> j) & 1u);
		}
	}

	// XOR precoding: what goes on the air is whether each bit differs from the one before it, the first from a zero
	uint8_t last = 0;
	for (int i = 0; i < (int)MDC_BURST_BITS; i++) {
		uint8_t b = out[i];
		out[i] = (uint8_t)(b ^ last);
		last = b;
	}
}

// --- The burst as a stream (the FM transmitter's generator) ---

void mdc_gen_begin(mdc_gen_t *g, const mdc_msg_t *msg, uint32_t rate_hz, int16_t amp, uint16_t lead_ms)
{
	memset(g, 0, sizeof *g);
	if (msg != NULL) {
		g->msg = *msg;
	}
	if (rate_hz < 4000u || rate_hz > 48000u) {
		return;
	}
	if (lead_ms > MDC_LEAD_MS_MAX) {
		lead_ms = MDC_LEAD_MS_MAX;
	}
	g->rate = rate_hz;
	g->amp = amp;
	g->burst = MDC_PCM_SAMPLES(rate_hz);
	g->lead = (uint16_t)(((uint32_t)rate_hz * lead_ms + 999u) / 1000u);
	g->total = (uint16_t)(g->lead + g->burst);
	mdc_burst_bits(&g->msg, g->bits);
	// Two fixed point accumulators, in 20 fractional bits: one at the bit rate, one at the tone's, which is a mark
	// (1200 Hz, one cycle a bit) or a space (1800 Hz, one and a half)
	const int32_t one = 1 << 20;
	g->bit_inc = (int32_t)(((uint64_t)MDC_BAUD << 20) / rate_hz);
	g->mark_inc = (int32_t)(((uint64_t)MDC_HZ_MARK << 20) / rate_hz);
	g->space_inc = (int32_t)(((uint64_t)MDC_HZ_SPACE << 20) / rate_hz);
	g->bit_acc = one;	// the first sample starts the first bit
}

uint16_t mdc_gen_samples(mdc_gen_t *g, int16_t *out, uint16_t n)
{
	if (out == NULL) {
		return 0;
	}
	const int32_t one = 1 << 20;
	uint16_t k = 0;
	for (; k < n && g->i < g->total; k++, g->i++) {
		if (g->i < g->lead) {
			out[k] = 0;		// the lead-in: a silent carrier, the receiver's mute opens on it
			continue;
		}
		uint16_t j = (uint16_t)(g->i - g->lead);
		g->bit_acc += g->bit_inc;
		while (g->bit_acc >= one) {
			g->bit_acc -= one;
			if (g->bit + 1u < (uint16_t)MDC_BURST_BITS) {
				g->bit++;
			}
		}
		int32_t inc = g->bits[g->bit] ? g->space_inc : g->mark_inc;
		g->ph += inc;
		while (g->ph >= one) {
			g->ph -= one;
		}
		// One cycle of the tone is 64 table points: the table's index is the phase
		int idx = (int)((g->ph * 64) >> 20) & 63;
		int16_t v = (int16_t)(((int32_t)sine[idx] * g->amp) / 32767);
		// A sample either side of the burst is silence, so a radio's modulator starts and stops cleanly
		out[k] = (j == 0 || j == (uint16_t)(g->burst - 1)) ? 0 : v;
	}
	return k;
}

bool mdc_gen_busy(const mdc_gen_t *g)
{
	return g->total != 0 && g->i < g->total;
}

uint16_t mdc_pcm(const mdc_msg_t *msg, uint32_t rate_hz, int16_t amp, int16_t *out, uint16_t max)
{
	if (out == NULL || rate_hz < 4000u || rate_hz > 48000u) {
		return 0;
	}
	uint16_t need = MDC_PCM_SAMPLES(rate_hz);
	if (max < need) {
		return 0;
	}
	mdc_gen_t g;
	mdc_gen_begin(&g, msg, rate_hz, amp, 0);
	return mdc_gen_samples(&g, out, need);
}

// --- The receiver (mdc1200.h) ---

#define MDC_SYNC_WORD	0x07092A446Full	// the sync word as one number: its first bit is the highest
#define MDC_RX_HIST	64u			// the delay line, a power of two: one bit period is 40 samples at 48 kHz
#define MDC_RX_PHASES	4u
#define MDC_RX_MASK40	0xFFFFFFFFFFull

void mdc_rx_init(mdc_rx_t *r, uint32_t fs_hz)
{
	if (fs_hz < 4000u) {
		fs_hz = 4000u;
	}
	if (fs_hz > 48000u) {
		fs_hz = 48000u;
	}
	memset(r, 0, sizeof *r);
	r->fs = fs_hz;
	r->delay = (int32_t)(((uint64_t)fs_hz << 16) / MDC_BAUD);	// 16.16 samples in a bit
	r->bit_inc = MDC_BAUD << 16;
	r->thresh = fs_hz << 16;
	for (uint32_t p = 0; p < MDC_RX_PHASES; p++) {
		r->acc[p] = (uint32_t)(((uint64_t)r->thresh * p) / MDC_RX_PHASES);
	}
}

void mdc_rx_reset(mdc_rx_t *r)
{
	uint32_t fs = r->fs;
	mdc_rx_init(r, fs);
}

// The 112 transmitted bits back into the codeword: bit k of the air is information bit n = (k % 16) * 7 + k / 16 of
// the 14 bytes (the encoder's column interleaver, read backwards)
static void mdc_deinterleave(const uint8_t *bits, uint8_t out[MDC_CODE_BYTES])
{
	memset(out, 0, MDC_CODE_BYTES);
	for (int k = 0; k < (int)MDC_CODE_BITS; k++) {
		int n = (k % 16) * 7 + (k / 16);
		if (bits[k]) {
			out[n / 8] |= (uint8_t)(1u << (n % 8));
		}
	}
}

// The codeword's seven information bytes. The code is systematic: the first seven bytes the interleaver carries are the
// information itself, so they are read as received and the CRC decides. A burst that fails is tried again with each of
// its 56 information bits turned over, so one bit the audio got wrong is put right; the parity bytes are there for a
// receiver that does the full trellis, which this one has no RAM to hold (mdc1200.md 5). 57 CRC's is a few hundred cycles
static bool mdc_crc_ok(const uint8_t *got)
{
	uint16_t want = (uint16_t)(got[4] | (uint16_t)got[5] << 8);
	return mdc_crc(got, 4) == want;
}

static bool mdc_decode_bits(const uint8_t *bits, mdc_frame_t *out)
{
	uint8_t code[MDC_CODE_BYTES];
	mdc_deinterleave(bits, code);
	uint8_t got[7];
	memcpy(got, code, sizeof got);	// the systematic half
	if (!mdc_crc_ok(got)) {
		bool fixed = false;
		for (int b = 0; b < 56 && !fixed; b++) {
			got[b / 8] ^= (uint8_t)(1u << (b % 8));
			if (mdc_crc_ok(got)) {
				fixed = true;	// this bit was the wrong one: kept as turned over
			} else {
				got[b / 8] ^= (uint8_t)(1u << (b % 8));
			}
		}
		if (!fixed) {
			return false;
		}
	}
	out->op = got[0];
	out->arg = got[1];
	out->id = (uint16_t)((uint16_t)got[2] << 8 | got[3]);
	return true;
}

// A bit boundary of one of the four clocks: the differential decision, then its cumulative XOR (the burst's precoding),
// then the sync word, then the code
static bool mdc_bit(mdc_rx_t *r, uint32_t p, bool mark, mdc_frame_t *out, uint32_t now_ms)
{
	// A mark is a bit equal to the one before it: the burst's precoding sends a 0 for a mark, a 1 for a space
	uint8_t d = (uint8_t)((mark ? 0u : 1u) ^ r->dprev[p]);
	r->dprev[p] = d;
	if (r->state[p] == 0) {
		// The shift register of the last 40 bits, oldest byte first
		uint8_t carry = d;
		for (int i = 4; i >= 0; i--) {
			uint8_t nc = (uint8_t)(r->sr[p][i] >> 7);
			r->sr[p][i] = (uint8_t)((r->sr[p][i] << 1) | carry);
			carry = nc;
		}
		if (r->nbits[p] < 255u) {
			r->nbits[p]++;	// the register holds the last 40 all the same
		}
		if (r->nbits[p] >= 40u) {
			uint64_t w = 0;
			for (int i = 0; i < 5; i++) {
				w = (w << 8) | r->sr[p][i];
			}
			if ((w & MDC_RX_MASK40) == MDC_SYNC_WORD) {
				r->state[p] = 1;	// locked: the codeword follows
				r->got[p] = 0;
			}
		}
		return false;
	}
	r->bits[p][r->got[p]++] = d;
	if (r->got[p] < MDC_CODE_BITS) {
		return false;
	}
	r->state[p] = 0;
	r->nbits[p] = 0;
	memset(r->sr[p], 0, sizeof r->sr[p]);
	if (!mdc_decode_bits(r->bits[p], out)) {
		// A wrong decision at one bit inverts every bit the differential decoding gives after it, and the codeword is
		// only 112 bits, so each place it could have happened is tried: turn over the rest of the burst from there
		for (uint8_t j = 1; j < (uint8_t)MDC_CODE_BITS; j++) {
			for (uint8_t k = j; k < (uint8_t)MDC_CODE_BITS; k++) {
				r->bits[p][k] ^= 1u;
			}
			if (mdc_decode_bits(r->bits[p], out)) {
				out->at_ms = now_ms;
				return true;
			}
			for (uint8_t k = j; k < (uint8_t)MDC_CODE_BITS; k++) {
				r->bits[p][k] ^= 1u;	// put it back for the next place
			}
		}
		return false;
	}
	out->at_ms = now_ms;
	return true;
}

bool mdc_rx_feed(mdc_rx_t *r, const int16_t *pcm, int n, uint32_t now_ms, mdc_frame_t *out)
{
	if (r->fs == 0) {
		mdc_rx_init(r, 8000u);
	}
	int32_t di = r->delay >> 16;
	int32_t frac = r->delay & 0xFFFF;
	bool got = false;
	for (int i = 0; i < n; i++) {
		int32_t x = pcm[i];
		// The audio's mean is taken out: a DC offset would read as a continuous mark
		r->dc += (x - r->dc) >> 6;
		x -= r->dc;
		r->hist[r->hn & (MDC_RX_HIST - 1u)] = (int16_t)x;
		int32_t a = r->hist[(r->hn + MDC_RX_HIST - (uint32_t)di) & (MDC_RX_HIST - 1u)];
		int32_t b = r->hist[(r->hn + MDC_RX_HIST - (uint32_t)di - 1u) & (MDC_RX_HIST - 1u)];
		int32_t xd = a - (int32_t)(((int64_t)(a - b) * frac) >> 16);
		int32_t prod = (x * xd) >> 8;
		r->hn++;
		for (uint32_t p = 0; p < MDC_RX_PHASES; p++) {
			r->soft[p] += prod;
			r->acc[p] += r->bit_inc;
			if (r->acc[p] >= r->thresh) {
				r->acc[p] -= r->thresh;
				bool mark = r->soft[p] > 0;
				r->soft[p] = 0;
				if (!got && mdc_bit(r, p, mark, out, now_ms)) {
					got = true;	// a burst in this block checked out; the rest of the block still runs the detector
				}
			}
		}
	}
	return got;
}
