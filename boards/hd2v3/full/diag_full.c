// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The third Diagnostics page: where codec sound stops, from the clocks to the amplifier. Reads only.
#include "board.h"
#include "hd2_full.h"
#include "platform.h"

#if CONFIG_DMR && CONFIG_DIAG	// the whole file
#include "audio_pcm.h"
#include "dmr/ambe/ambeVoice.h"
#include "radio/beep.h"

static void hex(sbuf_t *b, const char *label, uint32_t v, int digits)
{
	sb_str(b, label);
	while (digits--)
		sb_chr(b, "0123456789ABCDEF"[v >> 4 * digits & 15]);
}

static void codec_regs(sbuf_t *b, const uint8_t *regs)
{
	sb_str(b, "cr");
	for (unsigned i = 0; i < 5; ++i) {
		hex(b, " ", regs[i], 2);
		hex(b, "=", hrc7000_codec_rd(&hd2_modem, regs[i]), 2);
	}
}

// The fourth page, one empty line after the third's
static bool tx_line(unsigned i, sbuf_t *b)
{
#if HD2_TRANSMIT
	hd2_tx_diag_t t;
	hd2_tx_diag(&t);
	switch (i) {
	case 0:
		return true;
	case 1:
		sb_str(b, "tx ");
		sb_str(b, t.result);
		hd2_number(b, " blocked", (int32_t)t.blocked);
		return true;
	case 2:
		hd2_number(b, "tx Hz ", (int32_t)t.hz);
		hd2_number(b, " keyed", (int32_t)t.count);
		return true;
	case 3:
		sb_str(b, t.level < HD2_LEVELS ? board.power_names[t.level] : "level?");	// refused for it
		sb_str(b, t.held ? " held " : " ");
		sb_u32(b, t.percent100 / 100u, 1);
		sb_chr(b, '.');
		sb_u32(b, t.percent100 % 100u, 2);
		hd2_number(b, "% dac", t.drive);
		hd2_number(b, " ok", hd2_cal.levels_ok);	// 15: all four levels
		return true;
	case 4:
		hd2_number(b, "tx ms ", (int32_t)t.ms);
		hex(b, " 30=", t.control, 4);
		hex(b, " 0A=", t.driver, 4);
		return true;
	case 5:
		hex(b, "41=", t.words[0], 4);
		hex(b, " 59=", t.words[1], 4);
		hex(b, " 58=", t.words[2], 4);
		hex(b, " 3A=", t.words[3], 4);
		return true;
	case 6:
		if (!t.lead && t.before_mv) {
			hd2_number(b, "mV pre ", t.before_mv);
			if (t.fm_mv)
				hd2_number(b, " FM ", t.fm_mv);
			else
				sb_str(b, " FM --");
			return true;
		}
		hd2_number(b, "bursts", (int32_t)t.bursts);
		hd2_number(b, " up", (int32_t)t.up_min);
		hd2_number(b, "/", (int32_t)t.up_max);
		hd2_number(b, " late", (int32_t)t.late);
		return true;
	case 7:
		hd2_number(b, "lead", t.lead);
		hd2_number(b, " write us", t.write_us);
		sb_str(b, hd2_cal.dmr_ok ? " levels ok" : " levels def");
		return true;
#if HD2_APRS_TX
	case 8: case 9: case 10: case 11:	// empty: GPS and APRS start a page of their own (dmr_full.c)
		return true;
#endif
	}
#endif
	(void)i;
	(void)b;
	return false;
}

bool hd2_sound_line(uint8_t i, char *buf, uint8_t len)
{
	static const uint8_t first[] = {C7_CODEC_AICR_DAC, C7_CODEC_AICR_ADC, C7_CODEC_CR_MIC1, C7_CODEC_CR_MIC2, C7_CODEC_CR_DAC};
	static const uint8_t second[] = {C7_CODEC_CR_ADC, C7_CODEC_CR_VIC, C7_CODEC_CR_CK, C7_CODEC_GCR_DACL, C7_CODEC_GCR_ADCL};
	sbuf_t b;
	sb_init(&b, buf, len);
	hd2_pcm_stats_t p;
	hd2_pcm_stats(&p);
	switch (i) {
	case 0:
		hex(&b, "clk 004=", CLK_MGR_CTRL, 8);
		hex(&b, " 018=", REG32(SYS_BASE + 0x018), 8);
		return true;
	case 1:
		hex(&b, "clk 024=", CLK_MGR_DIV, 8);
		hex(&b, " rst=", SYS_SOFT_RSTN, 8);
		return true;
	case 2:
		hex(&b, "aud=", hrc7000_rd(&hd2_modem, C7_AUDIO_CONTROL), 8);
		hex(&b, " line=", hrc7000_rd(&hd2_modem, C7_LINEOUT_CTRL), 8);
		return true;
	case 3:
		codec_regs(&b, first);
		return true;
	case 4:
		codec_regs(&b, second);
		return true;
	case 5:
		hd2_number(&b, HD2_CODEC_START_FULL ? "codec full wait" : "codec steps wait", hd2_codec.ms);
		sb_str(&b, hd2_codec.ready ? " ready" : " not ready");
		return true;
	case 6:
		hd2_number(&b, "pcm start", (int32_t)p.starts);
		hd2_number(&b, " fail", (int32_t)p.fails);
		sb_str(&b, p.starts == 0 ? " last-" : p.last_ok ? " last ok" : " last bad");
		return true;
	case 7: {	// blk: 50 a second while it runs. 0 with starts: the codec gives no microphone interrupts
		uint32_t done, over, under;
		hrc_audio_pcm_stats(&done, &over, &under);
		hd2_number(&b, "blk", (int32_t)p.blocks);
		hd2_number(&b, " ov", (int32_t)over);
		hd2_number(&b, " un", (int32_t)under);
		hd2_number(&b, " mic", p.mic);
		return true;
	}
	case 8: {
		ambe_voice_stats_t v;
		ambeVoiceGetStats(&v);
		hd2_number(&b, "vo in", (int32_t)v.rx_in);
		hd2_number(&b, " bad", (int32_t)v.rx_bad);
		hd2_number(&b, " fr", (int32_t)v.rx_frames);
		hd2_number(&b, " pk", (int32_t)v.rx_peak);
		return true;
	}
	case 9: {
#if CONFIG_BEEP
		beep_stats_t s;
		beep_get_stats(&s);
		hd2_number(&b, "beeps", (int32_t)s.played);
		hd2_number(&b, " none", (int32_t)s.no_stream);
		hd2_number(&b, " stall", (int32_t)s.stalls);
#else
		sb_str(&b, "beeps -");
#endif
		return true;
	}
	case 10:
		hd2_number(&b, "spk route", p.routed);
		hd2_number(&b, " loud", p.loud);
		hd2_number(&b, " opened", (int32_t)p.opened);
		return true;
	default:
		return HD2_TRANSMIT && tx_line(i - 11, &b);
	}
}
#endif
