// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Ailunce HD2 V2 GPS hardware bring-up. Flash and RF have no active HAL paths.
#include "board.h"
#include "config.h"
#include "modem/hrc7000/hrc7000.h"
#include "platform.h"
#include "ui_io.h"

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

void board_early_init(void)
{
	modem_idle();
	hrc_pin_out(PIN_GPS_POWER, false);
}

void board_init(void)
{
	hrc_gps_init(&gps_cfg);
}

static void idle_output(bool on)
{
	(void)on;
}

static bool switch_on(void)
{
	return true;	// Knob sense and the stock power latch need to be confirmed.
}

static const hal_power_t power = {
	.latch = idle_output,
	.switch_on = switch_on,
};

static void set_mode(radio_mode_t mode)
{
	(void)mode;
}

static bool rx(uint32_t frequency, radio_bw_t bandwidth, const subtone_t *tone)
{
	(void)frequency;
	(void)bandwidth;
	(void)tone;
	return false;
}

static bool tx(uint32_t frequency, radio_bw_t bandwidth, uint8_t level, const subtone_t *tone)
{
	(void)frequency;
	(void)bandwidth;
	(void)level;
	(void)tone;
	return false;
}

static void status(radio_status_t *result)
{
	*result = (radio_status_t){ 0 };
}

static const hal_radio_t radio = {
	.init = modem_idle,
	.set_mode = set_mode,
	.rx = rx,
	.tx = tx,
	.tx_off = modem_idle,
	.status = status,
	.audio = idle_output,
};

// VFO limits for exercising the UI while the RF front end is idle.
static const band_t bands[] = {
	{ 136000000u, 174000000u, false },
	{ 400000000u, 480000000u, false },
};

const board_t board = {
	.name = "HD2-V2-GPS",
	.caps = CAP_KEYPAD | CAP_GPS,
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
	.power = &power,
	.host_port = &hrc_host_uart_stream,
	.system = &hrc_system,
	.gps = &hrc_gps,
};
