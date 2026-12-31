// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// HD2 V3 full image: board descriptor, pins at start-up, key map and the storage layout (docs/spec/hardware-hd2v3.md).
#include "FreeRTOS.h"
#include "semphr.h"
#include "board.h"
#include "config.h"
#include "hd2_full.h"
#include "hd2v3.h"
#include "pins.h"
#include "platform.h"
#include "ui/fmt.h"
#include "ui/ui.h"
#if CONFIG_DMR
#include "dmr_glue.h"
#endif
#include "rf_link.h"

_Static_assert(HRC_CPU_HZ == 168000000u && HRC_APB_HZ == 84000000u, "HD2 clock profile");

// Receive only: no band may transmit, and hd2_radio.tx refuses whatever is asked. With HD2_TX=on the two amateur bands
// may, and come first: a frequency's last entry is the band the VFO scans
static const band_t bands[] = {
#if HD2_TRANSMIT
	{ 144000000, 148000000, true },
	{ 420000000, 450000000, true },
#endif
	{ 136000000, 174000000, false },
	{ 400000000, 480000000, false },
#if CONFIG_BCAST_FM
	{ 76000000, 108000000, false },		// on the broadcast receiver (7.23)
#endif
};
#if HD2_TRANSMIT
static const char *const power_names[HD2_LEVELS] = { "0.5W", "Low", "Mid", "High" };
// Channels stored when the board had its one level start again at Low, whatever power their bytes named
static const uint8_t power_legacy[] = { HD2_LOW };
#else
static const char *const power_names[] = { "Off" };
#endif

static const keymap_entry_t keymap[] = {
	{ KEY_MENU, ACT_SELECT, ACT_SELECT, false, false, 0 },
	{ KEY_EXIT, ACT_BACK, ACT_BACK, false, false, 0 },
	{ KEY_UP, ACT_NAV_UP, ACT_NAV_UP, false, true, 0 },
	{ KEY_DOWN, ACT_NAV_DOWN, ACT_NAV_DOWN, false, true, 0 },
	{ KEY_STAR, ACT_QUICK, ACT_QUICK, false, false, '*' },
	{ KEY_HASH, ACT_CONTEXT, ACT_CONTEXT, false, false, '#' },
	{ KEY_0, ACT_DIGIT_0, ACT_DIGIT_0, false, false, 0 },
	{ KEY_1, ACT_DIGIT_1, ACT_DIGIT_1, false, false, 0 },
	{ KEY_2, ACT_DIGIT_2, ACT_DIGIT_2, false, false, 0 },
	{ KEY_3, ACT_DIGIT_3, ACT_DIGIT_3, false, false, 0 },
	{ KEY_4, ACT_DIGIT_4, ACT_DIGIT_4, false, false, 0 },
	{ KEY_5, ACT_DIGIT_5, ACT_DIGIT_5, false, false, 0 },
	{ KEY_6, ACT_DIGIT_6, ACT_DIGIT_6, false, false, 0 },
	{ KEY_7, ACT_DIGIT_7, ACT_DIGIT_7, false, false, 0 },
	{ KEY_8, ACT_DIGIT_8, ACT_DIGIT_8, false, false, 0 },
	{ KEY_9, ACT_DIGIT_9, ACT_DIGIT_9, false, false, 0 },
	{ KEY_SK1, ACT_MONITOR, ACT_MONITOR, true, false, 0 },
	{ KEY_SK2, ACT_AB, ACT_USER_2, false, false, 0 },
	{ KEY_TOP, ACT_POWER, ACT_MONITOR_TOGGLE, false, false, 0 },	// never emergency unless the user sets it
	{ KEY_PTT, ACT_PTT, ACT_PTT, true, false, 0 },
};
static const uint8_t side_keys[] = { KEY_SK1, KEY_SK2, KEY_TOP };
static const char *const side_key_names[] = { "SK1", "SK2", "Top" };

static bool hw_line(uint8_t i, uint8_t *role, char *buf, uint8_t len)
{
	if (i != 0)
		return false;
	*role = BOARD_HW_RF;
	str_copy(buf, len, hd2_rf_ok() ? "RDA1846S" : "RDA1846S no answer");
	return true;
}

