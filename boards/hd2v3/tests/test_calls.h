// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// Text messages, private calls, call alerts and radio checks from end to end (spec 7.21): the core's own data service and call
// stack on this board's gate, transmitter, modem driver and RF chip model. The peer's bursts come in at the modem's registers.
// What radio_sm.c does between them (data_send, dmr_follow, data_tick) is written out below. Included by test_full.c.
#include "dmr/call/dmr_call.h"
#include "dmr/dmrDataService.h"
#include "dmr/dmr_data_api.h"
#include "dmr/dmrAirQueue.h"
#include "dmr/zone_share_api.h"

enum { ME = 1234567, PEER = 7654321, OTHER = 5555555, TG = 91, FM_CHANNEL = 146520000 };

static hal_dmr_modem_t spy;		// the board's modem, watched
static struct {
	uint8_t kind, p[12];
	uint32_t at;
} went[400];
static unsigned went_n;
static bool kept_going;			// the board's end by dmr_tx_end, not a full tune
static uint32_t blind_us, end_at;	// from the last burst's end to the receiver's return
static bool keyed;
static dmr_call_config_t conf;
static unsigned heard_frames, heard_begin;

#if CONFIG_BT_AUDIO
static bool in_calls;
#endif
static bool permits;			// start_tones runs
static bool spy_queue(const dmr_tx_burst_t *b)
{
	if (!hd2_dmr.tx_queue(b))
		return false;
	assert(!permits || !amp_heard());
	bt_queued(b->kind);
	assert(went_n < sizeof went / sizeof went[0]);
	went[went_n].kind = b->kind;
	went[went_n].at = hal_millis();
	memcpy(went[went_n++].p, b->payload, 12);
	return true;
}

// The start tone in the hold before a call (CAP_BEEP_NOT_ON_AIR), as beep.c plays it: blocks of silence, 80 ms of tone
static uint8_t permit_seen;
static unsigned permit_plays, permit_heard;	// tones begun, and passes with an output open
static uint32_t permit_from, permit_open;	// play, and the output's opening after it
static bool permit_playing;
static bool permit_busy(void) { return permit_playing || board.audio->spk_pending(); }
static void permit_stop(void)
{
	if (permit_playing)
		play_end();
	permit_playing = false;
}

static void permit_turn(void)
{
	if (dmr_call_view()->permit_seq != permit_seen) {
		permit_seen = dmr_call_view()->permit_seq;
		permit_stop();
		play(false);
		permit_playing = true;
		permit_from = now_us;
		permit_open = 0;
		++permit_plays;
	} else if (permit_playing && now_us - permit_from >= (board.audio->speaker_lead_ms + 80u) * 1000u) {
		permit_stop();
	}
}

static void permit_pass(void)		// every 50 us
{
	static unsigned half;
	if (fifo_due && (int32_t)(now_us - fifo_due) >= 0)
		fifo_isr();
	if (stream_on && ++half >= 200) {
		half = 0;
		mic_isr();
	}
	assert(!amp_heard() || (!in_air() && !level[HD2_BT_MIC]));
	if (amp_heard() && hd2_tx_live()) {
		assert(dmr_call_view()->phase == DMR_CALL_PHASE_TX_PERMIT && (codec_heard() || !permit_playing));
		++permit_heard;
		if (permit_playing && !permit_open)
			permit_open = now_us;
	}
}

static uint32_t id_at(const uint8_t *p) { return (uint32_t)p[0] << 16 | p[1] << 8 | p[2]; }

static unsigned count_of(uint8_t kind)
{
	unsigned n = 0;
	for (unsigned i = 0; i < went_n; ++i)
		n += went[i].kind == kind;
	return n;
}

static const uint8_t *last_of(uint8_t kind)
{
	for (unsigned i = went_n; i--;)
		if (went[i].kind == kind)
			return went[i].p;
	return NULL;
}

// --- radio_sm.c's part ------------------------------------------------------------------------------------------------

static const dmrBurst_t *list;
static int list_n, list_at;
static bool list_next(dmr_tx_burst_t *out, void *ctx)
{
	(void)ctx;
	if (!list || list_at >= list_n)
		return false;
	const dmrBurst_t *d = &list[list_at++];
	*out = (dmr_tx_burst_t){.kind = d->dataType, .host_crc = (d->flags & DMR_BURST_FLAG_MCU_CRC) != 0,
				.sync_override = DMR_SYNC_NONE, .len = d->length};
	memcpy(out->payload, d->payload, d->length);
	return true;
}
static void list_done(uint8_t err, void *ctx)
{
	(void)ctx;
	list = NULL;
	dmrDataServiceTxDone(err);
}

