// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// Spec 7.10-12. The RF chip and the sound paths, single owner: the RAM diagnostic, or with HD2_FULL_BUILD the full
// image's radio task (rf_link.h). Both write the chip through locked_write only.
#include "receive.h"
#if HD2_FULL_BUILD
#include "rf_link.h"
#if CONFIG_BCAST_FM
#include "bcast/rda5807m/rda5807m.h"
#include "full/hd2_full.h"
#endif
#else
#include "v3.h"
#endif
#include "board.h"
#include "pins.h"
#include "platform.h"
#include "hal_time.h"
#include "bus/i2c_gpio/i2c_gpio.h"
#if HD2_FULL_BUILD && CONFIG_REF_TRIM
#include "radio/ref_trim.h"
#endif

extern const i2c_gpio_t hd2_rf_bus;
#if HD2_TRANSMIT
static i2c_gpio_t rf_bus;	// hd2_rf_bus, and faster once the chip has answered with its ID
#else
#define rf_bus hd2_rf_bus
#endif
static bool fault;

static bool fail_closed(void)
{
	fault = true;
#if HD2_FULL_BUILD
	// Its pin changes aren't atomic: keep other tasks' pins on the same port out.
	uint32_t s = hrc_irq_save();
	board_rf_safe();
	hrc_irq_restore(s);
#else
	board_rf_safe();
#endif
	return false;
}

// Only register write path. No RX table needs this bit on either page.
// Never trust the page cache across a reset or a failed page select.
#if HD2_TRANSMIT
// The one value with the transmit bit that may pass, once, while hd2_rf_carrier has set it. 0: none
static uint16_t armed;
#define ARMED(value) (armed != 0 && (value) == armed)
#endif

static bool locked_write(void *ctx, uint8_t reg, uint16_t value)
{
	(void)ctx;
	if (fault)
		return false;
#if HD2_TRANSMIT
	bool transmit = reg == 0x30 && ARMED(value);
	armed = transmit ? 0 : armed;
	if (reg >= 0x80 || (reg == 0x30 && (value & 0x40) && !transmit))
		return fail_closed();
#else
	if (reg >= 0x80 || (reg == 0x30 && (value & 0x40)))
		return fail_closed();
#endif
	uint8_t packet[] = {reg, value >> 8, value & 255};
	return i2c_gpio_write(&rf_bus, 0x71, packet, sizeof packet) || fail_closed();
}

#if HD2_FULL_BUILD && CONFIG_BCAST_FM
// The broadcast receiver on the same two lines (7.23): the same bus code, so each transfer leaves them as the RF chip expects,
// and the same task, never while a transmission is on. Its address alone, and a failure of its own is no RF fault
enum { TUNER = 0x11 };
static __attribute__((noinline)) bool tuner_write(void *ctx, uint8_t reg, uint16_t value)
{
	(void)ctx;
	uint8_t packet[] = {reg, value >> 8, value & 255};
	return !fault && !hd2_tx_live() && i2c_gpio_write(&rf_bus, TUNER, packet, sizeof packet);
}

static __attribute__((noinline)) bool tuner_read(void *ctx, uint8_t reg, uint16_t *value)
{
	(void)ctx;
	uint8_t bytes[2];
	if (fault || hd2_tx_live() || !i2c_gpio_write_read(&rf_bus, TUNER, &reg, 1, bytes, 2))
		return false;
	*value = (uint16_t)(bytes[0] << 8 | bytes[1]);
	return true;
}

const rda5807m_bus_t hd2_tuner_bus = {.write = tuner_write, .read = tuner_read, .delay_ms = hal_delay_ms};
#endif

static bool read_reg(void *ctx, uint8_t reg, uint16_t *value)
{
	(void)ctx;
	uint8_t bytes[2];
	if (fault)
		return false;
	if (!i2c_gpio_write_read(&rf_bus, 0x71, &reg, 1, bytes, 2))
		return fail_closed();
	*value = (bytes[0] << 8) | bytes[1];
	return true;
}

#if HD2_FULL_BUILD
// Sleeps, and the idle task feeds the watchdog.
static void delay_ms(uint32_t ms)
{
	hal_delay_ms(ms);
}
#else
static void delay_ms(uint32_t ms)
{
	while (ms && !fault) {
		uint32_t step = ms > 10 ? 10 : ms;
		hal_delay_us(step * 1000);
		ms -= step;
		if (!hd2_setup_feed())
			fail_closed();
	}
}
#endif

