// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// NOAA Weather Radio SAME headers (docs/spec/noaa-alert.md 7): the 520.83 baud AFSK burst before an alert, 2083.3 Hz
// for a 1 and 1562.5 Hz for a 0, bytes least significant bit first behind 16 bytes of 0xAB, sent three times.
// "ZCZC-ORG-EEE-PSSCCC-...+TTTT-JJJHHMM-LLLLLLLL-" is a header, "NNNN" the end of the message. 8 kHz signed PCM in,
// fixed point only. noaaSameTest checks it against synthetic bursts.
#ifndef NOAA_SAME_H
#define NOAA_SAME_H
#include <stdint.h>
#include <stdbool.h>

#define NOAA_SAME_MAX_CHARS	268u	// the longest header: 31 locations
#define NOAA_SAME_MAX_AREAS	31u

typedef struct {
	char org[4];		// "WXR", "EAS", "CIV", "PEP"
	char event[4];		// "TOR", "SVR", "RWT", ...
	uint8_t n_areas;
	uint32_t areas[NOAA_SAME_MAX_AREAS];	// PSSCCC as a number (048141: El Paso County, Texas)
	uint16_t duration_min;	// +TTTT, hours and minutes, in minutes
	uint16_t issue_day;	// JJJ, day of the year
	uint8_t issue_hour, issue_min;	// HHMM, UTC
	char station[9];	// LLLLLLLL
} noaa_same_header_t;

typedef enum { NOAA_SAME_NONE, NOAA_SAME_HEADER, NOAA_SAME_EOM } noaa_same_result_t;

typedef struct {
	// tone correlators: a 15-sample (one bit) window of each tone's I and Q products
	int32_t buf[4][16];
	int32_t sum[4];
	uint8_t at;
	uint16_t ph_mark, ph_space;	// the reference tones' phases, 16.16 of a turn
	// bit clock
	uint32_t clk;
	bool last;
	// bytes
	uint8_t sr;
	uint8_t nbit;
	bool synced;
	uint8_t pre;		// preamble bytes seen
	uint16_t len;
	char text[NOAA_SAME_MAX_CHARS + 1];
	// the last header reported, so its two repeats give nothing
	char last_text[NOAA_SAME_MAX_CHARS + 1];
	uint32_t quiet;		// samples since the last header or EOM was reported
	bool eom_seen;
} noaa_same_t;

void noaa_same_reset(noaa_same_t *s);
// Feed one sample; NOAA_SAME_HEADER with *out filled when a new header has been read, NOAA_SAME_EOM at an end of
// message (once per message)
noaa_same_result_t noaa_same_sample(noaa_same_t *s, int16_t pcm, noaa_same_header_t *out);
// Parse a header's text ("ZCZC-..."); false when it isn't one
bool noaa_same_parse(const char *text, noaa_same_header_t *out);
// An event code's name ("TOR": "Tornado Warning"); NULL when not known
const char *noaa_same_event_name(const char *code);
#endif