static bool carrier(void)
{
	if (!keyed) {
		next_slot = next_slot ? next_slot : now_us + 30000;
		rftx_at = rfrx_at = 0;
		on_call = true;
		keyed = board.radio->tx(call_hz, RADIO_BW_12K5, call_level, NULL);
		sync_pins();
		on_call = keyed;
	}
	return keyed;
}

static bool list_start(const dmrBurst_t *b, int n, void *ctx)
{
	(void)ctx;
	if (key_down[KEY_PTT] || !carrier())
		return false;
	list = b;
	list_n = n;
	list_at = 0;
	const dmr_data_source_t src = {.next = list_next, .done = list_done, .count = (uint8_t)n};
	return dmr_call_data_tx(&src);
}
static bool list_clear(uint32_t ms, void *ctx) { (void)ctx; return dmr_call_channel_clear(ms); }

static void on_data(const dmr_burst_t *b, uint32_t ms, void *ctx)
{
	(void)ctx;
	dmrBurst_t d = {.dataType = b->kind, .length = b->len, .flags = b->crc_ok ? 0 : DMR_BURST_FLAG_RX_CRC_ERROR};
	memcpy(d.payload, b->payload, b->len);
	dmrDataServiceRxBurst(&d, ms);
}

static void follow(void)
{
	uint8_t p = dmr_call_view()->phase;
	bool tx = p == DMR_CALL_PHASE_TX_ACCESS || p == DMR_CALL_PHASE_TX_WAKEUP || p == DMR_CALL_PHASE_TX_VOICE ||
		  p == DMR_CALL_PHASE_TX_ENDING || p == DMR_CALL_PHASE_TX_DATA || p == DMR_CALL_PHASE_TX_PERMIT;
	if (!keyed || tx)
		return;
	keyed = false;
	end_at = now_us;
	kept_going = board.radio->dmr_tx_end();
	if (!kept_going)
		board.radio->tx_off();
	blind_us = now_us - end_at;
	sync_pins();
	on_call = false;
	safe();
}

static uint32_t talk_group;
static void core_turn(void)
{
	static unsigned turn;
	uint32_t ms = hal_millis();
	dmr_call_poll(ms);
	follow();
	if (++turn % 3 == 0) {	// RADIO_POLL_MS
		dmrDataChannel_t c = {.ownId = conf.own_id, .talkGroup = talk_group, .rmo = conf.rmo, .canTransmit = true,
					    .channelKey = 1};
#if CONFIG_MM_MESH
		if (talk_group == MM_GROUP) {
			c.meshHz = call_hz;
			c.meshRole = 3;
			strcpy(c.meshCall, "K0ABC");
		}
#endif
		dmrDataServiceTick(ms, &c);
		airqTick(conf.own_id, ms);
		zone_share_tick(ms);
	}
}

// --- The air ----------------------------------------------------------------------------------------------------------

static dmrBurst_t air[64];		// what the peer sends, one a frame
static unsigned air_n, air_at, air_lost;
static uint32_t rpt_until, rpt_hold;	// the repeater's outbound is up, and how long it stays after a wake-up
static bool rpt_dead;
static uint8_t tc;

// The microphone's gain and deviation (0x41, 0x59) are for transmitting only: they may stay while a repeater is waited for
static bool can_hear(void)
{
	for (unsigned i = 0; i < 128; ++i)
		if (i != 0x41 && i != 0x59 && rf[0][i] != dmr_regs[0][i])
			return false;
	return !in_air() && level[HD2_RX_EN] && rf[0][0x30] == 0x6026 && rf[0][0x40] == 0x31;
}

static void burst_in(const dmrBurst_t *b, uint8_t voice, const uint8_t *amb, bool bs)
{
	uint32_t rti = 1u << 4 | (bs ? 1u << 2 : 0) | (uint32_t)tc << 22 | (uint32_t)tc << 19;
	if (voice) {
		rti |= (uint32_t)voice << 12 | (voice == 1 ? 1u : 0u);
		for (unsigned i = 0; i < 27; ++i)
			hd2_modem.buf[C7_VOICE_RAM + i] = amb[i];
	} else {
		rti |= (uint32_t)b->dataType << 8 | 2u;
		for (unsigned i = 0; i < b->length; ++i)
			hd2_modem.buf[C7_RX_RAM + i] = b->payload[i];
	}
	MODEM(C7_RX_TYPE_INFO) = rti;
	MODEM(C7_SYS_INTERP_LIST) = 1u << 3;
	list_clears = true;
	modem_isr[0]();
	list_clears = false;
	MODEM(C7_SYS_INTERP_LIST) = 0;
}

