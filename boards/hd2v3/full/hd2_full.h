// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// Between the full image's board files. The files next door (pins.h, hd2v3.h, rf_link.h) are shared with the RAM tests.
#ifndef HD2_FULL_H
#define HD2_FULL_H
#include <stdbool.h>
#include <stdint.h>
#include "hal_audio.h"
#include "hal_display.h"
#include "hal_input.h"
#include "hal_power.h"
#include "hal_radio.h"
#include "hal_traits.h"
#include "hal_vocoder.h"
#include "config.h"
#include "modem/hrc7000/hrc7000.h"
#include "ui/fmt.h"
#include "rf_link.h"
#if HD2_TX_DMR
#include "dmr_rfburst.h"
#include "hal_dmr_modem.h"
#endif

// Bits of hd2_input.scan(): the matrix positions in hd2_key_name's order, then the keys with a pin of their own.
enum {
	KEY_1, KEY_2, KEY_3, KEY_STAR, KEY_4, KEY_5, KEY_6, KEY_0,
	KEY_7, KEY_8, KEY_9, KEY_HASH, KEY_MENU, KEY_UP, KEY_DOWN, KEY_EXIT,
	KEY_PTT, KEY_SK1, KEY_SK2, KEY_TOP,
	KEY_COUNT
};

extern const hal_display_t hd2_full_display;
extern const hal_input_t hd2_input;
extern const hal_power_t hd2_power;
extern const hal_radio_t hd2_radio;

// The LCD data lines are also the keypad's. Whoever holds the lock owns them, and leaves them to the LCD controller.
void hd2_lcdbus_lock(void);
void hd2_lcdbus_unlock(void);
// With the lock: the data lines as GPIOs, rows high and columns in, or back with the LCD controller.
void hd2_keypad_lines(bool gpio);
// Send again what a press of the lower side key, which holds LCD data line 0 low, spoiled. From the key scan.
void hd2_display_repair(void);

// The radio's tuning data (cal_full.c). Before hd2_modem_init
enum { HD2_CENTER_DEFAULT = 0x80, HD2_POWER_POINTS = 24 };
typedef struct {
	uint8_t center;		// the modem's center t
	bool center_ok;		// from the radio, else the default
#if HD2_TX_CARRIER
	bool half_ok;		// the power table was found and its 0.5 W column is 5 to 20 % throughout
	uint8_t half[HD2_POWER_POINTS];
#endif
#if HD2_TX_FM
#if HD2_TX_DMR
	bool dmr_ok;		// dmr is the radio's own, else stock's default
	uint8_t dmr[HD2_POWER_POINTS][3];
#endif
	bool mic_ok;		// mic is the radio's own, else stock's default
	hd2_mic_t mic;
#endif
} hd2_cal_t;
extern hd2_cal_t hd2_cal;
void hd2_cal_load(void);

#if HD2_TX_CARRIER
uint32_t hd2_cal_half_watt(uint32_t hz);	// the 0.5 W drive in hundredths of a percent, 0 none
#if HD2_TX_DMR
void hd2_cal_dmr(uint32_t hz, uint8_t *gain, uint8_t *first, uint8_t *second);
#endif
uint32_t hd2_battery_now_mv(void);		// not averaged

