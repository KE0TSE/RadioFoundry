// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// Between the full image's board files. The files next door (pins.h, hd2v3.h, rf_link.h) are shared with the RAM tests.
#ifndef HD2_FULL_H
#define HD2_FULL_H
#include <stdbool.h>
#include <stdint.h>
#include "hal_audio.h"
#include "hal_display.h"
#include "hal_input.h"
#include "hal_power.h"
#include "hal_radio.h"
#include "hal_traits.h"
#include "hal_vocoder.h"
#include "config.h"
#include "modem/hrc7000/hrc7000.h"
#include "ui/fmt.h"
#include "rf_link.h"
#ifndef HD2_AIR_TX
#define HD2_AIR_TX 0
#endif
#if HD2_AIR_TX
#include "hal_air.h"
extern hal_air_t hd2_air;
bool hd2_air_opened(void);
bool hd2_air_allowed(void);
bool hd2_tx_air_ready(void);
#endif
#ifndef HD2_APRS_TX
#define HD2_APRS_TX 0	// config.mk
#endif
#define HD2_ROLES (HD2_APRS_TX && (CONFIG_HOTSPOT || CONFIG_SFR))
// config.mk
#ifndef HD2_OPT_ARS
#define HD2_OPT_ARS 0
#endif
#ifndef HD2_OPT_EMERGENCY
#define HD2_OPT_EMERGENCY 0
#endif
#ifndef HD2_OPT_TRUNK
#define HD2_OPT_TRUNK 0
#endif
#ifndef HD2_OPT_NET
#define HD2_OPT_NET 0
#endif
#ifndef HD2_AUTO_REPLY
#define HD2_AUTO_REPLY 0	// config.mk
#endif
#if CONFIG_APRS_RX
#include "fm_rx_audio.h"
extern const hal_afsk_t hd2_afsk;
void hd2_listen_stop(void);
void hd2_listen_pause(void);	// for a transmission: the core still has the path, and gets it back with the next FM tune
void hd2_listen_resume(void);
bool hd2_listen_wide(void);
#endif
#if HD2_TRANSMIT
#include "dmr_rfburst.h"
#include "hal_dmr_modem.h"
#endif

// Bits of hd2_input.scan(): the matrix positions in hd2_key_name's order, then the keys with a pin of their own.
enum {
	KEY_1, KEY_2, KEY_3, KEY_STAR, KEY_4, KEY_5, KEY_6, KEY_0,
	KEY_7, KEY_8, KEY_9, KEY_HASH, KEY_MENU, KEY_UP, KEY_DOWN, KEY_EXIT,
	KEY_PTT, KEY_SK1, KEY_SK2, KEY_TOP,
	KEY_COUNT
};

extern const hal_display_t hd2_full_display;
extern const hal_input_t hd2_input;
extern const hal_power_t hd2_power;
extern const hal_radio_t hd2_radio;
bool hd2_radio_awake(void);	// the RF chip out of the receiver's sleep, before anything else is asked of it. False: lost
#if CONFIG_BCAST_FM
#include "hal_bcast.h"
#include "bcast/rda5807m/rda5807m.h"
extern const hal_bcast_t hd2_bcast;	// bcast_full.c
extern const rda5807m_bus_t hd2_tuner_bus;	// weather.c
void hd2_bcast_poll(void);
#endif
#if CONFIG_FREQ_SEARCH
#include "hal_freq_search.h"
extern const hal_freq_search_t hd2_search;	// radio_full.c
#endif

// The LCD data lines are also the keypad's. Whoever holds the lock owns them, and leaves them to the LCD controller.
void hd2_lcdbus_lock(void);
void hd2_lcdbus_unlock(void);
// With the lock: the data lines as GPIOs, rows high and columns in, or back with the LCD controller.
void hd2_keypad_lines(bool gpio);
// Send again what a press of the lower side key, which holds LCD data line 0 low, spoiled. From the key scan.
void hd2_display_repair(void);

