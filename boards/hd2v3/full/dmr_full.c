// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// DMR receive: the HR_C7000's modem on the shared glue (platform/hrc7000/dmr_glue.c), fed by the RF chip's demodulated
// audio (docs/spec/hardware-hd2v3.md 7.14). Receive only: no RF, PA or burst hook is given to the glue, which is built
// without its transmit half (HRC_DMR_RX_ONLY, board.mk).
#include <stddef.h>
#include <string.h>
#include "hd2_full.h"
#include "platform.h"
#if CONFIG_APRS_RX
#include "aprs/aprs.h"
#endif
#include "rf_link.h"
#if CONFIG_DMR
#include "dmr_glue.h"
#include "dmr/dmrDataService.h"
#include "pins.h"
#include "vocoder.h"
#endif

hrc7000_t hd2_modem;

#if CONFIG_DMR
_Static_assert(HRC_DMR_RX_ONLY == !HD2_TRANSMIT && RFOUNDRY_RX_ONLY == 1, "DMR alone may transmit, in its build alone");

// AF receive with averaging, AF gain 0x4C, RX IQ inverted, two-point, bit 7 clear: stock's word with bit 11 set. The other
// one is 0x034C9060 (7.14)
#ifndef HD2_DMR_RF_MODE
#define HD2_DMR_RF_MODE 0x034C9860u
#endif
// The modem's audio input bias, DAC channel C: stock's level (7.14)
#ifndef HD2_DMR_AF_BIAS
#define HD2_DMR_AF_BIAS 1825
#endif
_Static_assert(HD2_DMR_AF_BIAS > 0 && HD2_DMR_AF_BIAS <= DAC_MAX, "HD2_DMR_AF_BIAS is a 12-bit level");
enum {
	PHASE_OUT = 0x128	// the largest and smallest AF phase, 14-bit signed (modem-hrc7000.md 2.1)
};

#if HD2_TRANSMIT
static const hrc_dmr_board_t glue = { .burst = &hd2_burst };
#else
static const hrc_dmr_board_t glue = {0};	// receive only
#endif
static int16_t top, bottom;	// the widest AF swing since DMR was entered or the counters were reset
static bool swing;		// they are set
static uint16_t bias;		// channel C as read back, 0 off
static volatile uint32_t frames;	// voice frames decoded, 50 a second. Audio task
#endif

#if HD2_TRANSMIT
// The one gate for everything DMR that could transmit. A transmission begins only while tx_full.c has one on, and with PTT held
// or for what the user asked the data service for. Then only its own bursts pass, and the wake-up of a repeater before them.
// Nothing that the core sends by itself: answers, acknowledgments, registration, positions, alarms, probes
hal_dmr_modem_t hd2_dmr;
static uint32_t own_id;

static bool gate_start(const dmr_config_t *cfg, dmr_event_cb_t cb, void *ctx)
{
	own_id = cfg->own_id;
	bool ok = hrc_dmr.start(cfg, cb, ctx);
	own_id = ok ? own_id : 0;
	return ok;
}

static void gate_stop(void)
{
	own_id = 0;
	hrc_dmr.stop();
}

static void gate_configure(const dmr_config_t *cfg)
{
	own_id = own_id ? cfg->own_id : 0;
	hrc_dmr.configure(cfg);
}

bool hd2_dmr_by_user(void)
{
	// "ip" is a text that wants its delivery confirmed: this build has no gateway. The name is only good while a list is starting
	// or on air
	if (!dmrDataServiceIsBusy() || dmrDataServicePendingIsOwn())
		return false;
	const char *what = dmrDataServiceTxStartingName();
	return !strcmp(what, "sms") || !strcmp(what, "ip") || !strcmp(what, "signal");
}
_Static_assert(!CONFIG_DMR_IP_GATEWAY && !CONFIG_NET_PPP && DMR_DATA_TMS_ACK_IS_REPLY, "every ip list is the user's text");

static bool voice_ok, data_ok;	// what the transmission begun last may hold

static bool gate_begin(dmr_timing_t timing, int8_t ts, dmr_access_t access)
{
	voice_ok = !hrc_pin_read(HD2_PTT);
	data_ok = hd2_dmr_by_user();
	return hd2_tx_may_begin(data_ok) && hrc_dmr.tx_begin(timing, ts, access);
}

