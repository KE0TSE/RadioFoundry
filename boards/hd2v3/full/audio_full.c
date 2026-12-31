// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The speaker with DMR built in: FM sound straight from the RF chip, or beeps and DMR voice from the platform's PCM stream
// (platform/hrc7000/audio_pcm.c) through the codec (docs/spec/hardware-hd2v3.md 7.12). The knob sets the loudness of both.
//
// The stream says from its own task and interrupt what it wants. Only the radio task switches the speaker, since muting
// FM takes the RF chip's bus: hd2_audio_poll, within 20 ms, or 4 ms while more may come.
#include <stddef.h>
#include "hal_time.h"
#include "hd2_full.h"
#include "platform.h"
#include "rf_link.h"

#if CONFIG_DMR	// the whole file
#include "audio_pcm.h"

enum {
	POLL_MS = 20,
	SOON_MS = 4,	// the FIFO plays a sound up to 8 ms after sounded() hears of it
	HANG_S = 5	// the output stays open and silent this long after a key, a beep or a reception
};
// Silence before a beep from rest: at 40 ms the first ones were weak or missing on the radio (7.15). The core gives a
// beep one block, 20 ms, once the output has been open that long
#ifndef HD2_BEEP_LEAD_MS
#define HD2_BEEP_LEAD_MS 160
#endif
_Static_assert(HD2_BEEP_LEAD_MS >= 20 && HD2_BEEP_LEAD_MS <= 200, "HD2_BEEP_LEAD_MS: 20 to 200, the core's limit");

static volatile bool routed;	// the stream plays to the speaker: a beep, or a call
static volatile bool loud;	// and something other than silence has come since
static volatile uint8_t route;	// counts the times it was routed
static uint8_t cut_route;	// the one that must stay silent, if cut. Radio task, with the two below
static bool radio_wanted;	// the broadcast receiver plays, and the RF chip's sound stays off
static bool cut, fm_wanted, fm_muted, in_dmr;
static bool warm, warm_cut;	// the core's hang (hal_audio_t.speaker_warm); a fault ended it until the next sound

// For Diagnostics
static uint32_t starts, fails, blocks, opened;
static uint16_t mic_peak;
static bool last_ok, codec_open;

// The stream's callback, with a look at the microphone on the way: its samples pace the stream
static audio_block_cb_t user;
static void *user_ctx;
static void block(const int16_t *mic, int16_t *spk, void *ctx)
{
	(void)ctx;
	uint32_t s = hrc_irq_save();
	audio_block_cb_t fn = user;
	void *arg = user_ctx;
	hrc_irq_restore(s);
	blocks++;
	for (unsigned i = 0; i < AUDIO_BLOCK_SAMPLES; ++i) {
		uint16_t v = (uint16_t)(mic[i] < 0 ? -mic[i] : mic[i]);
		mic_peak = v > mic_peak ? v : mic_peak;
	}
	fn(mic, spk, arg);
}

static bool start(audio_block_cb_t cb, void *ctx)
{
	uint32_t s = hrc_irq_save();
	user = cb;
	user_ctx = ctx;
	hrc_irq_restore(s);
	last_ok = hrc_audio_pcm_start(block, NULL);
	starts++;
	fails += !last_ok;
	return last_ok;
}

void hd2_pcm_stats(hd2_pcm_stats_t *st)
{
	*st = (hd2_pcm_stats_t){ .starts = starts, .fails = fails, .blocks = blocks, .opened = opened, .mic = mic_peak,
				 .last_ok = last_ok, .routed = routed, .loud = loud };
}

void hd2_pcm_stats_reset(void)
{
	starts = fails = blocks = opened = 0;
	mic_peak = 0;
}

// Audio and radio tasks. Repeated every block
static void speaker_pcm(bool on)
{
	uint32_t s = hrc_irq_save();
	if (on != routed) {
		loud = false;
		route += on;
		routed = on;
		hrc_audio_pcm_ring(&hd2_modem, on);
	}
	hrc_irq_restore(s);
}

// Timer interrupt
static void sounded(bool on)
{
	if (on)
		loud = true;
}

void hd2_audio_init(void)
{
	hrc_audio_pcm_on_sound(sounded);
	hrc_audio_pcm_attach(&hd2_modem, speaker_pcm);
}

uint8_t hd2_audio_poll(void)
{
	uint32_t s = hrc_irq_save();
	cut = cut && routed && route == cut_route;
	warm_cut = warm_cut && warm && (cut || !routed);
	bool on = routed && !cut;
	bool heard = loud;
	hrc_irq_restore(s);
	// A digital call without the voice codec stays closed until something sounds, and it may never
	bool ready = !in_dmr || hd2_vocoder.present();
	bool codec = on && (heard || ready);
	hd2_sound_t want = codec ? HD2_SOUND_CODEC : radio_wanted && !in_dmr ? HD2_SOUND_RADIO : fm_wanted && !fm_muted && !in_dmr ? HD2_SOUND_FM :
			   warm && !warm_cut && ready ? HD2_SOUND_CODEC : HD2_SOUND_OFF;
	if (hd2_tx_live() && !hd2_tx_permit_hold())
		want = HD2_SOUND_OFF;
	bool open = hd2_sound(want) && want == HD2_SOUND_CODEC;
	opened += open && !codec_open;
	codec_open = open;
	// Warm, a beep comes with 20 ms of lead only, and over FM the output has to change over in it
	return warm || (on && !codec) ? SOON_MS : POLL_MS;
}

void hd2_audio(bool on)
{
	fm_wanted = on;
	hd2_audio_poll();
}

void hd2_audio_radio(bool on)
{
	radio_wanted = on;
	hd2_audio_poll();
}

// The amplifiers alone: while a decoder listens, silence() leaves the RF chip's audio on (hd2_rf_listen)
void hd2_audio_mute(bool on)
{
	fm_muted = on;
	hd2_audio_poll();
}

bool hd2_audio_idle(void)
{
	return !(fm_wanted && !fm_muted) && !radio_wanted && !routed;
}

void hd2_audio_mode(bool dmr)
{
	in_dmr = dmr;
	hd2_audio_poll();
}

// Radio task
static void speaker_warm(bool on)
{
	warm = on;
	hd2_audio_poll();
}

void hd2_audio_cut(void)
{
	uint32_t s = hrc_irq_save();
	cut = routed;
	cut_route = route;
	hrc_irq_restore(s);
	warm_cut = warm;
	hd2_sound(HD2_SOUND_OFF);
	codec_open = false;
}

const hal_audio_t hd2_pcm = {
	.start = start, .stop = hrc_audio_pcm_stop, .speaker_pcm = hrc_audio_pcm_speaker,
	.spk_pending = hrc_audio_pcm_spk_pending, .speaker_blocked = hrc_audio_pcm_speaker_blocked,
	.speaker_lead_ms = HD2_BEEP_LEAD_MS, .speaker_warm = speaker_warm, .speaker_hang_s = HANG_S
};
#endif
