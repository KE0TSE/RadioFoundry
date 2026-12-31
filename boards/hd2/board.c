// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
// Ailunce HD2 V2 GPS hardware bring-up. Default build is receive-only, without storage.
#include "board.h"
#include "config.h"
#include "modem/hrc7000/hrc7000.h"
#include "platform.h"
#include "ui_io.h"
#include "receiver.h"
#if HD2_TX_BENCH
#include "fm_tx.h"
static hd2_fm_tx_t transmitter;
static void tx_off(void);
#endif
#if HD2_DMR_TX
static volatile bool dmr_tx_armed, dmr_tx_stopped, dmr_tx_fault;
#if HD2_DMR_TX_BENCH
static volatile uint16_t dmr_tx_left_ms;
#endif
static bool dmr_tx_live(void);
static bool dmr_tx_disarm(void);
#endif
#include "power_hd2.h"
#include "bus/i2c_gpio/i2c_gpio.h"
#include "hal_time.h"
#include "debuglink/dl_fmt.h"
#if CONFIG_DEBUGLINK && CONFIG_DIAG && CONFIG_DMR && defined(HD2_DMR_AF_TEST)
#include "radio/radio.h"
#endif
#if CONFIG_DMR
#include "audio_pcm.h"
#include "dmr_glue.h"
#include "vocoder.h"
#if HD2_DMR_TX
static const hrc_rfburst_board_t dmr_burst;
#endif
#endif

extern const hal_display_t hd2_display;
extern const hal_input_t hd2_input;
extern const keymap_entry_t hd2_keymap[KEY_COUNT];
extern const uint8_t hd2_side_keys[HD2_SIDE_KEY_COUNT];
extern const char *const hd2_side_key_names[HD2_SIDE_KEY_COUNT];

#define PIN_GPS_POWER		47u	// PTB15, active high
#define GPS_UART_MUX		((1u << 11) | (1u << 12))	// PTA11/12

// UART2 at 9600 and GPS power wiring: fenfir/hd2_infodump, Developer Handbook ch. 10.
static const hrc_gps_cfg_t gps_cfg = {
	.uart_base = UART2_BASE,
	.irq = IRQ_UART2,
	.power_pin = PIN_GPS_POWER,
	.power_on_level = true,
	.rxd_mux_clear = GPS_UART_MUX,
	.listen_ms = 30000u,
};

HRC_RAMFUNC void board_rf_safe(void)
{
	DAC_DATA_B = 0;
	DAC_PD_CTRL |= DAC_B_OFF;
	hrc_barrier();
}

static void modem_idle(void)
{
	REG32(HRC7000_REG_BASE + C7_FM_PTT) = 0;
	REG32(HRC7000_REG_BASE + C7_LAYER2_TXRX_CTRL) = 0;
	hrc_barrier();
}

#define SCL 7u
#define SDA 8u
#define RF_ADDR 0x71u
#define ANALOG_PATH 49u	// PTB17
#define AUDIO_B4 36u	// PTB4, high during loud audio on this V2 GPS
#define ROUTE_OFF 42u	// PTB10, low connects the selected source
#define BAT_ADC 2u

static hd2_switch_t knob;
static volatile bool shutting_down;

void board_early_init(void)
{
	knob = hd2_switch_init(REG32(GPIOB_BASE + GPIO_DDR), REG32(GPIOB_BASE + GPIO_DR));
	board_rf_safe();
	modem_idle();
	hrc_pin_out(PIN_GPS_POWER, false);
}

#if HD2_STORAGE
// Only the final 2 MiB of the 64 MiB data chip. All earlier writes fail in the SPI HAL.
static const hal_flash_map_t map = {
	.openfw_eeprom = 0x03E00000u,
	.settings_addr = 0x03E10000u, .settings_size = 0x8000u,
	.journal_addr = 0x03E18000u,
	.openfw_flash = 0x03E20000u, .openfw_end = 0x04000000u,
};
static const hrc_flash_cfg_t flash_cfg = {
	.cs_pin = 18, .write_floor = 0x03E00000u, .map = &map, .w25q512 = true,
};
#endif

void board_init(void)
{
#if HD2_STORAGE
	hrc_pin_out(18, true);
	IO_DIPLEX1 = (IO_DIPLEX1 & ~0x1FFu) | 7u;
	hrc_flash_spi0_configure(&flash_cfg);
	(void)hrc_flash_spi0.init();
#endif
	hrc_pin_in(SCL);
	hrc_pin_in(SDA);
	IO_DIPLEX0 |= (1u << SCL) | (1u << SDA);
	hrc_pin_out(AUDIO_B4, true);
	hrc_pin_out(ROUTE_OFF, true);
	hrc_pin_out(ANALOG_PATH, false);
	hrc_adc_init();
	hrc_gps_init(&gps_cfg);
}

static bool switch_on(void)
{
	return hd2_switch_sample(&knob, hrc_pin_read(HD2_PIN_SWITCH));
}