static void enable(bool on)
{
	hrc_pin_out(HD2_RX_EN, on && !fault);
}

static void band(bool uhf)
{
	hrc_pin_out(HD2_UHF, uhf);
}

static const at1846s_bus_t bus = {
	.write = locked_write, .read = read_reg, .delay_ms = delay_ms
};
static at1846s_t chip = {.bus = &bus};
#if HD2_FULL_BUILD && CONFIG_REF_TRIM
// The user's trim. The channel's own frequency goes through every check. Only the words for the synthesizer move
static volatile int16_t trim_ppb;
void hd2_rf_trim(int16_t ppb) { trim_ppb = ppb; }
static uint32_t synth(uint32_t hz) { return ref_trim_tune_hz(hz, trim_ppb); }
#else
static uint32_t synth(uint32_t hz) { return hz; }
#endif
static const hd2_receiver_t rx = {.chip = &chip, .enable = enable, .band = band, .synth = synth};

#define LINEOUT_CTRL REG32(SYS_BASE + 0x088u) // Codec line out, spec 7.12
enum {
	CTRL = 0x30,
	MUTED = 0x80
};
static bool built_in;		// the output last opened
#if CONFIG_BT_AUDIO
static bool headset;		// it was the Bluetooth module's (7.22), and built_in doesn't count
#else
#define headset false
#endif

#if !HD2_FULL_BUILD
enum {
	CHANNELS = 7,
	FIRST_CHANNEL = 3, // 162.475 MHz, the station received in spec 7.11
	SAMPLE_MS = 100,
	NOISE_OPEN = 50, // Open below, shut above NOISE_SHUT. Between them nothing changes.
	NOISE_SHUT = 55,
	KEY_MENU = 0x1000
};

static uint32_t sampled_at;	// or tuned at, before the first sample
static int32_t clicks_taken;
static uint8_t agree;		// samples in a row asking for a squelch change
static bool menu_down;
#endif

static void amplifiers_off(void)
{
	hrc_pin_out(HD2_SPEAKER_AMP, true);
	hrc_pin_out(HD2_ACCESSORY_AMP, true);
#if CONFIG_BT_AUDIO
	hrc_pin_out(HD2_BT_SPEAKER, false);
#endif
}

// Both amplifiers are off here, so the select can't click.
static void open_output(void)
{
#if CONFIG_BT_AUDIO
	if (headset) {	// as stock: the module gets the sound, the select and both amplifiers stay as they are
		hd2_bt_open();
		return;
	}
#endif
	hrc_pin_out(HD2_OUTPUT_SELECT, built_in);
	hrc_pin_out(built_in ? HD2_SPEAKER_AMP : HD2_ACCESSORY_AMP, false);
}

// Only while receiving: the value also carries the receive state.
static bool mute(bool on)
{
	uint16_t receive = at1846s_state_value(chip.bw, AT1846S_STATE_RX);
	return at1846s_write(&chip, 0, CTRL, receive | (on ? MUTED : 0));
}

// Stock's values, spec 7.12. The shared FM table's are much louder. Forced, so every tune
// writes them whatever the driver's cache holds.
static bool audio_values(void)
{
	static const uint16_t values[][2] = {
		{0x58, 0x8005}, {0x44, 0x0AAF}, {0x41, 0x431E},
		{0x33, 0x44A5}, {0x0A, 0x4380}, {0x39, 0x0B24}
	};
	for (unsigned i = 0; i < sizeof values / sizeof values[0]; ++i)
		if (!at1846s_write_force(&chip, 0, values[i][0], values[i][1]))
			return false;
	return true;
}

#if !HD2_FULL_BUILD
static void stop_fault(hd2_startup_t *s)
{
	fail_closed();
	s->listening = s->squelch_open = s->speaker_open = false;
	s->rx_failed = true;
}

// Amplifiers first, so neither the mute nor the source switch can click.
static bool silence(hd2_startup_t *s)
{
	amplifiers_off();
	s->speaker_open = false;
	bool ok = mute(true);
	hrc_pin_out(HD2_FM_AUDIO, false);
	return ok;
}

