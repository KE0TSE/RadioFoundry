// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The Bluetooth module (spec 7.22, full/bt_full.c) on the model of the radio. Included by test_full.c, whose pin model also
// checks each write: one output at a time, no sound to the module while keyed or during its key, 0x3A never up.

static hal_bt_state_t bt_state(void) { return board.bt_audio->state(); }

static void bt_link(bool up)
{
	level[HD2_BT_STATUS] = up;
	settle();
}

static void bt_all_off(void)
{
	assert(output[HD2_BT_POWER] && output[HD2_BT_KEY] && output[HD2_BT_SPEAKER] && output[HD2_BT_MIC] && !output[HD2_BT_STATUS]);
	assert(!level[HD2_BT_POWER] && !level[HD2_BT_KEY] && !level[HD2_BT_SPEAKER] && !level[HD2_BT_MIC]);
}

// The board's part of a poll takes no time at all, whatever step the module is in
static void bt_no_wait(void)
{
	uint32_t was = now_us;
	uint8_t next = hd2_bt_poll();
	assert(now_us == was && next >= 1 && next <= 20);
}

// From the key's press to its release, in ms
static unsigned bt_pulse(void)
{
	unsigned ms = 0;
	assert(level[HD2_BT_KEY] && level[HD2_BT_POWER]);
	while (level[HD2_BT_KEY]) {
		run(1);
		bt_no_wait();
		assert(++ms < 600 && bt_state() == HAL_BT_WAITING);
	}
	return ms;
}

static unsigned bt_until(hal_bt_state_t want)
{
	unsigned ms = 0;
	while (bt_state() != want) {
		run(1);
		assert(++ms < 1100);
	}
	return ms;
}

// Before anything has set it: off, whatever the status pin does
static void test_bt_boot(void)
{
	bt_all_off();
	bt_link(true);
	run(1000);
	assert(bt_state() == HAL_BT_OFF && !board.bt_audio->pair() && !hd2_bt_headset());
	bt_all_off();
	bt_link(false);
	diag_has("bt off pin0 out0 key0 up0");
}

static void bt_on_and_connect(void)
{
	board.bt_audio->enable(true);
	bt_link(true);
	bt_until(HAL_BT_CONNECTED);
}

