// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// Power trim (Settings > Advanced > Power trim VHF / UHF, CONFIG_POWER_TRIM): per cent of every power level's PA drive
// on each band, for a radio that reads under (or over) its rated power on a wattmeter. Kept in the codeplug
// (CODEPLUG_KEY_KE_POWER_TRIM), read at every keying, so a change takes the next transmission. The board's
// hal_radio_t.power_trim applies it within its own limits; a radio without the hook has no rows.
#ifndef RADIO_POWER_TRIM_H
#define RADIO_POWER_TRIM_H

#include <stdbool.h>
#include <stdint.h>
#include "board.h"
#include "codeplug/codeplug_kv.h"
#include "config.h"

static inline bool power_trim_available(void)
{
	return CONFIG_POWER_TRIM && board.radio != NULL && board.radio->power_trim != NULL;
}

static inline int8_t power_trim_clamp(int32_t pct)
{
	return (int8_t)(pct < POWER_TRIM_MIN ? POWER_TRIM_MIN : pct > POWER_TRIM_MAX ? POWER_TRIM_MAX : pct);
}

// The codeplug's trim, VHF then UHF, held to the range. No key, or one of another length: 0
static inline void power_trim_read(int8_t t[2])
{
	int8_t raw[2] = { 0, 0 };
	bool ok = codeplug_kv_get(CODEPLUG_KEY_KE_POWER_TRIM, raw, sizeof raw) == (int)sizeof raw;
	for (unsigned i = 0; i < 2u; i++) {
		t[i] = ok ? power_trim_clamp(raw[i]) : 0;
	}
}

// Radio task, before every key-up: the trim handed to the board
static inline void power_trim_use(void)
{
	if (power_trim_available()) {
		int8_t t[2];
		power_trim_read(t);
		board.radio->power_trim(t[0], t[1]);
	}
}

#endif
