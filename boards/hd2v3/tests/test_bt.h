// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The Bluetooth module (spec 7.22, full/bt_full.c) on the model of the radio. Included by test_full.c, whose pin model also
// checks each write: one output at a time, no sound to the module while keyed or during its key, the headset's
// microphone only where a test allows it, never with an output open or a packet, 0x30 driven only with it and only low.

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

static void bt_plug(bool in)
{
	plug_due = 0;
	level[HD2_ACCESSORY_DETECT] = !in;
	settle();
}

static void bt_mic_down(void)
{
	assert(!level[HD2_BT_MIC] && output[HD2_BT_MIC] && !output[HD2_ACCESSORY_DETECT]);
}

// The core's own calls and data (test_calls.h) with a headset: each voice burst with its microphone, no data burst
static volatile unsigned bt_case;	// for a debugger
static bool in_calls;
static unsigned bt_voices, bt_data;
static void bt_queued(uint8_t kind)
{
	if (!in_calls)
		return;
	if (kind == DMR_BURST_VOICE || kind == DMR_BURST_VOICE_LC_HEADER) {
		assert(level[HD2_BT_MIC] && output[HD2_ACCESSORY_DETECT]);
		bt_voices++;
	} else if (kind != DMR_BURST_TERMINATOR_LC && kind != DMR_BURST_CSBK) {
		bt_mic_down();
		bt_data++;
	}
}

static void bt_calls(bool begin)
{
	next_poll = now_us;
	if (begin) {
		bt_on_and_connect();
		board.bt_audio->mic(HAL_BT_MIC_LINE);
		run(21);
	} else {
		assert(bt_voices > 50 && bt_data > 20);
		board.bt_audio->mic(HAL_BT_MIC_RADIO);
		board.bt_audio->enable(false);
		bt_link(false);
		run(121);
		bt_all_off();
		bt_mic_down();
	}
	in_calls = bt_mic_ok = begin;
}

static void bt_key_fm(bool line)
{
	board.radio->audio(true);
	assert(fm_heard() && level[HD2_BT_SPEAKER]);	// a call is playing as PTT goes down
	ready();
	board.radio->audio(true);
	bt_mic_down();
	ptt(true);
	bt_mic_at_open = false;
	assert(key(146520000) && in_air() && level[HD2_BT_MIC] && bt_mic_at_open && !level[HD2_BT_SPEAKER]);
	assert(output[HD2_ACCESSORY_DETECT] == line && !(line && level[HD2_ACCESSORY_DETECT]));
	run(300);
	assert(in_air() && level[HD2_BT_MIC] && output[HD2_ACCESSORY_DETECT] == line);
}

static void bt_mic_set(unsigned mode) { board.bt_audio->mic((hal_bt_mic_t)mode); }