// The radio's tuning data (cal_full.c). Before hd2_modem_init
enum { HD2_CENTER_DEFAULT = 0x80, HD2_POWER_POINTS = 24 };
enum { HD2_HALF_WATT, HD2_LOW, HD2_MID, HD2_HIGH, HD2_LEVELS };	// board.power_names
enum { HD2_POWER_TOP = 52 };	// percent: the hard ceiling, just above the most that stock ever uses (7.16)
typedef struct {
	uint8_t center;		// the modem's center t
	bool center_ok;		// from the radio, else the default
#if HD2_TRANSMIT
	uint8_t levels_ok;	// bit n: level n was found and is sane, else it is refused
	uint8_t power[HD2_POWER_POINTS][HD2_LEVELS];	// percent
	bool dmr_ok;		// dmr is the radio's own, else stock's default
	uint8_t dmr[HD2_POWER_POINTS][3];
	bool mic_ok;		// mic is the radio's own, else stock's default
	hd2_mic_t mic;
#endif
} hd2_cal_t;
extern hd2_cal_t hd2_cal;
void hd2_cal_load(void);

#if HD2_TRANSMIT
uint32_t hd2_cal_power(uint32_t hz, uint8_t level);	// the drive in hundredths of a percent, 0 none
#ifdef HD2_FM_BENCH
typedef struct {
	uint16_t base[HD2_LEVELS]; // factory drive at the exact bench frequency, hundredths of a percent
	uint16_t add[HD2_LEVELS];  // optional trial step per level, including High
} hd2_fm_profile_t;
uint32_t hd2_cal_fm_bench(uint32_t hz, uint8_t level);
#ifdef HD2_FULL_HOST_H
extern hd2_fm_profile_t hd2_trials[2];
#endif
#endif
void hd2_cal_dmr(uint32_t hz, uint8_t *gain, uint8_t *first, uint8_t *second);
uint32_t hd2_battery_now_mv(void);		// not averaged

