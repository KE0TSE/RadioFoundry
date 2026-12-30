// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
// HD2 receive-only bench. Use the real AT1846S and quadrature drivers.
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "receiver.h"
#include "pins.h"
#include "input/quadrature/quadrature.h"

static uint16_t regs[2][128];
static unsigned page, writes, resets;
static int fail_read = -1, fail_write = -1;
static bool non_echo, wrong_ctrl;

static bool read_reg(void *ctx, uint8_t reg, uint16_t *word)
{
	(void)ctx;
	if (reg == fail_read)
		return false;
	*word = regs[page][reg];
	if (non_echo && reg == 0x29) *word = 0x28ab;
	if (non_echo && reg == 0x2a) *word = 0xd0bd;
	if (wrong_ctrl && reg == 0x30) *word = 0x6046;
	return true;
}

static bool write_reg(void *ctx, uint8_t reg, uint16_t word)
{
	(void)ctx;
	assert(hd2_receive_word(reg, word));
	writes++;
	if (reg == fail_write)
		return false;
	if (page == 0 && reg == 0x30 && word == 0x0001)
		resets++;
	if (reg == 0x7F)
		page = word;
	else
		regs[page][reg] = word;
	assert(page < 2);
	return true;
}

static void wait_ms(uint32_t ms) { (void)ms; }

static const at1846s_bus_t bus = { .read = read_reg, .write = write_reg, .delay_ms = wait_ms };

