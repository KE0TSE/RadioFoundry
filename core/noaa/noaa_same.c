// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// NOAA SAME header decoder (noaa_same.h; docs/spec/noaa-alert.md 7)
#include "noaa/noaa_same.h"
#include <string.h>

#define RATE		8000u
#define WIN		15u	// one bit is 15.36 samples
// phase steps, 65536 a turn: 2083.33 Hz and 1562.5 Hz at 8 kHz
#define STEP_MARK	17067u
#define STEP_SPACE	12800u
// bit clock, 2^32 a bit: 520.833 baud at 8 kHz
#define CLK_STEP	279620267u
// gaps: a message's bursts are about 1 s apart, a header ends within 3 s of the next byte
#define REPEAT_QUIET	(RATE * 12u)

// A quarter of a sine wave, Q14, 64 steps; the rest by symmetry
static const int16_t quarter[65] = {
	0, 402, 804, 1205, 1606, 2006, 2404, 2801, 3196, 3590, 3981, 4370, 4756, 5139, 5520, 5897,
	6270, 6639, 7005, 7366, 7723, 8076, 8423, 8765, 9102, 9434, 9760, 10080, 10394, 10702, 11003, 11297,
	11585, 11866, 12140, 12406, 12665, 12916, 13160, 13395, 13623, 13842, 14053, 14256, 14449, 14635, 14811, 14978,
	15137, 15286, 15426, 15557, 15679, 15791, 15893, 15986, 16069, 16143, 16207, 16261, 16305, 16340, 16364, 16379,
	16384,
};

static int32_t sin16(uint16_t ph)
{
	uint16_t i = (uint16_t)(ph >> 8);	// 256 steps a turn
	uint8_t q = (uint8_t)(i >> 6);
	uint8_t k = (uint8_t)(i & 63u);
	int32_t v = (q & 1u) ? quarter[64 - k] : quarter[k];
	return (q & 2u) ? -v : v;
}

void noaa_same_reset(noaa_same_t *s)
{
	memset(s, 0, sizeof *s);
	s->quiet = REPEAT_QUIET;
}

static bool digits(const char *p, unsigned n, uint32_t *v)
{
	uint32_t x = 0;
	for (unsigned i = 0; i < n; i++) {
		if (p[i] < '0' || p[i] > '9') {
			return false;
		}
		x = x * 10u + (uint32_t)(p[i] - '0');
	}
	*v = x;
	return true;
}

static bool upper(const char *p, unsigned n)
{
	for (unsigned i = 0; i < n; i++) {
		if (p[i] < 'A' || p[i] > 'Z') {
			return false;
		}
	}
	return true;
}

bool noaa_same_parse(const char *t, noaa_same_header_t *h)
{
	memset(h, 0, sizeof *h);
	if (strncmp(t, "ZCZC-", 5) != 0) {
		return false;
	}
	const char *p = t + 5;
	if (!upper(p, 3) || p[3] != '-' || !upper(p + 4, 3) || p[7] != '-') {
		return false;
	}
	memcpy(h->org, p, 3);
	memcpy(h->event, p + 4, 3);
	p += 8;
	for (;;) {
		uint32_t a;
		if (!digits(p, 6, &a)) {
			return false;
		}
		if (h->n_areas < NOAA_SAME_MAX_AREAS) {
			h->areas[h->n_areas++] = a;
		}
		p += 6;
		if (*p == '+') {
			break;
		}
		if (*p != '-') {
			return false;
		}
		p++;
	}
	uint32_t hh, mm, jjj;
	if (!digits(p + 1, 2, &hh) || !digits(p + 3, 2, &mm) || p[5] != '-') {
		return false;
	}
	h->duration_min = (uint16_t)(hh * 60u + mm);
	p += 6;
	if (!digits(p, 3, &jjj) || !digits(p + 3, 2, &hh) || !digits(p + 5, 2, &mm) || p[7] != '-' || jjj > 366u ||
	    hh > 23u || mm > 59u) {
		return false;
	}
	h->issue_day = (uint16_t)jjj;
	h->issue_hour = (uint8_t)hh;
	h->issue_min = (uint8_t)mm;
	p += 8;
	unsigned n = 0;
	while (n < 8u && p[n] != 0 && p[n] != '-') {
		n++;
	}
	if (n == 0) {
		return false;
	}
	memcpy(h->station, p, n);
	return true;
}

// A header is complete once its station field ends: "-JJJHHMM-" then up to 8 characters and '-'
static bool header_complete(const char *t, uint16_t len)
{
	const char *plus = memchr(t, '+', len);
	if (plus == NULL) {
		return false;
	}
	unsigned dashes = 0;
	for (const char *q = plus; q < t + len; q++) {
		dashes += *q == '-';
	}
	return dashes >= 3u;
}

static noaa_same_result_t end_text(noaa_same_t *s, noaa_same_header_t *out)
{
	noaa_same_result_t r = NOAA_SAME_NONE;
	s->text[s->len] = 0;
	if (s->len >= 4u && strncmp(s->text, "NNNN", 4) == 0) {
		if (!s->eom_seen) {
			r = NOAA_SAME_EOM;
		}
		s->eom_seen = true;
		s->last_text[0] = 0;
		s->quiet = 0;
	} else if (noaa_same_parse(s->text, out)) {
		// the same header again within a message is one of its repeats
		if (!(s->quiet < REPEAT_QUIET && strcmp(s->text, s->last_text) == 0)) {
			strcpy(s->last_text, s->text);
			s->eom_seen = false;
			r = NOAA_SAME_HEADER;
		}
		s->quiet = 0;
	}
	s->synced = false;
	s->pre = 0;
	s->len = 0;
	return r;
}