static void latch(bool on)
{
	// Never configure a new output. Only release the loader's existing
	// latch on a confirmed OFF. Leave timed auto power-off to the core.
	if (on || knob.off_samples < 3 || !knob.permitted)
		return;
	uint32_t irq = hrc_irq_save();
	shutting_down = true;
	board_rf_safe();
	modem_idle();
	hrc_pin_write(AUDIO_B4, true);
	hrc_pin_write(ROUTE_OFF, true);
	hrc_pin_write(PIN_GPS_POWER, false);
	hrc_pin_write(HD2_PIN_HOLD, false);
	hrc_barrier();
	hrc_irq_restore(irq);
	// A powered accessory may keep the CPU alive. Reboot only after
	// three stable ON samples. On battery the supply should already be gone.
	unsigned stable = 0;
	while (stable < 3) {
		hal_delay_ms(100);
		stable = hrc_pin_read(HD2_PIN_SWITCH) ? 0 : stable + 1;
	}
	hrc_pin_write(HD2_PIN_HOLD, true);
	hrc_restart();
}

// The radio state machine calls both status LEDs unconditionally at startup.
// Leave the pins alone until the HD2 LED wiring has been checked.
static void idle_led(uint8_t which, bool on)
{
	(void)which;
	(void)on;
}

// No MCU knob-position reading. The physical pot remains in series
// with the receiver's adjustable gain (Settings > Sound > Volume).
static int8_t volume_position(void) { return -1; }

static const hal_power_t power = {
	.volume = volume_position,
	.latch = latch,
	.switch_on = switch_on,
	.led = idle_led,
};

// Open drain on both wires. The shared driver never waits on the peripheral.
static void line(uint8_t pin, bool high)
{
	if (high)
		hrc_pin_in(pin);
	else
		hrc_pin_out(pin, false);
}

static void scl(bool high) { line(SCL, high); }
static void sda(bool high) { line(SDA, high); }
static bool data_high(void) { return hrc_pin_read(SDA); }

static const i2c_gpio_t i2c = {
	.scl = scl, .sda = sda, .sda_in = data_high, .delay_us = hal_delay_us, .half_us = 5,
};

static uint32_t bus_failure;

static bool read_reg(void *ctx, uint8_t reg, uint16_t *value)
{
	(void)ctx;
	uint8_t b[2];
	if (!i2c_gpio_write_read(&i2c, RF_ADDR, &reg, 1, b, sizeof(b))) {
		if (!bus_failure)
			bus_failure = 0x1000000u | ((unsigned)reg << 16);
		return false;
	}
	*value = (uint16_t)((b[0] << 8) | b[1]);
	return true;
}

static bool write_reg(void *ctx, uint8_t reg, uint16_t value)
{
	(void)ctx;
	uint8_t b[] = { reg, (uint8_t)(value >> 8), (uint8_t)value };
	bool permitted = hd2_receive_word(reg, value);
#if HD2_TX_BENCH
	if (reg == 0x30 && (value == 0x4046 || value == 0x40c6)) {
		permitted = transmitter.armed && !transmitter.stopped && !shutting_down &&
			    !hrc_pin_read(HD2_PIN_PTT) && !hrc_pin_read(HD2_PIN_SWITCH);
#if HD2_DMR_TX
		permitted |= value == 0x4046 && dmr_tx_live();
#endif
		if (!permitted && transmitter.armed) {
			transmitter.blocked = true; // PTT released before the bus transaction
			return false;
		}
	}
#endif
	bool ok = permitted && i2c_gpio_write(&i2c, RF_ADDR, b, sizeof(b));
	if (!ok && !bus_failure)
		bus_failure = 0x2000000u | ((unsigned)reg << 16) | value;
	return ok;
}

static const at1846s_bus_t bus = { .read = read_reg, .write = write_reg, .delay_ms = hal_delay_ms };
static hd2_receiver_t receiver;
static hrc7000_t modem;
static radio_mode_t selected;
static volatile bool want_audio, pcm_active, signal_valid;
static volatile bool fm_muted;
static uint8_t audio_path;
static bool analog_selected, gate_open, b4_low;
#if CONFIG_DEBUGLINK && CONFIG_DIAG && CONFIG_DMR && defined(HD2_DMR_AF_TEST)
static bool pcm_b4_high;
static uint8_t pcm_gain_db;
enum { CODEC_CYCLE_PENDING = 1, CODEC_CYCLE_BUSY, CODEC_CYCLE_REFUSED, CODEC_CYCLE_OK, CODEC_CYCLE_FAILED };
static volatile uint32_t codec_cycle_result;
#endif
static uint32_t fm_opens, fm_closes, last_close, brief_gaps;
enum { KEEP_AMP = 1, KEEP_GATE, BOTH_SWITCH, GATE_ONLY, SOURCE_SQL, SOURCE_FIXED, GAIN_SQL, STAGED_SQL, CHIP_SQL };
static volatile uint8_t strategy = CHIP_SQL, requested_strategy = CHIP_SQL;
static bool connecting;

