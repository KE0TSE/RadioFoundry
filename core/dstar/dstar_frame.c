// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// D-STAR on air: the header and its FEC, the data field, slow data, D-PRS (dstar.h, docs/spec/dstar.md 2-4)
#include "dstar.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

const uint8_t dstar_data_sync[DSTAR_DATA_BYTES] = { 0x55, 0x2D, 0x16 };
const uint8_t dstar_data_scramble[DSTAR_DATA_BYTES] = { 0x70, 0x4F, 0x93 };
const uint8_t dstar_end_pattern[DSTAR_END_BYTES] = { 0x55, 0x55, 0x55, 0x55, 0xC8, 0x7A };
const uint8_t dstar_voice_silence[DSTAR_VOICE_BYTES] = { 0x9E, 0x8D, 0x32, 0x88, 0x26, 0x1A, 0x3F, 0x61, 0xE8 };

#define GET_BIT(b, i)	(((b)[(i) >> 3] >> ((i) & 7)) & 1u)
#define PUT_BIT(b, i, v) ((b)[(i) >> 3] = (uint8_t)(((b)[(i) >> 3] & ~(1u << ((i) & 7))) | ((unsigned)(v) << ((i) & 7))))

uint16_t dstar_crc(const uint8_t *b, size_t n)
{
	uint16_t crc = 0xFFFF;

	for (size_t i = 0; i < n; i++) {
		crc ^= b[i];
		for (int k = 0; k < 8; k++)
			crc = (crc & 1u) ? (uint16_t)((crc >> 1) ^ 0x8408u) : (uint16_t)(crc >> 1);
	}
	return (uint16_t)~crc;
}

void dstar_header_bytes(const dstar_header_t *h, uint8_t out[DSTAR_HEADER_BYTES])
{
	memcpy(out, h->flag, 3);
	memcpy(out + 3, h->rpt2, DSTAR_CALL_LEN);
	memcpy(out + 11, h->rpt1, DSTAR_CALL_LEN);
	memcpy(out + 19, h->ur, DSTAR_CALL_LEN);
	memcpy(out + 27, h->my, DSTAR_CALL_LEN);
	memcpy(out + 35, h->suffix, DSTAR_SUFFIX_LEN);
	uint16_t crc = dstar_crc(out, DSTAR_HEADER_BYTES - 2);
	out[39] = (uint8_t)crc;
	out[40] = (uint8_t)(crc >> 8);
}

bool dstar_header_from_bytes(const uint8_t in[DSTAR_HEADER_BYTES], dstar_header_t *h)
{
	uint16_t crc = dstar_crc(in, DSTAR_HEADER_BYTES - 2);

	memcpy(h->flag, in, 3);
	memcpy(h->rpt2, in + 3, DSTAR_CALL_LEN);
	memcpy(h->rpt1, in + 11, DSTAR_CALL_LEN);
	memcpy(h->ur, in + 19, DSTAR_CALL_LEN);
	memcpy(h->my, in + 27, DSTAR_CALL_LEN);
	memcpy(h->suffix, in + 35, DSTAR_SUFFIX_LEN);
	return in[39] == (uint8_t)crc && in[40] == (uint8_t)(crc >> 8);
}

// --- The header's FEC (JARL D-STAR, 2.1.4): rate 1/2 K = 3 (1 + D + D^2, 1 + D^2), then a 24-column interleave and the
// x^7 + x^4 + 1 scrambler from all ones ---

#define HDR_IN_BITS	330	// 328 + two tail bits

// The interleaver: air bit i is coded bit interleave_at(i). The air bits fill 24 columns down, the first 12 columns 28
// rows deep and the rest 27; the coded bits are read out of that table row by row
static uint16_t interleave_at(uint16_t i)
{
	uint16_t col, row;

	if (i < 12u * 28u) {
		col = (uint16_t)(i / 28u);
		row = (uint16_t)(i % 28u);
	} else {
		col = (uint16_t)(12u + (i - 336u) / 27u);
		row = (uint16_t)((i - 336u) % 27u);
	}
	return (uint16_t)(row * 24u + col);
}

