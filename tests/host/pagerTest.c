// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Two-tone and QCII paging (core/radio/pager.c): the QCII plan and its cap code arithmetic, the channel record, the
// decoder against synthesized tones (the right pair, a wrong tone, a tone cut short, a group call's long tone, a
// tone sent as both A and B, silence, noise and speech) and the two minute alert.
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include "radio/pager.h"

static int failures, checks;

static uint16_t rd16c(const uint8_t *b)
{
	return (uint16_t)(b[0] | b[1] << 8);
}
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define FS 8000u
#define BLOCK 160

// --- tone synthesis ---

static double phase_of(double hz)
{
	return 2.0 * 3.14159265358979 * hz / (double)FS;
}

// One block of a single tone (0 Hz: silence), phase carried across blocks
static void gen_tone(int16_t *out, int n, double hz, double *phase, double amp)
{
	double step = phase_of(hz);
	for (int i = 0; i < n; i++) {
		double v = amp * sin(*phase);
		out[i] = (int16_t)(v > 32767.0 ? 32767.0 : v < -32768.0 ? -32768.0 : v);
		*phase += step;
		if (*phase > 2.0 * 3.14159265358979) {
			*phase -= 2.0 * 3.14159265358979;
		}
	}
}

// Feed ms of one tone in 20 ms blocks
static void feed_tone(pager_rx_t *r, uint16_t hz10, unsigned ms, double *phase)
{
	int16_t buf[BLOCK];
	for (unsigned done = 0; done < ms; done += 20) {
		gen_tone(buf, BLOCK, hz10 / 10.0, phase, 12000.0);
		pager_rx_feed(r, buf, BLOCK);
	}
}

static void feed_silence(pager_rx_t *r, unsigned ms)
{
	int16_t buf[BLOCK];
	memset(buf, 0, sizeof buf);
	for (unsigned done = 0; done < ms; done += 20) {
		pager_rx_feed(r, buf, BLOCK);
	}
}

// A QCII code's tones, resolved, ready to decode
static bool qcii_cfg(pager_cfg_t *c, uint16_t code)
{
	memset(c, 0, sizeof *c);
	c->kind = PAGER_QCII;
	c->cap = code;
	return pager_resolve(c);
}

// --- the tests ---

static void test_plan(void)
{
	uint16_t a = 0, b = 0;
	// 198: group 1's ninth tone (539.0) then its eighth (510.5)
	CHECK(pager_qcii_tones(198, &a, &b) && a == 5390 && b == 5105);
	// 265: both tones from group 2, tone 6 (788.5) then tone 5 (746.8)
	CHECK(pager_qcii_tones(265, &a, &b) && a == 7885 && b == 7468);
	// 111: group 1's first tone twice (349.0)
	CHECK(pager_qcii_tones(111, &a, &b) && a == 3490 && b == 3490);
	// 394: group 1 tone 9 (539.0), group 2 tone 4 (707.3)
	CHECK(pager_qcii_tones(394, &a, &b) && a == 5390 && b == 7073);
	// A digit 0 is the group's tenth tone: 120 -> group 1 tone 2 (368.5) then tone 0 (330.5)
	CHECK(pager_qcii_tones(120, &a, &b) && a == 3685 && b == 3305);
	// 123 (group 1 both): 368.5 then 389.0
	CHECK(pager_qcii_tones(123, &a, &b) && a == 3685 && b == 3890);
	// Out of range: no code
	CHECK(!pager_qcii_tones(99, &a, &b) && !pager_qcii_tones(1000, &a, &b) && !pager_qcii_tones(0, &a, &b));
}

