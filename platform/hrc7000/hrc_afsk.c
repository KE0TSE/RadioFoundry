// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// HR_C7000 APRS AFSK (hrc_afsk.h, hal_afsk.h, docs/spec/aprs.md 5).
//
// Transmit: the tones as 8 kHz PCM (afsk_mod, phase continuous) through the prompt FIFO, which feeds the FM modulator
// while transmitting (modem-hrc7000.md 8.4); the board's tx_route mutes the microphone. The DTMF tone generator that
// makes the 1750 Hz burst would need no PCM, but its deviation field tops out near 1.5 kHz, short of APRS's 3 kHz.
// Timer 4 (or the board's choice, HRC_AFSK_TIMER) tops the FIFO up every 2 ms, in 32-sample chunks while it has room;
// after the last chunk it waits a few ticks for the FIFO to play out before tx_busy goes false. Speaker PCM stays off the
// FIFO meanwhile (hrc_audio_pcm_hold): its chunks would land between the tones.
//
// Receive: the HR_C7000 copies its demodulated FM audio to the CPU (fm_rx_audio.c); the board's listen hook keeps the
// receiver's audio on the HR_C7000's input. Needs the DMR glue's system interrupt (CONFIG_DMR).
#include "config.h"
#if CONFIG_APRS_AFSK
#include "hrc_afsk.h"
#include "platform.h"
#include "audio_pcm.h"
#include "prompt_fifo.h"
#include "fm_rx_audio.h"
#include "aprs/afsk.h"

// The timer that tops up the FIFO: a board that has TIMER_AFSK for something else names a free one (-DHRC_AFSK_TIMER in
// its MCU_DEFS). TIMER_PA is free on a board whose DMR bursts are keyed by the RF task (hrc_dmr_board_t.burst)
#ifndef HRC_AFSK_TIMER
#define HRC_AFSK_TIMER	TIMER_AFSK
#endif
#define AFSK_IRQ	(IRQ_TIMER1 + (HRC_AFSK_TIMER - TIMER_TICK))
_Static_assert(HRC_AFSK_TIMER == TIMER_AFSK || HRC_AFSK_TIMER == TIMER_PA, "the other timers have owners");

#define TICK_US		2000u	// FIFO top-up period: 16 samples' time, half a chunk
#define DRAIN_TICKS	8u	// after the last chunk: 16 ms for what the FIFO still holds

static hrc7000_t *modem;
static const hrc_afsk_board_t *hooks;
static afsk_mod_t mod;
static const uint8_t *tones;
static uint16_t nbits;
static int16_t amp;
static volatile bool busy;
static bool routed;
static bool done;
static uint8_t drain;
static bool irq_set;

// Generate and push chunks while the FIFO has room (interrupt context, or task level before the timer starts). A chunk
// the full FIFO refused waits in chunk[] for the next tick: the modulator's phase has moved past it
static int16_t chunk[C7_PROMPT_CHUNK];
static bool pending;

// Steady tones instead of a packet's (hrc_afsk_tone). Their amplitude moves in steps: no clicks
static volatile bool steady;
static volatile uint32_t tone_step[2];	// phase a sample; [1] 0: one tone
static volatile int16_t tone_peak;
static uint32_t tone_phase[2];
static int32_t tone_amp;
#define TONE_SLEW	50	// a sample: 4 ms to 1600

// Or a generator's samples (hal_afsk.h tx_gen_start)
static uint16_t (*gen_fn)(int16_t *out, uint16_t n, void *ctx);
static void *gen_ctx;

static void steady_chunk(void)
{
	uint32_t a = tone_step[0], b = tone_step[1];
	int32_t peak = tone_peak;
	for (unsigned i = 0; i < C7_PROMPT_CHUNK; i++) {
		int32_t d = peak - tone_amp;
		tone_amp += d > TONE_SLEW ? TONE_SLEW : d < -TONE_SLEW ? -TONE_SLEW : d;
		int32_t s = afsk_sine(tone_phase[0]);
		if (b != 0) {
			s = (s + afsk_sine(tone_phase[1])) / 2;	// each at half: the sum stays within the peak
		}
		chunk[i] = (int16_t)(s * tone_amp / 32767);
		tone_phase[0] += a;
		tone_phase[1] += b;
	}
}

static void fill(void)
{
	for (;;) {
		if (!pending) {
			if (done) {
				return;
			}
			if (steady) {
				steady_chunk();
			} else {
				size_t n = gen_fn != NULL ? gen_fn(chunk, C7_PROMPT_CHUNK, gen_ctx) :
							     afsk_mod(&mod, tones, nbits, amp, chunk, C7_PROMPT_CHUNK);
				if (n == 0) {
					done = true;
					return;
				}
				for (size_t i = n; i < C7_PROMPT_CHUNK; i++) {
					chunk[i] = 0;
				}
			}
			pending = true;
		}
		if (!hrc_prompt_push(modem, chunk)) {	// waits after the FIFO showed room (prompt_fifo.h)
			return;
		}
		pending = false;
	}
}

