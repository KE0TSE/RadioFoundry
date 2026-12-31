// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// MDC-1200 (core/mdc/mdc1200.c, docs/spec/mdc1200.md): the codeword against the published frame (the four cases below
// are the codewords an independent implementation, atmatthewat/mdc-encode-decode, produces for the same inputs), the
// burst around it (preamble, sync word, bit order, XOR precoding) and the FFSK audio.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "mdc/mdc1200.h"

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static void codeword_hex(const mdc_msg_t *m, char *out)
{
	uint8_t c[MDC_CODE_BYTES];
	mdc_codeword(m, c);
	for (int i = 0; i < (int)MDC_CODE_BYTES; i++) {
		sprintf(out + 3 * i, "%02X ", c[i]);
	}
	out[3 * MDC_CODE_BYTES - 1] = 0;
}

// The 14 byte codeword for an input, as another implementation of the same frame builds it
static void test_codewords(void)
{
	static const struct { uint8_t op, arg; uint16_t id; const char *hex; } v[] = {
		{ 0x12, 0x34, 0x5678, "0C 61 9A 93 0A 62 60 8B A8 BB 4A 1A 78 46" },
		{ 0x01, 0x01, 0x1234, "8C A7 4E 4B 00 9C 22 61 02 1A 18 A2 28 E8" },
		{ 0x01, 0x00, 0x0001, "84 84 00 0C 02 8A 16 10 0E 0B 02 96 0C 86" },
		{ 0x55, 0x34, 0x5678, "8C E5 1E 13 8A 61 60 0A AE 7F 46 D2 F0 CC" },
	};
	for (unsigned i = 0; i < sizeof(v) / sizeof(v[0]); i++) {
		mdc_msg_t m = { v[i].op, v[i].arg, v[i].id };
		char hex[3 * MDC_CODE_BYTES + 1];	// "XX " a byte, and the last one's NUL
		codeword_hex(&m, hex);
		if (strcmp(hex, v[i].hex) != 0) {
			printf("codeword %02X %02X %04X: got %s want %s\n", m.op, m.arg, m.id, hex, v[i].hex);
		}
		CHECK(strcmp(hex, v[i].hex) == 0);
	}
}

static void test_crc(void)
{
	// The CRC over the four header bytes, as the independent implementation computes it for the same inputs
	uint8_t h1[4] = { 0x12, 0x34, 0x56, 0x78 };
	uint8_t h2[4] = { 0x01, 0x01, 0x12, 0x34 };
	uint8_t zero[4] = { 0, 0, 0, 0 };
	CHECK(mdc_crc(h1, 4) == 0x980F);
	CHECK(mdc_crc(h2, 4) == 0x681E);
	CHECK(mdc_crc(zero, 4) == 0xFFFF);	// init 0, a zero payload leaves 0, then the final inversion
	// A single bit change moves it
	h1[0] ^= 1;
	CHECK(mdc_crc(h1, 4) != 0x980F);
}

// The bits of the burst: the preamble and the sync word in front, the codeword behind, all of it precoded
static void test_burst(void)
{
	mdc_msg_t m = { 0x01, 0x01, 0x1234 };
	uint8_t bits[MDC_BURST_BITS];
	static uint8_t raw[MDC_BURST_BITS];
	uint8_t code[MDC_CODE_BYTES];
	mdc_codeword(&m, code);
	mdc_burst_bits(&m, bits);
	CHECK(MDC_BURST_BITS == 208);
	CHECK(MDC_BURST_BYTES == 26);

	// Undo the precoding: the running XOR back to the bit it came from
	uint8_t last = 0;
	for (int i = 0; i < (int)MDC_BURST_BITS; i++) {
		uint8_t b = (uint8_t)(bits[i] ^ last);
		raw[i] = b;
		last = b;
	}
	CHECK(last == (uint8_t)((code[MDC_CODE_BYTES - 1] & 1u)));	// the last information bit is the byte's low bit

	// A burst starts with a change, which is a space: the first bit of a PTT ID is always sent as 1800 Hz
	CHECK(bits[0] == 0);

	// The preamble: alternating ones and zeros, 56 of them (seven bytes of 0x55)
	for (int i = 0; i < (int)MDC_PREAMBLE_BITS; i++) {
		CHECK(raw[i] == (uint8_t)(i & 1));
	}
	// The sync word 0x07092A446F, most significant bit first
	static const uint8_t sync[5] = { 0x07, 0x09, 0x2A, 0x44, 0x6F };
	for (int i = 0; i < 40; i++) {
		uint8_t want = (uint8_t)((sync[i / 8] >> (7 - i % 8)) & 1u);
		CHECK(raw[MDC_PREAMBLE_BITS + i] == want);
	}
	// The codeword, most significant bit first
	for (int i = 0; i < (int)MDC_CODE_BITS; i++) {
		uint8_t want = (uint8_t)((code[i / 8] >> (7 - i % 8)) & 1u);
		CHECK(raw[MDC_PREAMBLE_BITS + MDC_SYNC_BITS + i] == want);
	}
}