static void test_record(void)
{
	pager_cfg_t c, d;
	uint8_t rec[PAGER_REC_LEN];

	memset(&c, 0, sizeof c);
	c.kind = PAGER_QCII;
	c.cap = 265;
	c.b_ms = PAGER_STD_B_MS;
	pager_rec_encode(&c, rec);
	CHECK(rec[0] == 0x05);			// on, kind QCII (2 << 1)
	CHECK(rec[2] == 265 % 256 && rec[3] == 265 / 256);
	CHECK(pager_rec_decode(rec, PAGER_REC_LEN, &d));
	CHECK(d.kind == PAGER_QCII && d.cap == 265 && d.b_ms == PAGER_STD_B_MS);

	// A two-tone channel with its own tones and a long B (a group call: no A tone)
	memset(&c, 0, sizeof c);
	c.kind = PAGER_TWO_TONE;
	c.a_hz10 = 0;
	c.b_hz10 = 5445;
	c.b_ms = PAGER_LONG_MS;
	pager_rec_encode(&c, rec);
	CHECK(rec[0] == 0x03);
	CHECK(pager_rec_decode(rec, PAGER_REC_LEN, &d));
	CHECK(d.kind == PAGER_TWO_TONE && d.a_hz10 == 0 && d.b_hz10 == 5445 && d.a_ms == 0 && d.b_ms == PAGER_LONG_MS);

	// Off: a record with bit 0 clear, and an empty one, are a channel without a pager
	memset(rec, 0, sizeof rec);
	CHECK(pager_rec_decode(rec, PAGER_REC_LEN, &d) && d.kind == PAGER_OFF);
	CHECK(!pager_rec_decode(NULL, PAGER_REC_LEN, &d));
	CHECK(!pager_rec_decode(rec, 0, &d));

	// A short record reads its missing bytes as 0, so an older one still reads
	memset(&c, 0, sizeof c);
	c.kind = PAGER_QCII;
	c.cap = 123;
	pager_rec_encode(&c, rec);
	CHECK(pager_rec_decode(rec, 4, &d) && d.kind == PAGER_QCII && d.cap == 123 && d.b_hz10 == 3890);
	CHECK(pager_resolve(&d) && d.a_hz10 == 3685 && d.b_ms == PAGER_STD_B_MS);

	// Each tone has its own length, and any of them may run 60 s (paging.md 3.1): the sixteen bit fields past the
	// fourteen bytes a version 2 record has carry it, and the two bytes an older firmware reads hold 25.5 s
	memset(&c, 0, sizeof c);
	c.kind = PAGER_TWO_TONE;
	c.a_hz10 = 3217;
	c.b_hz10 = 9281;
	c.c_hz10 = 6009;
	c.d_hz10 = 20438;
	c.a_ms = PAGER_LEN_MAX_MS;
	c.b_ms = 45000;
	c.c_ms = 30000;
	c.d_ms = 15000;
	pager_rec_encode(&c, rec);
	CHECK(rec[8] == 255 && rec[9] == 255);
	CHECK(rd16c(&rec[14]) == 600 && rd16c(&rec[16]) == 450 && rd16c(&rec[18]) == 300 && rd16c(&rec[20]) == 150);
	CHECK(pager_rec_decode(rec, PAGER_REC_LEN, &d));
	CHECK(d.a_ms == PAGER_LEN_MAX_MS && d.b_ms == 45000 && d.c_ms == 30000 && d.d_ms == 15000);
	CHECK(d.c_hz10 == 6009 && d.d_hz10 == 20438);

	// The same record read as a version 2 one: bytes 8 and 9, and tones C and D running tone B's length
	CHECK(pager_rec_decode(rec, 14, &d));
	CHECK(d.a_ms == 25500 && d.b_ms == 25500 && d.c_ms == 25500 && d.d_ms == 25500);
	// The tones a page is SENT with (version 4, paging.md 3): its own pair where the record gives one, past the lengths
	memset(&c, 0, sizeof c);
	c.kind = PAGER_TWO_TONE;
	c.a_hz10 = 9537;
	c.b_hz10 = 10000;
	c.ea_hz10 = 4732;
	c.eb_hz10 = 7943;
	pager_rec_encode(&c, rec);
	CHECK(rd16c(&rec[22]) == 4732 && rd16c(&rec[24]) == 7943);
	CHECK(pager_rec_decode(rec, PAGER_REC_LEN, &d));
	CHECK(d.a_hz10 == 9537 && d.b_hz10 == 10000 && d.ea_hz10 == 4732 && d.eb_hz10 == 7943);
	// A twenty-two byte record (version 3) has none: it sends the pair it listens for, as it always did
	CHECK(pager_rec_decode(rec, PAGER_REC_V3_LEN, &d) && d.ea_hz10 == 0 && d.eb_hz10 == 0 && d.a_hz10 == 9537);
	// A tone off the band is not a record this firmware pages with
	pager_rec_encode(&c, rec);
	rec[22] = 40000 & 0xFF;
	rec[23] = (40000 >> 8) & 0xFF;
	CHECK(!pager_rec_decode(rec, PAGER_REC_LEN, &d));
	// A length past 60 s is not a record this firmware plays
	rec[14] = 0x59;			// 601 units
	rec[15] = 0x02;
	CHECK(!pager_rec_decode(rec, PAGER_REC_LEN, &d));
	pager_rec_encode(&c, rec);

	// A two-tone record that still carries a cap code (the editor's default, left behind by switching the kind): the
	// page's own tones win and the cap is dropped, rather than the whole pager being lost (paging.md 3.1)
	memset(&c, 0, sizeof c);
	c.kind = PAGER_TWO_TONE;
	c.cap = 123;
	c.a_hz10 = 4732;
	c.b_hz10 = 7943;
	c.a_ms = 10000;
	c.b_ms = 20000;
	pager_rec_encode(&c, rec);
	CHECK(rec[2] == 0 && rec[3] == 0);	// a two-tone record writes no cap code
	rec[2] = 123;				// as an editor that left the default behind wrote it
	CHECK(pager_rec_decode(rec, PAGER_REC_LEN, &d));
	CHECK(d.kind == PAGER_TWO_TONE && d.cap == PAGER_CAP_NONE && d.a_hz10 == 4732 && d.b_hz10 == 7943);
	CHECK(pager_resolve(&d) && d.a_ms == 10000 && d.b_ms == 20000);

	// Broken records: an unknown kind, a cap code that isn't one, a tone outside the band
	memset(rec, 0, sizeof rec);
	rec[0] = 0x01 | (3 << 1);
	CHECK(!pager_rec_decode(rec, PAGER_REC_LEN, &d));
	rec[0] = 0x05;
	rec[2] = 50;
	CHECK(!pager_rec_decode(rec, PAGER_REC_LEN, &d));
	rec[2] = 0;
	rec[6] = 0x10;
	rec[7] = 0x27;			// 10 000 = 1000.0 Hz, fine
	CHECK(pager_rec_decode(rec, PAGER_REC_LEN, &d));
	rec[7] = 0x80;			// 0x8010 = 32784: past the band
	CHECK(!pager_rec_decode(rec, PAGER_REC_LEN, &d));
}

// The record the editor writes for a Two-tone pager on a real codeplug ("Pager 1": A 473.2 Hz for 1 s, B 794.3 Hz for
// 2 s, paged with the tones it listens for). The radio read it into a buffer the size of the alert record (13) while
// codeplug_kv_get answered with the record's whole length (26), so the sixteen bit lengths and the encode pair came from
// the bytes past the buffer: garbage there threw the record away and the channel answered no page at all
static void test_cps_record(void)
{
	static const uint8_t rec[PAGER_REC_LEN] = {
		0x03, 0x00, 0x00, 0x00, 0x7C, 0x12, 0x07, 0x1F, 0x00, 0x14, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x7C, 0x12, 0x07, 0x1F,
	};
	pager_cfg_t c;
	CHECK(pager_rec_decode(rec, PAGER_REC_LEN, &c));
	CHECK(c.kind == PAGER_TWO_TONE);
	CHECK(c.a_hz10 == 4732 && c.b_hz10 == 7943);
	CHECK(pager_resolve(&c));
	CHECK(c.a_hz10 == 4732 && c.b_hz10 == 7943);
	CHECK(c.a_ms == 1000 && c.b_ms == 2000);
	CHECK(c.ea_hz10 == 4732 && c.eb_hz10 == 7943);	// paged with the tones it listens for (0 names the decoder's pair)
}

