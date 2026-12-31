// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
#include <assert.h>
#include <stdio.h>
#include "codeplug/codeplug.h"
#include "board.h"

void storage_lock(void) {}
void storage_unlock(void) {}
static const band_t bands[] = {{462637500u, 462637500u, true}};
const board_t board = {.bands = bands, .band_count = 1, .power_count = 4};

int main(void)
{
	channel_t ch;
	assert(codeplug_init() == CODEPLUG_BUILTIN && codeplug_channel_count() == 1);
#ifdef BUILTIN_DMR_ID
	assert(codeplug_dmr_id() == BUILTIN_DMR_ID);
#else
	assert(codeplug_dmr_id() == 0);
#endif
	assert(!codeplug_set_dmr_id(12345u));
	assert(codeplug_channel(1, &ch) && ch.power == CODEPLUG_POWER_DEFAULT);
	for (unsigned i = 0; i < 4; ++i) {
		uint32_t before = codeplug_serial();
		ch.power = i;
		assert(codeplug_set_channel(1, &ch) && codeplug_serial() != before);
		assert(codeplug_channel(1, &ch) && ch.power == i);
		assert(ch.tx_hz == 462637500u && ch.rx_hz == ch.tx_hz && !ch.rx_only);
	}
	ch.power = 4;
	assert(!codeplug_set_channel(1, &ch));
	ch.power = 0;
	assert(!codeplug_set_channel(2, &ch));
	ch.tx_hz++;
	assert(!codeplug_set_channel(1, &ch));
	assert(codeplug_channel(1, &ch) && ch.power == 3);
	ch.power = CODEPLUG_POWER_DEFAULT;
	assert(codeplug_set_channel(1, &ch));
	assert(codeplug_channel(1, &ch) && ch.power == CODEPLUG_POWER_DEFAULT);
	puts("HD2 session power and built-in ID passed");
	return 0;
}