// Late in every slot. The peer's bursts are on slot 1, tc 0
static void air_slot(void)
{
	static const uint8_t silence[27];
	bool up = conf.rmo && (int32_t)(rpt_until - now_us) > 0;
	tc ^= 1;
	if (conf.rmo && went_n && !rpt_dead && went[went_n - 1].kind == DMR_BURST_CSBK && (went[went_n - 1].p[0] & 0x3f) == 0x38 &&
	    hal_millis() - went[went_n - 1].at < 600 && !in_air())
		rpt_until = now_us + rpt_hold;
	const dmrBurst_t *b = tc == 0 && air_at < air_n ? &air[air_at] : NULL;
	bool ours = b != NULL;
	static const dmrBurst_t idle = {.dataType = DMR_BURST_IDLE, .length = 12};
	if (b)
		++air_at;
	else if (up)
		b = &idle;
	if (!b)
		return;
	if (!can_hear()) {
		air_lost += ours;
		return;
	}
	if (b->dataType >= 0x81)
		burst_in(NULL, b->dataType & 7, silence, conf.rmo);
	else
		burst_in(b, 0, NULL, conf.rmo);
}

static void go(unsigned ms)
{
	static uint32_t turn, late;
	for (uint32_t end = now_us + ms * 1000; (int32_t)(end - now_us) > 0;) {
		now_us += 50;
		uint32_t was = next_slot;
		on_delay_us(0);
		if (next_slot != was)
			late = next_slot - 5000;
		if (late && (int32_t)(now_us - late) >= 0) {
			late = 0;
			air_slot();
		}
		rf_task_run();
		sync_pins();
		if (now_us - turn >= 10000) {
			turn = now_us;
			dmr_task_once();
			task_now = NULL;
			core_turn();
			if (permits)
				permit_turn();
			board.radio->rx_watch();
			sync_pins();
		}
		if (permits)
			permit_pass();
		assert(!in_air() || (hd2_tx_live() && now_us - pa_from < 36100));
		assert(in_air() || DAC_DATA_B == 0);
	}
}

// A long time in which nothing happens, in coarse steps: the slots stop as they do without a signal
static void idle_for(unsigned minutes)
{
	next_slot = 0;
	for (unsigned i = 0; i < minutes * 6000u; ++i) {
		now_us += 10000;
		if (tasks[0].woken)
			dmr_task_once();
		task_now = NULL;
		core_turn();
		board.radio->rx_watch();
		if (i % 100 == 0) {
			radio_status_t st;
			board.radio->status(&st);
		}
		assert(!in_air() && !hd2_tx_live());
	}
	next_slot = now_us + 30000;
}

static void peer_sends(int n)
{
	assert(n > 0 && n <= 64);
	air_n = (unsigned)n;
	air_at = air_lost = 0;
}

static void wait_quiet(void)
{
	for (unsigned i = 0; i < 1200 && (keyed || air_at < air_n || real_data_busy()); ++i)
		go(10);
	assert(!keyed && !real_data_busy());
	assert(!memcmp(rf, dmr_regs, sizeof rf));	// received with exactly the words of a tune
}

static void forget(void) { went_n = 0; }

static dmrDataStats_t stats_now(void)
{
	dmrDataStats_t s;
	dmrDataServiceGetStats(&s);
	return s;
}

// The peer acknowledges our confirmed packet `after` ms after our last burst
static void peer_acks(unsigned after, uint32_t from)
{
	const uint8_t *h = last_of(DMR_BURST_DATA_HEADER);
	assert(h && (h[0] & 15) == DMR_DPF_CONFIRMED && id_at(h + 2) == PEER && id_at(h + 5) == ME);
	go(after);
	peer_sends(dmrDataBuildResponseAck(h[1] >> 4, ME, from, (uint8_t)(h[9] >> 4 & 7), air));
}

static const uint8_t *answer_header(void)
{
	const uint8_t *h = last_of(DMR_BURST_DATA_HEADER);
	return h && (h[0] & 15) == DMR_DPF_RESPONSE && id_at(h + 2) == PEER && id_at(h + 5) == ME ? h : NULL;
}

static uint8_t text_ns;
static int peer_text(const char *text, uint32_t to)
{
	uint8_t l4[DMR_ETSI_TEXT_UDP_MAX], sap;
	const uint8_t *pdu;
	int n = dmrDataIPTextUDP(text, l4);
	n = dmrDataEncodeIP(false, to, PEER, dmrDataIdAddress(false, to), dmrDataIdAddress(false, PEER), 0, 17, l4, n, false, 1, &pdu, &sap);
	return dmrDataBuildConfirmed(sap, to, PEER, pdu, n, DMR_TYPE_RATE_1_2, text_ns++ & 7, true, UINT64_MAX, 4, air, 64);
}