// ... and back: where coded bit k went on air
static uint16_t air_of(uint16_t k)
{
	uint16_t row = (uint16_t)(k / 24u), col = (uint16_t)(k % 24u);

	return col < 12u ? (uint16_t)(col * 28u + row) : (uint16_t)(336u + (col - 12u) * 27u + row);
}

static void scramble_bits(uint8_t *bits, uint16_t n)
{
	uint8_t r = 0x7F;

	for (uint16_t i = 0; i < n; i++) {
		uint8_t fb = (uint8_t)(((r >> 3) ^ (r >> 6)) & 1u);
		r = (uint8_t)(((r << 1) | fb) & 0x7Fu);
		if (fb)
			bits[i >> 3] ^= (uint8_t)(1u << (i & 7));
	}
}

void dstar_header_encode(const dstar_header_t *h, uint8_t air[DSTAR_HEADER_AIR_BYTES])
{
	uint8_t raw[DSTAR_HEADER_BYTES];
	uint8_t coded[DSTAR_HEADER_AIR_BYTES];
	unsigned d1 = 0, d2 = 0;

	dstar_header_bytes(h, raw);
	memset(coded, 0, sizeof coded);
	for (uint16_t i = 0; i < HDR_IN_BITS; i++) {
		unsigned b = i < DSTAR_HEADER_BYTES * 8u ? GET_BIT(raw, i) : 0u;
		PUT_BIT(coded, 2u * i, b ^ d1 ^ d2);
		PUT_BIT(coded, 2u * i + 1u, b ^ d2);
		d2 = d1;
		d1 = b;
	}
	memset(air, 0, DSTAR_HEADER_AIR_BYTES);
	for (uint16_t i = 0; i < DSTAR_HEADER_BITS; i++)
		PUT_BIT(air, i, GET_BIT(coded, interleave_at(i)));
	scramble_bits(air, DSTAR_HEADER_BITS);
}

// Coded bit k's soft value: descrambled where it went on air
static int8_t coded_soft(const int8_t *soft, const uint8_t *seq, uint16_t k)
{
	uint16_t a = air_of(k);
	int8_t s = soft[a];

	return GET_BIT(seq, a) ? (int8_t)(s == -128 ? 127 : -s) : s;
}

bool dstar_header_decode(const int8_t soft[DSTAR_HEADER_BITS], dstar_header_t *h, uint16_t *errs)
{
	// The scrambler's sequence by air position; coded bit k's soft value is read from where it went (air_of)
	uint8_t seq[DSTAR_HEADER_AIR_BYTES];
	memset(seq, 0, sizeof seq);
	scramble_bits(seq, DSTAR_HEADER_BITS);
#define CODED(k)	coded_soft(soft, seq, (uint16_t)(k))

	// Viterbi over four states (d1, d2): branch metric = agreement of the soft values with the expected bits
	int32_t pm[4] = { 0, -1000000, -1000000, -1000000 };
	// Survivors, a nibble a step: bit k, the survivor into state k came from the predecessor with d2 = 1 (the bit that
	// fell out). Task-level, one header at a time
	static uint8_t dec[(HDR_IN_BITS + 1) / 2];
	for (uint16_t i = 0; i < HDR_IN_BITS; i++) {
		int32_t s1 = CODED(2u * i), s2 = CODED(2u * i + 1u);
		int32_t npm[4];
		uint8_t d = 0;
		for (unsigned ns = 0; ns < 4; ns++) {
			// new state ns = (b, d1_old): b = ns >> 1... state encoding: bit1 = d1 (newest), bit0 = d2
			unsigned b = (ns >> 1) & 1u, od1 = ns & 1u;
			int32_t best = INT32_MIN;
			unsigned pick = 0;
			for (unsigned od2 = 0; od2 < 2; od2++) {
				unsigned ps = (od1 << 1) | od2;
				unsigned g1 = b ^ od1 ^ od2, g2 = b ^ od2;
				int32_t m = pm[ps] + (g1 ? s1 : -s1) + (g2 ? s2 : -s2);
				if (m > best) {
					best = m;
					pick = od2;
				}
			}
			npm[ns] = best;
			d |= (uint8_t)(pick << ns);
		}
		if (i & 1u)
			dec[i / 2] = (uint8_t)((dec[i / 2] & 0x0Fu) | (d << 4));
		else
			dec[i / 2] = d;
		memcpy(pm, npm, sizeof pm);
	}
	// The tail leaves the encoder at state 0: trace back from there
	uint8_t raw[DSTAR_HEADER_BYTES + 1];
	memset(raw, 0, sizeof raw);
	unsigned st = 0;
	for (int i = HDR_IN_BITS - 1; i >= 0; i--) {
		unsigned b = (st >> 1) & 1u, od1 = st & 1u, od2 = (dec[i / 2] >> ((i & 1) * 4 + (int)st)) & 1u;
		if ((unsigned)i < DSTAR_HEADER_BYTES * 8u)
			PUT_BIT(raw, (unsigned)i, b);
		st = (od1 << 1) | od2;
	}
	if (errs != NULL) {
		// The channel bits the decoder disagreed with: re-encode and compare with the hard decisions
		unsigned d1 = 0, d2 = 0;
		uint16_t n = 0;
		for (uint16_t i = 0; i < HDR_IN_BITS; i++) {
			unsigned b = i < DSTAR_HEADER_BYTES * 8u ? GET_BIT(raw, i) : 0u;
			unsigned g1 = b ^ d1 ^ d2, g2 = b ^ d2;
			n = (uint16_t)(n + ((CODED(2u * i) >= 0) != (g1 != 0)) + ((CODED(2u * i + 1u) >= 0) != (g2 != 0)));
			d2 = d1;
			d1 = b;
		}
		*errs = n;
	}
#undef CODED
	return dstar_header_from_bytes(raw, h);
}