static void set_audio(hd2_startup_t *s, bool on)
{
	bool none = hrc_pin_read(HD2_ACCESSORY_DETECT);
	if (s->speaker_open && (!on || none != built_in) && !silence(s)) {
		stop_fault(s);
		return;
	}
	if (!on || s->speaker_open)
		return;
	built_in = none;
	hrc_pin_out(HD2_FM_AUDIO, true);
	if (!mute(false)) {
		stop_fault(s);
		return;
	}
	open_output();
	s->speaker_open = true;
}

static void tune(hd2_startup_t *s, unsigned i)
{
	// The shared driver's state writes clear the mute bit. The amplifiers stay off
	// throughout, and the chip is muted again until the squelch opens.
	if ((s->listening && !silence(s)) ||
	    !hd2_receive(&rx, 162400000u + i * 25000u, AT1846S_MODE_FM, AT1846S_BW_25K) ||
	    !mute(true) || !audio_values()) {
		stop_fault(s);
		return;
	}
	sampled_at = hal_millis();
	agree = 0;
	s->squelch_open = false;
	s->channel = i;
	s->listening = true;
}

void hd2_weather_start(hd2_startup_t *s)
{
	if (!s->active || s->listening || !s->rf_id_read || !s->rf_id_ok || s->rf_id != 0x1846)
		return;
	board_rf_safe();
	hrc_pin_in(HD2_ACCESSORY_DETECT);
	hrc_pin_out(HD2_FM_RADIO, false);
	hrc_pin_out(HD2_AUDIO_IDLE, false);
	LINEOUT_CTRL = 0;
	s->sound_on = true;
	clicks_taken = s->inputs.encoder.detents;
	menu_down = true; // A key held since power-on is not a press.
	if (fault || !hd2_setup_feed() || !at1846s_init(&chip) || fault || !at1846s_init_finish(&chip)) {
		stop_fault(s);
		return;
	}
	tune(s, FIRST_CHANNEL);
}

static void squelch(hd2_startup_t *s, uint8_t noise)
{
	bool change = s->squelch_open ? noise > NOISE_SHUT : noise < NOISE_OPEN;
	agree = change ? agree + 1 : 0;
	if (agree < 2)
		return;
	agree = 0;
	s->squelch_open = !s->squelch_open;
}

void hd2_weather_poll(hd2_startup_t *s)
{
	if (!s->active || !s->listening)
		return;
	// Follow the MENU position itself, so letting go of a second key is not a new press.
	bool menu = s->keys & KEY_MENU;
	if (menu && !menu_down && s->keys == KEY_MENU)
		s->sound_on = !s->sound_on;
	menu_down = menu;

	int32_t detents = s->inputs.encoder.detents;
	int32_t clicks = (int32_t)((uint32_t)detents - (uint32_t)clicks_taken);
	clicks_taken = detents;
	unsigned next = hd2_wrap_channel(s->channel, CHANNELS, clicks);
	if (next != s->channel) {
		tune(s, next);
		return;
	}
	uint32_t now = hal_millis();
	if (now - sampled_at >= SAMPLE_MS) {
		unsigned i = s->channel;
		if (!at1846s_read_signal(&chip, &s->signal[i], &s->noise[i])) {
			stop_fault(s);
			return;
		}
		sampled_at = now;
		s->valid |= 1u << i;
		squelch(s, s->noise[i]);
	}
	set_audio(s, s->sound_on && s->squelch_open);
}

void hd2_weather_stop(hd2_startup_t *s, bool bus_ok)
{
	if (!s->listening)
		return;
	s->listening = s->squelch_open = s->speaker_open = false;
	// board_rf_safe already did the pins. A latched bus fault refuses the write.
	if (bus_ok)
		silence(s);
}

#else // HD2_FULL_BUILD

enum { CHIP_ID = 0x1846 };
static bool receiving;		// tuned, in FM or DMR
static bool tuned;		// receiving FM, so it can be heard
static uint16_t reset_r39;	// 0x39 as the chip's reset leaves it: the shared driver never writes it
static hd2_sound_t playing;
#if CONFIG_SPECTRUM_SCOPE
static bool swept;		// the scope has moved the receiver: muted until it is back
static uint32_t tuned_hz;	// the channel
#else
#define swept false
#endif
#if CONFIG_APRS_RX
// Keep the demodulator fed even when the speaker is gated or playing a beep.
static bool listening;

bool hd2_rf_listen(bool on)
{
	listening = false;
	if (!tuned || fault || !mute((!on && playing != HD2_SOUND_FM) || swept))
		return false;
	listening = on;
	return true;
}
#else
#define listening false
#endif

