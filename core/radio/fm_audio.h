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

// The channel wants the FM audio (it is FM, with a pager in force). Takes effect on the next service, which starts or
// stops the path
void fm_audio_want(bool on);
bool fm_audio_active(void);
// The radio task, every poll: start or stop the path, drain what it has and feed the decoder
void fm_audio_service(uint32_t now_ms);
// Counters for the debug link: blocks read, starts the board refused
void fm_audio_stats(uint32_t *blocks, uint32_t *refusals);

#endif