// Every end of a transmission that has the headset's microphone, and every one that may not have it
static void test_bt_mic(void)
{
	const hal_radio_t *r = board.radio;
	const subtone_t none = {TONE_NONE, 0};
	static uint16_t fm[2][128];
	assert(r->rx(146520000, RADIO_BW_25K, &none));
	memcpy(fm, rf, sizeof fm);
	bt_on_and_connect();

	// Not set: the radio's own, with a headset too
	ready();
	ptt(true);
	assert(key(146520000) && in_air());
	run(100);
	bt_mic_down();
	r->tx_off();
	sync_pins();

	bt_mic_ok = true;
	for (unsigned mode = HAL_BT_MIC_HEADSET; mode <= HAL_BT_MIC_LINE; ++mode)
		for (unsigned plugged = 0; plugged < 2; ++plugged) {
			bool line = mode == HAL_BT_MIC_LINE;
			enum { RELEASE, CORE, LIMIT, SAFE, CHIP, DROP, CHANGE, RADIO, OFF, SEARCH, ENDS };
			for (unsigned end = 0; end < ENDS; ++end) {
				bt_case = mode * 100 + plugged * 10 + end;
				bt_plug(plugged);
				bt_mic_set(mode);
				bt_key_fm(line);
				bool goes_on = false;
				switch (end) {
				case RELEASE:	// seen by the board first
					ptt(false);
					run(21);
					break;
				case CORE:
					r->tx_off();
					break;
				case LIMIT:
					cut_now();
					bt_mic_down();
					r->tx_off();
					break;
				case SAFE:
					board_rf_safe();
					sync_pins();
					bt_mic_down();
					r->tx_off();
					break;
				case CHIP:
					rf_deaf = true;
					run(260);
					rf_deaf = false;
					bt_mic_down();
					break;
				case DROP:	// comes back too, and waits for the next press
					bt_link(false);
					run(121);
					bt_mic_down();
					bt_link(true);
					run(200);
					assert(bt_state() == HAL_BT_CONNECTED);
					goes_on = true;
					break;
				case CHANGE:
					bt_mic_set(mode == HAL_BT_MIC_LINE ? HAL_BT_MIC_HEADSET : HAL_BT_MIC_LINE);
					run(11);
					goes_on = true;
					break;
				case RADIO:
					bt_mic_set(HAL_BT_MIC_RADIO);
					run(11);
					goes_on = true;
					break;
				case OFF:
					board.bt_audio->enable(false);
					run(11);
					bt_all_off();
					goes_on = true;
					break;
				case SEARCH:
					assert(board.bt_audio->pair());
					run(11);
					assert(level[HD2_BT_KEY]);
					goes_on = true;
					break;
				}
				sync_pins();
				bt_mic_down();
				assert(in_air() == goes_on);
				if (goes_on) {
					assert(level[HD2_FM_AUDIO] && !amp_heard());	// the radio's own from here
					run(100);
					bt_mic_down();
					assert(in_air());
					// Without the headset the sound after it goes where the pin really points
					board.bt_audio->enable(false);
					run(11);
					r->tx_off();
					sync_pins();
				}
				if (end == CHIP) {
					radio_status_t st;
					now_us += 5000000;
					r->status(&st);
					memcpy(fm, rf, sizeof fm);	// started again: a register nobody writes is at its reset value
				}
				r->audio(true);
				assert(fm_heard());
				if (goes_on)
					assert(!level[plugged ? HD2_ACCESSORY_AMP : HD2_SPEAKER_AMP]);
				run(100);
				assert(fm_heard() && level[HD2_ACCESSORY_DETECT] == !plugged);
				bt_mic_down();
				r->audio(false);
				expect_rest(fm);
				if (goes_on)
					bt_on_and_connect();
			}
			// The headset gone just before the end: the reading of the driven line isn't taken for an accessory
			bt_mic_set(mode);
			bt_key_fm(line);
			bt_link(false);
			while (level[HD2_BT_MIC])
				run(1);
			r->tx_off();
			sync_pins();
			r->audio(true);
			assert(fm_heard() && !level[plugged ? HD2_ACCESSORY_AMP : HD2_SPEAKER_AMP]);
			run(100);
			assert(!level[plugged ? HD2_ACCESSORY_AMP : HD2_SPEAKER_AMP]);
			r->audio(false);
			bt_link(true);
			run(121);

			// Refused: not for a moment. bt_mic_ok off makes any rise fail
			bt_mic_ok = false;
			ready();
			refused(162475000, "band");
			ready();
			adc_raw = 700;
			refused(146520000, "battery");
			adc_raw = 825;
			bt_mic_down();
			// Without a headset
			bt_link(false);
			run(121);
			ready();
			ptt(true);
			assert(key(146520000));
			run(50);
			bt_mic_down();
			r->tx_off();
			sync_pins();
			bt_link(true);
			run(121);
#if HD2_APRS_TX
			ready();
			packet_make(10);
			assert(packet_key(144390000));
			run(25);
			assert(packet_send());
			run(50);
			bt_mic_down();
			run(packet_bits * 5 / 6 + 200);
			packet_end(true, fm);
#endif
			bt_mic_ok = true;
			// The RF chip fails in the key-up itself
			ready();
			ptt(true);
			rf_deaf = true;
			assert(!key(146520000));
			rf_deaf = false;
			bt_mic_down();
			radio_status_t st;
			now_us += 5000000;
			r->status(&st);
			memcpy(fm, rf, sizeof fm);
			ptt(false);
			// Cut in the ramp
			ready();
			ptt(true);
			delays = 0;
			act_at = 30;
			act = cut_now;
			assert(!key(146520000));
			act = NULL;
			bt_mic_down();
			r->tx_off();
			sync_pins();
			assert(r->rx(146520000, RADIO_BW_25K, &none));
		}
	bt_plug(false);

	// The level on Diagnostics: 0x3A while its line is drawn, nothing received plays and nobody transmits. 0x30 stays an input
	static const uint8_t pages[] = {3, 0};
	int16_t *pcm = (int16_t *)(uintptr_t)0x18000000;
	for (unsigned i = 0; i < sizeof pages; ++i) {
		for (unsigned k = 0; k < C7_PCM_SAMPLES; ++k)
			pcm[k] = pages[i] ? k & 1 ? 8000 : -8000 : 0;
		for (unsigned k = 0; k < 10; ++k) {
			diag_has("mic ");
			run(100);
		}
		assert(level[HD2_BT_MIC] && !output[HD2_ACCESSORY_DETECT] && !in_air() && !amp_heard());
		diag_has(pages[i] ? " pk 8000 3A=1 30=1" : "mic 0 pk 0 3A=1 30=1");
	}
	r->audio(true);
	run(21);
	bt_mic_down();			// a call comes in
	assert(fm_heard() && level[HD2_BT_SPEAKER]);
	r->audio(false);
	run(21);
	assert(level[HD2_BT_MIC]);
	bt_mic_set(HAL_BT_MIC_RADIO);
	run(21);
	bt_mic_down();
	diag_has(" 3A=0 30=1");
	bt_mic_set(HAL_BT_MIC_HEADSET);
	run(21);
	assert(level[HD2_BT_MIC]);
	run(800);			// the page was left
	bt_mic_down();
	run(1000);
	assert(!stream_on);		// and the codec's input isn't read any more
	bt_mic_set(HAL_BT_MIC_RADIO);
	diag_has("mic ");		// then a page open as a packet and a press come
	run(21);
	bt_mic_down();
	bt_mic_set(HAL_BT_MIC_HEADSET);
	ready();
	diag_has("mic ");
	run(21);
	assert(level[HD2_BT_MIC]);
#if HD2_APRS_TX
	packet_make(10);
	assert(packet_key(144390000));
	bt_mic_down();
	diag_has("mic - 3A=0");
	run(25);
	bt_mic_down();
	assert(packet_send());
	run(packet_bits * 5 / 6 + 200);
	packet_end(true, fm);
	ready();
	diag_has("mic ");
	run(21);
#endif
	ptt(true);
	assert(key(146520000) && level[HD2_BT_MIC]);
	r->tx_off();
	sync_pins();
	bt_mic_down();
	ready();
	run(1000);

	// DMR: voice has it over all its bursts and pauses, the user's data hasn't. A lost RF task and the limit end it
	const hal_dmr_modem_t *m = board.dmr;
	dmr_config_t cfg = {.own_id = 1234567, .cc = 1, .repeater = false};
	r->set_mode(RADIO_MODE_DMR);
	call_rx = 440000000;
	assert(r->rx(call_rx, RADIO_BW_12K5, &none));
	memcpy(dmr_regs, rf, sizeof rf);
	modem_words(dmr_modem_words);
	write_takes = 430;
	assert(m->start(&cfg, on_call_event, &tx_done));
	bt_mic_set(HAL_BT_MIC_LINE);
	for (unsigned i = 0; i < 4; ++i) {
		dmr_ready();
		ptt(true);
		assert(call_start(446000000) && level[HD2_BT_MIC]);
		for (unsigned k = 0; k < 300; ++k) {
			pass(1);
			assert(level[HD2_BT_MIC] && output[HD2_ACCESSORY_DETECT]);
		}
		assert(bursts_seen >= 4);
		if (i == 1) {
			cut_dmr();
			bt_mic_down();
		} else if (i == 2) {
			while (!in_air())
				pass(1);
			lose_task();
			pass(60);
			bt_mic_down();
			rf_lost = false;
		} else if (i == 3) {
			bt_link(false);
			pass(130);
			bt_mic_down();
			unsigned was = bursts_seen;
			pass(200);
			assert(hd2_tx_live() && bursts_seen > was);
			bt_link(true);
		}
		feed = false;
		ptt(false);
		m->tx_abort();
		pass(200);
		call_end();
		bt_mic_down();
	}
	pass(200);
	bt_mic_ok = false;
	dmr_ready();
	assert(hd2_tx_start_dmr(446000000, 0, 1234567, true));	// no PTT: a text
	bt_mic_down();
	hd2_tx_stop();
	sync_pins();
	write_takes = 0;
	m->stop();
	r->set_mode(RADIO_MODE_FM);
	assert(r->rx(146520000, RADIO_BW_25K, &none));
	expect_rest(fm);

	bt_mic_set(HAL_BT_MIC_RADIO);
	board.bt_audio->enable(false);
	bt_link(false);
	run(121);
	bt_all_off();

	// The radio switched off on the air, for good. In a copy of the test
	fflush(NULL);
	pid_t copy = fork();
	assert(copy >= 0);
	if (!copy) {
		bt_on_and_connect();
		bt_mic_ok = true;
		bt_mic_set(HAL_BT_MIC_LINE);
		bt_key_fm(true);
		board.power->latch(false);
		sync_pins();
		bt_all_off();
		bt_mic_down();
		assert(!in_air());
		run(200);
		bt_all_off();
		bt_mic_down();
		_exit(0);
	}
	int left = 1;
	assert(waitpid(copy, &left, 0) == copy && !left);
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
	diag_has("bt conn pin1 out1 key");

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
