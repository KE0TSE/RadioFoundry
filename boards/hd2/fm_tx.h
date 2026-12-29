// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead

#ifndef HD2_FM_TX_H
#define HD2_FM_TX_H
#include "receiver.h"

#if HD2_TEST18 || HD2_TEST19
#define HD2_RESTORE_RX 1
#endif
#if HD2_TEST17 || HD2_RESTORE_RX
#define HD2_LOCAL_PTT 1
#endif
#if HD2_TEST16 || HD2_LOCAL_PTT
#define HD2_MULTI_LEVEL 1
#endif

// Single-frequency narrow FM fixture. No default drive or unit conversions.
// These are register inputs. They imply no particular measured output.
typedef struct {
	uint32_t hz;
	uint16_t apc, balance;
	uint8_t driver, center, limiter, mic_db;
#if HD2_MULTI_LEVEL
	uint8_t level;
#endif
} hd2_fm_cal_t;

typedef struct {
	bool (*held)(void);
	void (*cut)(void); // independent of the serial bus, safe in an ISR
	void (*modulate)(const hd2_fm_cal_t *cal);
	void (*idle)(void);
	bool (*enable)(uint16_t apc);
#if HD2_RESTORE_RX
	bool (*resume_rx)(void); // RF task, after the PA is off and TX is disarmed
#endif
} hd2_fm_hw_t;

typedef struct {
	volatile bool armed, stopped;
	volatile uint16_t pending_ms; // zero after boot, cancellation or one attempt
	volatile uint16_t left_ms;
	bool fault, blocked;
	uint16_t drive_word;
	uint32_t cancellations;
#if HD2_TEST16
	uint16_t pending_apc;
#elif HD2_LOCAL_PTT
	volatile uint8_t released_ms;
#endif
} hd2_fm_tx_t;

// Call under the board IRQ lock. Selecting drive never keys the transmitter.
bool hd2_fm_select(hd2_fm_tx_t *tx, uint16_t drive, const hd2_fm_cal_t *cal, bool ready);
bool hd2_fm_take(hd2_fm_tx_t *tx);
#if HD2_TEST16
const hd2_fm_cal_t *hd2_fm_take_level(hd2_fm_tx_t *tx, uint8_t level);
#elif HD2_LOCAL_PTT
void hd2_fm_sample_release(hd2_fm_tx_t *tx, bool ready, bool released);
const hd2_fm_cal_t *hd2_fm_press(hd2_fm_tx_t *tx, uint8_t level, bool held);
#endif
bool hd2_fm_profile_complete(const hd2_fm_cal_t *cal, uint32_t hz);
bool hd2_fm_begin(hd2_fm_tx_t *tx, hd2_receiver_t *rx, const hd2_fm_hw_t *hw,
		  const hd2_fm_cal_t *cal, uint32_t hz, radio_bw_t width, uint8_t level, const subtone_t *tone);
void hd2_fm_end(hd2_fm_tx_t *tx, hd2_receiver_t *rx, const hd2_fm_hw_t *hw);
void hd2_fm_tick(hd2_fm_tx_t *tx, const hd2_fm_hw_t *hw);
void hd2_fm_poll(hd2_fm_tx_t *tx, hd2_receiver_t *rx, const hd2_fm_hw_t *hw);
#endif
