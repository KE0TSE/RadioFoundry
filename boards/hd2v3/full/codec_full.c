// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The SoC's audio codec, started in stock's steps and pauses (docs/spec/hardware-hd2v3.md 7.15), after the shared power-on
// set-up, which writes its registers all at once. From the start-up task: the delays sleep, and the idle task feeds the
// watchdog. The amplifiers are off. Nothing later writes these registers or SYS_SOFT_RSTN but the two gains, with the
// same values (hrc7000_dmr_enter, dmr_full.c).
#include "hal_time.h"
#include "hd2_full.h"

enum {
	RESET_CODEC = 1u << 4,		// SYS_SOFT_RSTN, 0 = in reset
	BUSY_MAX_MS = 500,
	// Out of reset at the end. Bits already set stay set
	RUNNING = HD2_CODEC_START_FULL ? 0x1FC : 0x190
};
#define LINEOUT_BUSY (1u << 31)

hd2_codec_t hd2_codec;

static void change(uint8_t reg, uint8_t clear, uint8_t set)
{
	hrc7000_codec_wr(&hd2_modem, reg, (uint8_t)((hrc7000_codec_rd(&hd2_modem, reg) & ~clear) | set));
}

void hd2_codec_start(void)
{
	hrc7000_t *m = &hd2_modem;
	change(C7_CODEC_CR_VIC, 0, 3);
	hrc7000_wr(m, C7_SYS_SOFT_RSTN, hrc7000_rd(m, C7_SYS_SOFT_RSTN) & ~(uint32_t)RESET_CODEC);
	hal_delay_ms(3);	// 2 at least: the first tick may be a short one
	change(C7_CODEC_CR_VIC, 1, 0);
	hal_delay_ms(100);
	change(C7_CODEC_CR_VIC, 2, 0);
	hrc7000_codec_wr(m, C7_CODEC_CR_CK, 0x40);
	hrc7000_codec_wr(m, C7_CODEC_CR_MIC1, 0);
	change(C7_CODEC_CR_MIC2, 0, 0x40);
	hrc7000_codec_wr(m, C7_CODEC_AICR_ADC, 0xC0);
	change(C7_CODEC_CR_ADC, 0x10, 0);
	hal_delay_ms(100);
	change(C7_CODEC_CR_ADC, 0x80, 0);
	hrc7000_codec_wr(m, C7_CODEC_AICR_DAC, 0xC0);
	change(C7_CODEC_CR_DAC, 0x10, 0);
	hd2_codec.ms = 0;
	while ((hrc7000_rd(m, C7_LINEOUT_CTRL) & LINEOUT_BUSY) && hd2_codec.ms < BUSY_MAX_MS) {
		hal_delay_ms(10);
		hd2_codec.ms += 10;
	}
	hd2_codec.ready = !(hrc7000_rd(m, C7_LINEOUT_CTRL) & LINEOUT_BUSY);
	change(C7_CODEC_CR_DAC, 0x80, 0);
	hal_delay_ms(100);
	hrc7000_set_dac_gain(m, HD2_CODEC_DAC_CODE);
	hrc7000_set_mic_gain(m, HD2_CODEC_MIC_DB);
	hrc7000_wr(m, C7_LINEOUT_CTRL, 0);
	hrc7000_wr(m, C7_SYS_SOFT_RSTN, hrc7000_rd(m, C7_SYS_SOFT_RSTN) | RUNNING);
}