static void test_bt(bool codec)
{
	const hal_radio_t *r = board.radio;
	const subtone_t none = {TONE_NONE, 0};
	static uint16_t fm[2][128];
	radio_status_t st;
	assert(r->rx(146520000, RADIO_BW_25K, &none));
	memcpy(fm, rf, sizeof fm);
	next_poll = now_us;	// the calls before this ran on pass() for longer than half the counter
	ready();

	// On: supply and key in the next poll, 500 ms, then 400 ms without a look at the status, then five readings
	board.bt_audio->enable(true);
	bt_all_off();		// the UI task touched nothing
	assert(bt_state() == HAL_BT_WAITING);
	bt_link(true);
	run(21);
	unsigned ms = bt_pulse();
	assert(ms >= 479 && ms <= 502);
	ms = bt_until(HAL_BT_CONNECTED);
	assert(ms >= 400 + 60 && ms <= 400 + 121);

	// Short dropouts don't count, longer ones do
	for (unsigned i = 0; i < 20; ++i) {
		bt_link(false);
		run(58);
		bt_link(true);
		run(25);
		assert(bt_state() == HAL_BT_CONNECTED);
	}
	bt_link(false);
	ms = bt_until(HAL_BT_WAITING);
	assert(ms >= 60 && ms <= 121);

	// FM sound: the speaker, the headset when it connects, the speaker again when it drops, and back
	r->audio(true);
	assert(fm_heard() && !level[HD2_SPEAKER_AMP]);
	for (unsigned i = 0; i < 3; ++i) {
		bt_link(true);
		run(121);
		assert(fm_heard() && level[HD2_BT_SPEAKER] && level[HD2_SPEAKER_AMP] && level[HD2_ACCESSORY_AMP]);
		uint32_t w = rf_writes;
		level[HD2_ACCESSORY_DETECT] = false;	// a plug makes no difference meanwhile
		run(60);
		assert(fm_heard() && level[HD2_BT_SPEAKER] && rf_writes == w);
		level[HD2_ACCESSORY_DETECT] = i != 1;
		bt_link(false);
		run(121);
		assert(fm_heard() && !level[HD2_BT_SPEAKER] && !level[i != 1 ? HD2_SPEAKER_AMP : HD2_ACCESSORY_AMP]);
		level[HD2_ACCESSORY_DETECT] = true;
		run(21);
	}

	// The squelch closes and opens with a headset. A beep over FM goes there too
	bt_link(true);
	run(121);
	r->audio(false);
	assert(!amp_heard());
	fifo_clear();
	play(false);
	run(HD2_LEAD + 100);
	assert(codec_heard() && level[HD2_BT_SPEAKER] && fifo_peak() == 9000);
	bt_link(false);			// lost in the beep
	run(121);
	assert(codec_heard() && !level[HD2_SPEAKER_AMP]);
	play_end();
	run(21);
	assert(!amp_heard());
	bt_link(true);
	run(121);
	r->audio(true);
	assert(fm_heard() && level[HD2_BT_SPEAKER]);
	diag_has("bt conn pin1 out1 key1 up");

	// PTT with a headset: the usual FM transmission, nothing to the module, and its sound comes back
	r->audio(false);
	ready();
	ptt(true);
	assert(key(146520000) && in_air() && !level[HD2_BT_SPEAKER] && level[HD2_FM_AUDIO]);
	run(300);
	assert(in_air() && !level[HD2_BT_SPEAKER] && bt_state() == HAL_BT_CONNECTED && level[HD2_BT_POWER]);
	bt_link(false);			// and one that drops on the air
	run(121);
	assert(in_air() && bt_state() == HAL_BT_WAITING && !amp_heard());
	bt_link(true);
	run(121);
	r->tx_off();
	sync_pins();
	expect_rest(fm);
	r->audio(true);
	assert(fm_heard() && level[HD2_BT_SPEAKER]);

	// A search in a call: the speaker first, then the key, then the headset again. Asked twice, one pulse
	assert(board.bt_audio->pair());
	run(21);
	assert(level[HD2_BT_KEY] && fm_heard() && !level[HD2_SPEAKER_AMP]);
	assert(board.bt_audio->pair());
	ms = bt_pulse();
	assert(ms >= 479 && ms <= 502);
	run(100);
	assert(!level[HD2_BT_KEY]);
	bt_until(HAL_BT_CONNECTED);
	run(21);
	assert(fm_heard() && level[HD2_BT_SPEAKER]);

	// Key-up in the middle of a pulse: as fast as without one, and the pulse ends on time
	r->audio(false);
	ready();
	ptt(true);
	uint32_t from = now_us;
	assert(key(146520000));
	uint32_t plain = now_us - from;
	r->tx_off();
	sync_pins();
	ready();
	assert(board.bt_audio->pair());
	run(200);
	assert(level[HD2_BT_KEY]);
	ptt(true);
	from = now_us;
	assert(key(146520000) && now_us - from == plain && level[HD2_BT_KEY]);
	ms = bt_pulse();
	assert(in_air() && ms >= 270 && ms <= 325);
	r->tx_off();
	sync_pins();
	expect_rest(fm);
	ready();
	bt_until(HAL_BT_CONNECTED);

	// An RF fault: silent, but the module keeps its supply and the headset is used again after it
	r->audio(true);
	assert(level[HD2_BT_SPEAKER]);
	rf_deaf = true;
	r->status(&st);
	sync_pins();
	assert(!amp_heard() && level[HD2_BT_POWER] && bt_state() == HAL_BT_CONNECTED);
	rf_deaf = false;
	now_us += 5000000;
	r->status(&st);
	assert(hd2_rf_ok());
	r->audio(true);
	assert(fm_heard() && level[HD2_BT_SPEAKER]);

	// Off in a call: the speaker at once, no supply. Then nothing until it is on again
	board.bt_audio->enable(false);
	assert(bt_state() == HAL_BT_OFF && !board.bt_audio->pair());
	run(21);
	bt_all_off();
	assert(fm_heard() && !level[HD2_SPEAKER_AMP]);
	run(1000);
	bt_all_off();
	r->audio(false);

	// DMR: a call's voice, then our own call with a pulse in it
	const hal_dmr_modem_t *m = board.dmr;
	dmr_config_t cfg = {.own_id = 1234567, .cc = 1, .repeater = false};
	bt_on_and_connect();
	r->set_mode(RADIO_MODE_DMR);
	call_rx = 440000000;
	assert(r->rx(call_rx, RADIO_BW_12K5, &none));
	memcpy(dmr_regs, rf, sizeof rf);
	modem_words(dmr_modem_words);
	play(true);
	run(200);
	assert(codec_heard() == codec && level[HD2_BT_SPEAKER] == codec);
	bt_link(false);
	run(121);
	assert(codec_heard() == codec && !level[HD2_SPEAKER_AMP] == codec && !level[HD2_BT_SPEAKER]);
	bt_link(true);
	run(121);
	assert(level[HD2_BT_SPEAKER] == codec);
	play_end();
	run(21);
	assert(!amp_heard());
	write_takes = 430;
	assert(m->start(&cfg, on_call_event, &tx_done));
	dmr_ready();
	ptt(true);
	assert(call_start(446000000));
	pass(200);
	assert(bursts_seen && hd2_tx_live() && !level[HD2_BT_SPEAKER]);
	assert(board.bt_audio->pair());
	hd2_tx_diag_t t;
	pass(21);
	assert(level[HD2_BT_KEY]);
	unsigned was = bursts_seen;
	pass(480);
	pass(25);
	assert(!level[HD2_BT_KEY] && hd2_tx_live() && bursts_seen >= was + 8 && bursts_seen <= was + 9);	// one every 60 ms
	hd2_tx_diag(&t);
	assert(!t.late);
	feed = false;
	ptt(false);
	m->tx_abort();
	pass(200);
	call_end();
	write_takes = 0;
	m->stop();
	r->set_mode(RADIO_MODE_FM);
	assert(r->rx(146520000, RADIO_BW_25K, &none));
	expect_rest(fm);

#if HD2_APRS_TX
	// A packet
	run(1000);
	assert(bt_state() == HAL_BT_CONNECTED);
	r->audio(true);
	assert(level[HD2_BT_SPEAKER]);
	run(21);
	r->audio(false);
	ready();
	packet_make(10);
	assert(packet_key(144390000) && !level[HD2_BT_SPEAKER]);
	run(25);
	assert(packet_send());
	run(50);
	assert(in_air() && !amp_heard() && bt_state() == HAL_BT_CONNECTED);
	run(packet_bits * 5 / 6 + 200);
	packet_end(true, fm);
	r->audio(true);
	assert(fm_heard() && level[HD2_BT_SPEAKER]);
	r->audio(false);
#endif
	board.bt_audio->enable(false);
	bt_link(false);
	run(21);
	bt_all_off();
}

// The radio switched off with a headset in use, and in a pulse. If it stays on, the module starts again as at power-on
static void test_bt_off(void)
{
	bt_on_and_connect();
	assert(board.radio->rx(146520000, RADIO_BW_25K, NULL));
	board.radio->audio(true);
	assert(fm_heard() && level[HD2_BT_SPEAKER]);
	for (unsigned i = 0; i < 2; ++i) {
		if (i) {
			assert(board.bt_audio->pair());
			run(100);
			assert(level[HD2_BT_KEY]);
		}
		board.power->latch(false);
		sync_pins();
		bt_all_off();
		board.bt_audio->pair();
		run(i ? 60 : 300);
		bt_all_off();
		board.radio->audio(false);
		run(21);
		board.power->latch(true);
		run(21);
		assert(level[HD2_BT_POWER]);
		bt_pulse();
		bt_until(HAL_BT_CONNECTED);
		assert(board.radio->rx(146520000, RADIO_BW_25K, NULL));
		board.radio->audio(true);
		assert(fm_heard() && level[HD2_BT_SPEAKER]);
	}
	board.power->latch(false);
	sync_pins();
	bt_all_off();
	safe();
}