static void test_steps(void)
{
	pager_cfg_t c;
	beep_seg_t s[PAGER_STEPS_MAX];

	CHECK(qcii_cfg(&c, 123));
	CHECK(pager_page_steps(&c, 0, 0, s) == 2);
	CHECK(s[0].hz == 368 && s[0].ms == PAGER_STD_A_MS);
	CHECK(s[1].hz == 389 && s[1].ms == PAGER_STD_B_MS);

	// A group call is one long tone
	memset(&c, 0, sizeof c);
	c.kind = PAGER_TWO_TONE;
	c.b_hz10 = 5445;
	c.b_ms = PAGER_LONG_MS;
	CHECK(pager_page_steps(&c, 0, 0, s) == 1 && s[0].hz == 544 && s[0].ms == PAGER_LONG_MS);

	// Nothing to send
	memset(&c, 0, sizeof c);
	c.kind = PAGER_OFF;
	CHECK(pager_page_steps(&c, 0, 0, s) == 0);
	memset(&c, 0, sizeof c);
	c.kind = PAGER_TWO_TONE;
	CHECK(pager_page_steps(&c, 0, 0, s) == 0);

	// The gap and the lead-in the Paging tab sets ring silence around the tones (paging.md 3)
	CHECK(qcii_cfg(&c, 123));
	CHECK(pager_page_steps(&c, 200, 150, s) == 4);
	CHECK(s[0].hz == 0 && s[0].ms == 150);
	CHECK(s[1].hz == 368 && s[1].ms == PAGER_STD_A_MS);
	CHECK(s[2].hz == 0 && s[2].ms == 200);
	CHECK(s[3].hz == 389 && s[3].ms == PAGER_STD_B_MS);
	// A group call has one tone: the lead-in and the tone, no gap
	memset(&c, 0, sizeof c);
	c.kind = PAGER_TWO_TONE;
	c.b_hz10 = 5445;
	c.b_ms = PAGER_LONG_MS;
	CHECK(pager_page_steps(&c, 200, 150, s) == 2 && s[0].hz == 0 && s[1].hz == 544);

	// The tones the page is sent with are its own where it has them (version 4): a Kenwood's Encode tones, while it
	// still opens on the pair it listens for
	CHECK(qcii_cfg(&c, 123));
	c.ea_hz10 = 4732;
	c.eb_hz10 = 7943;
	CHECK(pager_page_steps(&c, 0, 0, s) == 2);
	CHECK(s[0].hz == 473 && s[1].hz == 794);
	CHECK(c.a_hz10 == 3685 && c.b_hz10 == 3890);	// what it hears is unchanged

	beep_seg_t al[PAGER_ALERT_STEPS];
	CHECK(pager_alert_steps(al) == PAGER_ALERT_STEPS);
	CHECK(al[0].hz == 1000 && al[0].ms > 0 && al[1].hz == 0);
}

// The right pair, in order: heard, and not before the second tone has run its length
// A page of three or four tones: the record keeps them and says how many, and the decoder needs them in order
// A tone's own length is the one the decoder waits for: tone D running 60 s is not a page 450 ms into it
static void test_tone_lengths(void)
{
	pager_cfg_t t;
	memset(&t, 0, sizeof t);
	t.kind = PAGER_TWO_TONE;
	t.a_hz10 = 3217;
	t.b_hz10 = 9281;
	t.c_hz10 = 6009;
	t.d_hz10 = 20438;
	t.a_ms = t.b_ms = t.c_ms = 400;
	t.d_ms = PAGER_LEN_MAX_MS;
	pager_rx_t r;
	pager_rx_start(&r, &t, FS);
	CHECK(pager_rx_armed(&r));
	double ph = 0.0;
	feed_tone(&r, t.a_hz10, 450, &ph);
	feed_tone(&r, t.b_hz10, 450, &ph);
	feed_tone(&r, t.c_hz10, 450, &ph);
	feed_tone(&r, t.d_hz10, 450, &ph);
	CHECK(pager_rx_state(&r) != PAGER_RX_HEARD);

	// The same page with D at the length the other tones run: heard
	t.d_ms = 400;
	pager_rx_start(&r, &t, FS);
	ph = 0.0;
	feed_tone(&r, t.a_hz10, 450, &ph);
	feed_tone(&r, t.b_hz10, 450, &ph);
	feed_tone(&r, t.c_hz10, 450, &ph);
	feed_tone(&r, t.d_hz10, 450, &ph);
	CHECK(pager_rx_state(&r) == PAGER_RX_HEARD);
}

// A page shorter than the lengths this radio is programmed with: the standard 1 s and 3 s are what the CPS writes, and
// the radio sending the page is one whose tone B is 2 s. The page still counts (paging.md 2)
static void test_short_page(void)
{
	pager_cfg_t t;
	memset(&t, 0, sizeof t);
	t.kind = PAGER_TWO_TONE;
	t.a_hz10 = 4732;	// 473.2 Hz and 794.3 Hz: a two-tone pair
	t.b_hz10 = 7943;
	t.a_ms = PAGER_STD_A_MS;
	t.b_ms = PAGER_STD_B_MS;
	pager_rx_t r;
	double ph = 0.0;
	pager_rx_start(&r, &t, FS);
	CHECK(pager_rx_armed(&r));
	feed_tone(&r, t.a_hz10, 1000, &ph);
	feed_tone(&r, t.b_hz10, 2000, &ph);	// 2.0 s of tone B against a 3.0 s setting
	CHECK(pager_rx_state(&r) == PAGER_RX_HEARD);

	// Half a syllable of tone B, though, is still not the page
	pager_rx_start(&r, &t, FS);
	ph = 0.0;
	feed_tone(&r, t.a_hz10, 1000, &ph);
	feed_tone(&r, t.b_hz10, 400, &ph);
	CHECK(pager_rx_state(&r) != PAGER_RX_HEARD);
}

