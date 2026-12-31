// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// MDC-1200 (docs/spec/mdc1200.md): the 1200 baud data burst an FM radio keys at the start or end of a transmission to
// say which radio is talking. This file is the burst itself, with no board, no RTOS and no audio stream in it: the 14
// byte codeword from an opcode, an argument and a unit ID, the 26 byte on-air burst around it, and the FFSK audio a
// radio without a bit-level modulator sends instead.
//
// The framing is Motorola's, as Tait documents it (TN-1103, a Tait radio's own implementation): a 24 bit preamble, a
// 40 bit sync word, then a 112 bit codeword built from a 48 bit payload (opcode, argument, unit ID, CRC-16) through a
// rate 1/2 convolutional code and a column interleaver (mdc1200.md 4).
#ifndef CORE_MDC_MDC1200_H
#define CORE_MDC_MDC1200_H

#include <stdint.h>
#include <stdbool.h>

// The burst's constants. The sync word is sent most significant bit first, in five bytes
#define MDC_SYNC_BITS		40u
#define MDC_PREAMBLE_BITS	56u		// seven bytes of 01010101: long enough for the receiver's clock recovery
#define MDC_CODE_BITS		112u
#define MDC_CODE_BYTES		14u
#define MDC_BURST_BITS		(MDC_PREAMBLE_BITS + MDC_SYNC_BITS + MDC_CODE_BITS)	// 208: 173 ms at 1200 baud
#define MDC_BURST_BYTES		(MDC_BURST_BITS / 8u)				// 26
#define MDC_BAUD		1200u

// The FFSK audio: a mark (1200 Hz) for a bit equal to the one before it, a space (1800 Hz, one and a half cycles) for
// a bit that changed. A receiver recovers the data as the running XOR of its tone decisions, so the precoding is part
// of the burst, not of the modulator
#define MDC_HZ_MARK		1200u
#define MDC_HZ_SPACE		1800u

// The unit ID's opcode for a PTT ID (ANI): what a dispatch console reads as "this radio is talking". The argument is
// the sender's own, 0 unless a system asks for something else
#define MDC_OP_PTT_ID		0x01u
// The argument of the default ANI sequence. The 16 bit PTT message type a radio or a console publishes (Tait's TM8100,
// the Vertex encoders, AllStarLink's decoder logs) is 0x8001: opcode 0x01 with argument 0x80. A receiver's table reads
// the pair, so an ANI sent with 0x01 here is a different message and a Motorola or a Kenwood does not name it
#define MDC_ANI_ARG		0x80u

typedef struct {
	uint8_t op;		// MDC_OP_PTT_ID, or another opcode the radio's system needs
	uint8_t arg;
	uint16_t id;		// the unit ID, 0000-FFFF
} mdc_msg_t;

// The 48 information bits' CRC: CRC-16/CCITT reflected, polynomial 0x1021, initial 0, final XOR 0xFFFF, over the four
// header bytes (op, arg, ID high, ID low), emitted little endian
uint16_t mdc_crc(const uint8_t *v, int len);

// The codeword: op, arg, ID big endian, CRC little endian, one zero byte of code flush, then the convolutional parity
// of those seven bytes, column-interleaved over the 112 bits. out is MDC_CODE_BYTES bytes, most significant bit first
void mdc_codeword(const mdc_msg_t *msg, uint8_t out[MDC_CODE_BYTES]);

// The whole burst as bits, one per byte (0 or 1), in the order they go on the air: the preamble, the sync word, the
// codeword, with every bit already XOR precoded (bit 0 is sent as a change, so a burst always starts with a space)
void mdc_burst_bits(const mdc_msg_t *msg, uint8_t out[MDC_BURST_BITS]);

// The same burst as FFSK audio: PCM at rate_hz, amp is the peak sample (32767 = full scale; a radio's modulator has
// its own limiter, and the tone pairs of the FM path are sent at about 40 %). Returns the samples written, or 0 when
// max is too small for the burst (MDC_PCM_SAMPLES at most). The first and last sample are 0
uint16_t mdc_pcm(const mdc_msg_t *msg, uint32_t rate_hz, int16_t amp, int16_t *out, uint16_t max);