void hd2_sound_init(void)
{
	amplifiers_off();
	hrc_pin_in(HD2_ACCESSORY_DETECT);
	hrc_pin_out(HD2_FM_AUDIO, false);
	hrc_pin_out(HD2_FM_RADIO, false);
	hrc_pin_out(HD2_AUDIO_IDLE, false);
	LINEOUT_CTRL = 0;
	playing = HD2_SOUND_OFF;
}

// Amplifiers first, so neither the mute nor the source switch can click.
static bool silence(void)
{
	amplifiers_off();
	bool ok = playing != HD2_SOUND_FM || listening || mute(true);
	hrc_pin_out(HD2_FM_AUDIO, false);
	LINEOUT_CTRL = 0;
	playing = HD2_SOUND_OFF;
	return ok;
}

// Before the chip is retuned. The codec's sound doesn't pass the chip, so a beep plays on
static void chip_off_speaker(void)
{
	if (playing != HD2_SOUND_CODEC)
		silence();
}

bool hd2_rf_ok(void)
{
	return !fault;
}

#if HD2_TRANSMIT
static uint8_t kept_n;		// registers a transmission changed
#endif

static void forget_sweep(void)	// a full tune or a start follows
{
#if CONFIG_SPECTRUM_SCOPE
	swept = false;
#endif
}

bool hd2_rf_start(void)
{
	silence();
	receiving = tuned = false;
	forget_sweep();
#if HD2_TRANSMIT
	kept_n = 0;	// the chip's reset takes it all back
#endif
	fault = false;
	hrc_pin_out(HD2_RX_EN, false);
	hrc_pin_in(HD2_RF_SDA);
	hrc_pin_out(HD2_RF_SCL, true);
#if HD2_TRANSMIT
	rf_bus = hd2_rf_bus;
#endif
	hal_delay_us(rf_bus.half_us);
	at1846s_attach(&chip, &bus);
	uint16_t id = 0;
	if (!hrc_pin_read(HD2_RF_SDA) || !at1846s_read(&chip, 0, 0, &id) || id != CHIP_ID)
		return fail_closed();
#if HD2_TRANSMIT
	rf_bus.half_us = 2;	// a DMR burst's key-up is five writes. Stock's is about 1 us (7.16)
#endif
	return at1846s_init(&chip) && at1846s_init_finish(&chip) && at1846s_read(&chip, 0, 0x39, &reset_r39) && !fault;
}

#if HD2_TRANSMIT
static uint32_t dmr_rx_hz, dmr_rx_word;	// where a burst goes back to
#endif
#if HD2_TRANSMIT
static void voice_back(void);
#else
static void voice_back(void) {}	// a carrier changes nothing that a tune doesn't write
#endif

// What a DMR channel needs over the shared driver's DMR table. The values FM sound left (audio_values) go back first.
static bool dmr_values(void)
{
	static const uint16_t values[][2] = {
#if HD2_DMR_STOCK_WORDS
		// Stock's words (spec 7.14): its 12.5 kHz set, then its DMR set, with the receiver on. Its values for 0x40, 0x42 and
		// 0x43 aren't known: the shared table's stay
		{0x15, 0x1100}, {0x32, 0x4495}, {0x3C, 0x0407}, {0x3F, 0x28D0}, {0x59, 0x0A50}, {0x60, 0x1BB7},
		{0x62, 0x1425}, {0x65, 0x2494}, {0x66, 0xEB2E},
		{0x49, 0x0B14}, {0x48, 0x1F3D}, {0x58, 0xBCFD}, {0x41, 0x470F}, {0x33, 0x45F5}, {0x3A, 0x00C9},
		{0x0A, 0x4381}, {0x39, 0x0F24}, {0x44, 0x0AD1}
#else
		{0x33, 0x44A5}, {0x0A, 0x7C20}	// the shared driver's set-up values
#endif
	};
	for (unsigned i = 0; i < sizeof values / sizeof values[0]; ++i)
		if (!at1846s_write(&chip, 0, values[i][0], values[i][1]))
			return false;
	return HD2_DMR_STOCK_WORDS || at1846s_write(&chip, 0, 0x39, reset_r39);
}

// After DMR the next tune writes the whole bandwidth table again (what the chip already holds is skipped): the driver
// puts back only the registers of its own DMR table
static void leave_dmr(void)
{
	if (chip.mode == AT1846S_MODE_DMR)
		chip.bw = -1;
}

