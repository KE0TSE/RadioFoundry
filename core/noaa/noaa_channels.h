// SPDX-License-Identifier: MIT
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