// --- Callsigns ---

void dstar_call_set(char *field, size_t len, const char *text)
{
	size_t i = 0;

	for (; text != NULL && text[i] != '\0' && i < len; i++) {
		char ch = text[i];
		field[i] = (ch >= 'a' && ch <= 'z') ? (char)(ch - 'a' + 'A') : (ch < ' ' || ch > '~') ? ' ' : ch;
	}
	for (; i < len; i++)
		field[i] = ' ';
}

void dstar_call_get(const char *field, size_t len, char *out)
{
	size_t n = len;

	while (n > 0 && (field[n - 1] == ' ' || field[n - 1] == '\0'))
		n--;
	for (size_t i = 0; i < n; i++)
		out[i] = (field[i] < ' ' || field[i] > '~') ? '?' : field[i];
	out[n] = '\0';
}

bool dstar_call_valid(const char *field)
{
	size_t n = DSTAR_CALL_LEN;
	bool digit = false;

	while (n > 0 && field[n - 1] == ' ')
		n--;
	if (n < 3)
		return false;
	for (size_t i = 0; i < n; i++) {
		char c = field[i];
		bool d = c >= '0' && c <= '9';
		if (!d && !(c >= 'A' && c <= 'Z'))
			return false;
		if (d && i < 4)
			digit = true;
	}
	return digit;
}

// --- Slow data, transmit ---

void dstar_sd_tx_init(dstar_sd_tx_t *t, const dstar_header_t *h, const dstar_sd_tx_cfg_t *cfg)
{
	memset(t, 0, sizeof *t);
	if (cfg != NULL)
		t->cfg = *cfg;
	t->cfg.message[DSTAR_MESSAGE_LEN] = '\0';
	dstar_header_bytes(h, t->header);
}

