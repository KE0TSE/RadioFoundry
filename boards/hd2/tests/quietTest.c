// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
#include <assert.h>
#include <stdio.h>
#include "radio/radio_squelch.h"

int main(void)
{
	radio_squelch_t sql = {0};
	assert(RADIO_SQUELCH_DEFAULT == 1);
	assert(radio_squelch_open_below(1) == 49);
	assert(radio_squelch_step(&sql, radio_squelch_read(0, 90, true), 25));
	for (unsigned level=1; level<=9; level++) {
		int th = radio_squelch_open_below(level);
		assert(th == 49 - 2 * (int)(level - 1));
		sql = (radio_squelch_t){0};
		assert(!radio_squelch_step(&sql, radio_squelch_read(level, th, true), 25));
		assert(!radio_squelch_step(&sql, radio_squelch_read(level, th-1, false), 25));
		assert(radio_squelch_step(&sql, radio_squelch_read(level, th-1, true), 25));
		assert(radio_squelch_step(&sql, radio_squelch_read(level, th, true), 25));
		assert(radio_squelch_step(&sql, radio_squelch_read(level, th+1, true), 25));
		assert(!radio_squelch_step(&sql, radio_squelch_read(level, th+1, true), 25));
		for (int raw=61; raw<=68; raw++)
			assert(!radio_squelch_step(&sql, radio_squelch_read(level, raw, true), 25));
	}
	puts("Squelch levels, release, tone and open monitor threshold passed");
}