static void test_receiver(void)
{
	hd2_receiver_t rx;
	radio_status_t st;
	assert(!hd2_receive_word(0x30, 0x6046) && !hd2_receive_word(0x30, 0x60C6));
	assert(!hd2_receiver_start(&rx, &bus) && !writes);
	regs[0][0] = 0x1846;
	regs[0][0x0D] = 0x8289;
	fail_read = 0;
	assert(!hd2_receiver_start(&rx, &bus) && !writes);
	fail_read = -1;
	assert(hd2_receiver_start(&rx, &bus));
	assert(hd2_receiver_tune(&rx, RADIO_MODE_FM, 462637500, RADIO_BW_12K5, NULL));
	assert(rx.step == 13 && rx.requested == 462637500 && rx.hz == rx.requested);
	assert((((uint32_t)rx.high << 16) | rx.low) == 7402200 && rx.control == 0x4826);
	assert(regs[0][0x3a] == 0x80e1);
	assert(regs[0][0x44] == 0x06a7);
	assert(rx.gain == 0x06a7 && rx.filter == 0xbc05);
	// Both modes use a narrow channel here. FM must get the same receiver
	// settings on return from DMR that it got immediately after startup.
	const uint8_t fm_config[] = {0x15, 0x30, 0x32, 0x33, 0x3a, 0x3c, 0x3f, 0x40,
				     0x41, 0x42, 0x43, 0x44, 0x48, 0x58};
	uint16_t initial_fm[sizeof(fm_config)];
	for (unsigned i = 0; i < sizeof(fm_config); i++)
		initial_fm[i] = regs[0][fm_config[i]];
	unsigned resets_before = resets;
	assert(hd2_receiver_tune(&rx, RADIO_MODE_DMR, 462637500, RADIO_BW_12K5, NULL));
	assert(resets == resets_before);
	assert(hd2_receiver_tune(&rx, RADIO_MODE_FM, 462637500, RADIO_BW_12K5, NULL));
	assert(resets == resets_before + 1 && rx.volume_step == 10);
	for (unsigned i = 0; i < sizeof(fm_config); i++) {
		if (regs[0][fm_config[i]] != initial_fm[i])
			fprintf(stderr, "FM register 0x%02x after DMR: 0x%04x, expected 0x%04x\n",
				(unsigned)fm_config[i], (unsigned)regs[0][fm_config[i]], (unsigned)initial_fm[i]);
		assert(regs[0][fm_config[i]] == initial_fm[i]);
	}
	assert(hd2_receiver_tune(&rx, RADIO_MODE_FM, 462637500, RADIO_BW_12K5, NULL));
	assert(resets == resets_before + 1);
	for (unsigned i = 0; i < 100; ++i) {
		unsigned start = writes;
		assert(hd2_receiver_mute(&rx, true) && rx.control == 0x48a6);
		assert(hd2_receiver_mute(&rx, true) && writes == start + 1);
		assert(hd2_receiver_status(&rx, &st) && regs[0][0x30] == 0x48a6);
		assert(hd2_receiver_mute(&rx, false) && rx.control == 0x4826);
		assert(hd2_receiver_mute(&rx, false) && writes == start + 2);
	}
	fail_write = 0x30;
	assert(!hd2_receiver_mute(&rx, true) && !rx.control_valid);
	fail_write = -1;
	assert(hd2_receiver_mute(&rx, true) && rx.control_valid);
	fail_read = 0x30;
	assert(!hd2_receiver_mute(&rx, false) && !rx.control_valid);
	fail_read = -1;
	assert(hd2_receiver_mute(&rx, true) && regs[0][0x30] == 0x48a6);
	wrong_ctrl = true;
	assert(!hd2_receiver_mute(&rx, false) && !rx.control_valid && rx.control == 0x48a6);
	wrong_ctrl = false;
	assert(hd2_receiver_mute(&rx, false) && rx.control == 0x4826);
	assert(hd2_receiver_mute(&rx, true));
	assert(hd2_receiver_tune(&rx, RADIO_MODE_FM, 462637500, RADIO_BW_12K5, NULL));
	assert(rx.control == 0x4826 && rx.control_valid);
	uint16_t prev = 0;
	for (unsigned v = 0; v <= 16; v++) {
		assert(hd2_receiver_volume(&rx, (v*100u+8u)/16u));
		assert(rx.volume_step == v && (regs[0][0x44] >> 8) == 6);
		assert((rx.gain & 15u) >= (prev & 15u) && rx.gain > prev);
		prev = rx.gain;
	}
	assert(prev == 0x06dc);
	assert(hd2_receiver_volume(&rx, 88) && rx.gain == 0x06ba);
	assert(hd2_receiver_volume(&rx, 63));
	assert(rx.gain == 0x06a7);
	for (unsigned i = 0; i < 100; i++) {
		unsigned start = writes;
		assert(hd2_receiver_attenuate(&rx, true) && rx.gain == 0x0600);
		assert(hd2_receiver_volume(&rx, 50) && rx.volume_step == 8);
		assert(hd2_receiver_attenuate(&rx, true) && writes == start + 1);
		assert(hd2_receiver_attenuate(&rx, false) && rx.gain == 0x0696);
		assert(hd2_receiver_attenuate(&rx, false) && writes == start + 2);
		assert(hd2_receiver_volume(&rx, 63) && rx.gain == 0x06a7);
	}
	fail_read = 0x44;
	assert(!hd2_receiver_attenuate(&rx, true) && !rx.gain_valid);
	fail_read = -1;
	assert(hd2_receiver_attenuate(&rx, true) && rx.gain == 0x0600);
	assert(hd2_receiver_tune(&rx, RADIO_MODE_FM, 462637500, RADIO_BW_12K5, NULL));
	assert(rx.gain == 0x0600 && rx.volume_step == 10);
	assert(hd2_receiver_attenuate(&rx, false) && rx.gain == 0x06a7);
	fail_write = 0x44;
	assert(!hd2_receiver_volume(&rx, 50));
	fail_write = -1;
	assert(hd2_receiver_volume(&rx, 63));
	unsigned before = writes;
	assert(!hd2_receiver_tune(&rx, RADIO_MODE_FM, 175000000, RADIO_BW_25K, NULL));
	assert(!hd2_receiver_tune(&rx, RADIO_MODE_P25, 462662500, RADIO_BW_25K, NULL));
	assert(writes == before);
	const uint32_t channels[] = {136000000, 174000000, 400000000, 462662500, 480000000};
	for (unsigned i = 0; i < sizeof(channels)/sizeof(channels[0]); i++) {
		for (unsigned m = 0; m < 2; m++) {
			assert(hd2_receiver_tune(&rx, m ? RADIO_MODE_DMR : RADIO_MODE_FM, channels[i],
						RADIO_BW_25K, NULL));
			assert(rx.hz == channels[i]);
			uint32_t tuned_hz = channels[i];
			if (m && channels[i] >= 400000000u)
				tuned_hz = (uint32_t)((int32_t)tuned_hz + HD2_DMR_UHF_RX_OFFSET_HZ);
			assert(rx.tune_hz == tuned_hz);
			assert(regs[0][0x44] == (m ? 0x07ef : 0x06a7));
			if (m) {
				unsigned start = writes;
				assert(!hd2_receiver_mute(&rx, true));
				assert(hd2_receiver_attenuate(&rx, true) && hd2_receiver_attenuate(&rx, false));
				assert(hd2_receiver_volume(&rx, 50) && hd2_receiver_volume(&rx, 63));
				assert(writes == start);
			} else {
				assert(hd2_receiver_mute(&rx, true) && rx.control == 0x70a6);
				assert(hd2_receiver_mute(&rx, false) && rx.control == 0x7026);
			}
			assert(rx.filter == (m ? 0x9cfd : 0xbc05));
			assert(regs[0][0x30] == (m ? 0x4026 : 0x7026));
			assert((((uint32_t)regs[0][0x29] << 16) | regs[0][0x2A]) == at1846s_freq_word(tuned_hz));
		}
	}
	regs[0][0x1B] = 0x2D0F;
	regs[0][0x1C] = AT1846S_FLAG_SQ;
	assert(hd2_receiver_status(&rx, &st));
	assert(st.carrier && st.rssi_dbm == -92 && st.noise == 15 && st.tone_ok);
	fail_read = 0x1C;
	assert(!hd2_receiver_status(&rx, &st) && !st.carrier && st.noise == 255);
	fail_read = -1;
	const subtone_t tone = { TONE_CTCSS, 1000 };
	assert(hd2_receiver_tune(&rx, RADIO_MODE_FM, 145500000, RADIO_BW_12K5, &tone));
	assert(rx.tone == AT1846S_TONE_CTCSS);
	assert(hd2_receiver_tune(&rx, RADIO_MODE_DMR, 145500000, RADIO_BW_25K, &tone));
	assert(rx.tone == AT1846S_TONE_NONE);
	non_echo = true;
	assert(hd2_receiver_tune(&rx, RADIO_MODE_FM, 462637500, RADIO_BW_12K5, NULL));
	assert(rx.gain == 0x06a7);
	assert(rx.high == 0x28ab && rx.low == 0xd0bd && rx.control == 0x4826 && rx.pll == 0x8289);
	assert(regs[0][0x29] == 0x0070 && regs[0][0x2a] == 0xf2d8);
	wrong_ctrl = true;
	assert(!hd2_receiver_tune(&rx, RADIO_MODE_FM, 145500000, RADIO_BW_12K5, NULL));
	assert(rx.step == 12 && !rx.ready && !rx.hz && !hd2_receiver_status(&rx, &st));
	wrong_ctrl = non_echo = false;
	const uint16_t bad[] = {0, 0x0289, 0xffff};
	for (unsigned i=0; i<sizeof(bad)/sizeof(bad[0]); i++) {
		assert(hd2_receiver_start(&rx, &bus));
		regs[0][0x0D] = bad[i];
		assert(!hd2_receiver_tune(&rx, RADIO_MODE_FM, 462637500, RADIO_BW_12K5, NULL));
		assert(!rx.ready && !rx.tuned && !rx.hz);
	}
	regs[0][0x0D] = 0x8289;
	assert(hd2_receiver_start(&rx, &bus));
	fail_write = 0x2A;
	assert(!hd2_receiver_tune(&rx, RADIO_MODE_DMR, 438000000, RADIO_BW_12K5, NULL));
	assert(rx.step == 8 && !rx.ready && !rx.tuned);
}