static bool gate_queue(const dmr_tx_burst_t *b)
{
	bool ok = false;
	switch (b->kind) {
	case DMR_BURST_VOICE: case DMR_BURST_VOICE_LC_HEADER: case DMR_BURST_PI_HEADER:
		ok = voice_ok;
		break;
	case DMR_BURST_TERMINATOR_LC:	// a data list may end with one
		ok = voice_ok || data_ok;
		break;
	case DMR_BURST_CSBK:
		ok = data_ok || (b->payload[0] & 0x3F) == 0x38;	// BS_Dwn_Act, the wake-up (TS 102 361-2)
		break;
	case DMR_BURST_MBC_HEADER: case DMR_BURST_MBC_CONT: case DMR_BURST_DATA_HEADER: case DMR_BURST_RATE_12_DATA:
	case DMR_BURST_RATE_34_DATA: case DMR_BURST_RATE_1_DATA: case DMR_BURST_USBD:
		ok = data_ok;
		break;
	default:
		break;
	}
	return ok && hd2_tx_live() && hrc_dmr.tx_queue(b);
}

static void gate_embedded(const uint8_t lc[9])
{
	if ((lc[0] & 0x3F) != 8)	// GPS Info: the call's own LC stays
		hrc_dmr.set_embedded_lc(lc);
}

static bool gate_listen_split(void) { return false; }
static int8_t gate_fill(const dmr_tx_burst_t *b) { (void)b; return -1; }	// an SFR's

static void gate_init(void)
{
	hd2_dmr = hrc_dmr;
	hd2_dmr.start = gate_start;
	hd2_dmr.stop = gate_stop;
	hd2_dmr.configure = gate_configure;
	hd2_dmr.tx_begin = gate_begin;
	hd2_dmr.tx_queue = gate_queue;
	hd2_dmr.set_embedded_lc = gate_embedded;
	hd2_dmr.tx_listen_split = gate_listen_split;
	hd2_dmr.tx_fill = gate_fill;
}

uint32_t hd2_dmr_own_id(void)
{
	return own_id;
}

void hd2_dmr_levels(uint32_t hz, uint8_t lead)
{
	uint32_t bias_word = hrc7000_mod_bias(hd2_cal.center, HRC7000_MODCAL_DEFAULT);
	uint8_t gain = HD2_CODEC_MIC_DB;
	if (hz) {
		uint8_t first, second;
		hd2_cal_dmr(hz, &gain, &first, &second);
		gain = hd2_mic_gain(gain, hd2_mic_db, 42);	// dB (modem-hrc7000.md)
		bias_word = (bias_word & 0xFFFF0000u) | (uint32_t)second << 8 | first;
	}
	hrc7000_wr(&hd2_modem, C7_RF_MOD_BIAS, bias_word);
	hrc7000_codec_wr(&hd2_modem, C7_CODEC_GCR_ADCL, 0x80 | gain);
	hrc7000_set_rf_tx_lead(&hd2_modem, lead);	// 0: as the power-on set-up
}
#endif

void hd2_modem_init(void)
{
	hrc7000_attach(&hd2_modem, (volatile uint32_t *)HRC7000_REG_BASE, (volatile uint8_t *)HRC7000_BUF_BASE);
	hrc7000_power_on_init(&hd2_modem, hd2_cal.center, 0); // registers only: DAC channel B stays as board_rf_safe left it
	hd2_codec_start();
	hrc7000_fm_idle(&hd2_modem);
#if CONFIG_DMR
	hrc_dmr_board_init(&hd2_modem, &glue);
#if CONFIG_APRS_RX
	hrc_fm_rx_attach(&hd2_modem);
#endif
#if HD2_TRANSMIT
	gate_init();
#endif
#endif
}

#if CONFIG_DMR
// The only users of the DACs, but for board_rf_safe. Channel B is the PA drive: its level is never written here and its
// power-down bit is set again with every change. No branches, so tests/check_image.py can follow every store in the image
static __attribute__((noinline)) void af_bias_on(void)
{
	uint32_t s = hrc_irq_save();
	DAC_DATA_C = HD2_DMR_AF_BIAS;
	DAC_PD_MODE_EN = 0;	// as stock
	DAC_PD_CTRL = DAC_A_OFF | DAC_B_OFF;
	IO_DIPLEX2 &= ~IO_DIPLEX2_DAC_C;
	bias = (uint16_t)DAC_DATA_C;
	hrc_irq_restore(s);
}

static __attribute__((noinline)) void af_bias_off(void)
{
	uint32_t s = hrc_irq_save();
	DAC_PD_CTRL = DAC_A_OFF | DAC_B_OFF | DAC_C_OFF;
	DAC_DATA_C = 0;
	bias = 0;
	hrc_irq_restore(s);
}

#if CONFIG_APRS_RX
_Static_assert(!HD2_TRANSMIT && HRC_DMR_RX_ONLY && RFOUNDRY_RX_ONLY, "APRS trial requires RX only");
static bool copying;

