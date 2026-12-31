// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The RF chip and the sound paths for the full image (weather.c, HD2_FULL_BUILD). Radio task only, and the start-up
// task before the radio task exists. Nothing here can transmit: locked_write refuses the chip's transmit bit.
#ifndef HD2_RF_LINK_H
#define HD2_RF_LINK_H
#include <stdbool.h>
#include <stdint.h>
#include "config.h"
#include "rf/at1846s/at1846s.h"

// Tones within an FM voice transmission, on the packets' route (tx_full.c)
#define HD2_FM_TONES (HD2_APRS_TX && (CONFIG_FM_TX_TONES || CONFIG_DTMF || CONFIG_MDC))

// The RF chip's DMR registers: 0 the shared driver's table, 1 stock's words (HD2_DMR_WORDS in config.mk)
#ifndef HD2_DMR_STOCK_WORDS
#define HD2_DMR_STOCK_WORDS 0
#endif

typedef enum {
	HD2_SOUND_OFF,
	HD2_SOUND_FM,	// the RF chip's analog audio
	HD2_SOUND_RADIO,	// the broadcast receiver's
	HD2_SOUND_CODEC	// the HR_C7000's codec: beeps, in FM and DMR
} hd2_sound_t;

// Idle pins, both amplifiers off. Before anything else here, and enough for codec sound
void hd2_sound_init(void);
#if CONFIG_APRS_RX
bool hd2_rf_listen(bool on);
#endif
// Check the chip's ID and set it up, about 400 ms. Also the way back after a bus fault. False: no receiver
bool hd2_rf_start(void);
bool hd2_rf_ok(void);
#if CONFIG_REF_TRIM
void hd2_rf_trim(int16_t ppb);	// moves every frequency below from the next tune or key-up on. Any task
#endif
#if CONFIG_SPECTRUM_SCOPE
// The receiver alone on hz, muted, until scope_end or a tune. hd2_rf_read still reads it. False: not tuned there
bool hd2_rf_scope_tune(uint32_t hz);
bool hd2_rf_scope_end(void);	// back as the last tune left it. False: the bus failed. Nothing to do: true
#endif
// Tune and receive, muted, FM sound off; codec sound plays on. False: out of the bands, or the bus failed
bool hd2_rf_tune(uint32_t hz, at1846s_bw_t bw, at1846s_tone_t tone, uint16_t value);
// Tune and receive a DMR channel, the audio to the modem and nothing to the speaker
bool hd2_rf_tune_dmr(uint32_t hz);
#if HD2_TRANSMIT
bool hd2_rf_receiving(void);
// Receiver off, sound off, the chip on hz and transmitting without audio. Only tx_full.c, which holds the PA. hd2_rf_tune
// ends it, whatever it returned. driver: register 0x0A as the chip gives it back, before the chip transmits
enum { HD2_TX_DRIVER = 0x4380 };	// stock's, the only one a transmission may have
typedef enum {
	HD2_CARRIER_ON, HD2_CARRIER_FAILED,
	HD2_CARRIER_DRIVER,	// 0x0A holds something else
	HD2_CARRIER_SPEAKER	// an amplifier is on, so the microphone stays closed
} hd2_carrier_t;
typedef struct {
	uint8_t gain, deviation, ctcss, dcs;	// the tuning data's TDEV record (7.16)
} hd2_mic_t;
typedef struct {
	at1846s_bw_t bw;
	at1846s_tone_t tone;	// the tone or code to send, and its value as at1846s_set_tx_tone takes it
	uint16_t value;
	hd2_mic_t mic;
} hd2_voice_t;
hd2_carrier_t hd2_rf_carrier(uint32_t hz, const hd2_voice_t *voice, uint16_t *driver);
enum {
	HD2_TX_DRIVER_DMR = 0x4381,	// as HD2_TX_DRIVER, for DMR
	HD2_BURST_WRITES = 5		// register writes in hd2_rf_burst_on
};
hd2_carrier_t hd2_rf_dmr_begin(uint32_t hz, uint8_t gain, uint16_t *driver, uint32_t *write_us);
#if HD2_APRS_TX
hd2_carrier_t hd2_rf_packet(uint32_t hz, uint8_t gain, uint16_t *driver);	// as hd2_rf_carrier, for the modem's tones
#endif
#if HD2_FM_TONES
#if CONFIG_SUBTONE
bool hd2_rf_voice_tail(bool on);	// a DCS transmission's turn-off tail. False: not sent, or the bus failed
#endif
bool hd2_rf_voice_deviation(bool on);	// off: the chip's own voice deviation at 0, its sub-audio stays. On: as it was keyed
#endif
bool hd2_rf_burst_on(void);	// the RF task's two. The radio task keeps off the chip meanwhile (hd2_tx_live)
bool hd2_rf_burst_off(void);
bool hd2_rf_dmr_listen(bool listen);	// between a transmission's bursts, while a repeater is waited for
bool hd2_rf_dmr_resume(uint32_t hz);	// after its last burst: receiving hz again, as hd2_rf_tune_dmr left it
bool hd2_rf_voice_words(uint16_t words[4]);	// registers 0x41, 0x59, 0x58 and 0x3A as the chip gives them back
// The chip answers and still transmits. control: register 0x30
bool hd2_rf_transmitting(uint16_t *control);
#endif
#if CONFIG_BATTERY_SAVE
bool hd2_rf_sleep(void);	// False: not now, and nothing changed, or the bus failed
bool hd2_rf_wake(void);		// 20 ms. False: the bus failed
#endif
// The signal and noise readings, and the chip's flags (AT1846S_FLAG_*)
bool hd2_rf_read(uint8_t *signal, uint8_t *noise, uint16_t *flags);
// Send a source to the output the accessory pin asks for, amplifiers off around every change. Call it again with the
// same source to follow the pin. FM needs a receiver tuned to FM. False: that source stays silent
bool hd2_sound(hd2_sound_t source);
#if CONFIG_BT_AUDIO
bool hd2_bt_headset(void);	// a headset is connected: sound opens to it, and neither amplifier does (bt_full.c)
void hd2_bt_open(void);		// 0x38, but not after a power-off began
bool hd2_bt_accessory(void);	// the accessory pin, or its last real level while the headset's microphone drives it
#else
static inline bool hd2_bt_headset(void) { return false; }
#endif
#endif