static void send_text(uint32_t to, bool group)
{
	forget();
	assert(sms_send(to, group, "made-up words", true, DMR_SMS_FORMAT_DEFAULT));
	for (unsigned i = 0; i < 300 && !keyed; ++i)
		go(10);
	assert(keyed);
	for (unsigned i = 0; i < 1500 && keyed; ++i)
		go(10);
	assert(!keyed);
}

static void channel(bool rmo)
{
	conf.rmo = rmo;
	call_hz = rmo ? 445000000 : 440000000;
	dmr_call_configure(&conf);
	air_n = air_at = 0;
	rpt_until = now_us;
	next_slot = now_us + 30000;
	go(4000);
}

static void texts(bool rmo)
{
	channel(rmo);
	dmrDataStats_t was = stats_now();
	hd2_tx_diag_t t;

	// Ours goes as confirmed data. The answer comes two frames after the last burst, and is heard
	send_text(PEER, false);
	assert(count_of(DMR_BURST_DATA_HEADER) == 1 && kept_going && blind_us < 8000);
	if (rmo)
		assert((went[0].p[0] & 0x3f) == 0x38 && went[0].kind == DMR_BURST_CSBK);	// the repeater was woken
	peer_acks(30, PEER);
	go(300);
	assert(!air_lost && sms_send_state() == DMR_REQ_OK && stats_now().smsFailed == was.smsFailed);
	hd2_tx_diag(&t);
	assert(!strcmp(t.result, "sent") && t.late == 0);

	// No answer: sent again, and an answer to the second try is as good. One from another radio isn't one
	send_text(PEER, false);
	peer_acks(30, OTHER);
	go(500);
	assert(sms_send_state() == DMR_REQ_SENDING);
	for (unsigned i = 0; i < 1000 && count_of(DMR_BURST_DATA_HEADER) < 2; ++i)
		go(10);
	assert(count_of(DMR_BURST_DATA_HEADER) == 2);
	while (keyed)
		go(10);
	peer_acks(60, PEER);
	go(300);
	assert(sms_send_state() == DMR_REQ_OK);

	// Nobody there: it ends by itself, and says so
	send_text(PEER, false);
	for (unsigned i = 0; i < 6000 && sms_send_state() == DMR_REQ_SENDING; ++i)
		go(10);
	assert(sms_send_state() == DMR_REQ_FAILED && count_of(DMR_BURST_DATA_HEADER) >= 2);
	wait_quiet();

	// A group text goes once and wants no answer
	send_text(TG, true);
	assert(sms_send_state() == DMR_REQ_OK && count_of(DMR_BURST_DATA_HEADER) == 1);
	go(3500);

	// Theirs to us: kept, and acknowledged without a key pressed. Sent again, acknowledged again and kept once
	for (unsigned i = 0; i < 2; ++i) {
		dmrDataStats_t before = stats_now();
		forget();
		if (rmo)
			rpt_until = now_us + 6000000;
		go(300);
		peer_sends(peer_text(i ? "second" : "first", ME));
		go(3000);
		wait_quiet();
		dmrDataStats_t now = stats_now();
		assert(!air_lost && now.smsReceived == before.smsReceived + 1 && now.responsesSent == before.responsesSent + 1);
		assert(answer_header() && count_of(DMR_BURST_VOICE) == 0 && kept_going);
		hd2_tx_diag(&t);
		assert(t.hz == call_hz && !strcmp(t.result, "sent"));
		go(3500);
	}
	forget();
	--text_ns;
	if (rmo)
		rpt_until = now_us + 6000000;
	go(300);
	uint32_t kept = stats_now().smsReceived;
	peer_sends(peer_text("second", ME));
	go(3000);
	wait_quiet();
	assert(answer_header() && stats_now().smsReceived == kept);
	go(3500);

	// A TMS text from another make's radio: the ETSI response, then its own acknowledgment as confirmed data, once each
	forget();
	if (rmo)
		rpt_until = now_us + 6000000;
	go(300);
	uint8_t l4[DMR_TMS_UDP_MAX], sap;
	const uint8_t *pdu;
	int n = dmrDataTMSUDP("other words", 5, true, l4);
	n = dmrDataEncodeIP(false, ME, PEER, dmrDataIdAddress(false, ME), dmrDataIdAddress(false, PEER), 0, 17, l4, n, false, 1, &pdu, &sap);
	peer_sends(dmrDataBuildConfirmed(sap, ME, PEER, pdu, n, DMR_TYPE_RATE_1_2, text_ns++ & 7, true, UINT64_MAX, 4, air, 64));
	while (count_of(DMR_BURST_DATA_HEADER) < 2)
		go(10);
	while (keyed)
		go(10);
	peer_acks(60, PEER);
	go(12000);
	assert(count_of(DMR_BURST_DATA_HEADER) == 2 && stats_now().tmsAcksSent == was.tmsAcksSent + 1 && !keyed);
	assert((went[0].p[0] & 15) == DMR_DPF_RESPONSE || rmo);
	kept = stats_now().smsReceived;

	// Not to our ID, to another, to a group: nothing goes out
	uint32_t keyed_before = (hd2_tx_diag(&t), t.count);
	forget();
	if (rmo)
		rpt_until = now_us + 6000000;
	go(300);
	peer_sends(peer_text("not ours", OTHER));
	go(3500);
	peer_sends(dmrDataBuildIPText(true, TG, PEER, "group words", DMR_TYPE_RATE_1_2, 4, air, 64));
	go(3500);
	hd2_tx_diag(&t);
	assert(!went_n && t.count == keyed_before && stats_now().smsReceived == kept + 1);

	// After a long silence both ways work as at first
	for (unsigned i = 0; i < 2; ++i) {
		idle_for(i ? 75 : 20);	// past the microsecond clock's wrap too
		if (rmo)
			rpt_until = now_us + 6000000;
		forget();
		go(300);
		dmrDataStats_t before = stats_now();
		peer_sends(peer_text(i ? "after 75" : "after 20", ME));
		go(3000);
		wait_quiet();
		assert(!air_lost && stats_now().smsReceived == before.smsReceived + 1 && answer_header());
		idle_for(i ? 20 : 2);
		rpt_until = now_us;
		send_text(PEER, false);		// the reply
		peer_acks(30, PEER);
		go(300);
		assert(sms_send_state() == DMR_REQ_OK);
		go(3500);
	}

	// PTT held when their text comes: no answer over it. Released in time, it goes
	forget();
	if (rmo)
		rpt_until = now_us + 6000000;
	go(300);
	peer_sends(peer_text("under the key", ME));
	while (air_at < air_n)
		go(10);
	ptt(true);
	go(400);
	assert(!went_n && !keyed);
	ptt(false);
	go(3000);
	wait_quiet();
	go(3500);

	// Every gate of the board holds for an answer too
	forget();
	uint32_t hz = call_hz;
	call_hz = 451000000;
	if (rmo)
		rpt_until = now_us + 6000000;
	go(300);
	peer_sends(peer_text("out of band", ME));
	go(6000);
	assert(!went_n && !strcmp(result(), "band"));
	call_hz = hz;
	wait_quiet();
	adc_raw = 721;
	if (rmo)
		rpt_until = now_us + 6000000;
	go(300);
	peer_sends(peer_text("flat battery", ME));
	go(6000);
	assert(!went_n && !strcmp(result(), "battery"));
	adc_raw = 825;
	wait_quiet();

	// A repeater that doesn't answer: the text fails, nothing stays keyed
	if (rmo) {
		rpt_until = now_us;
		rpt_dead = true;
		go(3500);
		forget();
		assert(sms_send(PEER, false, "nobody", true, DMR_SMS_FORMAT_DEFAULT));
		for (unsigned i = 0; i < 6000 && sms_send_state() != DMR_REQ_FAILED; ++i)
			go(10);
		assert(sms_send_state() == DMR_REQ_FAILED && !count_of(DMR_BURST_DATA_HEADER));
		wait_quiet();
		rpt_dead = false;
	}
}

