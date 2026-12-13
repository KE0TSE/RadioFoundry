// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Two-tone sequential and QCII paging on a channel the radio is listening to (docs/spec/paging.md): the tone pair a
// channel is programmed with, decoded from the received audio, and the two minute alert that follows a match.
//
// The tones are carried in the voice band, so one decoder serves every mode: the digital voice paths hand it the
// speaker's PCM (core/dmr/ambe/ambeVoice.c for DMR and NXDN, core/p25/p25Voice.c for P25), and FM hands it the
// demodulated audio where the board has a copy of it for the CPU (docs/spec/paging.md 2). The same steps key a page
// on transmit, through the beep engine's generator (radio/beep.h beep_gen_t) on the speaker and through the voice
// path on air, which is how the signaling tones already travel (radio/sigtone.h).
//
// This file is pure data and arithmetic: no RTOS, no board, no audio stream. The radio task owns the singleton at the
// bottom; the receive block runs in the audio callback of whichever voice path is playing.
#ifndef RADIO_PAGER_H
#define RADIO_PAGER_H

#include <stdint.h>
#include <stdbool.h>
#include "config.h"
#include "radio/beep.h"

// Frequencies are held and compared in Hz x 10: a QCII tone is 288.5 Hz, and 0.1 Hz is the plan's own resolution
#define PAGER_HZ10_MIN		2000u		// 200.0 Hz, under the plan's lowest tone (288.5)
#define PAGER_HZ10_MAX		30000u		// 3000.0 Hz, inside the band the AMBE/IMBE voice carries (SIG_HZ_MAX's family)

typedef enum {
	PAGER_OFF = 0,		// the channel pages nobody
	PAGER_TWO_TONE = 1,	// the two tones the channel stores, A then B (docs/spec/paging.md 3)
	PAGER_QCII = 2,		// a Quik-Call II cap code: its two tones come from the standard plan (4)
	PAGER_KINDS
} pager_kind_t;

// A channel's pager, as the CPS stores it: PAGER_REC_LEN bytes of the settings area, key CODEPLUG_KEY_CH_PAGER +
// channel - 1 (codeplug/codeplug_kv.h). 22 bytes, little endian (version 3: each of a page's tones has its own length,
// and a tone may run PAGER_LEN_MAX_MS. A version 2 record is fourteen bytes, its tones C and D running tone B's length,
// and a version 1 record is ten and reads as a two tone page, bytes 10-13 reading as 0):
//   0  flags: bit 0 on, bits 1-2 the kind (pager_kind_t)
//   1  bits 0-1: the tones past A minus 2 (0: A and B, 1: A, B and C, 2: A, B, C and D); the rest 0
//   2  cap code, u16: a QCII cap code 100-899, 0 = the tones in bytes 4-13
//   4  tone A, u16 Hz x 10; 0 = no A tone (a group call: B alone)
//   6  tone B, u16 Hz x 10
//   8  tone A length in 100 ms, u8: 25.5 s at most, and 0 = the standard (PAGER_STD_A_MS)
//   9  tone B length in 100 ms, u8: 0 = the standard (PAGER_STD_B_MS)
//   10 tone C, u16 Hz x 10; 0 = no C tone (a two tone page)
//   12 tone D, u16 Hz x 10; 0 = no D tone
//   14 tone A length, u16, PAGER_LEN_UNIT units; 0 = byte 8's, or the standard
//   16 tone B length, u16, PAGER_LEN_UNIT units; 0 = byte 9's, or the standard
//   18 tone C length, u16, PAGER_LEN_UNIT units; 0 = tone B's length
//   20 tone D length, u16, PAGER_LEN_UNIT units; 0 = tone B's length
//   22 encode tone 1, u16 Hz x 10 (version 4); 0 = tone A, the one the page listens for
//   24 encode tone 2, u16 Hz x 10 (version 4); 0 = tone B
#define PAGER_REC_LEN		26u
#define PAGER_REC_VERSION	4u
#define PAGER_REC_V3_LEN	22u		// a version 3 record: the lengths in sixteen bits, no encode pair

// A length is stored in units of this: 100 ms holds a group call's 8 s in one byte, and 0.1 s is finer than any
// pager's timing tolerance
#define PAGER_LEN_UNIT		100u
#define PAGER_LEN_MAX_MS	60000u		// 60 s: the longest a tone may be programmed for (600 units of 100 ms)
#define PAGER_CAP_NONE		0u		// QCII: the tones are the channel's own, not a cap code
#define PAGER_CAP_MIN		100u
#define PAGER_CAP_MAX		899u

