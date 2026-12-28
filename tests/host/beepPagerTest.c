// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The beep's custom patterns in a build with the pager and without signaling tones (CONFIG_PAGER=1,
// CONFIG_SIG_TONES=0, as on radios short of RAM): the pager's alert and sidetone play through beep_play_custom, so it
// must be built and play there. It wasn't: such a build failed to link
#include <stdio.h>
#include "radio/beep.h"

static int checks, failures;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(void)
{
	beep_stats_t st;
	const beep_seg_t alert[3] = { { 1000, 100 }, { 0, 50 }, { 1500, 100 } };
	const beep_seg_t quiet[1] = { { 0, 100 } };

	CHECK(BEEP_CUSTOM_ON);
	beep_play_custom(quiet, 1, 100, true);	// no tone in it: nothing plays
	beep_get_stats(&st);
	CHECK(st.last != (uint8_t)BEEP_CUSTOM);
	beep_play_custom(alert, 3, 100, true);	// a pattern with tones: taken as the custom pattern (no audio here to play it)
	beep_get_stats(&st);
	CHECK(st.last == (uint8_t)BEEP_CUSTOM);
	printf("# beepPagerTest: %d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