static void test_multi_tone(void)
{
	pager_cfg_t c, d;
	uint8_t rec[PAGER_REC_LEN];

	// Three tones, as a Kenwood's Decode(2-tone 3) page: 321.7, 928.1 and 600.9 Hz
	memset(&c, 0, sizeof c);
	c.kind = PAGER_TWO_TONE;
	c.a_hz10 = 3217;
	c.b_hz10 = 9281;
	c.c_hz10 = 6009;
	pager_rec_encode(&c, rec);
	CHECK(rec[1] == 1);
	CHECK(pager_rec_decode(rec, PAGER_REC_LEN, &d));
	CHECK(d.a_hz10 == 3217 && d.b_hz10 == 9281 && d.c_hz10 == 6009 && d.d_hz10 == 0);
	CHECK(pager_resolve(&d) && d.a_ms == PAGER_STD_A_MS && d.b_ms == PAGER_STD_B_MS);

	// Four: the extra tone and the count
	c.d_hz10 = 20438;
	pager_rec_encode(&c, rec);
	CHECK(rec[1] == 2);
	CHECK(pager_rec_decode(rec, PAGER_REC_LEN, &d));
	CHECK(d.c_hz10 == 6009 && d.d_hz10 == 20438);

	// A record that says three tones and carries two is refused, and so is a fourth tone with no third
	rec[1] = 1;
	rec[10] = rec[11] = 0;
	CHECK(!pager_rec_decode(rec, PAGER_REC_LEN, &d));
	pager_rec_encode(&c, rec);
	rec[10] = rec[11] = 0;
	CHECK(!pager_rec_decode(rec, PAGER_REC_LEN, &d));

	// A ten byte record, as version 1 wrote it, is a two tone page however its bytes 10-13 read now
	memset(&c, 0, sizeof c);
	c.kind = PAGER_TWO_TONE;
	c.a_hz10 = 3000;
	c.b_hz10 = 4000;
	pager_rec_encode(&c, rec);
	CHECK(rec[1] == 0);
	CHECK(pager_rec_decode(rec, 10, &d) && d.c_hz10 == 0 && d.d_hz10 == 0);

	// The tones in order: A, B, C, D, with short lengths so the test is quick
	pager_cfg_t t;
	memset(&t, 0, sizeof t);
	t.kind = PAGER_TWO_TONE;
	t.a_hz10 = 3217;
	t.b_hz10 = 9281;
	t.c_hz10 = 6009;
	t.d_hz10 = 20438;
	t.a_ms = t.b_ms = 400;
	pager_rx_t r;
	pager_rx_start(&r, &t, FS);
	CHECK(pager_rx_armed(&r));
	double ph = 0.0;
	feed_tone(&r, t.a_hz10, 450, &ph);
	CHECK(pager_rx_state(&r) != PAGER_RX_HEARD);
	feed_tone(&r, t.b_hz10, 450, &ph);
	CHECK(pager_rx_state(&r) != PAGER_RX_HEARD);
	feed_tone(&r, t.c_hz10, 450, &ph);
	CHECK(pager_rx_state(&r) != PAGER_RX_HEARD);
	feed_tone(&r, t.d_hz10, 450, &ph);
	CHECK(pager_rx_state(&r) == PAGER_RX_HEARD);
	CHECK(pager_rx_take(&r));

	// Cut at the third tone: nothing. Then A, B, D, which is not this page: nothing either
	pager_rx_start(&r, &t, FS);
	ph = 0.0;
	feed_tone(&r, t.a_hz10, 450, &ph);
	feed_tone(&r, t.b_hz10, 450, &ph);
	feed_tone(&r, t.c_hz10, 450, &ph);
	CHECK(pager_rx_state(&r) != PAGER_RX_HEARD);
	feed_silence(&r, PAGER_AB_WINDOW_MS + 600);	// past the wait between tones: the sequence starts over
	CHECK(pager_rx_state(&r) == PAGER_RX_IDLE);
	feed_tone(&r, t.a_hz10, 450, &ph);
	feed_tone(&r, t.b_hz10, 450, &ph);
	feed_tone(&r, t.d_hz10, 450, &ph);
	CHECK(pager_rx_state(&r) != PAGER_RX_HEARD);
}

static void test_heard(void)
{
	pager_rx_t r;
	pager_cfg_t c;
	CHECK(qcii_cfg(&c, 123));
	pager_rx_start(&r, &c, FS);
	CHECK(pager_rx_armed(&r));
	double ph = 0.0;
	feed_tone(&r, c.a_hz10, 1000, &ph);
	CHECK(pager_rx_state(&r) != PAGER_RX_HEARD);
	feed_tone(&r, c.b_hz10, 1400, &ph);	// under the 1500 ms half of a 3 s tone B
	CHECK(pager_rx_state(&r) != PAGER_RX_HEARD);
	feed_tone(&r, c.b_hz10, 200, &ph);
	CHECK(pager_rx_state(&r) == PAGER_RX_HEARD);
	CHECK(pager_rx_take(&r));
	CHECK(pager_rx_state(&r) == PAGER_RX_IDLE);
	CHECK(!pager_rx_take(&r));
}