// The standard lengths: QCII one plus one individual paging is 1 s of tone A then 3 s of tone B, no gap (paging.md 4)
#define PAGER_STD_A_MS		1000u
#define PAGER_STD_B_MS		3000u
#define PAGER_LONG_MS		8000u		// a group call's long tone, and the all call (B alone, 8 s)
// A sender's timing is never exact, and a programmed length is only what *this* radio sends: a Kenwood, a Minitor or
// another radio of this build sends its own lengths (1.0 s then 2.0 s is a common pair). So a tone counts once it has run half of its
// programmed length, and never less than PAGER_MIN_TONE_MS: a 3.0 s tone B sent for 2.0 s is still the page, while a
// syllable of voice is still not
#define PAGER_MIN_TONE_MS	250u
// A tone that stops for this long restarts the sequence
#define PAGER_RESET_MS		300u
// Once a page's first tone has run, the next one may still be up to this long coming: a console or a radio with a gap
// between the tones (Kenwood's "Delay" is 0 to 1000 ms, this radio's own gap key 0x8048 goes to 2 s), where the first
// tone's silence used to restart the sequence and the page was never heard
#define PAGER_AB_WINDOW_MS	2000u

// The peak sample a page's tones go out at through the board's PCM transmit path (hal_afsk.h tx_gen_start): the same
// level the MDC burst uses, about 2.8 kHz of deviation at 25 kHz. The modem's own tone generator (hal_radio.h tx_tone)
// tops out near 1.5 kHz, which a pager's decoder and this radio's own 30%-of-energy test can miss
#define PAGER_LEAD_MS		400u	// the silent carrier a page keys before its first tone, at least: a receiver's
					// mute has to open, or the head of tone A is lost and a decoder that times it never opens
#define PAGER_FM_AMP_NARROW	210	// the same 60 % of a 12.5 kHz channel's 2.5 kHz: this platform's prompt path
// A diagnostic build (not a release): with 1 a single press of Page sends the same page three times, 400 ms of carrier
// apart, at three levels (the channel's own, then about 2.1 kHz and 2.7 kHz of deviation). One flash then says whether
// a far radio's two-tone decoder wants a louder page than the one this channel sends: Diagnostics line 2 reads
// pgt 3 pcm s3 after the press, and the far radio either opens on one of the three or on none
#define PAGER_LEVEL_SWEEP	0u
					// gives about 7.1 Hz of deviation a unit (one radio's AFSK calibration:
					// 435 -> 3.1 kHz peak), so the wide value fills a narrow channel twice over
#define PAGER_FM_AMP		400

// The alert: the screen flashes red and white for two minutes, or until OKAY / the clear key (paging.md 5)
#define PAGER_ALERT_MS		120000u
#define PAGER_STEPS_MAX		8u		// the steps a page keyed with a gap and a lead-in takes: up to four tones, three gaps,
					// and the silent lead-in (beep.h BEEP_CUSTOM_MAX holds ten)
#define PAGER_TONES_MAX		4u		// the tones a page carries: A-B, A-B-C or A-B-C-D
// The page codes one channel may carry (docs/spec/paging.md 3.1): a dispatch channel pages a department's several
// stations, each on a code of its own, and every code is decoded beside the others from the one audio the channel
// hears. Ten is the CPS's limit and this firmware's
#define PAGER_CODES_MAX 10u
#define PAGER_ALERT_STEPS	6u		// the beep alert's steps: three beeps with a pause between (beep.h BEEP_CUSTOM_MAX)

// The alert sound the operator programs (docs/spec/paging.md 5): 1 to 3 tones, each a frequency and a length, 100 ms
// to 2.5 s in all. Stored at CODEPLUG_KEY_W2_PAGER_ALERT as a count then, per tone, the frequency (u16 LE) and the
// length (u16 LE); an absent key, or one this firmware can't play, is the build's own three beep alert
#define PAGER_ALERT_TONES	3u
#define PAGER_ALERT_REC_LEN	(1u + 4u * PAGER_ALERT_TONES)
#define PAGER_ALERT_HZ_MIN	200u		// the band a pager's own tones live in, and what the record can hold
#define PAGER_ALERT_HZ_MAX	3000u
#define PAGER_ALERT_MS_MIN	50u
#define PAGER_ALERT_MS_MAX	1500u
#define PAGER_ALERT_TOTAL_MS	2500u