// --- Call alert and radio check ---

static int peer_csbk(uint8_t opcode, uint32_t to, bool request)
{
	uint8_t c[10] = {0x80 | opcode, 0, 0, request ? 0x80 : 0};
	if (opcode == DMR_CSBKO_RADIO_CHECK) {
		dmrDataBuildRadioCheck(to, PEER, true, c);
	} else {
		c[3] = 0;
		c[4] = to >> 16; c[5] = to >> 8; c[6] = to;
		c[7] = PEER >> 16 & 255; c[8] = PEER >> 8 & 255; c[9] = PEER & 255;
	}
	int n = 0;
	for (; n < 2; ++n)
		assert(dmrDataBuildCSBK(c, &air[n]) == 1);
	return n;
}

static void signals(bool rmo)
{
	static const uint8_t ops[] = {DMR_CSBKO_CALL_ALERT, DMR_CSBKO_RADIO_CHECK};
	channel(rmo);
	for (unsigned i = 0; i < 2; ++i) {
		// To us: answered once a try. To another: not
		for (unsigned us = 0; us < 2; ++us) {
			forget();
			if (rmo)
				rpt_until = now_us + 6000000;
			go(300);
			peer_sends(peer_csbk(ops[i], us ? ME : OTHER, true));
			go(2500);
			wait_quiet();
			if (!us) {
				assert(!went_n);
				continue;
			}
			const uint8_t *a = last_of(DMR_BURST_CSBK);
			assert(a && count_of(DMR_BURST_CSBK) == went_n);
			assert((a[0] & 0x3f) == (i ? DMR_CSBKO_RADIO_CHECK : DMR_CSBKO_CALL_ALERT_ACK));
			go(3500);
		}
		// Ours, and its answer
		rpt_until = now_us;
		forget();
		assert(i ? dmr_signal_radio_check(PEER) : dmr_signal_call_alert(PEER));
		for (unsigned k = 0; k < 500 && !keyed; ++k)
			go(10);
		while (keyed)
			go(10);
		const uint8_t *q = last_of(DMR_BURST_CSBK);
		assert(q && (q[0] & 0x3f) == ops[i]);
		uint8_t request[10];
		memcpy(request, q, 10);
		go(60);
		assert(dmrDataBuildCSBKAnswer(request, PEER, &air[0]) == 1);
		peer_sends(1);
		go(300);
		uint8_t kind;
		uint32_t dst;
		assert(!air_lost && dmr_signal_state(&kind, &dst) == DMR_REQ_OK && dst == PEER);
		go(3500);
	}
}