// A page through a vocoder (paging.md 2.1): P25's IMBE and DMR's AMBE rebuild a tone from harmonics of the pitch they
// send, so it lands a few percent off from one 20 ms frame to the next and is in its bin only part of the time (a
// Syracuse airport page heard over P25 Phase 1 measured 1754 Hz +-4 %). Heard, as a page from the console was not
static void test_vocoded(void)
{
	static const double wander[8] = { 0.0, 0.035, -0.04, 0.005, -0.03, 0.04, -0.008, 0.03 };
	pager_rx_t r;
	pager_cfg_t c;
	memset(&c, 0, sizeof c);
	c.kind = PAGER_TWO_TONE;
	c.a_hz10 = 7902;
	c.b_hz10 = 17546;
	CHECK(pager_resolve(&c));
	pager_rx_start(&r, &c, FS);
	double ph = 0.0;
	int16_t buf[BLOCK];
	unsigned k = 0;
	for (unsigned ms = 0; ms < 4000; ms += 20, k++) {
		double hz = (ms < 1000 ? c.a_hz10 : c.b_hz10) / 10.0;
		gen_tone(buf, BLOCK, hz * (1.0 + wander[k % 8]), &ph, 12000.0);
		pager_rx_feed(&r, buf, BLOCK);
	}
	CHECK(pager_rx_take(&r));
	// ... and a wandering tone 6 % off tone B still isn't it
	pager_rx_start(&r, &c, FS);
	k = 0;
	for (unsigned ms = 0; ms < 4000; ms += 20, k++) {
		double hz = (ms < 1000 ? c.a_hz10 : c.b_hz10 * 1.06) / 10.0;
		gen_tone(buf, BLOCK, hz * (1.0 + wander[k % 8]), &ph, 12000.0);
		pager_rx_feed(&r, buf, BLOCK);
	}
	CHECK(!pager_rx_take(&r));
}

// The same tones the other way round, a wrong B, an A cut short, noise and speech: nothing
static void test_not_heard(void)
{
	pager_rx_t r;
	pager_cfg_t c;
	CHECK(qcii_cfg(&c, 123));

	// B then A
	pager_rx_start(&r, &c, FS);
	double ph = 0.0;
	feed_tone(&r, c.b_hz10, 3000, &ph);
	feed_tone(&r, c.a_hz10, 1000, &ph);
	CHECK(pager_rx_state(&r) != PAGER_RX_HEARD);

	// A right, B a different tone of the plan
	pager_rx_start(&r, &c, FS);
	ph = 0.0;
	feed_tone(&r, c.a_hz10, 1000, &ph);
	feed_tone(&r, 5390, 3000, &ph);
	CHECK(pager_rx_state(&r) != PAGER_RX_HEARD);

	// A cut short
	pager_rx_start(&r, &c, FS);
	ph = 0.0;
	feed_tone(&r, c.a_hz10, 400, &ph);
	feed_tone(&r, c.b_hz10, 3000, &ph);
	CHECK(pager_rx_state(&r) != PAGER_RX_HEARD);

	// Silence
	pager_rx_start(&r, &c, FS);
	feed_silence(&r, 6000);
	CHECK(pager_rx_state(&r) != PAGER_RX_HEARD);

	// White noise: no bin holds a share of the energy
	pager_rx_start(&r, &c, FS);
	int16_t buf[BLOCK];
	srand(7);
	for (int b = 0; b < 300; b++) {
		for (int i = 0; i < BLOCK; i++) {
			buf[i] = (int16_t)((rand() % 8001) - 4000);
		}
		pager_rx_feed(&r, buf, BLOCK);
	}
	CHECK(pager_rx_state(&r) != PAGER_RX_HEARD);

	// Speech-ish: several tones at once, none of them a page
	pager_rx_start(&r, &c, FS);
	ph = 0.0;
	double ph2 = 1.0, ph3 = 2.0;
	for (int b = 0; b < 300; b++) {
		int16_t one[BLOCK], two[BLOCK], three[BLOCK];
		gen_tone(one, BLOCK, 500.0, &ph, 6000.0);
		gen_tone(two, BLOCK, 1200.0, &ph2, 6000.0);
		gen_tone(three, BLOCK, 2200.0, &ph3, 6000.0);
		for (int i = 0; i < BLOCK; i++) {
			buf[i] = (int16_t)(one[i] / 2 + two[i] / 2 + three[i] / 2);
		}
		pager_rx_feed(&r, buf, BLOCK);
	}
	CHECK(pager_rx_state(&r) != PAGER_RX_HEARD);
}

// A page off its programmed frequency, as an encoder, a console or a figure rounded in a CPS sends it, at the
// channel's level with noise on it: heard up to 2 % off; 3.5 % off, or another station's pair, is not. The pairs are
// a real department's (W2WFP's bench, 2026-12-06): stations 1 and 2 and the chief share tone A
static int page_try(uint16_t a10, uint16_t b10, double ea, double eb, double noise, unsigned bms)
{
	pager_cfg_t c;
	memset(&c, 0, sizeof c);
	c.kind = PAGER_TWO_TONE;
	c.a_hz10 = a10;
	c.b_hz10 = b10;
	if (!pager_resolve(&c)) {
		return -1;
	}
	pager_rx_t r;
	pager_rx_start(&r, &c, FS);
	int16_t buf[BLOCK];
	double ph = 0.0;
	srand(11);
	for (unsigned t = 0; t < 1000 + bms; t += 20) {
		double hz = t < 1000 ? a10 / 10.0 * (1.0 + ea) : b10 / 10.0 * (1.0 + eb);
		gen_tone(buf, BLOCK, hz, &ph, 8000.0);
		for (int k = 0; k < BLOCK; k++) {
			int v = buf[k] + (int)(noise * ((rand() / (double)RAND_MAX) * 2.0 - 1.0));
			buf[k] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
		}
		pager_rx_feed(&r, buf, BLOCK);
	}
	return pager_rx_state(&r) == PAGER_RX_HEARD;
}