// The transmitter (tx_full.c). Radio task only, but for power_off and the diagnostics
typedef struct {
	const char *result;	// of the last attempt, or why it was refused
	uint32_t hz, count;	// transmissions since start-up
	uint32_t blocked;	// DMR transmissions refused that the core wanted by itself
	uint8_t level;		// as sent. held: a low battery made it Low
	bool held;
	uint16_t percent100, drive;
	uint16_t before_mv, fm_mv; // pre-key and first successful on-air FM check
	uint32_t ms;
	uint16_t control, driver;	// the RF chip's 0x30 on air, and its 0x0A read before
	bool keyed;
	uint32_t bursts, up_min, up_max, late;	// DMR: bursts sent, the key-up in us (dmr_rfburst.h)
	uint8_t lead;		// DMR: the modem's lead, 100 us steps
	uint16_t write_us;	// and one register write
	uint16_t words[4];	// FM voice: 0x41, 0x59, 0x58 and 0x3A read on air
} hd2_tx_diag_t;
void hd2_tx_init(void);
bool hd2_tx_start(uint32_t hz, uint8_t level, const hd2_voice_t *voice);
#if CONFIG_POWER_TRIM && !defined(HD2_FM_BENCH)
void hd2_tx_power_trim(int8_t vhf_pct, int8_t uhf_pct);	// hal_radio_t.power_trim, for the next attempt
#endif
// DMR: a transmission of bursts, each keyed by the shared RF task (dmr_rfburst.h). by_user: hd2_dmr_by_user()
extern const hrc_rfburst_board_t hd2_burst;
bool hd2_tx_start_dmr(uint32_t hz, uint8_t level, uint32_t own_id, bool by_user);
#if HD2_ROLES
// A hotspot's or repeater's bursts. The core arms them once and the radio may then stay on for days, so arming keys nothing: the
// receiver runs, and each transmission passes every check and gets its own 3 minutes as it begins
bool hd2_tx_arm(uint32_t hz, uint8_t level);
void hd2_tx_disarm(void);
bool hd2_tx_armed(void);
bool hd2_tx_role_begin(void);	// any task. True: the transmission is up, and the modem may begin
bool hd2_tx_role_live(void);	// one is on
bool hd2_tx_role_start(void);	// radio task, with the next two
bool hd2_tx_role_wanted(void);	// another task waits for one
bool hd2_tx_role_over(void);	// the modem has long sent its last burst
bool hd2_role_start(void);	// hd2_tx_role_start, and after a failure the receiver (radio_full.c)
#endif
bool hd2_dmr_trunk(void);	// the trunking engine's own list (HD2_OPT_TRUNK)
bool hd2_dmr_hot_mic(void);	// the emergency's open microphone (HD2_OPT_EMERGENCY)
bool hd2_tx_permit_hold(void);	// radio task: a DMR call waits with nothing on air while its start tone plays, so the speaker may open
bool hd2_tx_may_begin(bool by_user);	// a DMR transmission is on, and PTT is held or by_user: the modem's gate (dmr_full.c)
bool hd2_dmr_answer(void);	// it answers what came to our own ID (HD2_AUTO_REPLY)
void hd2_dmr_tx_end(void);	// the glue's end of a transmission (radio_full.c)
bool hd2_dmr_by_user(void);	// the data service starts or sends something that the user asked for
extern volatile int8_t hd2_mic_db;	// the Mic gain setting against the table's gains
uint8_t hd2_mic_gain(int gain, int offset, int top);
extern hal_dmr_modem_t hd2_dmr;	// the glue's modem behind that gate
uint32_t hd2_dmr_own_id(void);	// 0: no DMR stack runs, or no ID
void hd2_dmr_levels(uint32_t hz, uint8_t lead);	// the modem's words for a transmission on hz; 0: for receiving
void hd2_tx_stop(void);
bool hd2_tx_stop_dmr(void);	// the same for DMR. True: it ended in order, and the chip receives
bool hd2_tx_poll(void);
bool hd2_tx_live(void);
void hd2_tx_power_off(void);	// before the power hold goes: nothing comes up again
void hd2_tx_diag(hd2_tx_diag_t *d);
void hd2_tx_diag_reset(void);
#if HD2_APRS_TX
// An APRS packet of nbits symbols on hz (7.20). mode: why the radio can't now, or NULL. hd2_tx_stop ends it
bool hd2_tx_start_packet(uint32_t hz, uint8_t level, uint16_t nbits, const char *mode);
bool hd2_key_packet(uint32_t hz, uint8_t power, uint16_t nbits);	// the same for the core (radio_full.c)
bool hd2_tx_packet_ready(void);	// nothing in the way that passes by itself
bool hd2_tx_packet_live(void);	// keyed for a packet
bool hd2_tx_packet_lost(void);	// the last one was cut
void hd2_tx_packet_done(void);	// its tones have all gone out
// The modem's side (dmr_full.c): its levels and audio input for the tones, and as they were
void hd2_packet_modem_on(uint32_t hz);	// before the PA drive's DAC is powered: it writes the DACs' power word
void hd2_packet_modem_off(void);
#if HD2_FM_TONES
// Within an FM voice transmission that PTT keyed: hz (and hz2, 0 none) instead of the microphone, 0 the microphone again.
// False: no such transmission. Never keys anything. Radio task
bool hd2_tx_tone(uint16_t hz, uint16_t hz2);
bool hd2_tx_tail(bool on);	// hal_radio_t.tx_tail: DCS alone
bool hd2_tx_tone_key(bool down);	// the tone set above silent, and back
// The same for a generator's samples (hal_afsk_t.tx_gen_start), to the generator's end or hd2_tx_burst_stop
bool hd2_tx_burst(uint16_t (*gen)(int16_t *out, uint16_t n, void *ctx), void *ctx);
bool hd2_tx_burst_stop(void);	// false: none was on
bool hd2_tx_tone_ready(bool *wide);	// the microphone is off for one: the modem may send (dmr_full.c)
#endif
typedef struct {
	const char *result;	// of the last one, or why it was refused
	uint32_t sent, refused, cut;	// since start-up or the counters' reset
	uint32_t ms;		// keyed, from the pins to the end
	uint16_t tones_ms;	// how long its tones take
} hd2_packet_diag_t;
void hd2_tx_packet_diag(hd2_packet_diag_t *d);
#endif
#else
static inline bool hd2_tx_live(void) { return false; }
static inline bool hd2_tx_permit_hold(void) { return false; }
#endif