// The next block's six bytes. Block b of superframe s: the message in the first four blocks of the first two
// superframes; D-PRS in the blocks after that until it is all sent (again every 15 superframes, about 6 s); the
// header in the rest, five bytes a block
static void next_block(dstar_sd_tx_t *t, uint32_t sf, uint8_t b, uint8_t out[DSTAR_BLOCK_BYTES])
{
	memset(out, 0x66, DSTAR_BLOCK_BYTES);
	if (t->cfg.message[0] != '\0' && sf < 2 && b < 4) {
		size_t len = strlen(t->cfg.message);
		out[0] = (uint8_t)(0x40u | b);
		for (unsigned i = 0; i < 5; i++) {
			unsigned at = b * 5u + i;
			out[1 + i] = (uint8_t)(at < len ? t->cfg.message[at] : ' ');
		}
		return;
	}
	if (t->cfg.gps != NULL && t->cfg.gps_len > 0 && sf >= 1) {
		if (t->gps_at >= t->cfg.gps_len && sf % 15u == 1u && b == 0)
			t->gps_at = 0;		// once more, for a station that came in late
		if (t->gps_at < t->cfg.gps_len) {
			uint16_t n = (uint16_t)(t->cfg.gps_len - t->gps_at);
			if (n > 5)
				n = 5;
			out[0] = (uint8_t)(0x30u | n);
			memcpy(out + 1, t->cfg.gps + t->gps_at, n);
			t->gps_at = (uint16_t)(t->gps_at + n);
			return;
		}
	}
	uint8_t n = (uint8_t)(DSTAR_HEADER_BYTES - t->hdr_at);
	if (n > 5)
		n = 5;
	out[0] = (uint8_t)(0x50u | n);
	memcpy(out + 1, t->header + t->hdr_at, n);
	t->hdr_at = (uint8_t)(t->hdr_at + n);
	if (t->hdr_at >= DSTAR_HEADER_BYTES)
		t->hdr_at = 0;
}

void dstar_sd_tx_next(dstar_sd_tx_t *t, uint8_t data[DSTAR_DATA_BYTES])
{
	uint32_t f = t->frame++;
	unsigned pos = (unsigned)(f % DSTAR_SUPERFRAME);

	if (pos == 0) {
		memcpy(data, dstar_data_sync, DSTAR_DATA_BYTES);
		t->hdr_at = 0;		// each superframe's header blocks start at its first byte
		return;
	}
	if (pos & 1u)
		next_block(t, f / DSTAR_SUPERFRAME, (uint8_t)((pos - 1u) / 2u), t->block);
	const uint8_t *half = t->block + ((pos & 1u) ? 0 : 3);
	for (unsigned i = 0; i < DSTAR_DATA_BYTES; i++)
		data[i] = (uint8_t)(half[i] ^ dstar_data_scramble[i]);
}

// --- Slow data, receive ---

void dstar_sd_rx_init(dstar_sd_rx_t *r)
{
	memset(r, 0, sizeof *r);
	memset(r->message, ' ', DSTAR_MESSAGE_LEN);
}

void dstar_sd_rx_lost(dstar_sd_rx_t *r)
{
	r->pos = 0;
}

static bool take_block(dstar_sd_rx_t *r)
{
	const uint8_t *b = r->block;
	unsigned type = b[0] >> 4, n = b[0] & 0x0Fu;
	bool changed = false;

	switch (type) {
	case DSTAR_SD_MESSAGE:
		if (n < 4) {
			for (unsigned i = 0; i < 5; i++) {
				char c = (char)b[1 + i];
				r->message[n * 5u + i] = (c < ' ' || c > '~') ? ' ' : c;
			}
			r->message[DSTAR_MESSAGE_LEN] = '\0';
			r->message_blocks |= (uint8_t)(1u << n);
			changed = true;
		}
		break;
	case DSTAR_SD_HEADER:
		if (n > 5)
			break;
		if (r->hdr_at + n > DSTAR_HEADER_BYTES)
			r->hdr_at = 0;
		memcpy(r->hdr + r->hdr_at, b + 1, n);
		r->hdr_at = (uint8_t)(r->hdr_at + n);
		if (r->hdr_at >= DSTAR_HEADER_BYTES) {
			dstar_header_t h;
			if (dstar_header_from_bytes(r->hdr, &h)) {
				if (!r->header_ok || memcmp(&h, &r->header, sizeof h) != 0)
					changed = true;
				r->header = h;
				r->header_ok = true;
			}
			r->hdr_at = 0;
		}
		break;
	case DSTAR_SD_GPS:
		if (n > 5)
			break;
		for (unsigned i = 0; i < n; i++) {
			char c = (char)b[1 + i];
			if (c == '\r' || c == '\n') {
				if (r->line_at > 0) {
					memcpy(r->gps, r->line, r->line_at);
					r->gps[r->line_at] = '\0';
					r->gps_lines++;
					changed = true;
				}
				r->line_at = 0;
			} else if (r->line_at < DSTAR_GPS_LINE_MAX) {
				r->line[r->line_at++] = c;
			} else {
				r->line_at = 0;		// too long: not a line we keep
			}
		}
		break;
	default:
		break;
	}
	return changed;
}