// Samples a burst takes at a rate, for sizing a buffer
#define MDC_PCM_SAMPLES(rate_hz)	(uint16_t)((MDC_BURST_BITS * (uint32_t)(rate_hz) + MDC_BAUD - 1u) / MDC_BAUD)

// --- The burst as a stream (the FM transmitter's generator) ---
//
// A radio keys its carrier, waits a lead-in (the far receiver's mute has to open), sends the burst, then speaks. The
// stream produces exactly that on demand, so no buffer of the burst has to live in the radio's RAM: lead_ms of silence,
// then MDC_PCM_SAMPLES(rate) of the burst, at the same arithmetic mdc_pcm uses
#define MDC_LEAD_MS_MAX		1000u

typedef struct {
	mdc_msg_t msg;
	uint32_t rate;
	int16_t amp;
	uint8_t bits[MDC_BURST_BITS];
	uint16_t lead;			// samples of silence before the burst
	uint16_t burst;			// samples of the burst itself
	uint16_t total;			// lead + burst
	uint16_t i;			// samples produced
	uint16_t bit;			// the burst bit being sent
	int32_t bit_acc, ph;
	int32_t bit_inc, mark_inc, space_inc;
} mdc_gen_t;

// A burst to play, lead_ms of silence first (lead_ms over MDC_LEAD_MS_MAX is cut to it)
void mdc_gen_begin(mdc_gen_t *g, const mdc_msg_t *msg, uint32_t rate_hz, int16_t amp, uint16_t lead_ms);
// Up to n samples of it: 0 once the burst has played out
uint16_t mdc_gen_samples(mdc_gen_t *g, int16_t *out, uint16_t n);
bool mdc_gen_busy(const mdc_gen_t *g);

// --- The receiver ---
//
// What a radio hears of another's burst: the FM receiver's audio, 8 kHz, the same copy the pager decoder gets
// (docs/spec/paging.md 2.2). The demodulator is the differential detector FFSK is built for: the audio times itself
// one bit period back is positive while the tone is a mark (1200 Hz, one cycle a bit) and negative while it is a space
// (1800 Hz, one and a half), which is exactly the burst's precoded bit. Four bit clocks run at once and each hunts for
// the sync word, so a burst that starts anywhere in a block is found; once one has it, it collects the 112 code bits,
// undoes the interleaver, error-corrects with the rate 1/2 code and checks the CRC
typedef struct {
	uint8_t op, arg;
	uint16_t id;
	uint32_t at_ms;			// the stream's time of the burst
} mdc_frame_t;

typedef struct {
	uint32_t fs;
	uint32_t hn;			// samples through the detector
	int32_t delay;			// one bit period, 16.16 samples
	int32_t dc;			// the audio's mean, taken out before the detector
	uint32_t bit_inc;		// one sample, in 16.16 of a bit
	uint32_t thresh;		// fs, in the same units: a bit boundary
	uint32_t acc[4];
	int32_t soft[4];
	int16_t hist[64];		// the delay line, a power of two
	uint8_t state[4];		// 0 hunting for the sync word, 1 collecting the code
	uint8_t dprev[4];		// the differential decoder's last bit
	uint8_t nbits[4];		// bits through the shift register
	uint8_t got[4];			// code bits collected
	uint8_t sr[4][5];		// the last 40 bits, oldest byte first
	uint8_t bits[4][MDC_CODE_BITS];
} mdc_rx_t;

// Set for a rate (the pager's AUDIO_RATE_HZ). 4000 to 48000 Hz
void mdc_rx_init(mdc_rx_t *r, uint32_t fs_hz);
void mdc_rx_reset(mdc_rx_t *r);
// One block of received audio. true when a burst in it checked out; the frame is in *out then
bool mdc_rx_feed(mdc_rx_t *r, const int16_t *pcm, int n, uint32_t now_ms, mdc_frame_t *out);

#endif
