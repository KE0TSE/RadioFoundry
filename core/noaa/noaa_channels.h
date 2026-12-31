// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// The seven NOAA Weather Radio channels (docs/spec/noaa-alert.md 1), WX1 to WX7, receive only
#ifndef NOAA_CHANNELS_H
#define NOAA_CHANNELS_H
#include <stdint.h>
#include <stdbool.h>

#define NOAA_CHANNEL_COUNT 7u

// Conventional WX channel numbering; frequencies in Hz.
// These presets are for reception only.
static inline uint32_t noaa_channel_hz(unsigned channel)
{
    static const uint32_t hz[NOAA_CHANNEL_COUNT] = {
        162550000u, 162400000u, 162475000u, 162425000u,
        162450000u, 162500000u, 162525000u
    };
    return channel >= 1u && channel <= NOAA_CHANNEL_COUNT
        ? hz[channel - 1u] : 0u;
}

static inline bool noaa_is_channel_hz(uint32_t hz)
{
    for (unsigned i = 1u; i <= NOAA_CHANNEL_COUNT; ++i) {
        if (noaa_channel_hz(i) == hz) {
            return true;
        }
    }
    return false;
}
#endif