static uint8_t levels(unsigned bank)
{
	return QUAD_AB(bank & (1u << (HD2_PIN_ENC_A - 32u)), bank & (1u << (HD2_PIN_ENC_B - 32u)));
}

static void test_selector(void)
{
	quad_dec_t q;
	int32_t taken = 0;
	// Observed GPIOB masks, clockwise and back, two clicks each.
	const unsigned changes[] = { 0x20, 0x60, 0x40, 0, 0x40, 0x60, 0x20, 0 };
	quad_init(&q, 2, QUAD_REST_EQUAL, 0);
	for (unsigned dir = 0; dir < 2; dir++) {
		for (unsigned i = 0; i < 12; i++) {
			quad_sample(&q, levels(changes[dir * 4 + i % 4]));
			assert(quad_take(&q, &taken) == ((i & 1) ? (dir ? -1 : 1) : 0));
		}
	}
	assert(q.detents == 0 && q.transitions == 24 && q.illegal == 0);
	quad_sample(&q, levels(0x20));
	quad_sample(&q, 0);
	assert(quad_take(&q, &taken) == 0);
}

// Measured PTB5/6 transitions on this HD2, in 84 MHz timer cycles.
// Simulate every 50 us tick phase across a millisecond and all ten
// alignments of the normal UI consumer, including unrelated pin activity.
static void replay_selector(void)
{
	static const uint32_t at[] = {
		0x6c7037cf,0x6c7f57b3,0x70fa2e59,0x710220bd,0x7640d90c,0x764fb750,
		0x7b6363f3,0x7b7a7637,0x80da73a0,0x80e3ae24,0x85afccde,0x85bc1ae2,
		0x9c620ef8,0x9c6b07dc,0xa0bd9d02,0xa0c8e486,0xa59dfcac,0xa5ade170,
		0xab0c9151,0xab1713f5,0xb0a0d776,0xb0a7401a,0xb7b6c15b,0xb7bf789f
	};
	const unsigned bits[] = {0x20,0x60,0x40,0,0x40,0x60,0x20,0};
	for (unsigned phase = 0; phase < 840000; phase += 4200) {
		quad_dec_t q;
		quad_init(&q, 2, QUAD_REST_EQUAL, 0);
		unsigned edge = 0, count = 0, bank = 0;
		int32_t taken = 0;
		uint32_t t = at[0] - 840000 + phase;
		for (unsigned tick = 0; t < at[23] + 1680000; t += 84000, tick++) {
			while (edge < 24 && t >= at[edge]) {
				bank = bits[(edge >= 12 ? 4 : 0) + edge % 4];
				edge++;
			}
			quad_sample(&q, levels(bank | ((tick & 1) ? 0x20010 : 0x400)));
			if (tick % 10 == 0) {
				int d = quad_take(&q, &taken);
				if (d) {
					assert(d == (count < 6 ? 1 : -1));
					count++;
				}
			}
		}
		assert(count == 12 && taken == 0 && q.transitions == 24 && !q.illegal);
	}
}

int main(void)
{
	test_receiver();
	test_selector();
	replay_selector();
	puts("HD2 receiver and selector passed");
	return 0;
}
