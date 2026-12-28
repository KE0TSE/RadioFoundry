// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// D-STAR digital voice (DV) on air (docs/spec/dstar.md): the radio header with its FEC, the voice frames and their
// data field, the slow data carried in it (the header again, the text message, D-PRS positions) and the bits that open
// and close a transmission. Bits go on air least significant bit of each byte first. Pure: no RTOS or board call.
//
// D-STAR is a registered trademark of Icom Incorporated. RadioFoundry is not affiliated with or endorsed by Icom.
#ifndef RFOUNDRY_DSTAR_H
#define RFOUNDRY_DSTAR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DSTAR_CALL_LEN		8	// a callsign field: space padded
#define DSTAR_SUFFIX_LEN	4
#define DSTAR_HEADER_BYTES	41	// three flags, RPT2, RPT1, UR, MY, the suffix and the check (P_FCS)
#define DSTAR_HEADER_BITS	660	// on air, after the FEC (330 bits in, two tail bits included)
#define DSTAR_HEADER_AIR_BYTES	83	// 660 bits, the last byte's top four unused
#define DSTAR_VOICE_BYTES	9	// the 72-bit voice frame (core/mbe/mbe2400.h's frame, as on air)
#define DSTAR_DATA_BYTES	3	// the data field behind it
#define DSTAR_FRAME_BYTES	12
#define DSTAR_FRAME_BITS	96
#define DSTAR_SUPERFRAME	21	// frames from one data sync to the next: the sync frame and 20 carrying slow data
#define DSTAR_BLOCK_BYTES	6	// slow data travels in blocks of two frames: a mini-header and five bytes
#define DSTAR_MESSAGE_LEN	20	// the text message: four blocks of five characters
#define DSTAR_END_BYTES		6	// the end pattern, sent in place of a frame
#define DSTAR_SYNC_BITS		24	// the data field's sync pattern, every 21st frame
#define DSTAR_FRAME_SYNC_BITS	15	// the frame sync ahead of the header

// Header flag 1
#define DSTAR_FLAG1_REPEATER	0x40	// sent through a repeater (RPT1 and RPT2 name it), else direct
#define DSTAR_FLAG1_URGENT	0x08

// The data field of the sync frame, the scrambling of the others, the end pattern (all as on air)
extern const uint8_t dstar_data_sync[DSTAR_DATA_BYTES];
extern const uint8_t dstar_data_scramble[DSTAR_DATA_BYTES];
extern const uint8_t dstar_end_pattern[DSTAR_END_BYTES];
// A voice frame of silence (the 2400 bit/s codec's, core/mbe/mbe2400.h)
extern const uint8_t dstar_voice_silence[DSTAR_VOICE_BYTES];
// The frame sync (15 bits, least significant first) and the bit sync's two symbols ahead of it: 1010... ending in 0
#define DSTAR_FRAME_SYNC	0x0537u

typedef struct {
	uint8_t flag[3];
	char rpt2[DSTAR_CALL_LEN];	// space padded, not terminated
	char rpt1[DSTAR_CALL_LEN];
	char ur[DSTAR_CALL_LEN];
	char my[DSTAR_CALL_LEN];
	char suffix[DSTAR_SUFFIX_LEN];
} dstar_header_t;

// The header's check: CRC-CCITT, reflected (0x8408), from 0xFFFF, inverted, over n bytes
uint16_t dstar_crc(const uint8_t *b, size_t n);
// The 41 bytes, the check filled in; their check right
void dstar_header_bytes(const dstar_header_t *h, uint8_t out[DSTAR_HEADER_BYTES]);
bool dstar_header_from_bytes(const uint8_t in[DSTAR_HEADER_BYTES], dstar_header_t *h);

// The header on air: FEC (rate 1/2, K = 3), interleave and scramble. 660 bits in air[], bit i at bit i % 8 of byte i / 8
void dstar_header_encode(const dstar_header_t *h, uint8_t air[DSTAR_HEADER_AIR_BYTES]);
// The other way, from soft values (one per bit, + for a 1, - for a 0; NULL hard bits): Viterbi. False when the check
// fails. errs, when not NULL: the channel bits the decoder corrected
bool dstar_header_decode(const int8_t soft[DSTAR_HEADER_BITS], dstar_header_t *h, uint16_t *errs);