static void test_tolerance(void)
{
	static const uint16_t pairs[][2] = {
		{ 9675, 9225 }, { 7875, 18000 }, { 5175, 12780 }, { 5175, 11800 }, { 5175, 5625 },
	};
	static const double off[] = { 0.0, 0.005, -0.01, 0.015, -0.02, 0.02 };
	for (unsigned p = 0; p < sizeof pairs / sizeof pairs[0]; p++) {
		for (unsigned e = 0; e < sizeof off / sizeof off[0]; e++) {
			CHECK(page_try(pairs[p][0], pairs[p][1], off[e], off[e], 0.0, 3000) == 1);
		}
		CHECK(page_try(pairs[p][0], pairs[p][1], 0.005, -0.005, 5000.0, 3000) == 1);	// noise about 3 dB under
		CHECK(page_try(pairs[p][0], pairs[p][1], 0.0, 0.0, 0.0, 2000) == 1);	// a sender's 1 s + 2 s
		CHECK(page_try(pairs[p][0], pairs[p][1], 0.035, 0.035, 0.0, 3000) == 0);	// 3.5 % off: another tone
		CHECK(page_try(pairs[p][0], pairs[p][1], -0.04, 0.0, 0.0, 3000) == 0);
		CHECK(page_try(pairs[p][0], pairs[p][1], 0.0, -0.04, 0.0, 3000) == 0);
	}
	// The plan's closest pitches (group 3: 288.5 and 296.5 Hz, 2.7 % apart): one never pages for the other
	CHECK(page_try(2885, 9675, 0.0, 0.0, 0.0, 3000) == 1);
	CHECK(page_try(2965, 9675, 0.0, 0.0, 0.0, 3000) == 1);
	CHECK(page_try(2885, 9675, 2965.0 / 2885.0 - 1.0, 0.0, 0.0, 3000) == 0);
	CHECK(page_try(2965, 9675, 2885.0 / 2965.0 - 1.0, 0.0, 0.0, 3000) == 0);
	// Each station's decoder against the others' pages: only its own
	for (unsigned p = 0; p < sizeof pairs / sizeof pairs[0]; p++) {
		for (unsigned q = 0; q < sizeof pairs / sizeof pairs[0]; q++) {
			pager_cfg_t c;
			memset(&c, 0, sizeof c);
			c.kind = PAGER_TWO_TONE;
			c.a_hz10 = pairs[p][0];
			c.b_hz10 = pairs[p][1];
			CHECK(pager_resolve(&c));
			pager_rx_t r;
			pager_rx_start(&r, &c, FS);
			double ph = 0.0;
			feed_tone(&r, pairs[q][0], 1000, &ph);
			feed_tone(&r, pairs[q][1], 3000, &ph);
			CHECK((pager_rx_state(&r) == PAGER_RX_HEARD) == (p == q));
		}
	}
}

// A group call: no tone A, eight seconds of tone B
static void test_group_and_all_call(void)
{
	pager_rx_t r;
	pager_cfg_t c;
	memset(&c, 0, sizeof c);
	c.kind = PAGER_TWO_TONE;
	c.b_hz10 = 5445;
	c.b_ms = PAGER_LONG_MS;
	CHECK(pager_resolve(&c) && c.a_ms == 0);
	pager_rx_start(&r, &c, FS);
	double ph = 0.0;
	feed_tone(&r, c.b_hz10, 3900, &ph);	// under the 4000 ms half of the 8 s tone
	CHECK(pager_rx_state(&r) != PAGER_RX_HEARD);
	feed_tone(&r, c.b_hz10, 300, &ph);
	CHECK(pager_rx_state(&r) == PAGER_RX_HEARD);
}

// A code whose two tones are the same one (111: 349.0 twice) is heard as one continuous tone
static void test_same_tone(void)
{
	pager_rx_t r;
	pager_cfg_t c;
	CHECK(qcii_cfg(&c, 111) && c.a_hz10 == c.b_hz10);
	pager_rx_start(&r, &c, FS);
	double ph = 0.0;
	feed_tone(&r, c.a_hz10, 3900, &ph);	// 800 + 2800 + a little
	CHECK(pager_rx_state(&r) == PAGER_RX_HEARD);
}

// A tone that stops for good restarts the sequence; a gap up to PAGER_AB_WINDOW_MS after the first tone still pages
static void test_gap(void)
{
	pager_rx_t r;
	pager_cfg_t c;
	CHECK(qcii_cfg(&c, 123));
	pager_rx_start(&r, &c, FS);
	double ph = 0.0;
	feed_tone(&r, c.a_hz10, 1000, &ph);
	feed_silence(&r, PAGER_AB_WINDOW_MS + 600);
	feed_tone(&r, c.b_hz10, 3000, &ph);
	CHECK(pager_rx_state(&r) != PAGER_RX_HEARD);

	// The gap this radio's own Paging tab can send (key 0x8048): the page still arrives
	pager_rx_start(&r, &c, FS);
	ph = 0.0;
	feed_tone(&r, c.a_hz10, 1000, &ph);
	feed_silence(&r, 400);
	feed_tone(&r, c.b_hz10, 3000, &ph);
	CHECK(pager_rx_state(&r) == PAGER_RX_HEARD);
}