typedef struct {
	uint8_t kind;			// pager_kind_t
	uint16_t cap;			// QCII cap code, PAGER_CAP_NONE for the tones below
	uint16_t a_hz10, b_hz10;	// Hz x 10; a_hz10 0: a group call, tone B alone
	uint16_t c_hz10, d_hz10;	// Hz x 10; 0: the page has no third or fourth tone
	// The tones a page sends (version 4): a Kenwood's Encode section has its own pair, so a department may send one
	// pair and listen for another. 0 sends the tones above, which is what a version 3 record means
	uint16_t ea_hz10, eb_hz10;	// Hz x 10; 0: the page sends tone A and tone B
	uint16_t a_ms, b_ms, c_ms, d_ms;	// resolved lengths (a record's 0 becomes the standard, and C and D take b_ms)
} pager_cfg_t;

// A record as read (len bytes at v) into cfg: false when it isn't one this firmware can use (an unknown kind, a tone
// off the band or the 0.1 Hz grid, a cap code out of range), which the caller reads as a channel with no pager. A
// record shorter than PAGER_REC_LEN reads its missing bytes as 0 (off), a longer one from the front
bool pager_rec_decode(const uint8_t *v, int len, pager_cfg_t *cfg);
void pager_rec_encode(const pager_cfg_t *cfg, uint8_t out[PAGER_REC_LEN]);
// The lengths a decoded record resolves to, and the tones a QCII cap code selects (false: no such code)
void pager_lengths(pager_cfg_t *cfg);
bool pager_qcii_tones(uint16_t cap, uint16_t *a_hz10, uint16_t *b_hz10);
// Resolve the cap code into the tones (PAGER_QCII) and the lengths; false when the configuration sends nothing
bool pager_resolve(pager_cfg_t *cfg);

// The steps that key a page (paging.md 3): a silent lead-in of delay_ms, then the tones in order, a gap_ms of silence
// between each pair: {A a_ms}{gap}{B b_ms}... A group call has one tone. 0 when there is nothing to send
uint8_t pager_page_steps(const pager_cfg_t *cfg, uint16_t gap_ms, uint16_t delay_ms, beep_seg_t out[PAGER_STEPS_MAX]);
// --- The page as PCM, through the board's FM transmit path (radio/pager.c) ---

typedef struct {
	const beep_seg_t *seg;	// the steps: a tone, or 0 Hz for silence
	uint8_t n;		// steps in seg
	uint8_t i;		// the step being played
	bool running;		// more samples after this call
	uint32_t fs;
	uint32_t pos;		// samples into the step
	uint32_t step_n;	// samples in the step
	uint32_t ph, dp;	// the sine's phase and its step (f x 2^32 / fs), so phases join across steps
	int16_t amp;
} pager_gen_t;

// Start gen on segs (ms each, hz or 0): amp is the tone's peak sample. pager_gen_samples fills out with up to max
// samples as hal_afsk.h tx_gen_start's generator, 0 when the page has run out
void pager_gen_begin(pager_gen_t *g, const beep_seg_t *segs, uint8_t n, uint32_t fs_hz, int16_t amp);
uint16_t pager_gen_samples(pager_gen_t *g, int16_t *out, uint16_t max);

// The alert sound's record (PAGER_ALERT_REC_LEN bytes at v, len of them): n tones in out, false when the record is
// not one this firmware plays (a count of 0 or past PAGER_ALERT_TONES, a frequency off the band or over the length
// limit), which leaves the alert at its own sound. A shorter record reads its missing bytes as 0, a longer one from
// the front
bool pager_alert_rec_decode(const uint8_t *v, int len, beep_seg_t out[PAGER_ALERT_TONES], uint8_t *n);
// The sound the radio plays when a page is decoded: n tones of segs (0: back to the build's own three beeps)
void pager_alert_sound_set(const beep_seg_t *segs, uint8_t n);
// The alert's steps, for beep_play_custom: the programmed sound, or the build's three beeps
uint8_t pager_alert_steps(beep_seg_t out[PAGER_ALERT_STEPS]);

// --- The decoder (radio/pager.c) ---

typedef enum {
	PAGER_RX_IDLE = 0,	// no tone
	PAGER_RX_A,		// tone A is running
	PAGER_RX_B,		// tone B is running, the page is nearly there
	PAGER_RX_HEARD		// matched: held until pager_rx_take
} pager_rx_state_t;

// Each tone is measured over a window of PAGER_CYCLES of its own cycles, by three Goertzel bins: the tone and
// PAGER_SPREAD_PPM either side of it. A window that long makes a bin about 2.5 % of the tone wide, and the side bins
// fill the dip between, so a tone up to about 2 % off its programmed frequency is heard (an encoder, a console or a
// figure rounded in the CPS) while a tone 3.5 % or more away is not. A single 5 Hz bin, as before, heard a tone 0.5 %
// off as nothing
#define PAGER_CYCLES		40u
#define PAGER_SPREAD_PPM	10000u		// 1 %
#define PAGER_BINS		3u
#define PAGER_TICK_MS		50u		// how often the sequence is decided, from each tone's last window