static void tick(void)
{
	hrc_timer_ack(HRC_AFSK_TIMER);
	if (!busy) {
		return;
	}
	fill();
	if (done && !pending && ++drain >= DRAIN_TICKS) {
		hrc_timer_stop(HRC_AFSK_TIMER);
		busy = false;
	}
}

void hrc_afsk_attach(hrc7000_t *m, const hrc_afsk_board_t *b)
{
	modem = m;
	hooks = b;
	if (b->modem_tx) {
		// Only the tones use the modem's FM transmitter here, and the default 4 caps them near 1.65 kHz, the louder
		// space tone most (modem-hrc7000.md 8.4)
		m->fm_tx_limit[0] = m->fm_tx_limit[1] = 0x0Fu;
	}
	hrc_fm_rx_listen_hook(b->listen);
}

void hrc_afsk_modem_tx(bool on, bool wide)
{
	if (on) {
		hrc7000_fm_tx(modem, wide);
		hrc7000_codec_dac_to_tx(modem, true);	// ring play alone sent no tones; the mic's input is zeroed in the mix
		hrc_audio_pcm_ring_tones(modem, true);
	} else {
		hrc_audio_pcm_ring_tones(modem, false);	// back to what the speaker PCM last asked for
		hrc7000_codec_dac_to_tx(modem, false);
	}
}

void hrc_afsk_modem_fm(bool listen, bool wide)
{
#if CONFIG_APRS_RX
	if (listen) {
		hrc_fm_rx_copy(true, wide);	// FM receive with its playback off in one step: no FM under a beep
		return;
	}
#else
	(void)listen;
	(void)wide;
#endif
	hrc7000_fm_idle(modem);
}

// The FIFO to the modulator: speaker PCM held off it first, so no beep chunk lands between the tones
static bool route(bool on)
{
	if (on) {
		hrc_audio_pcm_hold(true);
		routed = hooks->tx_route(true);
		if (!routed) {
			hrc_audio_pcm_hold(false);
		}
		return routed;
	}
	hooks->tx_route(false);
	hrc_audio_pcm_hold(false);
	routed = false;
	return true;
}

// The FIFO filled, then its timer
static void run(void)
{
	done = false;
	pending = false;
	drain = 0;
	if (!irq_set) {
		hrc_irq_register(AFSK_IRQ, tick);
		hrc_irq_enable(AFSK_IRQ, true);
		irq_set = true;
	}
	fill();
	busy = true;
	hrc_timer_periodic(HRC_AFSK_TIMER, TICK_US);
}

static bool tx_start(const uint8_t *t, uint16_t n, uint16_t baud, uint16_t mark, uint16_t space, uint8_t level)
{
	if (modem == NULL || busy || n == 0 || baud != AFSK_BAUD || mark != AFSK_MARK_HZ || space != AFSK_SPACE_HZ) {
		return false;	// afsk_mod makes Bell 202 only
	}
	if (!route(true)) {
		return false;
	}
	tones = t;
	nbits = n;
	int32_t a = (int32_t)level * hooks->amp_per_level;
	amp = (int16_t)(a > 32000 ? 32000 : a);
	afsk_mod_init(&mod, 8000u);
	gen_fn = NULL;
	steady = false;
	run();
	return true;
}

bool hrc_afsk_tone(uint16_t hz1, uint16_t hz2, int16_t peak)
{
	if (modem == NULL || (busy && !steady) || (!busy && !route(true))) {
		return false;
	}
	uint32_t s = hrc_irq_save();
	tone_step[0] = (uint32_t)(((uint64_t)hz1 << 32) / 8000u);
	tone_step[1] = (uint32_t)(((uint64_t)hz2 << 32) / 8000u);
	tone_peak = peak;
	hrc_irq_restore(s);
	if (!busy) {
		tone_phase[0] = tone_phase[1] = 0;
		tone_amp = 0;
		steady = true;
		run();
	}
	return true;
}

static bool tx_gen_start(uint16_t (*gen)(int16_t *out, uint16_t n, void *ctx), void *ctx)
{
	if (modem == NULL || busy || gen == NULL || !route(true)) {
		return false;
	}
	gen_fn = gen;
	gen_ctx = ctx;
	steady = false;
	run();
	return true;
}

static bool tx_busy(void)
{
	return busy;
}

static void tx_stop(void)
{
	uint32_t s = hrc_irq_save();
	hrc_timer_stop(HRC_AFSK_TIMER);
	busy = false;
	hrc_irq_restore(s);
	if (routed) {
		route(false);
	}
}

const hal_afsk_t hrc_afsk = {
	.tx_start = tx_start,
	.tx_busy = tx_busy,
	.tx_stop = tx_stop,
	.tx_gen_start = tx_gen_start,
	HRC_FM_RX_AFSK,
};
#endif