bool hd2_rf_tune(uint32_t hz, at1846s_bw_t bw, at1846s_tone_t tone, uint16_t value)
{
	// The shared driver's state writes clear the mute bit. FM is off the speaker
	// throughout, and the chip is muted again until the squelch opens.
	chip_off_speaker();
	receiving = tuned = false;
	forget_sweep();
	voice_back();
	leave_dmr();
	if (fault || !hd2_receive(&rx, hz, AT1846S_MODE_FM, bw) || !mute(!listening) || !audio_values() ||
	    !at1846s_set_rx_tone(&chip, tone, value) || fault) {
		enable(false);
		return false;
	}
	receiving = tuned = true;
#if CONFIG_SPECTRUM_SCOPE
	tuned_hz = hz;
#endif
	return true;
}

bool hd2_rf_tune_dmr(uint32_t hz)
{
	// Not muted: the modem listens to the output that the mute bit stops. The speaker's source stays the codec
	chip_off_speaker();
	receiving = tuned = false;
	forget_sweep();
	voice_back();
#if HD2_TRANSMIT
	dmr_rx_hz = hz;
	dmr_rx_word = at1846s_freq_word(synth(hz));
#endif
	if (fault || !hd2_receive(&rx, hz, AT1846S_MODE_DMR, AT1846S_BW_12K5) || !dmr_values() || fault) {
		enable(false);
		return false;
	}
	receiving = true;
#if CONFIG_SPECTRUM_SCOPE
	tuned_hz = hz;
#endif
	return true;
}

#if CONFIG_SPECTRUM_SCOPE
// The frequency alone, as a burst's end sets it: 0x05 is the same word everywhere here, and 0x49 stays the channel's
static bool sweep_to(uint32_t hz, bool quiet)
{
	uint32_t word = at1846s_freq_word(synth(hz));
	bool uhf = hz >= 400000000u;
	bool ok = at1846s_write_force(&chip, 0, CTRL, at1846s_state_value(chip.bw, AT1846S_STATE_IDLE));
	if (uhf != hrc_pin_read(HD2_UHF)) {
		enable(false);
		band(uhf);
		enable(true);
	}
	return ok && at1846s_write_force(&chip, 0, 0x29, (uint16_t)(word >> 16 & 0x3FFF)) &&
	       at1846s_write_force(&chip, 0, 0x2A, (uint16_t)word) && mute(quiet) && !fault;
}

bool hd2_rf_scope_tune(uint32_t hz)
{
	bool vhf = hz >= 136000000u && hz <= 174000000u, uhf = hz >= 400000000u && hz <= 480000000u;	// hd2_receive's
	if (!receiving || fault || (!vhf && !uhf))
		return false;
	chip_off_speaker();
	swept = true;	// also muted for the modem: a call or a packet passed on the way isn't this channel's
	return sweep_to(hz, true);
}

bool hd2_rf_scope_end(void)
{
	if (!swept)
		return true;
	swept = false;
	return receiving && sweep_to(tuned_hz, tuned && !listening);
}
#endif

#if HD2_TRANSMIT
bool hd2_rf_receiving(void)
{
	return receiving && !fault;
}

// What a transmission changes in the chip beyond the values that every tune writes: kept before it, put back by the next tune
static struct {
	uint8_t reg;
	uint16_t value;
} kept[8];

static bool keep(const uint8_t *regs, unsigned n)
{
	for (unsigned i = 0; i < n; ++i) {
		// Changes nothing, but leaves the register in the driver's cache
		if (!at1846s_modify(&chip, 0, regs[i], 0xFFFF, 0))
			return false;
		kept[i].reg = regs[i];
		kept[i].value = chip.cache[0][regs[i]];
	}
	kept_n = (uint8_t)n;
	return true;
}

