// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead

// Execute the HD2 transmit driver with a fake bus and non-electrical controls.
// The small sentinel values below test parameter flow only. They are not PA data.
#include "fm_tx.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint16_t regs[128];
static unsigned count, fail_at, drop_at, pll_reads, corrupt;
static bool down, power, mic, drive, reject;
static hd2_fm_tx_t tx;
static hd2_receiver_t rx;
static const hd2_fm_cal_t fixture = {462637500, 1, 1, 1, 1, 1, 1};
static bool held(void) { return down && power; }
static void cut(void) { drive = mic = false; }
static void modulate(const hd2_fm_cal_t *cal) { assert(cal == &fixture && !drive); mic = true; }
static void idle(void) { assert(!drive && !mic); }
static bool enable(uint16_t level)
{
	assert(held() && tx.armed && !tx.stopped && mic && !drive);
	assert(regs[0x30] == 0x40c6 && regs[0x0d] == 0x8289 && level == fixture.apc);
	drive = !reject;
	return drive;
}
static const hd2_fm_hw_t hw = {held, cut, modulate, idle, enable};
static bool transfer(void)
{
	if (++count == drop_at) {
		down = false;
		hd2_fm_tick(&tx, &hw);
	}
	return count != fail_at;
}
static bool put(void *ctx, uint8_t reg, uint16_t word)
{
	(void)ctx;
	if (!transfer()) return false;
	if (!hd2_receive_word(reg, word)) {
		assert(!drive && tx.armed && (word == 0x4046 || word == 0x40c6));
		if (!held() || tx.stopped) {
			tx.blocked = true;
			return false;
		}
	}
	regs[reg] = word;
	return true;
}
static bool get(void *ctx, uint8_t reg, uint16_t *word)
{
	(void)ctx;
	if (!transfer()) return false;
	*word = regs[reg];
	if (reg == 0x0d) {
		pll_reads++;
		if (corrupt == reg && !(pll_reads & 1u)) *word &= 0x7fffu;
	} else if (corrupt == reg && pll_reads >= 2) {
		*word ^= 1u;
	}
	return true;
}
static void wait_ms(uint32_t ms)
{
	while (ms--) hd2_fm_tick(&tx, &hw);
}
static const at1846s_bus_t bus = {.read=get, .write=put, .delay_ms=wait_ms};
static void setup(void)
{
	memset(regs,0,sizeof regs);
	regs[0x0d] = 0x8289;
	rx = (hd2_receiver_t){.ready=true,.tuned=true,.control_valid=true,.control=0x48a6,.hz=fixture.hz};
	at1846s_attach(&rx.chip,&bus);
	tx = (hd2_fm_tx_t){0};
	down = power = true;
	mic = drive = reject = false;
	count = fail_at = drop_at = 0;
	pll_reads = corrupt = 0;
}
static bool press(void)
{
	return hd2_fm_begin(&tx,&rx,&hw,&fixture,fixture.hz,RADIO_BW_12K5,0,NULL);
}
int main(void)
{
	setup();
	hd2_fm_cal_t empty = {0};
	assert(!hd2_fm_take(&tx));
	assert(!hd2_fm_select(&tx, 1, &empty, true));
	assert(!hd2_fm_select(&tx, 2, &fixture, true));
	assert(!hd2_fm_select(&tx, 1, &fixture, false));
	assert(!hd2_fm_take(&tx));
	assert(hd2_fm_select(&tx, 1, &fixture, true));
	wait_ms(30000);
	assert(!hd2_fm_take(&tx));
	assert(hd2_fm_select(&tx, 1, &fixture, true));
	assert(hd2_fm_select(&tx, 0, &fixture, false));
	assert(!hd2_fm_take(&tx));
	assert(hd2_fm_select(&tx, 1, &fixture, true));
	wait_ms(29999);
	assert(hd2_fm_take(&tx) && !hd2_fm_take(&tx));
	assert(!count && !drive && !mic);
	tx.fault=true;
	assert(!hd2_fm_select(&tx, 1, &fixture, true));
	setup();
	assert(!hd2_fm_begin(&tx,&rx,&hw,&empty,fixture.hz,RADIO_BW_12K5,0,NULL));
	// The public APRS Extra Low DAC count alone cannot define FM power.
	hd2_fm_cal_t partial = {.hz=fixture.hz, .apc=0x060};
	assert(!hd2_fm_begin(&tx,&rx,&hw,&partial,fixture.hz,RADIO_BW_12K5,0,NULL));
	partial.driver = 8;
	assert(!hd2_fm_begin(&tx,&rx,&hw,&partial,fixture.hz,RADIO_BW_12K5,0,NULL));
	assert(!drive && !mic && !count);
	assert(!hd2_fm_begin(&tx,&rx,&hw,&fixture,fixture.hz+1,RADIO_BW_12K5,0,NULL));
	assert(!hd2_fm_begin(&tx,&rx,&hw,&fixture,fixture.hz,RADIO_BW_25K,0,NULL));
	assert(!hd2_fm_begin(&tx,&rx,&hw,&fixture,fixture.hz,RADIO_BW_12K5,1,NULL));
	subtone_t tone = {TONE_CTCSS, 1000};
	assert(!hd2_fm_begin(&tx,&rx,&hw,&fixture,fixture.hz,RADIO_BW_12K5,0,&tone));
	down = false; assert(!press());
	down = true; rx.digital = true; assert(!press() && !count);
	setup();
	assert(press() && drive && mic && !press());
	assert(regs[0x29]==0x70 && regs[0x2a]==0xf2d8);
	unsigned startup = count;
	assert(pll_reads == 2);
	wait_ms(2993); assert(drive);
	wait_ms(1); assert(tx.stopped && !drive && !mic && !press());
	hd2_fm_end(&tx,&rx,&hw);
	assert(!tx.armed && !tx.fault && !rx.tuned && regs[0x30]==0x4006 && regs[0x59]==0x0b90);
	unsigned total = count;
	// Never apply power on intermittent lock or a control change during settling.
	const unsigned bad[] = {0x0d, 0x0a, 0x30};
	for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
		setup(); corrupt = bad[i];
		assert(!press() && !drive && !mic && !tx.armed && tx.fault);
	}
	for(unsigned i=1; i<=total; i++) {
		setup(); fail_at=i;
		if (press()) hd2_fm_end(&tx,&rx,&hw);
		assert(!tx.armed && !drive && !mic && tx.fault && !press());
	}
	for(unsigned i=1; i<=startup; i++) {
		setup(); drop_at=i;
		assert(!press() && !tx.armed && !drive && !mic);
		assert(!tx.fault && !rx.errors && tx.cancellations == 1 && !rx.tuned);
		// Re-establish the receiver as the radio task would, without resetting TX state.
		down = true;
		assert(!press());
		rx.tuned = rx.control_valid = true;
		rx.hz = fixture.hz;
		assert(press() && drive);
		hd2_fm_end(&tx,&rx,&hw);
		assert(!tx.fault && !drive);
	}
	// A real error, even simultaneous with release, must leave TX inhibited.
	setup(); drop_at=fail_at=1;
	assert(!press() && tx.fault && !drive && !tx.cancellations);
	setup(); drop_at=startup; fail_at=startup+1;
	assert(!press() && tx.fault && !drive && tx.cancellations == 1);
	for (unsigned i=0; i<7; i++) {
		setup(); assert(press());
		hd2_fm_poll(&tx,&rx,&hw);
		assert(drive && !tx.fault && tx.armed);
		if (i<3) fail_at=count+1+i;
		else if (i==3) regs[0x0d]=0;
		else if (i==4) regs[0x0d]=0xffff;
		else if (i==5) regs[0x0a]^=1;
		else regs[0x30]^=1;
		hd2_fm_poll(&tx,&rx,&hw);
		assert(!drive && !mic && !tx.armed && tx.fault && rx.errors && !press());
	}
	for (unsigned i=1; i<=3; i++) {
		setup(); assert(press()); drop_at=count+i;
		hd2_fm_poll(&tx,&rx,&hw);
		assert(!drive && !mic && !tx.armed && !tx.fault && !rx.errors);
	}
	for(unsigned i=0; i<2; i++) {
		setup(); regs[0x0d]=i?0xffff:0;
		assert(!press() && !drive && !mic);
		setup(); assert(press());
		if(i) down=false; else power=false;
		wait_ms(1); assert(!mic && !drive && tx.stopped);
		hd2_fm_end(&tx,&rx,&hw);
	}
	setup(); reject=true; assert(!press() && !drive && !mic);
	printf("HD2 FM driver passed %u bus faults, %u early releases, PLL, controls and timeout\n",total,startup);
	return 0;
}