bool dstar_sd_rx_frame(dstar_sd_rx_t *r, const uint8_t data[DSTAR_DATA_BYTES], bool sync)
{
	if (sync) {
		r->pos = 1;		// the next frame is the first of the superframe's data
		r->hdr_at = 0;
		return false;
	}
	if (r->pos == 0 || r->pos > 20)
		return false;
	unsigned p = r->pos++;
	uint8_t *half = r->block + ((p & 1u) ? 0 : 3);
	for (unsigned i = 0; i < DSTAR_DATA_BYTES; i++)
		half[i] = (uint8_t)(data[i] ^ dstar_data_scramble[i]);
	return (p & 1u) ? false : take_block(r);
}

// --- D-PRS ---

size_t dstar_dprs_build(const char *call, const char *info, char *out, size_t max)
{
	char body[160];
	int n = snprintf(body, sizeof body, "%s>APRS,DSTAR*:%s\r", call, info);

	if (n <= 0 || (size_t)n >= sizeof body || (size_t)n + 11u > max)
		return 0;
	uint16_t crc = dstar_crc((const uint8_t *)body, (size_t)n);
	int m = snprintf(out, max, "$$CRC%04X,%s", crc, body);
	return m > 0 && (size_t)m < max ? (size_t)m : 0;
}

static int hexval(char c)
{
	return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

bool dstar_dprs_parse(const char *line, size_t n, const char **src, size_t *src_len, const char **info,
		      size_t *info_len)
{
	if (n < 12 || memcmp(line, "$$CRC", 5) != 0 || line[9] != ',')
		return false;
	unsigned want = 0;
	for (int i = 5; i < 9; i++) {
		int v = hexval(line[i]);
		if (v < 0)
			return false;
		want = (want << 4) | (unsigned)v;
	}
	// The check covers everything after the comma and the line's end, which the slow data receiver drops
	uint8_t tmp[DSTAR_GPS_LINE_MAX + 2];
	size_t body = n - 10;
	if (body > DSTAR_GPS_LINE_MAX)
		return false;
	memcpy(tmp, line + 10, body);
	tmp[body] = '\r';
	if (dstar_crc(tmp, body + 1) != want)
		return false;
	const char *s = line + 10, *end = line + n;
	const char *gt = memchr(s, '>', (size_t)(end - s));
	const char *colon = memchr(s, ':', (size_t)(end - s));
	if (gt == NULL || colon == NULL || gt > colon || gt == s)
		return false;
	*src = s;
	*src_len = (size_t)(gt - s);
	*info = colon + 1;
	*info_len = (size_t)(end - colon - 1);
	return true;
}

uint16_t dstar_opening(const dstar_header_t *h, uint16_t sync_bits, uint8_t *out, size_t max)
{
	uint16_t total = (uint16_t)(sync_bits + DSTAR_FRAME_SYNC_BITS + DSTAR_HEADER_BITS);
	uint8_t air[DSTAR_HEADER_AIR_BYTES];

	if ((size_t)(total + 7u) / 8u > max)
		return 0;
	memset(out, 0, (total + 7u) / 8u);
	uint16_t at = 0;
	for (uint16_t i = 0; i < sync_bits; i++, at++)
		PUT_BIT(out, at, (i & 1u) == 0);	// 1010...
	for (uint16_t i = 0; i < DSTAR_FRAME_SYNC_BITS; i++, at++)
		PUT_BIT(out, at, (DSTAR_FRAME_SYNC >> i) & 1u);
	dstar_header_encode(h, air);
	for (uint16_t i = 0; i < DSTAR_HEADER_BITS; i++, at++)
		PUT_BIT(out, at, GET_BIT(air, i));
	return at;
}