const board_t board = {
	.name = "HD2-V3",
	.dual_dwell_ms = 400,	// §7.18 estimate for one receiver, about 20 idle passes
	.dual_hold = true,
#if CONFIG_GPS
	.gps = &hrc_gps,
#endif
	.caps = CAP_KEYPAD | CAP_ENCODER | (CONFIG_GPS ? CAP_GPS : 0) | (CONFIG_DMR ? CAP_DMR : 0) | (CONFIG_BCAST_FM ? CAP_BCAST_FM : 0) |
		(HD2_TRANSMIT ? CAP_BEEP_NOT_IN_FM_TX | CAP_BEEP_NOT_ON_AIR : 0),
	.bands = bands,
	.band_count = sizeof bands / sizeof bands[0],
	.power_count = sizeof power_names / sizeof power_names[0],
	.power_names = power_names,
#if HD2_TRANSMIT
	.power_default = HD2_LOW,
	.quick_power_all = true,
	.power_legacy_count = 1,
	.power_legacy = power_legacy,
#endif
	.display = &hd2_full_display,
	.input = &hd2_input,
	.keymap = keymap,
	.keymap_len = sizeof keymap / sizeof keymap[0],
	.side_keys = side_keys,
	.side_key_names = side_key_names,
	.side_key_count = sizeof side_keys,
	.radio = &hd2_radio,
#if CONFIG_APRS_RX
	.afsk = &hd2_afsk,
#endif
#if CONFIG_BCAST_FM
	.bcast = &hd2_bcast,
#endif
#if CONFIG_FREQ_SEARCH
	.freq_search = &hd2_search,
#endif
	.power = &hd2_power,
	.flash = &hrc_flash_spi0,
#if CONFIG_HOSTLINK
	.host_port = &hrc_host_uart_stream,
#endif
	.system = &hrc_system,
	.hw_line = hw_line,
#if CONFIG_DIAG
	.diag_line = hd2_diag_line,
	.diag_reset = hd2_diag_reset,
#endif
#if CONFIG_DMR
	// Without a codec in its slot calls show and stay silent
#if HD2_TRANSMIT
	.dmr = &hd2_dmr,	// what the user sends, nothing else (dmr_full.c)
#else
	.dmr = &hrc_dmr,
#endif
	.audio = &hd2_pcm,
#if CONFIG_BT_AUDIO
	.bt_audio = &hd2_bt,
#endif
	.vocoder = &hd2_vocoder,
#if CONFIG_AIR
	// Voice verified at the half-watt setting. Higher levels await bench checks.
#if HD2_AIR_TX
	.air = &hd2_air,
#else
	.air = &hrc_air,
#endif
	.baseband = &hrc_baseband,
#endif
#endif
};

static SemaphoreHandle_t lcdbus;

void hd2_lcdbus_lock(void)
{
	if (lcdbus != NULL)
		xSemaphoreTakeRecursive(lcdbus, portMAX_DELAY);
}

void hd2_lcdbus_unlock(void)
{
	if (lcdbus != NULL)
		xSemaphoreGiveRecursive(lcdbus);
}

void hd2_keypad_lines(bool gpio)
{
	const uint32_t shared = 0x3ffu << 9;	// section 7.6, the bits stock switches for a scan
	uint32_t s = hrc_irq_save();
	IO_DIPLEX2 = gpio ? IO_DIPLEX2 | shared : IO_DIPLEX2 & ~shared;
	hrc_irq_restore(s);
}

