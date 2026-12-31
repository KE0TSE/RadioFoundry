// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// The NOAA Weather Radio warning alarm tone (docs/spec/noaa-alert.md 2): 1050 Hz, sent for 8 to 10 s before an
// alert. A Goertzel resonator over 80 ms windows of 8 kHz FM receive audio; a window is a hit when the audio is loud
// enough and at least 3/8 of its energy is at 1050 Hz, and 38 hits in a row (about 3 s) are one alert. The tone held on
// gives no more; a miss starts over. noaaToneTest checks it against tones, near frequencies and silence.
#ifndef NOAA_TONE_H
#define NOAA_TONE_H
#include <stdint.h>
#include <stdbool.h>

// 80 ms windows, 1050 Hz exactly 84 cycles at 8 kHz.
// Experimental thresholds; validate against recorded RF audio.
#define NOAA_TONE_WINDOW 640u
#define NOAA_TONE_WINDOWS 38u
typedef struct {
    int32_t q1, q2;
    int64_t energy;
    uint16_t count, consecutive;
    bool active;
} noaa_tone_t;

static inline void noaa_tone_reset(noaa_tone_t *s)
{
    *s = (noaa_tone_t){0};
}

// Feed contiguous signed 16-bit PCM at 8000 Hz in task context.
// Returns true once per sustained tone. Reset on tuning, RX gaps or TX.
static inline bool noaa_tone_sample(noaa_tone_t *s, int16_t pcm)
{
    // Scale input to bound the resonator and its squared products.
    const int32_t x = pcm / 32;
    const int32_t q = x + (int32_t)((22243LL * s->q1) / 16384) - s->q2;
    s->q2 = s->q1;
    s->q1 = q;
    s->energy += (int64_t)x * x;
    if (++s->count < NOAA_TONE_WINDOW) return false;
    const int64_t a = s->q1, b = s->q2;
    const int64_t power = a*a + b*b - ((22243LL*a*b)/16384);
    // Require minimum RMS and at least 75% of energy at target frequency.
    const bool hit = s->energy >= (int64_t)NOAA_TONE_WINDOW * 64
        && power * 8 >= s->energy * NOAA_TONE_WINDOW * 3;
    s->q1 = s->q2 = 0;
    s->energy = 0;
    s->count = 0;
    if (!hit) {
        s->consecutive = 0;
        s->active = false;
        return false;
    }
    if (s->consecutive < NOAA_TONE_WINDOWS) ++s->consecutive;
    if (s->consecutive == NOAA_TONE_WINDOWS && !s->active) {
        s->active = true;
        return true;
    }
    return false;
}
#endif