// The audio: the right length for 1200 baud, silent at both ends, and a tone whose frequency follows the bits (a mark
// is one cycle a bit)
static void test_pcm(void)
{
	mdc_msg_t m = { 0x01, 0x01, 0x1234 };
	enum { N = MDC_PCM_SAMPLES(8000) };
	static int16_t pcm[N];
	CHECK(MDC_PCM_SAMPLES(8000) == 1387);
	CHECK(MDC_PCM_SAMPLES(16000) == 2774);
	CHECK(mdc_pcm(&m, 8000, 13107, pcm, N) == N);
	CHECK(pcm[0] == 0 && pcm[N - 1] == 0);

	// 173 ms
	CHECK((N * 1000u) / 8000u == 173u);

	int peak = 0;
	for (int i = 0; i < N; i++) {
		int v = pcm[i] < 0 ? -pcm[i] : pcm[i];
		if (v > peak) {
			peak = v;
		}
	}
	CHECK(peak <= 13107);
	CHECK(peak > 12000);	// it reaches the amplitude asked for

	// Zero crossings inside one bit of the preamble: alternating data means every bit after the first is a space, so the
	// tone is 1800 Hz: 0.3 of a millisecond is 2.4 samples, and 6.67 samples to a bit give about 2 crossings
	int cross = 0;
	for (int i = 20; i < 26; i++) {
		if ((pcm[i] < 0) != (pcm[i + 1] < 0)) {
			cross++;
		}
	}
	CHECK(cross >= 1 && cross <= 3);

	// A rate the burst can't fit in, and a rate off the list: nothing, never a half burst
	static int16_t small[64];
	CHECK(mdc_pcm(&m, 8000, 13107, small, 64) == 0);
	CHECK(mdc_pcm(&m, 500u, 13107, pcm, N) == 0);
	CHECK(mdc_pcm(&m, 96000u, 13107, pcm, N) == 0);
	CHECK(mdc_pcm(&m, 8000, 13107, NULL, N) == 0);

	// Every rate from 8 to 48 kHz fills its buffer and stays silent at the ends
	static int16_t big[MDC_PCM_SAMPLES(48000)];
	static const uint32_t rates[] = { 8000, 16000, 22050, 32000, 44100, 48000 };
	for (unsigned r = 0; r < sizeof(rates) / sizeof(rates[0]); r++) {
		uint16_t n = MDC_PCM_SAMPLES(rates[r]);
		CHECK(mdc_pcm(&m, rates[r], 8000, big, n) == n);
		CHECK(big[0] == 0 && big[n - 1] == 0);
		int p = 0;
		for (uint16_t i = 0; i < n; i++) {
			p += big[i] != 0;
		}
		CHECK(p > (int)n / 2);	// mostly not silent
	}
}