static void route(void)
{
	uint32_t irq = hrc_irq_save();
	bool fm = !shutting_down && selected == RADIO_MODE_FM;
	bool audible = fm && signal_valid && want_audio && !fm_muted;
	bool by_source = strategy == SOURCE_SQL || strategy == SOURCE_FIXED;
	bool idle = fm && signal_valid && !want_audio && !pcm_active && !fm_muted;
	// Mode 7 uses exactly mode 2's GPIO pattern. Apply attenuation on
	// the radio task before connecting the path. PCM callbacks only route.
	bool warm = fm && signal_valid && connecting && !fm_muted;
	bool analog = fm && (audible || warm || (!pcm_active && !by_source));
	uint8_t next = shutting_down || warm ? 0 : audible ? 1 : pcm_active ? 2 : 0;
#if HD2_TX_BENCH
	if (transmitter.armed)
		next = 0;
#endif
	bool pcm_low = next == 2;
#if CONFIG_DEBUGLINK && CONFIG_DIAG && CONFIG_DMR && defined(HD2_DMR_AF_TEST)
	pcm_low = pcm_low && !pcm_b4_high;
#endif
	bool low = pcm_low || (audible && strategy != GATE_ONLY && strategy != SOURCE_FIXED) ||
		   (idle && strategy == KEEP_AMP);
	bool gate = next || warm || (idle && (strategy == KEEP_GATE || strategy == GAIN_SQL ||
					      strategy == CHIP_SQL || by_source));
	if (audio_path == 1 && next != 1) {
		fm_closes++;
		last_close = hal_millis();
	}
	if (next == 1 && audio_path != 1) {
		fm_opens++;
		if (fm_closes && hal_millis() - last_close < 250u)
			brief_gaps++;
	}
	// Keep B10 connected for a key tone on the two continuous FM paths.
	// Change the source with B4 high. Retunes and faults still disconnect.
	bool change = analog_selected != analog;
	bool continuous = strategy == GAIN_SQL || strategy == CHIP_SQL;
	bool retain = fm && signal_valid && !fm_muted && gate &&
		      (continuous || (by_source && !pcm_active && audio_path != 2));
#if CONFIG_DEBUGLINK && CONFIG_DIAG && CONFIG_DMR && defined(HD2_DMR_AF_TEST)
	// On the GPS bench unit, pulsing B10 disconnected can leave the speaker
	// quiet after reconnecting. Keep the already-open switch connected while
	// CHIP_SQL hands off between receive paths. B4 still follows the audio.
	bool keep_connected = gate_open && strategy == CHIP_SQL && !shutting_down && !transmitter.armed;
	gate |= keep_connected;
	retain |= keep_connected;
#endif
	if (b4_low && (!low || change)) {
		hrc_pin_write(AUDIO_B4, true);
		b4_low = false;
	}
	if (gate_open && (!gate || (change && !retain))) {
		hrc_pin_write(ROUTE_OFF, true);
		gate_open = false;
	}
	if (change) {
		hrc_pin_write(ANALOG_PATH, analog);
		analog_selected = analog;
	}
	if (gate && !gate_open) {
		hrc_pin_write(ROUTE_OFF, false);
		gate_open = true;
	}
	if (low && !b4_low) {
		hrc_pin_write(AUDIO_B4, false);
		b4_low = true;
	}
	audio_path = next;
	hrc_irq_restore(irq);
}

// Called only by the radio task. Never run I2C in a PCM callback,
// a UI callback or with interrupts masked. Retry failed writes on status.
static void sync_audio(bool on)
{
	uint8_t mode = requested_strategy;
	bool ready = !shutting_down && selected == RADIO_MODE_FM && signal_valid;
	// Mode 8 idles with B10 disconnected (4) and the receiver at minimum
	// gain (7). Reconnect at minimum before restoring speech. B4 stays high
	// during the short lead, as on the measured mode 7 idle path.
	if (ready && mode == STAGED_SQL && on && receiver.volume_step && audio_path != 1) {
		ready = hd2_receiver_attenuate(&receiver, true);
		if (ready) {
			uint32_t psr = hrc_irq_save();
			strategy = mode;
			want_audio = false;
			fm_muted = false;
			connecting = true;
			route();
			hrc_irq_restore(psr);
			hal_delay_ms(6);
		}
	}
	// Mode 9 retains mode 7's B10 connection. Mute before lowering gain,
	// and restore the selected level before unmuting. Leaving mode 9
	// clears the chip mute even if no call arrives.
	bool mute = mode == CHIP_SQL && !on;
	bool quiet = !on && (mode == GAIN_SQL || mode == STAGED_SQL || mode == CHIP_SQL);
	bool ok = ready && !shutting_down &&
		  (!mute || hd2_receiver_mute(&receiver, true)) &&
		  hd2_receiver_attenuate(&receiver, quiet) &&
		  (mute || hd2_receiver_mute(&receiver, false));
	uint32_t irq = hrc_irq_save();
	connecting = false;
	strategy = mode;
	want_audio = on;
	fm_muted = !ok || receiver.volume_step == 0;
	route();
	hrc_irq_restore(irq);
}

static void volume(uint8_t percent)
{
	if (shutting_down)
		return;
	bool staged = strategy == STAGED_SQL && selected == RADIO_MODE_FM && audio_path != 1;
	if (staged)
		receiver.attenuated = true;
	bool ok = hd2_receiver_volume(&receiver, percent);
	if (ok && (staged || strategy == CHIP_SQL)) {
		sync_audio(want_audio);
		return;
	}
	fm_muted = !ok || receiver.volume_step == 0;
	route();
}

static void audio(bool on)
{
	sync_audio(on);
}

