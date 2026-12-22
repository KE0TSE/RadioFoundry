// SPDX-License-Identifier: MIT
// Run from repository root:
// cc -std=c99 -Wall -Wextra -Werror tests/host/noaa_tone_test.c -lm -o /tmp/noaa_test && /tmp/noaa_test
#include "../../core/noaa/noaa_tone.h"
#include "../../core/noaa/noaa_channels.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static unsigned feed(noaa_tone_t *s, double hz, double amp, unsigned n)
{
    unsigned events = 0;
    for (unsigned i = 0; i < n; ++i) {
        events += noaa_tone_sample(s, (int16_t)(amp * sin(6.283185307179586 * hz * i / 8000.0)));
    }
    return events;
}

int main(void)
{
    noaa_tone_t s;
    noaa_tone_reset(&s);
    assert(noaa_channel_hz(1) == 162550000u);
    assert(noaa_channel_hz(7) == 162525000u);
    assert(noaa_channel_hz(0) == 0u && noaa_channel_hz(8) == 0u);
    for (unsigned i = 1; i <= 7; ++i)
        assert(noaa_is_channel_hz(noaa_channel_hz(i)));
    assert(!noaa_is_channel_hz(145000000u));
    assert(feed(&s, 1050, 12000, 24000) == 0);
    assert(feed(&s, 1050, 12000, 8000) == 1);
    assert(feed(&s, 1050, 12000, 80000) == 0);
    assert(feed(&s, 0, 0, 640) == 0);
    assert(feed(&s, 1050, 12000, 32000) == 1);
    const double rejected[] = { 0, 900, 1000, 1100, 1200, 1562.5, 2083.333 };
    for (unsigned i = 0; i < sizeof rejected / sizeof rejected[0]; ++i) {
        noaa_tone_reset(&s);
        assert(feed(&s, rejected[i], 12000, 80000) == 0);
    }
    noaa_tone_reset(&s);
    assert(feed(&s, 1050, 32, 80000) == 0);
    noaa_tone_reset(&s);
    assert(feed(&s, 1050, 12000, 16000) == 0);
    noaa_tone_reset(&s);
    assert(feed(&s, 1050, 12000, 16000) == 0);
    puts("NOAA tests passed");
    return 0;
}