// The transmitter (tx_full.c). Radio task only, but for power_off and the diagnostics
typedef struct {
	const char *result;	// of the last attempt, or why it was refused
	uint32_t hz, count;	// transmissions since start-up
	uint16_t percent100, drive, ms;
	uint16_t control, driver;	// the RF chip's 0x30 on air, and its 0x0A read before
	bool keyed;
	uint32_t bursts, up_min, up_max, late;	// DMR: bursts sent, the key-up in us (dmr_rfburst.h)
	uint8_t lead;		// DMR: the modem's lead, 100 us steps
	uint16_t write_us;	// and one register write
	uint16_t words[4];	// FM voice: 0x41, 0x59, 0x58 and 0x3A read on air
} hd2_tx_diag_t;
void hd2_tx_init(void);
bool hd2_tx_start(uint32_t hz, bool fm, const hd2_voice_t *voice);
#if HD2_TX_DMR
// DMR voice: a transmission of bursts, each keyed by the shared RF task (dmr_rfburst.h)
extern const hrc_rfburst_board_t hd2_burst;
bool hd2_tx_start_dmr(uint32_t hz, uint32_t own_id);
bool hd2_tx_may_begin(void);	// a DMR transmission is on and PTT is held: the modem's gate (dmr_full.c)
extern hal_dmr_modem_t hd2_dmr;	// the glue's modem behind that gate
uint32_t hd2_dmr_own_id(void);	// 0: no DMR stack runs, or no ID
void hd2_dmr_levels(uint32_t hz, uint8_t lead);	// the modem's words for a transmission on hz; 0: for receiving
#endif
void hd2_tx_stop(void);
bool hd2_tx_poll(void);
bool hd2_tx_live(void);
void hd2_tx_power_off(void);	// before the power hold goes: nothing comes up again
void hd2_tx_diag(hd2_tx_diag_t *d);
void hd2_tx_diag_reset(void);
#else
static inline bool hd2_tx_live(void) { return false; }
#endif

// The modem, for the beeps and DMR (dmr_full.c). Its set-up runs once, before anything else here uses it.
void hd2_modem_init(void);
extern hrc7000_t hd2_modem;
// The audio codec started as stock does (codec_full.c), about 0.4 s with the amplifiers off
typedef struct {
	uint16_t ms;	// how long the codec took to say that it is ready
	bool ready;	// it did, within the limit
} hd2_codec_t;
extern hd2_codec_t hd2_codec;
void hd2_codec_start(void);
enum { HD2_CODEC_MIC_DB = 14, HD2_CODEC_DAC_CODE = 0x39 };	// stock's gains: GCR_ADCL 0x8E, GCR_DACL 0xB9

// DMR receive (dmr_full.c). Radio task only, but for the diagnostics
void hd2_dmr_enter(void);
void hd2_dmr_leave(void);
void hd2_dmr_watch(void);	// keeps the widest AF swing, every 20 ms in DMR
bool hd2_diag_line(uint8_t i, char *buf, uint8_t len);
void hd2_diag_reset(void);
void hd2_number(sbuf_t *b, const char *label, int32_t v);
bool hd2_sound_line(uint8_t i, char *buf, uint8_t len);	// its third page (diag_full.c)
void hd2_radio_diag(uint8_t *signal, uint8_t *noise, uint16_t *faults);	// the last reading, RF bus faults so far

// The speaker: FM sound, or beeps and DMR voice from the codec (audio_full.c; tone_full.c without DMR). Radio task only.
void hd2_audio_init(void);
void hd2_audio(bool on);	// FM sound wanted
uint8_t hd2_audio_poll(void);	// open and close what is due, follow the accessory pin. Milliseconds to the next call
void hd2_audio_mode(bool dmr);
void hd2_audio_cut(void);	// silent now, and what is playing stays so
void hd2_tone(uint16_t hz, uint8_t level);	// tone_full.c only
extern const hal_audio_t hd2_pcm;		// audio_full.c only
typedef struct {
	uint32_t starts, fails;		// the stream's start calls, and those refused
	uint32_t blocks;		// 20 ms blocks its callback was asked for
	uint32_t opened;		// times the amplifier opened for the codec
	uint16_t mic;			// the highest microphone sample
	bool last_ok, routed, loud;	// the last start, and now
} hd2_pcm_stats_t;
void hd2_pcm_stats(hd2_pcm_stats_t *st);
void hd2_pcm_stats_reset(void);
extern const hal_vocoder_t hd2_vocoder;		// decodes, never encodes (dmr_full.c)
#endif