#if CONFIG_DMR
static void pcm(bool on)
{
	// The audio task repeats the callback while feeding the prompt FIFO.
	// Selecting the codec alone does not enable playback of queued samples.
	uint32_t irq = hrc_irq_save();
#if HD2_TX_BENCH
	if (transmitter.armed)
		on = false;
#endif
	if (pcm_active != on) {
		pcm_active = on;
		hrc_audio_pcm_ring(&modem, on);
		route();
	}
	hrc_irq_restore(irq);
}

#if !HD2_DMR_TX
static void block_switch(bool tx)
{
	(void)tx;
	board_rf_safe();
}
#endif

static const hrc_dmr_board_t hooks = {
#if HD2_DMR_TX
	.burst = &dmr_burst,
#else
	.rf_switch = block_switch, .pa_on = board_rf_safe, .pa_delay_us = 28000u,
#endif
};
#endif

static void init_radio(void)
{
	board_rf_safe();
#ifdef HD2_DMR_AF_TEST
	// Use the platform's analog reset and try its usual DAC C bias on the AF ADC.
	// The HD2's bias wiring and level still need to be checked on the bench.
	IO_DIPLEX2 &= ~IO_DIPLEX2_DAC_C;
	hrc_modem_analog_init(1762u);
	board_rf_safe();
#endif
	hrc7000_attach(&modem, (volatile uint32_t *)HRC7000_REG_BASE, (volatile uint8_t *)HRC7000_BUF_BASE);
	hrc7000_power_on_init(&modem, 128, 0);
	_Static_assert(HD2_PCM_LINEOUT == 1 || HD2_PCM_LINEOUT == 2 || HD2_PCM_LINEOUT == 3,
		       "Select a valid HD2 codec line output");
	hrc7000_wr(&modem, C7_LINEOUT_CTRL, HD2_PCM_LINEOUT);
	modem_idle();
#if CONFIG_DMR
	hrc_dmr_board_init(&modem, &hooks);
	hrc_audio_pcm_attach(&modem, pcm);
#endif
	selected = RADIO_MODE_FM;
	route();
	if (hrc_pin_read(SCL) && data_high())
		(void)hd2_receiver_start(&receiver, &bus);
	else
		receiver.errors++;
	board_rf_safe();
}

static void set_mode(radio_mode_t mode)
{
#if HD2_TX_BENCH
	if (transmitter.armed)
		tx_off();
#endif
	if (selected == mode)
		return;
#if HD2_DMR_TX
	(void)dmr_tx_disarm();
#endif
	signal_valid = false;
	route();
#if CONFIG_DMR
	if (selected == RADIO_MODE_DMR)
		hrc_dmr_leave();
	if (mode == RADIO_MODE_DMR) {
		hrc7000_dmr_enter(&modem, hrc7000_mod_bias(128, HRC7000_MODCAL_DEFAULT), 0);
		hrc_dmr_enter();
	} else
#endif
		hrc7000_fm_idle(&modem);
	selected = mode;
	route();
	board_rf_safe();
}

#if HD2_RESTORE_RX
static radio_bw_t last_rx_width;
static subtone_t last_rx_tone;
static uint32_t resumed_calls;
#endif

static bool rx(uint32_t frequency, radio_bw_t bandwidth, const subtone_t *tone)
{
#if HD2_TX_BENCH
	if (transmitter.armed)
		tx_off();
#endif
#if HD2_DMR_TX
	(void)dmr_tx_disarm();
#endif
	signal_valid = false;
	route();
	uint8_t mode = requested_strategy;
	receiver.attenuated = mode == STAGED_SQL || ((mode == GAIN_SQL || mode == CHIP_SQL) && !want_audio);
	if (shutting_down || !hd2_receiver_tune(&receiver, selected, frequency, bandwidth, tone))
		return false;
#if HD2_RESTORE_RX
	last_rx_width = bandwidth;
	last_rx_tone = tone ? *tone : (subtone_t){0};
#endif
#if CONFIG_DMR
	if (selected == RADIO_MODE_DMR)
		hrc_dmr_rx_restart();
	else
#endif
	{
		fm_muted = receiver.volume_step == 0;
		hrc7000_fm_rx(&modem, bandwidth == RADIO_BW_25K);
		hrc7000_audio_bits(&modem, 0, C7_AUDIO_FM_PLAY);
	}
	board_rf_safe();
	return true;
}

#if HD2_TX_BENCH
#include "fm_tx_board.inc"
#else
static bool tx(uint32_t frequency, radio_bw_t bandwidth, uint8_t level, const subtone_t *tone)
{
	(void)frequency;
	(void)bandwidth;
	(void)level;
	(void)tone;
	board_rf_safe();
	return false;
}
#endif

#if CONFIG_DEBUGLINK && CONFIG_DIAG && CONFIG_DMR && defined(HD2_DMR_AF_TEST)
static bool codec_cycle_ready(void)
{
	return !shutting_down && selected == RADIO_MODE_FM && signal_valid && !pcm_active &&
	       radio_get_state() == RS_IDLE && hrc_pin_read(HD2_PIN_PTT) &&
	       (modem.audio_ctl & (C7_AUDIO_PCM_MIC | C7_AUDIO_RING_PLAY)) == 0;
}