// The modem, for the beeps and DMR (dmr_full.c). Its set-up runs once, before anything else here uses it.
void hd2_modem_init(void);
extern hrc7000_t hd2_modem;
// The audio codec started as stock does (codec_full.c), about 0.4 s with the amplifiers off
typedef struct {
	uint16_t ms;	// how long the codec took to say that it is ready
	bool ready;	// it did, within the limit
} hd2_codec_t;
extern hd2_codec_t hd2_codec;
void hd2_codec_start(void);
enum { HD2_CODEC_MIC_DB = 14, HD2_CODEC_DAC_CODE = 0x39 };	// stock's gains: GCR_ADCL 0x8E, GCR_DACL 0xB9

#ifdef HD2_GPS_TEST
void hd2_gps_init(void);
void hd2_gps_watch(void);
void hd2_gps_stop(void);
bool hd2_gps_line(uint8_t i, sbuf_t *b);
#endif

// DMR receive (dmr_full.c). Radio task only, but for the diagnostics
void hd2_dmr_enter(void);
void hd2_dmr_leave(void);
void hd2_dmr_watch(void);	// keeps the widest AF swing, every 20 ms in DMR
bool hd2_diag_line(uint8_t i, char *buf, uint8_t len);
void hd2_diag_reset(void);
void hd2_number(sbuf_t *b, const char *label, int32_t v);
bool hd2_sound_line(uint8_t i, char *buf, uint8_t len);	// its third page (diag_full.c)
void hd2_radio_diag(uint8_t *signal, uint8_t *noise, uint16_t *faults);	// the last reading, RF bus faults so far

#if CONFIG_BT_AUDIO
// The Bluetooth audio module (bt_full.c)
extern const hal_bt_audio_t hd2_bt;
void hd2_bt_init(void);		// off, from board_early_init
uint8_t hd2_bt_poll(void);	// radio task. Never waits. Milliseconds to the next call
void hd2_bt_allow(bool yes);	// false: off at once and for good, for the power-off. Any task
void hd2_bt_line(sbuf_t *b);	// for Diagnostics
void hd2_bt_mic_line(sbuf_t *b);	// the same. While it is shown the microphone can be compared without transmitting
void hd2_bt_talk(void);		// radio task, a voice transmission just begun and not on air yet: the headset's microphone, if set
void hd2_bt_mic_off(void);	// the radio's own. Any task
#endif

// The speaker: FM sound, or beeps and DMR voice from the codec (audio_full.c; tone_full.c without DMR). Radio task only.
void hd2_audio_init(void);
void hd2_audio(bool on);	// FM sound wanted
void hd2_audio_radio(bool on);	// the broadcast receiver's sound wanted. audio_full.c only
void hd2_audio_mute(bool on);	// FM sound held off, whatever hd2_audio says. Beeps and digital voice play. audio_full.c only
uint8_t hd2_audio_poll(void);	// open and close what is due, follow the accessory pin. Milliseconds to the next call
void hd2_audio_mode(bool dmr);
bool hd2_audio_idle(void);	// nothing received or beeping plays. audio_full.c only
void hd2_audio_cut(void);	// silent now, and what is playing stays so
void hd2_tone(uint16_t hz, uint8_t level);	// tone_full.c only
extern const hal_audio_t hd2_pcm;		// audio_full.c only
typedef struct {
	uint32_t starts, fails;		// the stream's start calls, and those refused
	uint32_t blocks;		// 20 ms blocks its callback was asked for
	uint32_t opened;		// times the amplifier opened for the codec
	uint16_t mic;			// the highest microphone sample
	bool last_ok, routed, loud;	// the last start, and now
} hd2_pcm_stats_t;
void hd2_pcm_stats(hd2_pcm_stats_t *st);
void hd2_pcm_stats_reset(void);
extern const hal_vocoder_t hd2_vocoder;		// decodes, never encodes (dmr_full.c)
#endif