// The stream the FM transmitter plays: the lead-in's silence, then the same samples mdc_pcm makes
static void test_gen(void)
{
	mdc_msg_t m = { MDC_OP_PTT_ID, MDC_ANI_ARG, 0x2A5C };
	static int16_t burst[MDC_PCM_SAMPLES(8000)];
	CHECK(mdc_pcm(&m, 8000, 12000, burst, sizeof burst / sizeof burst[0]) == sizeof burst / sizeof burst[0]);

	mdc_gen_t g;
	mdc_gen_begin(&g, &m, 8000, 12000, 400);	// 400 ms of lead-in: 3200 samples
	CHECK(mdc_gen_busy(&g));
	int16_t out[4096];
	uint16_t n = mdc_gen_samples(&g, out, 4096);
	CHECK(n == 4096);
	CHECK(g.total == 3200u + sizeof burst / sizeof burst[0]);
	bool quiet = true, same = true;
	for (int i = 0; i < 4096; i++) {
		if (i < 3200 && out[i] != 0) {
			quiet = false;
		} else if (i >= 3200 && out[i] != burst[i - 3200]) {
			same = false;	// the burst itself, sample for sample
		}
	}
	CHECK(quiet);
	CHECK(same);
	CHECK(mdc_gen_busy(&g));
	int left = (int)(g.total - g.i);
	while (mdc_gen_busy(&g)) {
		int16_t rest[256];
		uint16_t k = mdc_gen_samples(&g, rest, 256);
		CHECK(k > 0 && k <= 256);
		left -= k;
	}
	CHECK(left == 0);
	CHECK(mdc_gen_samples(&g, out, 16) == 0);	// played out: nothing more

	// A lead-in over the maximum is cut to it, and a rate off the list produces nothing
	mdc_gen_begin(&g, &m, 8000, 12000, 5000);
	CHECK(g.lead == 8000u);
	mdc_gen_begin(&g, &m, 96000, 12000, 400);
	CHECK(!mdc_gen_busy(&g));
}

// The receiver on the transmitter's own audio: the burst anywhere in the stream, with the lead-in before it
static void test_receive(void)
{
	static const uint16_t ids[] = { 0x0001, 0x1234, 0x2A5C, 0xABCD, 0xFFFF };
	for (unsigned t = 0; t < sizeof(ids) / sizeof(ids[0]); t++) {
		mdc_msg_t m = { MDC_OP_PTT_ID, MDC_ANI_ARG, ids[t] };
		mdc_gen_t g;
		mdc_gen_begin(&g, &m, 8000, 12000, 250);
		mdc_rx_t rx;
		mdc_rx_init(&rx, 8000);
		mdc_frame_t f;
		memset(&f, 0, sizeof f);
		bool got = false;
		int16_t buf[160];
		uint16_t k;
		while ((k = mdc_gen_samples(&g, buf, sizeof buf / sizeof buf[0])) != 0) {
			if (!got) {
				got = mdc_rx_feed(&rx, buf, k, 1000u + t, &f);
			}
		}
		CHECK(got);
		CHECK(f.id == ids[t]);
		CHECK(f.op == MDC_OP_PTT_ID && f.arg == MDC_ANI_ARG);
		CHECK(f.at_ms == 1000u + t);
	}

	// Noise alone never reads as a burst: three seconds of it, at the burst's own amplitude
	mdc_rx_t rx;
	mdc_rx_init(&rx, 8000);
	mdc_frame_t f;
	uint32_t seed = 12345u;
	bool false_alarm = false;
	int16_t buf[160];
	for (int b = 0; b < 150; b++) {
		for (int i = 0; i < 160; i++) {
			seed = seed * 1103515245u + 12345u;
			buf[i] = (int16_t)((int32_t)((seed >> 16) & 0xFFFF) - 32768) / 3;
		}
		if (mdc_rx_feed(&rx, buf, 160, 0, &f)) {
			false_alarm = true;
		}
	}
	CHECK(!false_alarm);

	// A burst with noise on it still reads: the code and the CRC are what make that work
	mdc_msg_t m = { MDC_OP_PTT_ID, MDC_ANI_ARG, 0x3C3C };
	mdc_gen_t g;
	mdc_gen_begin(&g, &m, 8000, 12000, 250);	// the lead-in a radio sends
	mdc_rx_init(&rx, 8000);
	bool got = false;
	uint16_t k;
	seed = 999u;
	while ((k = mdc_gen_samples(&g, buf, sizeof buf / sizeof buf[0])) != 0) {
		for (uint16_t i = 0; i < k; i++) {
			seed = seed * 1103515245u + 12345u;
			int32_t noise = (int32_t)((seed >> 20) & 0x1FFu) - 256; // about 2 % of the burst's own peak
			buf[i] = (int16_t)(buf[i] + noise);
		}
		if (!got) {
			got = mdc_rx_feed(&rx, buf, k, 0, &f);
		}
	}
	CHECK(got);
	CHECK(f.id == 0x3C3C);
}

int main(void)
{
	test_codewords();
	test_crc();
	test_burst();
	test_pcm();
	test_gen();
	test_receive();
	printf("%d checks, %d failures\n", checks, failures);
	return failures ? 1 : 0;
}