// Run on the radio task so no PTT or tune can start during the power cycle.
// HR_C7000 User Guide, sections 6.4.2 and 6.5.2.12. Leave the FM speaker route alone.
static void codec_power_cycle(void)
{
	enum { POWER_DOWN = 1u << 0, SLEEP = 1u << 1, STANDBY = 1u << 4, SOFT_MUTE = 1u << 7 };
	static const uint8_t regs[] = { C7_CODEC_CR_DAC, C7_CODEC_CR_ADC, C7_CODEC_AICR_DAC, C7_CODEC_AICR_ADC };
	codec_cycle_result = CODEC_CYCLE_BUSY;
	uint8_t active = hrc7000_codec_rd(&modem, C7_CODEC_CR_VIC);
	if (!codec_cycle_ready() || (active & (POWER_DOWN | SLEEP)) != 0) {
		codec_cycle_result = CODEC_CYCLE_REFUSED;
		return;
	}
	uint8_t saved[sizeof regs];
	for (size_t i = 0; i < sizeof regs; ++i)
		saved[i] = hrc7000_codec_rd(&modem, regs[i]);
	hrc7000_codec_mute(&modem, true, true);
	hal_delay_ms(25);
	uint8_t down = active | SLEEP | POWER_DOWN;
	hrc7000_codec_wr(&modem, C7_CODEC_CR_VIC, down);
	for (size_t i = 0; i < sizeof regs; ++i)
		hrc7000_codec_wr(&modem, regs[i], hrc7000_codec_rd(&modem, regs[i]) | STANDBY);
	hal_delay_ms(350);
	uint8_t observed = hrc7000_codec_rd(&modem, C7_CODEC_CR_VIC);
	bool ok = observed == down;
	for (size_t i = 0; i < sizeof regs; ++i)
		ok &= (hrc7000_codec_rd(&modem, regs[i]) & STANDBY) != 0;

	hrc7000_codec_wr(&modem, C7_CODEC_CR_VIC, active | SLEEP);
	hal_delay_ms(100);
	hrc7000_codec_wr(&modem, C7_CODEC_CR_VIC, active);
	hrc7000_codec_wr(&modem, C7_CODEC_AICR_DAC, saved[2]);
	hrc7000_codec_wr(&modem, C7_CODEC_AICR_ADC, saved[3]);
	hrc7000_codec_wr(&modem, C7_CODEC_CR_DAC, saved[0] | SOFT_MUTE);
	hrc7000_codec_wr(&modem, C7_CODEC_CR_ADC, saved[1] | SOFT_MUTE);
	hal_delay_ms(100);
	hrc7000_codec_wr(&modem, C7_CODEC_CR_DAC, saved[0]);
	hrc7000_codec_wr(&modem, C7_CODEC_CR_ADC, saved[1]);
	uint8_t restored = hrc7000_codec_rd(&modem, C7_CODEC_CR_VIC);
	ok &= restored == active;
	for (size_t i = 0; i < sizeof regs; ++i)
		ok &= hrc7000_codec_rd(&modem, regs[i]) == saved[i];
	codec_cycle_result = (ok ? CODEC_CYCLE_OK : CODEC_CYCLE_FAILED) |
		((uint32_t)active << 8) | ((uint32_t)observed << 16) | ((uint32_t)restored << 24);
}
#endif

static void status(radio_status_t *result)
{
	static uint32_t last_check;
#if HD2_DMR_TX
	if (dmr_tx_armed) {
		// The high-priority burst task owns the bit-banged bus while armed.
		// No polling can interrupt a transaction or change its register page.
		if (dmr_tx_stopped) {
			hrc_dmr_tx_drop();
			tx_off();
		}
		*result = (radio_status_t){ .rssi_dbm = -140, .noise = 255 };
		return;
	}
#endif
#if HD2_TX_BENCH
	if (transmitter.armed)
		hd2_fm_poll(&transmitter, &receiver, &hw);
#endif
	signal_valid = hd2_receiver_status(&receiver, result);
#if CONFIG_DEBUGLINK && CONFIG_DIAG && CONFIG_DMR && defined(HD2_DMR_AF_TEST)
	if (codec_cycle_result == CODEC_CYCLE_PENDING)
		codec_power_cycle();
#endif
	sync_audio(want_audio);
	// Refresh readbacks on the RF task, never on the UI task.
	if (signal_valid && selected == RADIO_MODE_FM && hal_millis() - last_check >= 500u) {
		last_check = hal_millis();
		if (!at1846s_read(&receiver.chip, 0, 0x44, &receiver.gain) ||
		    !at1846s_read(&receiver.chip, 0, 0x58, &receiver.filter)) {
			receiver.gain = receiver.filter = 0xffffu;
			receiver.errors++;
		}
	}
}

#if CONFIG_DIAG
// Channel mode only. No flash writes and no RF tuning on key presses.
static bool diag_digit(uint8_t digit)
{
	if (digit < KEEP_AMP || digit > CHIP_SQL || shutting_down || selected != RADIO_MODE_FM)
		return false;
	requested_strategy = digit;
	return true;
}