// main() has switched the transmitter and both amplifiers off (board_rf_safe) and set the clocks. The mux registers
// are changed only where this image needs a pad: the bootloader's values are not known.
void board_early_init(void)
{
	hrc_pin_out(HD2_POWER_HOLD, true);	// section 7.4: early, before anything slow
	CLK_MGR_USB_SDIO = 0x00030006u;		// stock's value (7.1)
	hrc_pin_out(HD2_FLASH_CS, true);
	hrc_pin_in(HD2_POWER_SENSE);

	IO_DIPLEX0 |= 3u << 7;			// PTA7 and PTA8 GPIO: the RF bus
	IO_DIPLEX1 &= ~(0x3fu << 3);		// SPI0 to the data flash, as on every board with this SoC
	IO_DIPLEX1 |= 7u << 27;			// PTB2..4 GPIO: output select, PA enable (held low), receive enable
	IO_DIPLEX2 &= ~(7u << 19);		// ADC0..2 analog (7.5)
#if CONFIG_BT_AUDIO
	hd2_bt_init();				// off until the setting is read
#else
	hrc_pin_out(HD2_BT_POWER, false);	// not used by this build
#endif
	hrc_pin_out(HD2_GPS_POWER, false);

	hrc_pin_in(HD2_ENCODER_A);
	hrc_pin_in(HD2_ENCODER_B);
	hrc_pin_in(HD2_TOP);
	hrc_pin_in(HD2_SIDE_UPPER);
	hrc_pin_in(HD2_PTT);
	hrc_pin_out(HD2_PTC0, true);		// high before the LCD starts (7.6)
	hrc_pin_out(HD2_LCD_RESET, true);
	for (unsigned i = 0; i < 4; ++i) {
		hrc_pin_in(HD2_KEY_COL_FIRST + i);
		hrc_pin_out(HD2_KEY_ROW_FIRST + i, true);
	}
	hd2_keypad_lines(true);			// no LCD traffic yet
}

// The core's areas inside the blank 2 to 8 MB of the data flash (section 6). The driver refuses writes elsewhere.
enum { STORE_START = 0x200000, STORE_END = 0x800000 };
static const hal_flash_map_t flash_map = {
	.openfw_eeprom = 0x200000u,	// 64 KB
	.settings_addr = 0x210000u,
	.settings_size = 0x008000u,	// 8 sectors
	.journal_addr = 0x218000u,	// 2 sectors
	.openfw_flash = 0x220000u,
	.openfw_end = 0x700000u,
	.native_addr = 0x700000u,
	.native_size = 0x100000u,
	.satellite_addr = CONFIG_SATELLITE_TLE ? 0x21A000u : 0u,	// after the journal's two sectors
	.satellite_size = CONFIG_SATELLITE_TLE ? 0x003000u : 0u,
};
_Static_assert(HRC_FLASH_WRITE_END == STORE_END, "the driver's limit and the layout");
_Static_assert(CODEPLUG_OPENFW_EEPROM_BASE == 0x200000u && CODEPLUG_OPENFW_FLASH_BASE == 0x220000u,
	       "board.mk and the layout");
// The same while the data flash's 32 to 48 MB are in use too: the driver shows them at 0x700000, for the ID database to run
// on into, and the native area's place behind them. The last sector before that is the driver's
static const hal_flash_map_t high_map = {
	.openfw_eeprom = 0x200000u,
	.settings_addr = 0x210000u,
	.settings_size = 0x008000u,
	.journal_addr = 0x218000u,
	.openfw_flash = 0x220000u,
	.openfw_end = 0x16FF000u,
	.native_addr = 0x1700000u,
	.native_size = 0x100000u,
	.satellite_addr = CONFIG_SATELLITE_TLE ? 0x21A000u : 0u,
	.satellite_size = CONFIG_SATELLITE_TLE ? 0x003000u : 0u,
};
_Static_assert(HRC_FLASH_HIGH_AT == 0x700000u && HRC_FLASH_HIGH_SIZE == 0x1000000u, "board.mk and the layout");

// The first start with the high window reads all of it, seconds: the start screen meanwhile. The start-up task does the
// same again after board_init
static void first_start(void)
{
	hd2_full_display.init();
	hd2_full_display.set_backlight(100);
	ui_boot_splash();
}

static const hrc_flash_cfg_t flash_cfg = {
	.cs_pin = HD2_FLASH_CS,
	.write_floor = STORE_START,
	.map = &flash_map,
	.high_map = &high_map,
	.first_start = first_start,
};

void board_init(void)
{
	lcdbus = xSemaphoreCreateRecursiveMutex();
	hrc_flash_spi0_configure(&flash_cfg);
	hd2_power.init();
	hrc_flash_spi0.init();
#ifdef HD2_GPS_TEST
	hd2_gps_init();
#elif CONFIG_GPS
	// Spec 7.17. Route only PTA11 RX. The module needs no commands.
	static const hrc_gps_cfg_t gps = {
		.uart_base = UART2_BASE, .irq = IRQ_UART2,
		.power_pin = HD2_GPS_POWER, .power_on_level = true,
		.rxd_mux_clear = 1u << 11,
	};
	hrc_gps_init(&gps);
#endif
}