static uint16_t voice_59;	// register 0x59 of the voice on air: deviation, then sub-audio
// 7.16 "FM voice". 0x3A bits 14:12 = 4 select the microphone: stock's FM receive value has them, the shared table doesn't
static bool voice_values(at1846s_bw_t bw, at1846s_tone_t tone, uint16_t value, const hd2_mic_t *mic)
{
	static const uint8_t regs[] = {0x3A, 0x4A, 0x4B, 0x4C, 0x4D, 0x4E, 0x59};
	if (!keep(regs, sizeof regs))
		return false;
	uint16_t sub = tone == AT1846S_TONE_NONE || tone == AT1846S_TONE_CTCSS ? mic->ctcss : mic->dcs;
	voice_59 = (uint16_t)(mic->deviation << 6 | sub);
	return at1846s_set_bandwidth(&chip, bw) && at1846s_set_mode(&chip, AT1846S_MODE_FM) && audio_values() &&
	       at1846s_set_tx_tone(&chip, tone, value) &&
	       at1846s_modify(&chip, 0, 0x3A, 0x8FFF, 0x4000) &&
	       at1846s_write(&chip, 0, 0x59, voice_59) &&
	       at1846s_write(&chip, 0, 0x58, tone == AT1846S_TONE_NONE ? 0x840D : 0x8085) &&
	       at1846s_write(&chip, 0, 0x41, (uint16_t)(0x4300 | mic->gain));
}

static void voice_back(void)
{
	bool ok = true;
	for (unsigned i = 0; ok && i < kept_n; ++i)
		ok = at1846s_write(&chip, 0, kept[i].reg, kept[i].value);
	kept_n = 0;	// after a failure the chip is started again
}

bool hd2_rf_voice_words(uint16_t words[4])
{
	static const uint8_t regs[] = {0x41, 0x59, 0x58, 0x3A};
	bool ok = !fault;
	for (unsigned i = 0; ok && i < 4; ++i)
		ok = at1846s_read(&chip, 0, regs[i], &words[i]);
	return ok;
}

// The microphone to the RF chip, only with both amplifiers off as the pins show: the same switch feeds the speaker
static bool open_microphone(void)
{
	if (!hrc_pin_read(HD2_SPEAKER_AMP) || !hrc_pin_read(HD2_ACCESSORY_AMP))
		return false;
	hrc_pin_out(HD2_FM_AUDIO, true);
	return true;
}

// 7.16 "DMR transmit". Radio task: the values of a whole transmission, the receiver still on. The deviation of the chip's own
// audio is 0, since the modem modulates its oscillators. write_us: how long one register write takes here
static uint32_t burst_word;
static uint16_t on_air[8];	// kept[]'s registers during the transmission's bursts

hd2_carrier_t hd2_rf_dmr_begin(uint32_t hz, uint8_t gain, uint16_t *driver, uint32_t *write_us)
{
	static const uint8_t regs[] = {0x0A, 0x33, 0x39, 0x40, 0x41, 0x44, 0x58, 0x59};
	if (!receiving || fault || chip.mode != AT1846S_MODE_DMR || !keep(regs, sizeof regs))
		return HD2_CARRIER_FAILED;
	receiving = false;	// the next tune is a full one
	burst_word = at1846s_freq_word(synth(hz));
	const uint16_t values[][2] = {
		{0x0A, HD2_TX_DRIVER_DMR}, {0x44, 0x0AD1}, {0x33, 0x45F5}, {0x39, 0x0F24}, {0x58, 0xBCFD},
		{0x59, chip.cache[0][0x59] & 0x3F}, {0x41, (uint16_t)(0x4700 | gain)}
	};
	uint32_t from = hal_micros();
	for (unsigned i = 0; i < sizeof values / sizeof values[0]; ++i)
		if (!at1846s_write_force(&chip, 0, values[i][0], values[i][1]))
			return HD2_CARRIER_FAILED;
	for (unsigned i = 0; i < sizeof regs; ++i)
		on_air[i] = chip.cache[0][regs[i]];
	*write_us = (hal_micros() - from) / (sizeof values / sizeof values[0]) + 1;
	if (!at1846s_read(&chip, 0, 0x0A, driver) || fault)
		return HD2_CARRIER_FAILED;
	if (*driver != HD2_TX_DRIVER_DMR)
		return HD2_CARRIER_DRIVER;
	return hrc_pin_read(HD2_SPEAKER_AMP) && hrc_pin_read(HD2_ACCESSORY_AMP) && !hrc_pin_read(HD2_FM_AUDIO) ?
	       HD2_CARRIER_ON : HD2_CARRIER_SPEAKER;
}