// Tools > Diagnostics. GPIO_EXT is live, receiver registers are sampled
// by the RF task only. No board I/O or decoder resets on menu entry.
static bool diag_line(uint8_t i, char *buf, uint8_t len)
{
#if CONFIG_DMR
	if (selected == RADIO_MODE_DMR) {
		if (i == 1) {
			dl_fmt(buf, len, "mode %02X L2 %02X RX %02X",
			       (unsigned)hrc7000_rd(&modem, C7_WORK_MODE),
			       (unsigned)hrc7000_rd(&modem, C7_LAYER2_CONTROL),
			       (unsigned)hrc7000_rd(&modem, C7_LAYER2_TXRX_CTRL));
			return true;
		}
		if (i == 2) {
			dl_fmt(buf, len, "AF %04X filt %04X", (unsigned)receiver.gain,
			       (unsigned)receiver.filter);
			return true;
		}
		if (i == 3) {
			dl_fmt(buf, len, "RF %08X ADC %04X", (unsigned)hrc7000_rd(&modem, C7_RF_MODE),
			       (unsigned)hrc7000_rd(&modem, C7_ADC_CONTROL));
			return true;
		}
		if (i != 0)
			return hrc_dmr_stats_line(i - 4u, buf, len);
		uint32_t phase = hrc7000_rd(&modem, C7_PHASE_OUT);
		dl_fmt(buf, len, "ph %ld/%ld RSSI %u", (long)((int32_t)(phase << 2) >> 18),
			(long)((int32_t)(phase << 18) >> 18), (unsigned)receiver.signal);
		return true;
	}
#endif
	hal_encoder_stats_t e = {0};
	uint32_t port = REG32(GPIOB_BASE + GPIO_EXT);
	switch (i) {
	case 0: dl_fmt(buf, len, "FM%u B17=%u B10=%u B4=%u", (unsigned)(audio_path == 1),
			(unsigned)((port >> 17) & 1u), (unsigned)((port >> 10) & 1u),
			(unsigned)((port >> 4) & 1u)); break;
	case 1: dl_fmt(buf, len, "Gain %u/16 ctrl %04X", (unsigned)receiver.volume_step,
			receiver.control_valid ? (unsigned)receiver.control : 0xffffu); break;
	case 2: dl_fmt(buf, len, "AF %04X filt %04X", (unsigned)receiver.gain, (unsigned)receiver.filter); break;
	case 3: dl_fmt(buf, len, "mode %u gaps<250ms %u", (unsigned)strategy, (unsigned)brief_gaps); break;
	case 4:
		hd2_input.encoder_stats(&e);
		dl_fmt(buf, len, "edges %u lost %u", (unsigned)e.transitions, (unsigned)e.illegal); break;
	case 6: dl_fmt(buf, len, "open %u close %u", (unsigned)fm_opens, (unsigned)fm_closes); break;
	case 5: dl_fmt(buf, len, "RF err %u hold %u", (unsigned)receiver.errors, (unsigned)knob.permitted); break;
	default: return false;
	}
	return true;
}
#endif

#if CONFIG_DEBUGLINK
#if CONFIG_DIAG && CONFIG_DMR && defined(HD2_DMR_AF_TEST)
// Chip 1 exposes the modem registers used by the HD2 AF and speaker tests.
// Chip 2 holds the bench settings for PCM playback and the codec power-cycle test.
static bool dmr_bench_reg(uint8_t chip, uint8_t page, uint8_t reg, uint32_t *value, bool write)
{
	uint16_t offset = ((uint16_t)page << 8) | reg;
	if (chip == 2 && page == 0 && reg == 2) {
		if (write) {
			if (*value != 1 || !codec_cycle_ready() || codec_cycle_result == CODEC_CYCLE_PENDING ||
			    codec_cycle_result == CODEC_CYCLE_BUSY)
				return false;
			codec_cycle_result = CODEC_CYCLE_PENDING;
		}
		*value = codec_cycle_result;
		return true;
	}
	bool audio_setting = chip == 2 && page == 0 && reg <= 1;
	bool modem_setting = chip == 1 &&
		(offset == C7_RF_MODE || offset == C7_PHASE_OUT || offset == C7_LINEOUT_CTRL ||
		 offset == C7_AUDIO_CONTROL);
	if (!audio_setting && !modem_setting) {
		return false;
	}
	if (write && (shutting_down || pcm_active || !signal_valid ||
	    selected != RADIO_MODE_DMR || radio_get_state() != RS_IDLE ||
	    hrc7000_rd(&modem, C7_WORK_MODE) != C7_WORK_MODE_DMR)) {
		return false;
	}
	if (audio_setting) {
		if (write) {
			if (*value > (reg == 0 ? 1u : 12u))
				return false;
			if (reg == 0) {
				pcm_b4_high = *value != 0;
			} else {
				pcm_gain_db = (uint8_t)*value;
				hrc7000_set_dac_gain(&modem, hrc7000_dac_code(pcm_gain_db));
			}
		}
		*value = reg == 0 ? pcm_b4_high : pcm_gain_db;
		return true;
	}
	if (write && offset == C7_LINEOUT_CTRL) {
		if (*value < 1 || *value > 3)
			return false;
		hrc7000_wr(&modem, offset, *value);
	}
	if (!write || offset == C7_LINEOUT_CTRL) {
		*value = hrc7000_rd(&modem, offset);
		return true;
	}
	if (offset != C7_RF_MODE) {
		return false;
	}
	const uint32_t gain_mask = 0x00ff0000u;
	const uint32_t rx_mask = gain_mask | (1u << 15);
	const uint32_t gain = (*value & gain_mask) >> 16;
	uint32_t irq = hrc_irq_save();
	uint32_t current = hrc7000_rd(&modem, C7_RF_MODE);
	bool valid = (((*value ^ current) & ~rx_mask) == 0) && gain >= 0x0c && gain <= 0x60;
	if (valid && *value != current) {
		hrc7000_wr(&modem, C7_RF_MODE, *value);
		hrc_dmr_rx_restart();
	}
	*value = hrc7000_rd(&modem, C7_RF_MODE);
	hrc_irq_restore(irq);
	return valid;
}
#endif