void hd2_listen_stop(void)
{
	if (!copying)
		return;
	hrc_fm_rx_stop();
	hrc_fm_rx_copy(false, false);
	hd2_rf_listen(false);
	af_bias_off();
	copying = false;
}

static bool listen_start(void)
{
	if (copying || !hd2_rf_listen(true))
		return false;
	af_bias_on();
	hrc7000_wr(&hd2_modem, C7_RF_MODE, HD2_DMR_RF_MODE);
	hrc_fm_rx_copy(true, hd2_listen_wide());
	copying = true;
	if (!hrc_fm_rx_start()) {
		hd2_listen_stop();
		return false;
	}
	return true;
}

// No transmit callbacks, even if a saved profile requests a beacon.
const hal_afsk_t hd2_afsk = {
	.rx_rate_hz = HAL_AFSK_RX_RATE(HRC7000_FM_RX_RATE), .rx_ungated = true,
	.rx_start = listen_start, .rx_stop = hd2_listen_stop,
	.rx_read = hrc_fm_rx_read, .rx_stats = hrc_fm_rx_stats,
};
#endif

void hd2_dmr_enter(void)
{
#if CONFIG_APRS_RX
	hd2_listen_stop();
#endif
	swing = false;
	af_bias_on();
	hrc7000_dmr_enter(&hd2_modem, hrc7000_mod_bias(hd2_cal.center, HRC7000_MODCAL_DEFAULT), HD2_CODEC_MIC_DB);
	hrc7000_wr(&hd2_modem, C7_RF_MODE, HD2_DMR_RF_MODE);
	hrc_dmr_enter();
}

void hd2_dmr_leave(void)
{
	hrc_dmr_leave();
	hrc7000_fm_idle(&hd2_modem);
	hrc7000_wr(&hd2_modem, C7_WORK_MODE, C7_WORK_MODE_FM); // as hd2_modem_init left it
	af_bias_off();
}

// The shared codec host (platform/hrc7000/vocoder.c). Its encoder is used with HD2_TX=on only
static bool codec_present(void) { return hrc_vocoder.present(); }
static void codec_reset(void) { hrc_vocoder.reset(); }
static const char *codec_profile(void) { return hrc_vocoder.profile(); }
static void *codec_lend(size_t *len) { return hrc_vocoder.lend(len); }

#if !HD2_TRANSMIT
static void encode(const int16_t pcm[VOCODER_FRAME_SAMPLES], uint8_t bits[VOCODER_BITS])
{
	(void)pcm;
	memset(bits, 0, VOCODER_BITS);
}
#else
static void encode(const int16_t pcm[VOCODER_FRAME_SAMPLES], uint8_t bits[VOCODER_BITS])
{
	hrc_vocoder.encode(pcm, bits);
}
static uint32_t codec_options(void) { return hrc_vocoder.options(); }
static void codec_set_options(uint32_t o) { hrc_vocoder.set_options(o); }
#endif

static void decode(const uint8_t bits[VOCODER_BITS], int16_t pcm[VOCODER_FRAME_SAMPLES])
{
	hrc_vocoder.decode(bits, pcm);
	if (codec_present())
		frames++;
}

const hal_vocoder_t hd2_vocoder = {
	.present = codec_present, .reset = codec_reset, .encode = encode, .decode = decode, .profile = codec_profile,
	.lend = codec_lend,
#if HD2_TRANSMIT
	.options = codec_options, .set_options = codec_set_options,
#endif
};

static void phase(int16_t *high, int16_t *low)
{
	uint32_t v = hrc7000_rd(&hd2_modem, PHASE_OUT);
	*high = (int16_t)((int32_t)(v << 2) >> 18);
	*low = (int16_t)((int32_t)(v << 18) >> 18);
}

void hd2_dmr_watch(void)
{
	int16_t high, low;
	phase(&high, &low);
	if (!swing || high > top)
		top = high;
	if (!swing || low < bottom)
		bottom = low;
	swing = true;
}
#endif

#if CONFIG_DIAG
// The first lines answer the first question on a new radio: does the signal reach the RF chip, does its audio reach the
// modem, does the modem sync. Then the glue's counters, the first of them on the same page
void hd2_number(sbuf_t *b, const char *label, int32_t v)
{
	sb_str(b, label);
	if (v < 0) {
		sb_chr(b, '-');
		v = -v;
	}
	sb_u32(b, (uint32_t)v, 1);
}

enum { SOUND_PAGE = 24 };	// the third page: 12 lines each on this panel