// A callsign field from text: upper case, space padded, cut at 8 (len for the suffix: 4)
void dstar_call_set(char *field, size_t len, const char *text);
// ... back to text without trailing spaces (out: len + 1)
void dstar_call_get(const char *field, size_t len, char *out);
// A callsign field that a radio would send as MY: letters and digits, a digit in the first four, no space inside
bool dstar_call_valid(const char *field);

// --- Slow data ---

// The mini-header's type (its top four bits)
enum {
	DSTAR_SD_GPS = 0x3,		// D-PRS or NMEA text, n bytes (low four bits)
	DSTAR_SD_MESSAGE = 0x4,		// the text message: block 0..3 (low four bits), five characters
	DSTAR_SD_HEADER = 0x5,		// the radio header again, n bytes
	DSTAR_SD_FILL = 0x6,		// 0x66: nothing
	DSTAR_SD_SQUELCH = 0xC,		// digital code squelch
};

// What a transmission sends in its slow data
typedef struct {
	char message[DSTAR_MESSAGE_LEN + 1];	// "" none
	const char *gps;			// a D-PRS line ("$$CRC...\r"), NULL none
	uint16_t gps_len;
} dstar_sd_tx_cfg_t;

typedef struct {
	dstar_sd_tx_cfg_t cfg;
	uint8_t header[DSTAR_HEADER_BYTES];
	uint32_t frame;			// voice frames sent (frame % 21 == 0: the sync frame)
	uint16_t gps_at;		// bytes of the D-PRS line sent
	uint8_t hdr_at;			// bytes of the header sent in the current round
	uint8_t block[DSTAR_BLOCK_BYTES];
} dstar_sd_tx_t;

void dstar_sd_tx_init(dstar_sd_tx_t *t, const dstar_header_t *h, const dstar_sd_tx_cfg_t *cfg);
// The data field of the next voice frame, as on air (scrambled, or the sync)
void dstar_sd_tx_next(dstar_sd_tx_t *t, uint8_t data[DSTAR_DATA_BYTES]);

// Receive: what came in the slow data of one call
#define DSTAR_GPS_LINE_MAX	120
typedef struct {
	char message[DSTAR_MESSAGE_LEN + 1];	// as received; blocks not yet in are spaces
	uint8_t message_blocks;			// bit k: block k came
	bool header_ok;				// the header came in the slow data with a good check
	dstar_header_t header;
	char gps[DSTAR_GPS_LINE_MAX + 1];	// the last whole GPS line (D-PRS or NMEA), "" none
	uint8_t gps_lines;			// lines completed (moves when a new one is in gps)
	// working state
	uint8_t pos;				// frames since the sync, 1..20 (0: unknown, no sync seen)
	uint8_t block[DSTAR_BLOCK_BYTES];
	uint8_t hdr[DSTAR_HEADER_BYTES];
	uint8_t hdr_at;
	char line[DSTAR_GPS_LINE_MAX + 1];
	uint8_t line_at;
} dstar_sd_rx_t;

void dstar_sd_rx_init(dstar_sd_rx_t *r);
// The data field of a frame as on air; sync: the frame is a sync frame (the caller found the pattern), frames
// between syncs count on. Returns true when something visible changed (message, header, a GPS line)
bool dstar_sd_rx_frame(dstar_sd_rx_t *r, const uint8_t data[DSTAR_DATA_BYTES], bool sync);
// The frame count was lost (a frame missed): blocks in progress are dropped until the next sync
void dstar_sd_rx_lost(dstar_sd_rx_t *r);

// --- D-PRS (positions in the GPS slow data) ---

// "$$CRCxxxx,CALL>APRS,DSTAR*:" + info + "\r": info is an APRS information field (aprs_build_position). call is MY
// as text (with an SSID or not). Returns the length (0 when it doesn't fit)
size_t dstar_dprs_build(const char *call, const char *info, char *out, size_t max);
// A D-PRS line's check right: the source call and the information field (pointers into line, lengths)
bool dstar_dprs_parse(const char *line, size_t n, const char **src, size_t *src_len, const char **info,
		      size_t *info_len);

// The bits of a transmission's opening: n bit-sync symbols (1010..., n even), the frame sync, the header. Writes
// bit i of the opening to bit i % 8 of out[i / 8]; returns the bit count
uint16_t dstar_opening(const dstar_header_t *h, uint16_t sync_bits, uint8_t *out, size_t max);

#endif