// Radio task, no burst on: the values to receive a repeater with, as a tune left them, or the bursts' again. 0x40 is with the bursts
bool hd2_rf_dmr_listen(bool listen)
{
	bool ok = !fault;
	for (unsigned i = 0; ok && i < kept_n; ++i)
		ok = kept[i].reg == 0x40 || at1846s_write(&chip, 0, kept[i].reg, listen ? kept[i].value : on_air[i]);
	return ok;
}

// Radio task, the transmission over, no burst on: the chip receives since the last burst's end, or never stopped. Its words are
// put back and that is all
bool hd2_rf_dmr_resume(uint32_t hz)
{
	if (fault || chip.mode != AT1846S_MODE_DMR || hz != dmr_rx_hz || !kept_n || !hd2_rf_dmr_listen(true))
		return false;
	kept_n = 0;
	band(hz >= 400000000u);
	enable(true);	// the end of the transmission left every pin in its safe state
	receiving = true;
	return true;
}

// The RF task, each burst: HD2_BURST_WRITES register writes, then the pins (tx_full.c)
bool hd2_rf_burst_on(void)
{
	uint32_t word = burst_word;
	enable(false);
	bool ok = at1846s_write_force(&chip, 0, 0x40, 0x0030) && at1846s_write_force(&chip, 0, CTRL, 0x4006) &&
		  at1846s_write(&chip, 0, 0x05, AT1846S_R05_NORMAL) &&
		  at1846s_write_force(&chip, 0, 0x29, (uint16_t)(word >> 16 & 0x3FFF)) &&
		  at1846s_write_force(&chip, 0, 0x2A, (uint16_t)word);
	if (ok) {
		armed = 0x4046;		// for this burst's one write
		ok = at1846s_write_force(&chip, 0, CTRL, 0x4046);
	}
	armed = 0;
	return ok && !fault;
}

bool hd2_rf_burst_off(void)
{
	uint32_t word = dmr_rx_word;
	bool ok = !fault && at1846s_write_force(&chip, 0, CTRL, 0x6006) &&
		  at1846s_write_force(&chip, 0, 0x29, (uint16_t)(word >> 16 & 0x3FFF)) &&
		  at1846s_write_force(&chip, 0, 0x2A, (uint16_t)word) && at1846s_write_force(&chip, 0, CTRL, 0x6026) &&
		  at1846s_write_force(&chip, 0, 0x40, 0x0031);
	if (ok) {
		band(dmr_rx_hz >= 400000000u);
		enable(true);
	}
	return ok;
}

// Key-up steps 1 and 2 (7.16). As stock, the chip keeps its FM receive values: audio_values, written again whatever the
// cache holds. 0x0A, believed to set the chip's own transmit driver, is then read from the chip: the shared driver starts
// it at 0x7C20, near full. Without voice there is no sub-audio, and the microphone's path stays closed: silence() left the
// audio source on the codec, whose line out is off
hd2_carrier_t hd2_rf_carrier(uint32_t hz, const hd2_voice_t *voice, uint16_t *driver)
{
	silence();
	receiving = tuned = false;
	enable(false);
	if (fault || chip.mode != AT1846S_MODE_FM || chip.bw < 0 || !at1846s_set_state(&chip, AT1846S_STATE_IDLE))
		return HD2_CARRIER_FAILED;
	bool ready = voice_values(voice->bw, voice->tone, voice->value, &voice->mic);
	if (!ready || !at1846s_set_freq(&chip, synth(hz), hz) || !at1846s_read(&chip, 0, 0x0A, driver) || fault)
		return HD2_CARRIER_FAILED;
	if (*driver != HD2_TX_DRIVER)
		return HD2_CARRIER_DRIVER;
	if (!open_microphone())
		return HD2_CARRIER_SPEAKER;
	armed = at1846s_state_value(chip.bw, AT1846S_STATE_FM_TX);
	bool ok = at1846s_set_state(&chip, AT1846S_STATE_FM_TX);
	armed = 0;
	return ok && !fault ? HD2_CARRIER_ON : HD2_CARRIER_FAILED;
}

#if HD2_FM_TONES
// While a tone goes out within voice. The voice deviation alone, one write: 0x30, the frequency and the sub-audio stay
bool hd2_rf_voice_deviation(bool on)
{
	return !fault && at1846s_write_force(&chip, 0, 0x59, on ? voice_59 : voice_59 & 0x3F) && !fault;
}
#endif