// Zone sharing: what the user sends passes the gate as confirmed text does, and nothing goes by itself
static void zones(bool rmo)
{
	channel(rmo);
	forget();
	assert(zone_share_request(PEER));
	go(8000);
	wait_quiet();
	const uint8_t *h = last_of(DMR_BURST_DATA_HEADER);
	assert(h && count_of(DMR_BURST_DATA_HEADER) == 1 && id_at(h + 2) == PEER && id_at(h + 5) == ME && !count_of(DMR_BURST_VOICE));
	forget();
	go(10000);
	assert(!went_n);
	// Out of band: refused as the rest
	uint32_t hz = call_hz;
	call_hz = 451000000;
	assert(zone_share_request(PEER));
	go(12000);
	assert(!went_n && !strcmp(result(), "band"));
	call_hz = hz;
	wait_quiet();
}

// --- Voice ---

static void sink_begin(const dmr_caller_t *c, void *ctx) { (void)c; (void)ctx; ++heard_begin; }
static void sink_frame(const uint8_t f[DMR_AMBE_FRAME_BYTES], void *ctx) { (void)f; (void)ctx; ++heard_frames; }
static void sink_lost(void *ctx) { (void)ctx; }
static bool src_next(uint8_t f[DMR_AMBE_FRAME_BYTES], void *ctx)
{
	(void)ctx;
	memcpy(f, dmr_ambe_silence, DMR_AMBE_FRAME_BYTES);
	return true;
}

static void lc_burst(dmrBurst_t *b, uint8_t kind, bool group, uint32_t to)
{
	const dmr_lc_t lc = {.flco = group ? 0 : 3, .dst = to, .src = PEER};
	uint8_t p[DMR_LC_BYTES];
	dmr_lc_pack(&lc, p);
	*b = (dmrBurst_t){.dataType = kind, .length = 12};
	dmr_lc_encode_full(p, kind == DMR_BURST_VOICE_LC_HEADER ? 0x96 : 0x99, b->payload);
}

static int peer_voice(bool group, uint32_t to)
{
	int n = 0;
	for (; n < 3; ++n)
		lc_burst(&air[n], DMR_BURST_VOICE_LC_HEADER, group, to);
	for (unsigned i = 0; i < 12; ++i)
		air[n++].dataType = (uint8_t)(0x81 + i % 6);
	lc_burst(&air[n++], DMR_BURST_TERMINATOR_LC, group, to);
	return n;
}

static const uint8_t *talk(void)
{
	forget();
	ptt(true);
	assert(carrier());
	dmr_call_ptt(true);
	go(1500);
	assert(keyed && count_of(DMR_BURST_VOICE) >= 6);
	ptt(false);
	dmr_call_ptt(false);
	for (unsigned i = 0; i < 100 && keyed; ++i)
		go(10);
	assert(!keyed && !strcmp(result(), "sent") && kept_going && count_of(DMR_BURST_TERMINATOR_LC) == 1);
	return last_of(DMR_BURST_VOICE_LC_HEADER);
}