static bool view_line(uint8_t i, char *buf, uint8_t len)
{
	switch (i) {
	case 0: dl_fmt(buf, len, "rf_id=0x%04x", (unsigned)receiver.id); break;
	case 1: dl_fmt(buf, len, "rf_ready=%u", (unsigned)receiver.ready); break;
	case 2: dl_fmt(buf, len, "rx_hz=%u", (unsigned)receiver.hz); break;
	case 3: dl_fmt(buf, len, "rf_errors=%u", (unsigned)receiver.errors); break;
	case 4: dl_fmt(buf, len, "rf_flags=0x%04x", (unsigned)receiver.flags); break;
	case 5: dl_fmt(buf, len, "rf_rssi_raw=%u", (unsigned)receiver.signal); break;
	case 6: dl_fmt(buf, len, "rf_noise=%u", (unsigned)receiver.noise); break;
	case 7: dl_fmt(buf, len, "audio_fm=%u", (unsigned)hrc_pin_read(ANALOG_PATH)); break;
	case 8: dl_fmt(buf, len, "battery_adc=%u", (unsigned)hrc_adc_read(BAT_ADC)); break;
#if HD2_LOCAL_PTT
	case 9: dl_fmt(buf, len, "tx_enabled=%u", (unsigned)!transmitter.fault); break;
#elif HD2_TEST16
	case 9: dl_fmt(buf, len, "tx_enabled=%u", (unsigned)((transmitter.pending_ms || transmitter.armed) &&
			!transmitter.fault)); break;
#elif HD2_TX_BENCH
	case 9: dl_fmt(buf, len, "tx_enabled=%u", (unsigned)((transmitter.pending_ms || transmitter.armed) &&
			hd2_fm_profile_complete(&hd2_fm_cal, BUILTIN_FM_HZ) &&
			!transmitter.fault)); break;
#else
	case 9: dl_fmt(buf, len, "tx_enabled=0"); break;
#endif
	case 10: dl_fmt(buf, len, "gps_power=%u", (unsigned)hrc_pin_read(PIN_GPS_POWER)); break;
	case 11: dl_fmt(buf, len, "dmr_selected=%u", (unsigned)(selected == RADIO_MODE_DMR)); break;
	case 12: dl_fmt(buf, len, "audio_path=%u", (unsigned)audio_path); break;
	case 13: dl_fmt(buf, len, "rf_valid=%u", (unsigned)signal_valid); break;
	case 14: dl_fmt(buf, len, "rf_step=%u", (unsigned)receiver.step); break;
	case 15: dl_fmt(buf, len, "rf_requested=%u", (unsigned)receiver.requested); break;
	case 16: dl_fmt(buf, len, "rf_word=0x%04x%04x", (unsigned)receiver.high, (unsigned)receiver.low); break;
	case 17: dl_fmt(buf, len, "rf_ctrl=0x%04x", (unsigned)receiver.control); break;
	case 18: dl_fmt(buf, len, "rf_bus=0x%08x", (unsigned)bus_failure); break;
	case 19: dl_fmt(buf, len, "rf_pll=0x%04x", (unsigned)receiver.pll); break;
	case 20: dl_fmt(buf, len, "rf_echo=%u", (unsigned)(receiver.tuned &&
			(((uint32_t)receiver.high << 16) | receiver.low) == at1846s_freq_word(receiver.tune_hz))); break;
	case 21: dl_fmt(buf, len, "power_latch=%u", (unsigned)knob.permitted); break;
	case 22: dl_fmt(buf, len, "power_off=%u", (unsigned)hrc_pin_read(HD2_PIN_SWITCH)); break;
	case 23: dl_fmt(buf, len, "fm_policy=%u", (unsigned)strategy); break;
	case 24: dl_fmt(buf, len, "fm_gain=0x%04x", (unsigned)receiver.gain); break;
	case 25: dl_fmt(buf, len, "fm_step=%u", (unsigned)receiver.volume_step); break;
	case 26: dl_fmt(buf, len, "rf_tune_hz=%u", (unsigned)receiver.tune_hz); break;
#if HD2_TX_BENCH
	case 27: dl_fmt(buf, len, "tx_armed=%u", (unsigned)transmitter.armed); break;
	case 28: dl_fmt(buf, len, "tx_fault=%u", (unsigned)transmitter.fault); break;
	case 29: dl_fmt(buf, len, "tx_cancelled=%u", (unsigned)transmitter.cancellations); break;
	case 30: dl_fmt(buf, len, "tx_left_ms=%u", (unsigned)transmitter.left_ms); break;
	case 31: dl_fmt(buf, len, "tx_window_ms=%u", (unsigned)transmitter.pending_ms); break;
#if HD2_LOCAL_PTT
#if HD2_RESTORE_RX
#if HD2_TEST19
	case 32: dl_fmt(buf, len, "tx_build=19"); break;
#else
	case 32: dl_fmt(buf, len, "tx_build=18"); break;
#endif
	case 34: dl_fmt(buf, len, "tx_rx_restores=%u", (unsigned)resumed_calls); break;
#else
	case 32: dl_fmt(buf, len, "tx_build=17"); break;
#endif
	case 33: dl_fmt(buf, len, "tx_released_ms=%u", (unsigned)transmitter.released_ms); break;
#elif HD2_TEST16
	case 32: dl_fmt(buf, len, "tx_build=16"); break;
	case 33: dl_fmt(buf, len, "tx_pending_apc=%u", transmitter.pending_ms ? (unsigned)transmitter.pending_apc : 0u); break;
#elif HD2_TEST15
	case 32: dl_fmt(buf, len, "tx_build=15"); break;
#endif
#endif
#if HD2_DMR_TX
	case 35: dl_fmt(buf, len, "dmr_tx_enabled=%u", (unsigned)!dmr_tx_fault); break;
	case 36: dl_fmt(buf, len, "dmr_tx_armed=%u", (unsigned)dmr_tx_armed); break;
	case 37: dl_fmt(buf, len, "dmr_tx_fault=%u", (unsigned)dmr_tx_fault); break;
#if HD2_DMR_TX_BENCH
	case 38: dl_fmt(buf, len, "dmr_tx_left_ms=%u", (unsigned)dmr_tx_left_ms); break;
#endif
#endif
	default: return false;
	}
	return true;
}
#endif