bool hd2_diag_line(uint8_t i, char *buf, uint8_t len)
{
	sbuf_t b;
	if (len == 0)
		return false;
	sb_init(&b, buf, len);
#if CONFIG_APRS_RX
	// Follow the GPS lines on page four. The radio task owns the counters.
	if (i == 35)
		return true;
	if (i >= (CONFIG_GPS ? 39 : 36)) {
		aprs_rx_stats_t stats;
		uint32_t blocks, lost;
		hrc_fm_rx_stats(&blocks, &lost);
		aprs_rx_stats(&stats);
		switch (i - (CONFIG_GPS ? 39 : 36)) {
		case 0:
			hd2_number(&b, "APRS blocks ", blocks);
			hd2_number(&b, " lost ", lost);
			return true;
		case 1:
			hd2_number(&b, "peak ", stats.peak);
			hd2_number(&b, " fail ", stats.start_fails);
			return true;
		case 2:
			hd2_number(&b, "frames ", stats.frames);
			hd2_number(&b, " fcs ", stats.fcs_errors);
			return true;
		default:
			return false;
		}
	}
#endif
#ifdef HD2_GPS_TEST
	if (i >= 36)
		return hd2_gps_line(i - 36, &b);
	if (i == 35)
		return true;
#elif CONFIG_GPS
	if (i == 35)
		return true;
	if (i == 36) {
		sb_str(&b, hrc_gps.running() ? "GPS UART2 on" : "GPS UART2 off");
		return true;
	}
	if (i == 37) {
		uint32_t ms = hrc_gps_first_ms();
		if (ms != UINT32_MAX)
			hd2_number(&b, "first ms ", (int32_t)ms);
		else
			sb_str(&b, hrc_gps.running() ? "first pending" : "no sentence");
		return true;
	}
	if (i == 38) {
		uint32_t good, bad, bytes;
		hrc_gps.counts(&good, &bad, &bytes);
		hd2_number(&b, "ok ", (int32_t)good);
		hd2_number(&b, " bad ", (int32_t)bad);
		return true;
	}
	if (i > 38)
		return false;
#endif
	if (i == 0) {
		uint8_t signal, noise;
		uint16_t lost;
		hd2_radio_diag(&signal, &noise, &lost);
		hd2_number(&b, "rf s", signal);
		hd2_number(&b, " n", noise);
		hd2_number(&b, " lost", lost);
		hd2_number(&b, " t", hd2_cal.center);
		sb_str(&b, hd2_cal.center_ok ? " cal ok" : " cal none");
		return true;
	}
#if CONFIG_DMR
	int16_t high, low;
	switch (i) {
	case 1:	// a few counts apart: no audio reaches the modem. Over a thousand each way: a DMR signal does
		phase(&high, &low);
		hd2_number(&b, "af hi", high);
		hd2_number(&b, " lo", low);
		return true;
	case 2:
		hd2_number(&b, "swing", swing ? top - bottom : 0);
		hd2_number(&b, " max", swing ? top : 0);
		hd2_number(&b, " min", swing ? bottom : 0);
		return true;
	case 3:	// this build's choices (config.mk), for comparing builds from photos. The engine moves bit 12 of the word
		sb_str(&b, "mode ");
		for (int s = 28; s >= 0; s -= 4)
			sb_chr(&b, "0123456789ABCDEF"[hrc7000_rd(&hd2_modem, C7_RF_MODE) >> s & 15]);
		sb_str(&b, HD2_DMR_STOCK_WORDS ? " rf stock" : " rf shared");
		hd2_number(&b, " bias", bias);
		return true;
	case 4 + HRC_DMR_DIAG_LINES:	// on the second page: the codec's stock version (321), and that it runs
		sb_str(&b, "codec ");
		if (hrc_vocoder_tag())
			sb_u32(&b, hrc_vocoder_tag(), 1);
		else
			sb_str(&b, "none");
		hd2_number(&b, " frames", (int32_t)(frames & INT32_MAX));
		return true;
	default:
		if (i < 4 + HRC_DMR_DIAG_LINES)
			return hrc_dmr_stats_line(i - 4, buf, len);
		if (i >= SOUND_PAGE)
			return hd2_sound_line(i - SOUND_PAGE, buf, len);
		return true;	// empty: the sound lines start a page of their own
	}
#else
	return false;
#endif
}

void hd2_diag_reset(void)
{
#if CONFIG_DMR
	swing = false;
	frames = 0;
#if HD2_TRANSMIT
	hd2_tx_diag_reset();
#endif
	hd2_pcm_stats_reset();
	hrc_dmr_stats_reset();
#endif
}
#endif
