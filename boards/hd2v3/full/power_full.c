// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// Power hold, switch and battery (docs/spec/hardware-hd2v3.md 7.4, 7.5). The LEDs' colors are not known: not driven.
#include "board.h"
#include "hal_time.h"
#include "hd2_full.h"
#include "pins.h"
#include "platform.h"
#include "power/battery/battery.h"

#define OFF_MS (3u * 170u) // the switch reads off this long before the radio believes it

static battery_avg_t bat;
static bool off_pending;
static uint32_t off_since;

static void init(void)
{
	REG32(ADC_BASE) = 8;	// section 7.5: pulsed to 8, then hrc_adc_init's 0
	hrc_adc_init();
	bat.valid = false;
	off_pending = false;
}

static bool switch_on(void)
{
	if (!hrc_pin_read(HD2_POWER_SENSE)) {
		off_pending = false;
		return true;
	}
	uint32_t now = hal_millis();
	if (!off_pending) {
		off_since = now;
		off_pending = true;
	}
	return now - off_since < OFF_MS;
}

// Off in stock's order: sound, then the hold. Nothing was switched on that board_rf_safe doesn't switch off.
static void latch(bool on)
{
	if (!on) {
#ifdef HD2_GPS_TEST
		hd2_gps_stop();
		hal_delay_ms(50);
#elif CONFIG_GPS
		hrc_gps_shutdown();
		hal_delay_ms(50);
#endif
#if HD2_TRANSMIT
		hd2_tx_power_off();
#endif
#if CONFIG_BT_AUDIO
		hd2_bt_allow(false);
#endif
		uint32_t s = hrc_irq_save();
		board_rf_safe();
		hrc_irq_restore(s);
		hal_delay_ms(50);
	}
	hrc_pin_out(HD2_POWER_HOLD, on);
#if CONFIG_BT_AUDIO
	if (on)
		hd2_bt_allow(true);	// the auto power-off didn't take: the knob is on
#endif
}

static uint32_t read_mv(void)
{
	uint32_t sum = 0;
	for (unsigned i = 0; i < 10; ++i)
		sum += hrc_adc_read(HD2_BATTERY_ADC);
	return sum / 10u * 993u / 1024u * 10u;	// whole counts, then whole 10 mV steps
}

#if HD2_TRANSMIT
uint32_t hd2_battery_now_mv(void)
{
	return read_mv();
}
#endif

static uint16_t battery_mv(void)
{
	return battery_avg_mv(&bat, hal_millis(), read_mv);
}

static uint8_t battery_pct(void)
{
	return battery_linear_pct(battery_mv(), 6000u, 8000u);
}

// The knob works on the amplifier. Nothing to read.
static int8_t volume(void)
{
	return -1;
}

static void led(uint8_t which, bool on)
{
	(void)which;
	(void)on;
}

const hal_power_t hd2_power = {
	.init = init, .latch = latch, .battery_mv = battery_mv, .battery_pct = battery_pct,
	.volume = volume, .switch_on = switch_on, .led = led
};