static noaa_same_result_t byte_in(noaa_same_t *s, uint8_t c, noaa_same_header_t *out)
{
	if (s->len == 0 && c == 0xABu) {
		return NOAA_SAME_NONE;	// still the preamble
	}
	if (c < 0x20u || c > 0x7Eu) {
		return s->len != 0 ? end_text(s, out) : (s->synced = false, s->pre = 0, NOAA_SAME_NONE);
	}
	s->text[s->len++] = (char)c;
	if (s->len == 4u && strncmp(s->text, "NNNN", 4) == 0) {
		return end_text(s, out);
	}
	if (s->len >= 5u && strncmp(s->text, "ZCZC-", 5) != 0) {
		s->len = 0;		// not a header
		s->synced = false;
		s->pre = 0;
		return NOAA_SAME_NONE;
	}
	if ((c == '-' && header_complete(s->text, s->len)) || s->len >= NOAA_SAME_MAX_CHARS) {
		return end_text(s, out);
	}
	return NOAA_SAME_NONE;
}

noaa_same_result_t noaa_same_sample(noaa_same_t *s, int16_t pcm, noaa_same_header_t *out)
{
	if (s->quiet < 0xFFFFFFFFu) {
		s->quiet++;
	}
	int32_t x = pcm / 8;		// 12 bits
	int32_t v[4] = {
		(x * sin16(s->ph_mark)) >> 14, (x * sin16((uint16_t)(s->ph_mark + 16384u))) >> 14,
		(x * sin16(s->ph_space)) >> 14, (x * sin16((uint16_t)(s->ph_space + 16384u))) >> 14,
	};
	s->ph_mark = (uint16_t)(s->ph_mark + STEP_MARK);
	s->ph_space = (uint16_t)(s->ph_space + STEP_SPACE);
	for (unsigned k = 0; k < 4u; k++) {
		s->sum[k] += v[k] - s->buf[k][s->at];
		s->buf[k][s->at] = v[k];
	}
	s->at = (uint8_t)((s->at + 1u) % WIN);
	int64_t mark = (int64_t)s->sum[0] * s->sum[0] + (int64_t)s->sum[1] * s->sum[1];
	int64_t space = (int64_t)s->sum[2] * s->sum[2] + (int64_t)s->sum[3] * s->sum[3];
	bool d = mark > space;
	// the bit clock: a transition is the edge between bits, half a bit from the sampling point
	if (d != s->last) {
		s->last = d;
		int32_t err = (int32_t)(s->clk - 0x80000000u);
		s->clk -= (uint32_t)(err / 4);
	}
	uint32_t was = s->clk;
	s->clk += CLK_STEP;
	if (s->clk >= was) {
		return NOAA_SAME_NONE;
	}
	// a bit (the window lags half a bit behind: the clock's wrap is the window's middle)
	s->sr = (uint8_t)((s->sr >> 1) | (d ? 0x80u : 0u));
	if (!s->synced) {
		if (s->sr == 0xABu) {
			s->synced = true;
			s->nbit = 0;
			s->pre = 1;
			s->len = 0;
		}
		return NOAA_SAME_NONE;
	}
	if (++s->nbit < 8u) {
		return NOAA_SAME_NONE;
	}
	s->nbit = 0;
	return byte_in(s, s->sr, out);
}

static const struct { char code[4]; const char *name; } events[] = {
	{ "TOR", "Tornado Warning" }, { "TOA", "Tornado Watch" }, { "SVR", "Severe T-storm Warning" },
	{ "SVA", "Severe T-storm Watch" }, { "SVS", "Severe Weather Stmt" }, { "FFW", "Flash Flood Warning" },
	{ "FFA", "Flash Flood Watch" }, { "FFS", "Flash Flood Statement" }, { "FLW", "Flood Warning" },
	{ "FLA", "Flood Watch" }, { "FLS", "Flood Statement" }, { "WSW", "Winter Storm Warning" },
	{ "WSA", "Winter Storm Watch" }, { "BZW", "Blizzard Warning" }, { "HWW", "High Wind Warning" },
	{ "HWA", "High Wind Watch" }, { "EWW", "Extreme Wind Warning" }, { "DSW", "Dust Storm Warning" },
	{ "FRW", "Fire Warning" }, { "HUW", "Hurricane Warning" }, { "HUA", "Hurricane Watch" },
	{ "TRW", "Tropical Storm Warning" }, { "TRA", "Tropical Storm Watch" }, { "TSW", "Tsunami Warning" },
	{ "TSA", "Tsunami Watch" }, { "SMW", "Special Marine Warning" }, { "SPS", "Special Weather Stmt" },
	{ "CEM", "Civil Emergency" }, { "EVI", "Evacuation Immediate" }, { "SPW", "Shelter in Place" },
	{ "LAE", "Local Area Emergency" }, { "HMW", "Hazardous Materials" }, { "CAE", "Child Abduction" },
	{ "EAN", "National Emergency" }, { "NPT", "National Periodic Test" }, { "RWT", "Required Weekly Test" },
	{ "RMT", "Required Monthly Test" }, { "ADR", "Administrative Message" }, { "AVW", "Avalanche Warning" },
	{ "EQW", "Earthquake Warning" }, { "NUW", "Nuclear Plant Warning" }, { "RHW", "Radiological Hazard" },
	{ "VOW", "Volcano Warning" }, { "WFW", "Wildfire Warning" },
};

const char *noaa_same_event_name(const char *code)
{
	for (unsigned i = 0; i < sizeof events / sizeof events[0]; i++) {
		if (strncmp(code, events[i].code, 3) == 0) {
			return events[i].name;
		}
	}
	return NULL;
}
