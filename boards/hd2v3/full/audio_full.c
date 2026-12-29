// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The speaker with DMR built in: FM sound straight from the RF chip, or beeps and DMR voice from the platform's PCM stream
// (platform/hrc7000/audio_pcm.c) through the codec (docs/spec/hardware-hd2v3.md 7.12). The knob sets the loudness of both.
//
// The stream says from its own task and interrupt what it wants. Only the radio task switches the speaker, since muting
// FM takes the RF chip's bus: hd2_audio_poll, within 20 ms, and within 4 ms of the first sound.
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
	LEAD_MS = 40	// silence before a beep: two polls
};

static volatile bool routed;	// the stream plays to the speaker: a beep, or a call
static volatile bool loud;	// and something other than silence has come since
static volatile uint8_t route;	// counts the times it was routed
static uint8_t cut_route;	// the one that must stay silent, if cut. Radio task, with the two below
static bool cut, fm_wanted, in_dmr;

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
	bool on = routed && !cut;
	bool heard = loud;
	hrc_irq_restore(s);
	// FM waits muted under a beep's lead, as short as it is. In DMR the amplifier waits for the first sound: a call without
	// a codec never makes one
	bool codec = on && (heard || !in_dmr);
	bool open = hd2_sound(codec ? HD2_SOUND_CODEC : fm_wanted && !in_dmr ? HD2_SOUND_FM : HD2_SOUND_OFF) && codec;
	opened += open && !codec_open;
	codec_open = open;
	return on && !codec ? SOON_MS : POLL_MS;
}

void hd2_audio(bool on)
{
	fm_wanted = on;
	hd2_audio_poll();
}

void hd2_audio_mode(bool dmr)
{
	in_dmr = dmr;
	hd2_sound(HD2_SOUND_OFF);
}

void hd2_audio_cut(void)
{
	uint32_t s = hrc_irq_save();
	cut = routed;
	cut_route = route;
	hrc_irq_restore(s);
	hd2_sound(HD2_SOUND_OFF);
}

const hal_audio_t hd2_pcm = {
	.start = start, .stop = hrc_audio_pcm_stop, .speaker_pcm = hrc_audio_pcm_speaker,
	.spk_pending = hrc_audio_pcm_spk_pending, .speaker_blocked = hrc_audio_pcm_speaker_blocked,
	.speaker_lead_ms = LEAD_MS
};
#endif
