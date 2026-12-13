// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// W2WFP paging (docs/spec/paging.md 5-6): what the UI needs of the pager, and nothing else. The alert itself lives in
// core/radio/pager.c (the decoder and its two minute clock, run by the radio task); the pagers are the codeplug's list,
// which the CPS's Paging tab builds. Sending asks the radio, which re-checks the channel before it keys anything
#include "config.h"

#if CONFIG_PAGER
#include <string.h>
#include "ui_svc.h"
#include "radio/pager.h"
#include "radio/radio.h"
#include "codeplug/codeplug_kv.h"

bool ui_svc_pager_active(void)
{
	return pager_alert_active();
}

uint32_t ui_svc_pager_left_ms(uint32_t now_ms)
{
	return pager_alert_left_ms(now_ms);
}

void ui_svc_pager_dismiss(void)
{
	pager_alert_dismiss();
}

bool ui_svc_pager_last(char *name, uint8_t size, uint16_t *a_hz, uint16_t *b_hz)
{
	pager_cfg_t cfg;
	uint8_t code = 0;
	if (!pager_last_page(&cfg, NULL, &code)) {
		return false;
	}
	// The name comes from the code the pager decoded: the bank knows which of the channel's codes it was (paging.md 3.1)
	uint8_t idx = (uint8_t)(code + 1u);
	if (name != NULL && size != 0) {
		name[0] = 0;
	}
	if (name != NULL) {
		uint8_t b[64];
		int len = codeplug_kv_get(CODEPLUG_KEY_W2_PAGER_NAMES, b, sizeof b);
		if (len > 0 && b[0] >= idx) {
			unsigned at = 1;
			for (uint8_t i = 0; i < idx; i++) {
				uint8_t l = b[at++];
				if (i + 1u == idx) {
					uint8_t c = l < (uint8_t)(size - 1u) ? l : (uint8_t)(size - 1u);
					memcpy(name, &b[at], c);
					name[c] = 0;
					break;
				}
				at += l;
			}
		}
	}
	if (a_hz != NULL) {
		*a_hz = cfg.a_hz10 / 10u;
	}
	if (b_hz != NULL) {
		*b_hz = cfg.b_hz10 / 10u;
	}
	return true;
}

// The pagers, as the tab built them: contiguous from 0, so the first absent record ends the list
uint8_t ui_svc_pager_count(void)
{
	uint8_t rec[PAGER_REC_LEN];
	uint8_t n = 0;
	while (n < 63 && codeplug_kv_get((uint16_t)(CODEPLUG_KEY_CH_PAGER + n), rec, sizeof rec) > 0) {
		n++;
	}
	return n;
}

bool ui_svc_pager_info(uint8_t i, char *name, uint8_t size, uint16_t *a_hz, uint16_t *a_ms, uint16_t *b_hz, uint16_t *b_ms)
{
	uint8_t rec[PAGER_REC_LEN];
	pager_cfg_t cfg;
	int len = codeplug_kv_get((uint16_t)(CODEPLUG_KEY_CH_PAGER + i), rec, sizeof rec);
	if (len <= 0 || !pager_rec_decode(rec, len, &cfg) || !pager_resolve(&cfg)) {
		return false;
	}
	if (name != NULL && size != 0) {
		name[0] = 0;
		uint8_t b[64];
		len = codeplug_kv_get(CODEPLUG_KEY_W2_PAGER_NAMES, b, sizeof b);
		if (len > 0 && b[0] > i) {
			unsigned at = 1;
			for (uint8_t k = 0; k <= i && at < (unsigned)len; k++) {
				uint8_t l = b[at++];
				if (k == i) {
					uint8_t c = l < (uint8_t)(size - 1u) ? l : (uint8_t)(size - 1u);
					memcpy(name, &b[at], c);
					name[c] = 0;
					break;
				}
				at += l;
			}
		}
	}
	if (a_hz != NULL) {
		*a_hz = cfg.a_hz10 / 10u;
	}
	if (b_hz != NULL) {
		*b_hz = cfg.b_hz10 / 10u;
	}
	if (a_ms != NULL) {
		*a_ms = cfg.a_ms;
	}
	if (b_ms != NULL) {
		*b_ms = cfg.b_ms;
	}
	return true;
}

// The radio task's (radio_task.c). A binary with the UI and the pager but without the task (the host's UI tests) takes
// this weak stand-in instead, and a page requested there goes nowhere
__attribute__((weak)) void radio_req_page(uint16_t a_hz, uint16_t a_ms, uint16_t b_hz, uint16_t b_ms)
{
	(void)a_hz;
	(void)a_ms;
	(void)b_hz;
	(void)b_ms;
}

uint8_t ui_svc_pager_send(uint8_t i)
{
	uint8_t rec[PAGER_REC_LEN];
	pager_cfg_t cfg;
	radio_view_t v;
	int len = codeplug_kv_get((uint16_t)(CODEPLUG_KEY_CH_PAGER + i), rec, sizeof rec);
	if (len <= 0 || !pager_rec_decode(rec, len, &cfg) || !pager_resolve(&cfg)) {
		return UI_PAGE_NONE;
	}
	radio_get_view(&v);
	// The channel the page would go out on, answered here so the screen can say it before anything is keyed. The radio
	// asks the same questions again: this is the warning, that is the refusal
	if (v.vfo || v.channel_number == 0) {
		return UI_PAGE_NOT_FM;
	}
	if (v.ch.rx_only) {
		return UI_PAGE_RX_ONLY;
	}
	if (v.ch.mode != RADIO_MODE_FM) {
		return UI_PAGE_NOT_FM;
	}
	beep_seg_t steps[PAGER_STEPS_MAX];
	// The radio adds the gap and the lead-in itself, from the settings (radio_sm.c page_start): here the tones alone
	uint8_t n = pager_page_steps(&cfg, 0, 0, steps);
	if (n == 0) {
		return UI_PAGE_NONE;
	}
	radio_req_page(steps[0].hz, steps[0].ms, n > 1 ? steps[1].hz : 0, n > 1 ? steps[1].ms : 0);
	return UI_PAGE_SENT;
}

#endif	// CONFIG_PAGER