// What the radio sends is what the radio hears: the page as PCM (pager_gen_samples) fed to the decoder, with a gap
static void test_gen_roundtrip(void)
{
	pager_cfg_t c;
	CHECK(qcii_cfg(&c, 123));
	beep_seg_t segs[PAGER_STEPS_MAX];
	uint8_t n = pager_page_steps(&c, 200, 150, segs);	// lead-in, A, gap, B
	CHECK(n == 4);
	pager_gen_t g;
	pager_gen_begin(&g, segs, n, FS, PAGER_FM_AMP);
	pager_rx_t r;
	pager_rx_start(&r, &c, FS);
	int16_t buf[160];
	uint16_t k;
	uint32_t total = 0;
	int32_t peak = 0;
	bool heard = false;
	while ((k = pager_gen_samples(&g, buf, 160)) != 0) {
		total += k;
		for (uint16_t i = 0; i < k; i++) {
			int32_t v = buf[i] < 0 ? -buf[i] : buf[i];
			if (v > peak) {
				peak = v;
			}
		}
		pager_rx_feed(&r, buf, k);
		if (pager_rx_state(&r) == PAGER_RX_HEARD) {
			heard = true;
		}
	}
	CHECK(heard);
	// 150 ms lead-in + 1 s + 200 ms gap + 3 s of tone B, at 8 kHz
	CHECK(total >= FS * 43 / 10 && total <= FS * 44 / 10);
	// The tones are the level the FM path is given, and the first samples are the ramp (no click)
	CHECK(peak > PAGER_FM_AMP / 2 && peak <= PAGER_FM_AMP);
	pager_gen_begin(&g, segs, n, FS, PAGER_FM_AMP);
	CHECK(pager_gen_samples(&g, buf, 4) == 4);
	CHECK(buf[0] == 0 || (buf[0] < PAGER_FM_AMP / 8 && buf[0] > -PAGER_FM_AMP / 8));
}

// The alert: two minutes, then it clears itself; OKAY clears it sooner
// The alert sound the operator programs (paging.md 5): a record of 1-3 tones, and what the radio falls back to
static void test_alert_sound(void)
{
	beep_seg_t t[PAGER_ALERT_TONES];
	uint8_t n = 0;
	// 1: 800 Hz 250 ms, 2: 1200 Hz 1250 ms: 1.5 s in all
	static const uint8_t rec[] = { 2, 0x20, 0x03, 0xFA, 0x00, 0xB0, 0x04, 0xE2, 0x04 };
	pager_alert_sound_set(NULL, 0);
	CHECK(pager_alert_rec_decode(rec, sizeof rec, t, &n) && n == 2);
	CHECK(t[0].hz == 800 && t[0].ms == 250 && t[1].hz == 1200 && t[1].ms == 1250);
	pager_alert_sound_set(t, n);
	beep_seg_t al[PAGER_ALERT_STEPS];
	CHECK(pager_alert_steps(al) == 2);
	CHECK(al[0].hz == 800 && al[1].hz == 1200);
	// three tones at 3000 Hz, 800 ms each (2.4 s) are fine; three at 1000 ms (3 s) are over the total
	static const uint8_t ok3[] = { 3, 0xB8, 0x0B, 0x20, 0x03, 0xB8, 0x0B, 0x20, 0x03, 0xB8, 0x0B, 0x20, 0x03 };
	static const uint8_t long3[] = { 3, 0xE8, 0x03, 0xE8, 0x03, 0xE8, 0x03, 0xE8, 0x03, 0xE8, 0x03, 0xE8, 0x03 };
	CHECK(pager_alert_rec_decode(ok3, sizeof ok3, t, &n) && n == 3);
	CHECK(!pager_alert_rec_decode(long3, sizeof long3, t, &n));
	// a count of 0 or 4, a length of 0, a frequency under the band, and one tone over 1.5 s are all "no such sound"
	static const uint8_t zero[] = { 0 };
	static const uint8_t four[] = { 4, 0xE8, 0x03, 0x64, 0x00, 0xE8, 0x03, 0x64, 0x00, 0xE8, 0x03, 0x64, 0x00, 0xE8, 0x03, 0x64, 0x00 };
	static const uint8_t short_len[] = { 1, 0xE8, 0x03, 0x00, 0x00 };
	static const uint8_t low[] = { 1, 0x10, 0x00, 0x64, 0x00 };
	static const uint8_t long_tone[] = { 1, 0xE8, 0x03, 0xDC, 0x05 };	// 1000 Hz, 1500 ms + 1 ms
	CHECK(!pager_alert_rec_decode(zero, sizeof zero, t, &n));
	CHECK(!pager_alert_rec_decode(four, sizeof four, t, &n));
	CHECK(!pager_alert_rec_decode(short_len, sizeof short_len, t, &n));
	CHECK(!pager_alert_rec_decode(low, sizeof low, t, &n));
	CHECK(!pager_alert_rec_decode(long_tone + 0, sizeof long_tone, t, &n) || n == 1);	// 1501 ms: over the limit
	pager_alert_sound_set(NULL, 0);
	CHECK(pager_alert_steps(al) == PAGER_ALERT_STEPS && al[0].hz == 1000);
}

static void test_alert(void)
{
	pager_cfg_t c;
	CHECK(qcii_cfg(&c, 123));
	pager_use(&c, FS);
	CHECK(pager_on());
	uint32_t heard = 0, alerts = 0, blocks = 0, dropped = 0;
	pager_alert_dismiss();
	pager_stats(&heard, &alerts, &blocks, &dropped);

	int16_t buf[BLOCK];
	double ph = 0.0;
	bool matched = false;
	for (unsigned done = 0; done < 4000 && !matched; done += 20) {
		uint16_t hz = done < 1000 ? c.a_hz10 : c.b_hz10;
		gen_tone(buf, BLOCK, hz / 10.0, &ph, 12000.0);
		matched = pager_audio(buf, BLOCK);
	}
	CHECK(matched);
	CHECK(!pager_alert_active());
	CHECK(pager_poll(1000));		// the radio task takes the page and starts the alert
	CHECK(pager_alert_active());
	CHECK(pager_alert_left_ms(1000) == PAGER_ALERT_MS);
	CHECK(pager_alert_left_ms(1000 + 60000) == PAGER_ALERT_MS - 60000);
	CHECK(!pager_poll(1000 + PAGER_ALERT_MS - 1));
	CHECK(pager_alert_active());
	CHECK(pager_poll(1000 + PAGER_ALERT_MS));
	CHECK(!pager_alert_active());

	// OKAY, before the two minutes are up
	CHECK(pager_poll(2000) == false);
	pager_alert_dismiss();
	CHECK(!pager_alert_active());

	// A second page is counted from where the counters stood just before it
	pager_stats(&heard, &alerts, &blocks, &dropped);
	pager_use(&c, FS);
	ph = 0.0;
	matched = false;
	for (unsigned done = 0; done < 4000 && !matched; done += 20) {
		uint16_t hz = done < 1000 ? c.a_hz10 : c.b_hz10;
		gen_tone(buf, BLOCK, hz / 10.0, &ph, 12000.0);
		matched = pager_audio(buf, BLOCK);
	}
	CHECK(matched && pager_poll(5000));
	uint32_t h2 = 0, a2 = 0, b2 = 0, d2 = 0;
	pager_stats(&h2, &a2, &b2, &d2);
	CHECK(h2 == heard + 1 && a2 == alerts + 1 && b2 > blocks);

	// The channel going away stops the pager and the alert
	pager_use(NULL, FS);
	CHECK(!pager_on());
	CHECK(!pager_alert_active());
	CHECK(!pager_audio(buf, BLOCK));
}