static const hal_radio_t radio = {
	.init = init_radio,
	.set_mode = set_mode,
	.rx = rx,
	.tx = tx,
#if HD2_TX_BENCH
	.tx_off = tx_off,
#if !HD2_LOCAL_PTT
	.tx_drive = select_drive,
#endif
	.tx_drive_level = drive_level,
#else
	.tx_off = board_rf_safe,
#endif
	.status = status,
	.audio = audio,
	.volume = volume,
};

// RX hardware coverage. The normal DMR path uses the channel's RX and TX
// permissions and the existing radio TX checks within the hardware bands.
static const band_t bands[] = {
#if HD2_DMR_TX && !HD2_DMR_TX_BENCH
	{ 136000000u, 174000000u, true },
	{ 400000000u, 480000000u, true },
#else
	{ 136000000u, 174000000u, false },
	{ 400000000u, 480000000u, false },
#if HD2_TX_BENCH
	{ BUILTIN_FM_HZ, BUILTIN_FM_HZ, true },
#endif
#endif
};

#if HD2_TX_BENCH
#if HD2_MULTI_LEVEL
static const char *const bench_power[] = { "XLow", "Low", "Med", "High" };
_Static_assert(sizeof bench_power / sizeof bench_power[0] == HD2_LEVEL_COUNT, "HD2 power labels");
#else
static const char *const bench_power[] = { "Bench" };
#endif
#define HD2_TX_CAPS CAP_BEEP_NOT_IN_FM_TX
#else
#define HD2_TX_CAPS 0u
#endif

const board_t board = {
	.name = "HD2-V2-GPS",
	.volume_fm_gain = true,
	.caps = CAP_KEYPAD | CAP_ENCODER | CAP_GPS | (CONFIG_DMR ? CAP_DMR : 0) | HD2_TX_CAPS,
#if HD2_TX_BENCH
	.power_count = sizeof bench_power / sizeof bench_power[0],
	.power_default = 0,
	.power_names = bench_power,
#endif
	.bands = bands,
	.band_count = sizeof(bands) / sizeof(bands[0]),
	.display = &hd2_display,
	.input = &hd2_input,
	.keymap = hd2_keymap,
	.keymap_len = KEY_COUNT,
	.side_keys = hd2_side_keys,
	.side_key_names = hd2_side_key_names,
	.side_key_count = HD2_SIDE_KEY_COUNT,
	.radio = &radio,
#if CONFIG_DMR
	.dmr = &hrc_dmr,
	.audio = &hrc_audio_pcm,
	.vocoder = &hrc_vocoder,
#if CONFIG_AIR
	// Use the modem's uncorrected receive copy until this RF path is measured.
	.air = &hrc_air,
	.baseband = &hrc_baseband,
#endif
#endif
#if CONFIG_DIAG
	.diag_line = diag_line,
	.diag_digit = diag_digit,
#endif
#if CONFIG_DEBUGLINK
	.view_line = view_line,
#if CONFIG_DIAG && CONFIG_DMR && defined(HD2_DMR_AF_TEST)
	.chip_reg = dmr_bench_reg,
#endif
#endif
	.power = &power,
#if HD2_STORAGE
	.flash = &hrc_flash_spi0,
#endif
	.host_port = &hrc_host_uart_stream,
	.system = &hrc_system,
	.gps = &hrc_gps,
};