#if CONFIG_SUBTONE && HD2_APRS_TX
// 7.23, a DCS transmission's turn-off tail: 134.4 Hz from the chip's tone generator, and bit 11 of 0x30. Only while the chip
// transmits FM, so it keys nothing. Off: as it was keyed
static uint16_t code_4a, code_4d;
bool hd2_rf_voice_tail(bool on)
{
	uint16_t send = at1846s_state_value(chip.bw, AT1846S_STATE_FM_TX);
	if (fault || chip.state != AT1846S_STATE_FM_TX)
		return false;
	bool ok = true;
	if (on) {
		code_4a = chip.cache[0][0x4A];
		code_4d = chip.cache[0][0x4D];
		ok = at1846s_write_force(&chip, 0, 0x4A, 0x3480) && at1846s_write_force(&chip, 0, 0x4D, 0x3480);
	}
	armed = on ? send | 0x0800 : send;
	ok = ok && at1846s_write_force(&chip, 0, CTRL, on ? send | 0x0800 : send);
	armed = 0;
	return ok && (on || (at1846s_write_force(&chip, 0, 0x4A, code_4a) && at1846s_write_force(&chip, 0, 0x4D, code_4d))) && !fault;
}
#endif

#if HD2_APRS_TX
// 7.20. A packet is modulated as a DMR burst is, by the modem on the chip's oscillators, so the chip holds exactly what a
// burst holds: its DMR receive set, then a transmission's words with its own deviation at 0, then one burst's key-up. The
// microphone's switch stays shut. The next tune of FM writes everything back, as after DMR
hd2_carrier_t hd2_rf_packet(uint32_t hz, uint8_t gain, uint16_t *driver)
{
	uint32_t write_us;
	if (!hd2_rf_tune_dmr(hz))
		return HD2_CARRIER_FAILED;
	hd2_carrier_t rf = hd2_rf_dmr_begin(hz, gain, driver, &write_us);
	return rf != HD2_CARRIER_ON || hd2_rf_burst_on() ? rf : HD2_CARRIER_FAILED;
}
#endif

bool hd2_rf_transmitting(uint16_t *control)
{
	return !fault && at1846s_read(&chip, 0, CTRL, control) && (*control & 0xE0) == 0x40;
}
#endif

#if CONFIG_BATTERY_SAVE
// 7.23: bit 2 of 0x30 is the chip's power. Only an FM receiver that nobody hears sleeps, and nothing else here may run before the
// wake (radio_full.c)
static uint32_t slept_at;
bool hd2_rf_sleep(void)
{
	if (!tuned || fault || swept || listening || playing == HD2_SOUND_FM)
		return false;
	slept_at = hal_millis();
	return at1846s_write_force(&chip, 0, CTRL, (at1846s_state_value(chip.bw, AT1846S_STATE_RX) | MUTED) & ~4u) && !fault;
}

bool hd2_rf_wake(void)
{
	while (hal_millis() - slept_at < 11)	// its 10 ms to fall asleep
		hal_delay_ms(1);
	bool ok = !fault && mute(true);
	hal_delay_ms(20);
	return ok && !fault;
}
#endif

bool hd2_rf_read(uint8_t *signal, uint8_t *noise, uint16_t *flags)
{
	return receiving && !fault && at1846s_read_signal(&chip, signal, noise) &&
	       at1846s_read_flags(&chip, flags) && !fault;
}

bool hd2_sound(hd2_sound_t source)
{
#if CONFIG_BT_AUDIO
	bool none = hd2_bt_accessory();
#else
	bool none = hrc_pin_read(HD2_ACCESSORY_DETECT);
#endif
	if (source == HD2_SOUND_FM && (!tuned || fault || swept))
		source = HD2_SOUND_OFF;
	bool to_headset = hd2_bt_headset();
	if (source == playing && (source == HD2_SOUND_OFF || (to_headset == headset && (headset || none == built_in))))
		return source != HD2_SOUND_OFF;
	silence();
	if (source == HD2_SOUND_OFF || (source == HD2_SOUND_FM && fault))
		return false;
	built_in = none;
#if CONFIG_BT_AUDIO
	headset = to_headset;
#endif
	if (source == HD2_SOUND_FM) {
		hrc_pin_out(HD2_FM_AUDIO, true);
		if (!mute(false))
			return false;
	} else if (source == HD2_SOUND_CODEC) {
		LINEOUT_CTRL = 1;
	}	// the broadcast receiver: both as silence() left them
	open_output();
	playing = source;
	return true;
}
#endif