typedef struct {
	// set-up
	uint32_t fs;
	uint8_t tones;			// 1 to PAGER_TONES_MAX, in the order they come
	uint16_t hz10[PAGER_TONES_MAX];
	uint16_t need_ms[PAGER_TONES_MAX];	// what a tone must run for: half its programmed length, PAGER_MIN_TONE_MS at least
	int32_t coef[PAGER_TONES_MAX][PAGER_BINS];	// Goertzel coefficients, Q15 of 2 cos(w): below, on and above the tone
	uint16_t win[PAGER_TONES_MAX];	// each tone's window in samples (PAGER_CYCLES of it)
	uint16_t tick;			// samples in a decision tick (PAGER_TICK_MS)
	// running
	uint8_t state;			// pager_rx_state_t
	uint8_t idx;			// the tone being listened for
	uint8_t hit;			// bit k: tone k's last full window held it
	uint16_t n[PAGER_TONES_MAX];	// samples in each tone's window so far
	uint16_t tn;			// samples in the tick so far
	int32_t s1[PAGER_TONES_MAX][PAGER_BINS], s2[PAGER_TONES_MAX][PAGER_BINS];
	uint32_t energy[PAGER_TONES_MAX];	// each window's sum of x^2 / 1024
	uint16_t wpeak;			// the tick's largest sample, for the diagnostics' level line
	uint32_t ms;			// what the tone being listened for has run for
	uint16_t quiet_ms;		// since a tone was last heard
	uint32_t at_ms;			// the stream's time of the match (for tests and the debug link)
	uint32_t samples;
} pager_rx_t;

// Set the decoder to a configuration (a group call has no tone A). fs is the audio rate (AUDIO_RATE_HZ). A
// configuration that sends nothing leaves the decoder off (pager_rx_armed false)
void pager_rx_start(pager_rx_t *r, const pager_cfg_t *cfg, uint32_t fs_hz);
void pager_rx_reset(pager_rx_t *r);
bool pager_rx_armed(const pager_rx_t *r);
// One block of received audio, as the voice path plays it (any level; the decoder works on a share of the block's
// energy). Runs a decision at every window's end, so the block's length doesn't have to divide the window
void pager_rx_feed(pager_rx_t *r, const int16_t *pcm, int n);
// The page heard since the last take: true once and the match is cleared
bool pager_rx_take(pager_rx_t *r);
pager_rx_state_t pager_rx_state(const pager_rx_t *r);

// --- The radio's one pager (the radio task's, and the audio callback's) ---

// The channel the radio is on: its page codes, or NULL/none for a channel that pages nobody. codes[i] is the codeplug
// pager index cfg[i] came from, which the alert screen names; NULL leaves them unnamed. n is capped at PAGER_CODES_MAX,
// and a code this firmware can't resolve is dropped. Called from the radio task on a channel change
void pager_use_codes(const pager_cfg_t *cfgs, const uint8_t *codes, uint8_t n, uint32_t fs_hz);
// The same with one code
void pager_use(const pager_cfg_t *cfg, uint32_t fs_hz);
bool pager_on(void);
// One received block of any voice path (the audio callback's). Returns true when this block completed a page
bool pager_audio(const int16_t *pcm, int n);
// The radio task, every poll: a page heard starts the two minute alert, and the alert ends when its time is up.
// Returns true when the state changed (the UI repaints). now_ms is the radio's clock
bool pager_poll(uint32_t now_ms);
bool pager_alert_active(void);
uint32_t pager_alert_left_ms(uint32_t now_ms);
// OKAY, the home/clear key, or the channel going away: the alert, and with it the flashing screen, ends
void pager_alert_dismiss(void);
// The page heard last, for the screen: its tones, when it came, and which of the bank's codes it was (an index into the
// codes pager_use_codes was given)
bool pager_last_page(pager_cfg_t *cfg, uint32_t *now_ms, uint8_t *code);
// Counters for the debug link: pages heard, alert started, blocks decided, matches thrown away for a full alert
void pager_stats(uint32_t *heard, uint32_t *alerts, uint32_t *blocks, uint32_t *dropped);
// The last decided window: its largest sample, and the share of its energy in the nearest page tone, in percent. The
// diagnostics' level line, which tells a receive path that is quiet or muted (peak near 0) from tones arriving that
// this page doesn't match (a level, a low share) from a decoder that is being fed the right tones (a high share)
void pager_probe(uint32_t *peak, uint32_t *share);

#endif
