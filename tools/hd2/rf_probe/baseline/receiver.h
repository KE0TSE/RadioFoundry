// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
#ifndef HD2_RECEIVER_H
#define HD2_RECEIVER_H
#include "hal_radio.h"
#include "rf/at1846s/at1846s.h"

typedef struct {
	at1846s_t chip;
	uint32_t hz, errors;
	uint16_t id, flags;
	uint8_t signal, noise;
	at1846s_tone_t tone;
	bool ready, tuned;
} hd2_receiver_t;

bool hd2_receiver_start(hd2_receiver_t *rx, const at1846s_bus_t *bus);
bool hd2_receiver_tune(hd2_receiver_t *rx, radio_mode_t mode, uint32_t hz,
		       radio_bw_t bw, const subtone_t *tone);
bool hd2_receiver_status(hd2_receiver_t *rx, radio_status_t *st);
bool hd2_receive_word(uint8_t reg, uint16_t word);

#endif