static void private_calls(bool rmo)
{
	channel(rmo);
	ptt(false);
	go(400);
	const uint8_t *h = talk();	// the channel's talkgroup
	assert((h[0] & 0x3f) == 0 && id_at(h + 3) == TG && id_at(h + 6) == ME);
	go(rmo ? 3500 : 500);
	for (unsigned i = 0; i < 3; ++i) {
		if (i == 2)
			idle_for(20);
		// Theirs to us is heard, another's isn't
		heard_frames = heard_begin = 0;
		if (rmo)
			rpt_until = now_us + 30000000;
		go(300);
		peer_sends(peer_voice(false, i == 1 ? OTHER : ME));
		go(2200);
		const dmr_call_view_t *v = dmr_call_view();
		if (i == 1) {
			assert(!heard_frames && !v->reply_active);
			go(3500);
			continue;
		}
		assert(!air_lost && heard_begin == 1 && heard_frames >= 30 && v->last_heard.src == PEER && !v->last_heard.group);
		assert(v->reply_active && v->tx_target.private_call && v->tx_target.id == PEER);
		// Talking back within the window goes to the caller, who hears our ID
		h = talk();
		assert((h[0] & 0x3f) == 3 && id_at(h + 3) == PEER && id_at(h + 6) == ME);
		// The answer to that is heard, and after the window the channel's talkgroup is back
		heard_frames = 0;
		go(200);
		peer_sends(peer_voice(false, ME));
		go(2200);
		assert(heard_frames >= 30);
		go(12000);
		assert(!v->reply_active && !v->tx_target.private_call && v->tx_target.id == TG);
		rpt_until = now_us;
		go(500);
		h = talk();
		assert((h[0] & 0x3f) == 0 && id_at(h + 3) == TG);
		go(rmo ? 3500 : 500);
	}
	// A private call that we start: a chosen contact is the talk target until the channel's is back
	conf.talk_target = (dmr_target_t){PEER, true};
	dmr_call_configure(&conf);
	h = talk();
	assert((h[0] & 0x3f) == 3 && id_at(h + 3) == PEER);
	conf.talk_target = (dmr_target_t){TG, false};
	dmr_call_configure(&conf);
	go(rmo ? 3500 : 500);
	h = talk();
	assert((h[0] & 0x3f) == 0 && id_at(h + 3) == TG);
	go(500);
}

static void talk_key(bool down)
{
	ptt(down);
	dmr_call_ptt(down);
	if (down)
		assert(carrier());
}

static void start_tones(bool rmo)
{
	channel(rmo);
	conf.permit_hold_ms = 40;
	conf.permit_busy = permit_busy;
	dmr_call_configure(&conf);
	permit_seen = dmr_call_view()->permit_seq;
	permits = true;
	hd2_tx_diag_t t;

	// At PTT: heard whole, with all of the lead but the first look at it, then silent and on air. Through a repeater after its
	// wake-up. Twice: the second with the output still open from the first
	for (unsigned i = 0; i < 2; ++i) {
		forget();
		permit_plays = permit_heard = 0;
		talk_key(true);
		for (unsigned k = 0; k < 200 && !count_of(DMR_BURST_VOICE_LC_HEADER); ++k)
			go(10);
		assert(permit_plays == 1 && permit_heard * 50u >= 200000 && permit_open - permit_from <= 40000);
		assert(count_of(DMR_BURST_VOICE_LC_HEADER) && !amp_heard() && !permit_playing);
		assert(now_us - permit_from <= (board.audio->speaker_lead_ms + 80u + 100u) * 1000u);
		unsigned heard_then = permit_heard;
		go(1000);
		assert(permit_heard == heard_then && count_of(DMR_BURST_VOICE) > 10);
		talk_key(false);
		for (unsigned k = 0; k < 200 && keyed; ++k)
			go(10);
		hd2_tx_diag(&t);
		assert(!keyed && !strcmp(t.result, "sent") && !t.late);
		// The speaker works after it
		play(false);
		go(100);
		assert(codec_heard());
		play_end();
		go(rmo ? 7000 : 1000);
	}

	// Every other end in the hold: PTT up, the guard, the chip, the power-off's pins. All shut at once, nothing on air
	for (unsigned i = 0; i < 3; ++i) {
		go(4000);
		if (rmo)
			rpt_until = now_us + 6000000;
		go(300);
		forget();
		talk_key(true);
		for (unsigned k = 0; k < 50 && !amp_heard(); ++k)
			go(10);
		assert(amp_heard() && hd2_tx_live() && !in_air());
		unsigned was = went_n;
		if (i == 0) {
			permit_stop();
			talk_key(false);
			go(20);
		} else if (i == 1) {
			board.radio->tx_off();
			assert(!hd2_tx_live());
			permit_stop();
			talk_key(false);
		} else {
			cut_dmr();
			sync_pins();
			assert(!amp_heard() && !in_air());
			permit_stop();
			go(20);
			talk_key(false);
		}
		go(300);
		assert(went_n == was && !in_air() && !hd2_tx_live() && !keyed);
	}

	// Someone begins to talk in the hold: after them it plays again, and our call follows it
	if (!rmo) {
		conf.access_wait_ms = 10000;
		dmr_call_configure(&conf);
		go(4000);
		forget();
		permit_plays = 0;
		talk_key(true);
		go(50);
		assert(permit_plays == 1 && amp_heard());
		peer_sends(peer_voice(false, OTHER));
		for (unsigned k = 0; k < 600 && !count_of(DMR_BURST_VOICE_LC_HEADER); ++k)
			go(10);
		assert(permit_plays == 2 && count_of(DMR_BURST_VOICE_LC_HEADER) && !amp_heard());
		talk_key(false);
		go(1000);
	}

	// Data plays none
	go(4000);
	permit_plays = permit_heard = 0;
	send_text(TG, true);
	assert(!permit_plays && !permit_heard);
	permits = false;
	conf.permit_hold_ms = 0;
	conf.permit_busy = NULL;
	dmr_call_configure(&conf);
	go(3500);
}

