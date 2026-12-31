// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// The NOAA SAME header decoder (core/noaa/noaa_same.c, docs/spec/noaa-alert.md 7): synthetic bursts with noise and a
// clock error, three repeats giving one header, the end of message, the parser, and nothing from voice-band tones
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "noaa/noaa_same.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static noaa_same_t dec;
static unsigned headers, eoms;
static noaa_same_header_t last;
static double ph;		// the transmitter's continuous phase
static uint32_t seed = 99u;
static double noise = 0, baud = 520.8333, amp = 9000;

static void out(double v)
{
	seed = seed * 1103515245u + 12345u;
	v += ((double)((seed >> 16) & 0x7FFF) / 16384.0 - 1.0) * noise;
	noaa_same_header_t h;
	noaa_same_result_t r = noaa_same_sample(&dec, (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v), &h);
	if (r == NOAA_SAME_HEADER) {
		headers++;
		last = h;
	} else if (r == NOAA_SAME_EOM) {
		eoms++;
	}
}

static void silence(double s)
{
	for (unsigned i = 0; i < (unsigned)(s * 8000); i++) {
		out(0);
	}
}

// one burst: 16 bytes of 0xAB, then the text, LSB first
static void burst(const char *text)
{
	static double t;	// fractional samples carried between bits
	uint8_t bytes[300];
	unsigned n = 0;
	for (unsigned i = 0; i < 16; i++) {
		bytes[n++] = 0xAB;
	}
	for (const char *p = text; *p; p++) {
		bytes[n++] = (uint8_t)*p;
	}
	for (unsigned i = 0; i < n; i++) {
		for (unsigned b = 0; b < 8; b++) {
			double f = (bytes[i] >> b) & 1 ? 2083.3333 : 1562.5;
			t += 8000.0 / baud;
			while (t >= 1.0) {
				ph += 6.283185307179586 * f / 8000.0;
				out(amp * sin(ph));
				t -= 1.0;
			}
		}
	}
}

static void message(const char *hdr)
{
	for (int k = 0; k < 3; k++) {
		burst(hdr);
		silence(1.0);
	}
}

static const char *HDR = "ZCZC-WXR-TOR-048141-048229+0045-3561830-KEPZ/NWS-";

static void test_parse(void)
{
	noaa_same_header_t h;
	CHECK(noaa_same_parse(HDR, &h));
	CHECK(strcmp(h.org, "WXR") == 0 && strcmp(h.event, "TOR") == 0);
	CHECK(h.n_areas == 2 && h.areas[0] == 48141u && h.areas[1] == 48229u);
	CHECK(h.duration_min == 45 && h.issue_day == 356 && h.issue_hour == 18 && h.issue_min == 30);
	CHECK(strcmp(h.station, "KEPZ/NWS") == 0);
	CHECK(noaa_same_parse("ZCZC-WXR-RWT-000000+0015-0011200-KXYZ    -", &h) && h.areas[0] == 0);
	CHECK(!noaa_same_parse("ZCZC-WXR-TOR-04814-+0045-3561830-KEPZ/NWS-", &h));
	CHECK(!noaa_same_parse("ZCZC-WXR-TOR-048141+0045-3562530-KEPZ/NWS-", &h));	// hour 25
	CHECK(!noaa_same_parse("NNNN", &h));
	CHECK(strcmp(noaa_same_event_name("TOR"), "Tornado Warning") == 0);
	CHECK(noaa_same_event_name("XYZ") == NULL);
}

static void run(double n, double b, const char *what)
{
	noaa_same_reset(&dec);
	headers = eoms = 0;
	noise = n;
	baud = b;
	silence(0.5);
	message(HDR);
	CHECK(headers == 1);
	CHECK(strcmp(last.event, "TOR") == 0 && last.n_areas == 2 && strcmp(last.station, "KEPZ/NWS") == 0);
	silence(5.0);
	for (int k = 0; k < 3; k++) {
		burst("NNNN");
		silence(1.0);
	}
	CHECK(eoms == 1);
	// the next alert: a new header
	message("ZCZC-WXR-SVR-048141+0100-3561900-KEPZ/NWS-");
	CHECK(headers == 2 && strcmp(last.event, "SVR") == 0);
	if (failures) {
		printf("  (in: %s)\n", what);
	}
}

int main(void)
{
	test_parse();
	run(0, 520.8333, "clean");
	run(3000, 520.8333, "noise");
	run(1500, 520.8333 * 1.02, "2% fast");
	run(1500, 520.8333 * 0.98, "2% slow");
	// tones and silence alone: nothing
	noaa_same_reset(&dec);
	headers = eoms = 0;
	for (unsigned i = 0; i < 80000; i++) {
		out(9000 * sin(6.283185307179586 * 1050.0 * i / 8000.0));
	}
	noise = 4000;
	silence(10);
	CHECK(headers == 0 && eoms == 0);
	if (failures) {
		printf("noaaSameTest: %d failure(s)\n", failures);
		return 1;
	}
	printf("noaaSameTest: all passed\n");
	return 0;
}