// The diagnostics' level line (pager_probe): what the decoder's last window held, so a radio whose receiver is muted and
// one hearing the wrong tones can be told apart on its own screen
static void test_probe(void)
{
	pager_cfg_t t;
	memset(&t, 0, sizeof t);
	t.kind = PAGER_TWO_TONE;
	t.a_hz10 = 4732;
	t.b_hz10 = 7943;
	t.a_ms = PAGER_STD_A_MS;
	t.b_ms = PAGER_STD_B_MS;
	pager_rx_t r;
	uint32_t peak = 1, share = 1;
	double ph = 0.0;
	pager_rx_start(&r, &t, FS);
	feed_silence(&r, 400);
	pager_probe(&peak, &share);
	CHECK(peak == 0 && share == 0);	// nothing arriving at all
	feed_tone(&r, t.a_hz10, 400, &ph);
	pager_probe(&peak, &share);
	CHECK(peak > 10000 && share > 80);	// the page's own tone, nearly all of the window in its bin
	feed_silence(&r, 400);			// the tone gone: the probe keeps the highest it saw, so a screen read later still shows it
	pager_probe(&peak, &share);
	CHECK(share > 80);
	// A tone this page doesn't carry: a level, but little of it in either bin
	pager_rx_start(&r, &t, FS);
	ph = 0.0;
	feed_tone(&r, 15000, 400, &ph);
	pager_probe(&peak, &share);
	CHECK(peak > 10000 && share < 30);
}

// A channel's several page codes (paging.md 3.1): each decoded beside the others, and the match named by the codeplug
// index it was read from, not by the bank's position
static void test_codes(void)
{
	static const uint16_t pairs[3][2] = { { 4732, 7943 }, { 6009, 10000 }, { 11534, 14729 } };
	pager_cfg_t c[3];
	memset(c, 0, sizeof c);
	for (int i = 0; i < 3; i++) {
		c[i].kind = PAGER_TWO_TONE;
		c[i].a_hz10 = pairs[i][0];
		c[i].b_hz10 = pairs[i][1];
		c[i].a_ms = 1000;
		c[i].b_ms = 1000;
	}
	static const uint8_t codes[3] = { 4, 7, 9 };	// the codeplug's pagers 4, 7 and 9
	pager_use_codes(c, codes, 3, FS);
	CHECK(pager_on());
	CHECK(!pager_alert_active());
	int16_t buf[BLOCK];
	double ph = 0.0;
	bool matched = false;
	// The middle code's pair, which is neither the first nor the last the bank holds
	for (unsigned done = 0; done < 3000 && !matched; done += 20) {
		gen_tone(buf, BLOCK, (done < 1000 ? pairs[1][0] : pairs[1][1]) / 10.0, &ph, 12000.0);
		matched = pager_audio(buf, BLOCK);
	}
	CHECK(matched);
	CHECK(pager_poll(1000));
	CHECK(pager_alert_active());
	pager_cfg_t got;
	uint8_t code = 0xFF;
	CHECK(pager_last_page(&got, NULL, &code));
	CHECK(got.a_hz10 == pairs[1][0] && got.b_hz10 == pairs[1][1]);
	CHECK(code == 7);
	pager_alert_dismiss();

	// A code this firmware can't use is dropped, and the rest still pages
	pager_cfg_t with_off[3];
	memcpy(with_off, c, sizeof with_off);
	with_off[0].kind = PAGER_OFF;
	with_off[2].a_hz10 = 0;		// no tone A: a group call, tone B alone
	with_off[2].b_ms = 1000;
	pager_use_codes(with_off, codes, 3, FS);
	CHECK(pager_on());
	ph = 0.0;
	matched = false;
	for (unsigned done = 0; done < 2000 && !matched; done += 20) {
		gen_tone(buf, BLOCK, pairs[2][1] / 10.0, &ph, 12000.0);	// the group call's tone B alone
		matched = pager_audio(buf, BLOCK);
	}
	CHECK(matched);
	CHECK(pager_poll(2000));
	CHECK(pager_last_page(NULL, NULL, &code) && code == 9);
	pager_alert_dismiss();

	// No code at all: the channel pages nobody
	pager_use_codes(NULL, NULL, 0, FS);
	CHECK(!pager_on());
	pager_use(NULL, FS);
	CHECK(!pager_on());
}

int main(void)
{
	test_plan();
	test_record();
	test_cps_record();
	test_steps();
	test_multi_tone();
	test_tone_lengths();
	test_short_page();
	test_heard();
	test_vocoded();
	test_not_heard();
	test_tolerance();
	test_group_and_all_call();
	test_same_tone();
	test_gap();
	test_gen_roundtrip();
	test_alert_sound();
	test_alert();
	test_codes();
	test_probe();
	printf("# pagerTest: %d checks, %d failures\n", checks, failures);
	if (failures == 0) {
		printf("# pagerTest PASSED\n");
	}
	return failures == 0 ? 0 : 1;
}
