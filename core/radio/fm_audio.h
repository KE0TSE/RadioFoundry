// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The FM receiver's audio for the pager's tone decoder (from RadioWorks, W2WFP; docs/spec/paging.md 2.2): on a channel
// with a pager the radio task starts the board's FM receive audio and drains it here into the decoder. The audio is the
// one APRS receive uses: the board's own path (hal_afsk.h rx_start / rx_read), or the shared PCM stream's FM receive
// audio (usbaudio/audio_mux.h, a board with AUDIO_TAP_FM_RX). The radio core never runs both at once.
#ifndef CORE_RADIO_FM_AUDIO_H
#define CORE_RADIO_FM_AUDIO_H

#include <stdint.h>
#include <stdbool.h>
#include "config.h"
#include "noaa/noaa_same.h"
#include "mdc/mdc1200.h"

// The channel wants the FM audio (it is FM, with a pager in force). Takes effect on the next service, which starts or
// stops the path
void fm_audio_want(bool on);
bool fm_audio_active(void);
// KE0TSE (docs/spec/noaa-alert.md 3): the NOAA 1050 Hz detector on this audio, on a weather channel; true once per
// alert tone heard. CONFIG_NOAA_ALERT builds only (no-ops otherwise)
void fm_audio_noaa(bool on);
bool fm_audio_take_noaa(void);
// KE0TSE (noaa-alert.md 7): a SAME header read since the last call (NOAA_SAME_HEADER, *out filled), an end of message
// (NOAA_SAME_EOM), or NOAA_SAME_NONE
uint8_t fm_audio_take_same(noaa_same_header_t *out);
// MDC-1200 (docs/spec/mdc1200.md 6): the decoder on this audio, and a burst heard since the last call. CONFIG_MDC only
void fm_audio_mdc(bool on);
bool fm_audio_take_mdc(mdc_frame_t *out);
// The radio task, every poll: start or stop the path, drain what it has and feed the decoder
void fm_audio_service(uint32_t now_ms);
// Counters for the debug link: blocks read, starts the board refused
void fm_audio_stats(uint32_t *blocks, uint32_t *refusals);

#endif
