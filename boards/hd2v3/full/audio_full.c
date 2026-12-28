// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The speaker with DMR built in: FM sound straight from the RF chip, or beeps and DMR voice from the platform's PCM stream
// (platform/hrc7000/audio_pcm.c) through the codec (docs/spec/hardware-hd2v3.md 7.12). The knob sets the loudness of both.
//
// The stream says from its own task and interrupt what it wants. Only the radio task switches the speaker, since muting
// FM takes the RF chip's bus: hd2_audio_poll, within 20 ms, and within 4 ms of the first sound.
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
	hd2_sound(codec ? HD2_SOUND_CODEC : fm_wanted && !in_dmr ? HD2_SOUND_FM : HD2_SOUND_OFF);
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

const hal_audio_t hd2_pcm = { HRC_AUDIO_PCM_OPS, .speaker_lead_ms = LEAD_MS };
#endif