static void test_calls(void)
{
	const subtone_t none = {TONE_NONE, 0};
	const dmr_voice_sink_t sink = {.begin = sink_begin, .frame = sink_frame, .lost = sink_lost};
	const dmr_voice_source_t source = {.next = src_next};
	const dmrDataEnv_t env = {.txStart = list_start, .channelClear = list_clear};
	ptt(false);
	now_us += 4000000;
	run(150);
	board.radio->set_mode(RADIO_MODE_DMR);
	call_rx = 440000000;
	assert(board.radio->rx(call_rx, RADIO_BW_12K5, &none));
	memcpy(dmr_regs, rf, sizeof rf);
	write_takes = 569;	// as measured on the radio
	call_level = 0;
	real_data = true;
	talk_group = TG;
	rpt_hold = 5000000;
	spy = hd2_dmr;
	spy.tx_queue = spy_queue;
	dmr_call_init(&spy);
	dmr_call_config_default(&conf);
	conf.own_id = ME;
	conf.cc = 1;
	conf.ts = 1;
	conf.talk_target = (dmr_target_t){TG, false};
	dmr_call_configure(&conf);
	dmr_call_set_voice(&sink, &source);
	dmr_call_set_data_rx(on_data, NULL);
	dmrDataServiceInit(&env);
	airqInit();
	zone_share_init();
	assert(dmr_call_start());
	for (unsigned rmo = 0; rmo < 2; ++rmo) {
		texts(rmo);
		signals(rmo);
		zones(rmo);
		private_calls(rmo);
		if (board.vocoder->present())	// without the codec the core sends no voice
			start_tones(rmo);
	}
#if CONFIG_MM_MESH
	// MM2 client+relay. Exercise the real service, including its automatic one-hop forward.
	conf.own_id = 990004;
	talk_group = MM_GROUP;
	conf.talk_target = (dmr_target_t){MM_GROUP, false};
	channel(false);
	send_text(MM_GROUP, true);
	assert(sms_send_state() == DMR_REQ_OK && count_of(DMR_BURST_DATA_HEADER) == 1);
	go(4000);
	forget();
	for (unsigned i = 0; i < 2; ++i) {
		peer_sends(dmrDataBuildEtsiText(true, MM_GROUP, 990001, "MM2A0D1234ABCD K0ABC test", false, 4, air, 64));
		go(7000);
		wait_quiet();
		assert(!air_lost && stats_now().meshDelivered == 1 && count_of(DMR_BURST_DATA_HEADER) == 1);
	}
	const uint8_t *h = last_of(DMR_BURST_DATA_HEADER);
	assert(h && id_at(h + 2) == MM_GROUP && id_at(h + 5) == conf.own_id);
	puts("MM Mesh client TX, receive, one-hop relay and duplicate suppression");
#endif
#if CONFIG_BT_AUDIO
	// The start tones on the radio's own speaker too: the headset off for the rest
	board.bt_audio->enable(false);
	in_calls = bt_mic_ok = false;
	go(200);
	assert(!level[HD2_BT_POWER] && !hd2_bt_headset());
	conf.own_id = ME;
	talk_group = TG;
	conf.talk_target = (dmr_target_t){TG, false};
	if (board.vocoder->present())
		start_tones(false);
#endif
	dmr_call_stop();
	real_data = false;
	write_takes = 0;
	next_slot = 0;
	board.radio->set_mode(RADIO_MODE_FM);
	assert(board.radio->rx(FM_CHANNEL, RADIO_BW_25K, &none));
	puts("Texts, private calls, alerts, checks and zone requests from end to end, simplex and through a repeater");
}
