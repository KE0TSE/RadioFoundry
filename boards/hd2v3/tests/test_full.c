// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The full image's board files against a model of the radio: pins, RF chip, storage chip and panel. The models fail the
// test on anything the hardware must never see, whichever test runs.
#define _GNU_SOURCE
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include "FreeRTOS.h"
#include "board.h"
#include "bus/i2c_gpio/i2c_gpio.h"
#include "config.h"
#if CONFIG_APRS_RX
#include "aprs/aprs.h"
void aprs_rx_stats(aprs_rx_stats_t *s)
{
	*s = (aprs_rx_stats_t){ .peak = 1234, .frames = 3, .fcs_errors = 1 };
}
#endif
#include "codec_slot.h"
#include "dmr/ambe/ambeVoice.h"
#include "dmr_glue.h"
#include "input/input_engine.h"
#include "input/keyassign.h"
#include "nxdn/nxdn.h"
#if CONFIG_DSTAR
#include "dstar/dstar_engine.h"
#endif
#include "p25/p25.h"
#include "radio/beep.h"
#include "radio/power_trim.h"
#include "radio/radio.h"
#include "radio/radio_sm.h"
#include "radio/ref_trim.h"
#include "vocoder.h"
#include "hal_dtmf.h"
#if CONFIG_HOTSPOT
#include "radio/radio_hotspot.h"
#endif
#if CONFIG_SFR
#include "radio/radio_sfr.h"
#endif
#if CONFIG_DMR_EMERGENCY
#include "dmr/dmr_emergency.h"
#endif
#include "radio/sigtone.h"
#include "ysf/ysf.h"
#include "full/hd2_full.h"
#include "modem/hrc7000/hrc7000.h"
#include "pins.h"
#include "rf_link.h"
#include "ui/fmt.h"
#include "app/watchdog.h"

static uint32_t now_us;
static unsigned lock_depth;

static void time_seen(void);
uint32_t hal_millis(void)	// goes on past the microseconds' wrap, as the radio's does
{
	time_seen();
	static uint64_t all;
	static uint32_t last;
	all += now_us - last;
	last = now_us;
	return (uint32_t)(all / 1000);
}
uint32_t hal_micros(void) { return now_us; }
static void on_delay_us(uint32_t us);
void hal_delay_us(uint32_t us)
{
	now_us += us;
	on_delay_us(us);
}
static void (*on_delay)(uint32_t ms);
void hal_delay_ms(uint32_t ms)
{
	now_us += ms * 1000;
	if (on_delay)
		on_delay(ms);
}
SemaphoreHandle_t test_lock_new(void) { return calloc(1, sizeof(int)); }
static void flash_idle(int by);
void test_lock(SemaphoreHandle_t lock, int by)
{
	*(int *)lock += by;
	flash_idle(by);
	assert(*(int *)lock >= 0);
	lock_depth += by;
}
void hrc_chip_set_uid(const uint8_t *id, uint32_t len) { (void)id; (void)len; }
void str_copy(char *dst, size_t cap, const char *src) { snprintf(dst, cap, "%s", src); }
void sb_init(sbuf_t *b, char *buf, size_t len) { *b = (sbuf_t){buf, buf + len - 1}; *buf = 0; }
void sb_str(sbuf_t *b, const char *s) { while (*s) sb_chr(b, *s++); }
void sb_chr(sbuf_t *b, char c)
{
	assert(b->p < b->end);	// a diagnostics line that would be cut
	*b->p++ = c;
	*b->p = 0;
}
void sb_u32(sbuf_t *b, uint32_t v, int digits)
{
	char t[12];
	snprintf(t, sizeof t, "%0*u", digits, v);
	sb_str(b, t);
}
void ambeVoiceGetStats(ambe_voice_stats_t *out)
{
	*out = (ambe_voice_stats_t){ .rx_in = 1234567, .rx_bad = 12, .rx_frames = 99999, .rx_peak = 32767 };
}
void beep_get_stats(beep_stats_t *out) { *out = (beep_stats_t){ .played = 7, .no_stream = 2, .stalls = 1 }; }
static unsigned core_released;	// the board told the core that PTT is up
void radio_req_ptt(bool down)
{
	assert(!down);
	core_released++;
}
const hal_system_t hrc_system;
int test_task_id = 1;
// What the core says that it runs
#if HD2_APRS_TX
static bool hotspot_runs, repeater_runs, trunk_sends;
#endif
#if CONFIG_HOTSPOT
static bool hs_on(void) { return hotspot_runs; }
const hotspot_radio_ops_t radio_hs_ops = {.active = hs_on};
#endif
#if CONFIG_SFR
bool radio_sfr_running(void) { return repeater_runs; }
#endif
#if CONFIG_DMR_TRUNK_TX
bool radio_trunk_sending(void) { return trunk_sends; }
#endif
static radio_settings_t user_set;	// all 0, as a new radio has it
void radio_get_settings(radio_settings_t *s) { *s = user_set; }
#if CONFIG_MDC
static bool mdc_tail;
bool radio_mdc_tail(void) { return mdc_tail; }
#endif
#if CONFIG_DEBUGLINK
void dlog(const char *fmt, ...) { (void)fmt; }
#endif
const hal_stream_t hrc_host_uart_stream;

// --- Pins -------------------------------------------------------------------------------------------------------------

static bool level[96], output[96];
#if CONFIG_BT_AUDIO
static bool bt_mic_ok;		// the headset's microphone may go up now
static bool plug = true;	// the accessory pin's own level while it is driven, and for 5 ms after
static uint32_t plug_due;
static bool bt_mic_at_open;	// its level as the microphone's switch to the RF chip last closed
static bool accessory_none(void) { return output[HD2_ACCESSORY_DETECT] || plug_due ? plug : level[HD2_ACCESSORY_DETECT]; }
#else
static bool accessory_none(void) { return level[HD2_ACCESSORY_DETECT]; }
#endif
static bool key_down[KEY_COUNT];
#if HD2_TRANSMIT
#define HD2_MODEM &hd2_dmr
#else
#define HD2_MODEM &hrc_dmr
#endif
#ifdef HD2_BEEP_LEAD_MS
#define HD2_LEAD HD2_BEEP_LEAD_MS
#else
#define HD2_LEAD 160
#endif
#define LCDC_TIMING REG32(LCDC_BASE + 0x10)

static bool on_tone;	// a tone may play within voice: the FIFO is watched
static bool on_packet;	// APRS's tones play on the modem's FM transmitter
static bool on_call;	// a DMR transmission is on: between its bursts the drive's DAC stays powered, at 0
static void safe(void)
{
	assert(output[HD2_PA_EN] && !level[HD2_PA_EN]);
	assert(output[HD2_TX_ON] && !level[HD2_TX_ON]);
	assert(DAC_DATA_B == 0 && (on_call || (DAC_PD_CTRL & DAC_B_OFF)));
	assert(REG32(HRC7000_REG_BASE + C7_FM_PTT) == 0 || on_packet || on_tone);
	assert(!(REG32(HRC7000_REG_BASE + C7_LAYER2_TXRX_CTRL) & 0x80) || on_call); // the modem's next slot is never a transmit slot
}

static bool bus_is_gpio(void)
{
	return (IO_DIPLEX2 & (0x3ffu << 9)) == 0x3ffu << 9;
}

// The levels a read sees, from the outputs and the keys.
static void settle(void)
{
	static const uint8_t direct[][2] = {{KEY_PTT, HD2_PTT}, {KEY_SK1, HD2_SIDE_UPPER}, {KEY_TOP, HD2_TOP}};
	for (unsigned i = 0; i < 3; ++i)
		level[direct[i][1]] = !key_down[direct[i][0]];
	for (unsigned c = 0; c < 4; ++c) {
		bool low = c == 0 && key_down[KEY_SK2];
		for (unsigned r = 0; r < 4; ++r)
			low |= key_down[r * 4 + c] && !level[HD2_KEY_ROW_FIRST + r];
		level[HD2_KEY_COL_FIRST + c] = !low;
	}
	uint32_t ext[3] = {0}, ddr[3] = {0};
	for (unsigned p = 0; p < 96; ++p) {
		ext[p / 32] |= (uint32_t)level[p] << p % 32;
		ddr[p / 32] |= (uint32_t)output[p] << p % 32;
	}
	static const uint32_t banks[] = {GPIOA_BASE, GPIOB_BASE, GPIOC_BASE};
	for (unsigned b = 0; b < 3; ++b) {
		REG32(banks[b] + GPIO_EXT) = REG32(banks[b] + GPIO_DR) = ext[b];
		REG32(banks[b] + GPIO_DDR) = ddr[b];
	}
}

static void time_seen(void)
{
#if CONFIG_BT_AUDIO
	if (plug_due && (int32_t)(now_us - plug_due) >= 0) {
		plug_due = 0;
		level[HD2_ACCESSORY_DETECT] = plug;
		settle();
	}
#endif
}

static bool in_air_now(void) { return level[HD2_PA_EN] || level[HD2_TX_ON]; }
static bool amp_heard(void)
{
	return !level[HD2_SPEAKER_AMP] || !level[HD2_ACCESSORY_AMP] || level[HD2_BT_SPEAKER];	// any output, the module's too
}

// board_rf_safe writes the bank registers itself. Take its levels over into the model.
#if CONFIG_BT_AUDIO
static void plug_free(void)
{
	output[HD2_ACCESSORY_DETECT] = false;
	plug_due = now_us + 5000;
	plug_due += !plug_due;
}
#endif
static void sync_pins(void)
{
#if CONFIG_BT_AUDIO
	if (output[HD2_ACCESSORY_DETECT] && !(REG32(GPIOB_BASE + GPIO_DDR) >> HD2_ACCESSORY_DETECT % 32 & 1))
		plug_free();
#endif
	for (unsigned p = 32; p < 64; ++p)
		if (output[p] || REG32(GPIOB_BASE + GPIO_DDR) >> p % 32 & 1) {
			output[p] = true;
			level[p] = REG32(GPIOB_BASE + GPIO_DR) >> p % 32 & 1;
		}
	settle();
}

static void tx_pin(uint8_t pin, bool high);
void hrc_pin_write(uint8_t pin, bool high)
{
	sync_pins();
	if (pin == HD2_PA_EN || pin == HD2_TX_ON)
		tx_pin(pin, high);	// else only board_rf_safe touches these
	if (pin == HD2_FM_AUDIO || pin == HD2_OUTPUT_SELECT)
		assert(high == level[pin] || !amp_heard());
	if ((pin == HD2_SPEAKER_AMP || pin == HD2_ACCESSORY_AMP) && !high) {
		assert(!amp_heard()); // one output at a time, the one the detect pin asks for
		assert((pin == HD2_SPEAKER_AMP) == accessory_none());
		assert(level[HD2_OUTPUT_SELECT] == accessory_none());
	}
#if CONFIG_BT_AUDIO
	assert(pin != HD2_BT_STATUS);
	if (pin == HD2_BT_MIC && high)
		assert(bt_mic_ok && !on_packet && level[HD2_BT_POWER] && !level[HD2_BT_KEY] && !amp_heard() && !level[HD2_PA_EN] && !level[HD2_TX_ON]);
	if (pin == HD2_BT_KEY && high)
		assert(!level[HD2_BT_MIC]);
	if (pin == HD2_FM_AUDIO && high)
		bt_mic_at_open = level[HD2_BT_MIC];
	if (pin == HD2_ACCESSORY_DETECT && !output[pin]) {	// driven: low, for the microphone, in a transmission
		assert(!high && level[HD2_BT_MIC] && hd2_tx_live());
		plug = accessory_none();
		plug_due = 0;
	}
	assert(!(pin == HD2_ACCESSORY_DETECT && high));
	if (pin == HD2_BT_SPEAKER && high)
		assert(!amp_heard() && level[HD2_BT_POWER] && !level[HD2_BT_KEY] && !level[HD2_PA_EN] && !level[HD2_TX_ON]);
	if (pin == HD2_BT_KEY && high)
		assert(level[HD2_BT_POWER] && !level[HD2_BT_SPEAKER]);
#else
	assert(!(pin >= HD2_BT_SPEAKER && pin <= HD2_BT_KEY) && !(pin == HD2_BT_POWER && high));
#endif
	level[pin] = high;
	settle();
}

void hrc_pin_out(uint8_t pin, bool high)
{
	hrc_pin_write(pin, high);
	output[pin] = true;
	settle();
}

void hrc_pin_in(uint8_t pin)
{
	sync_pins();
	assert(pin != HD2_PA_EN && pin != HD2_TX_ON);
#if CONFIG_BT_AUDIO
	if (pin == HD2_ACCESSORY_DETECT && output[pin])
		plug_free();
#endif
	output[pin] = false;
	settle();
}

static hrc_irq_fn knob_isr, mic_isr, fifo_isr, modem_isr[4];	// system, slot TX, slot RX, RF TX
static hrc_irq_fn limit_isr;	// the transmission's guard, whose timer has no other user
static uint32_t limit_due;
#if HD2_TRANSMIT
#define LIMIT_TIMER TIMER_AFSK
static hrc_irq_fn wait_isr, rfrx_isr;	// the RF task's waits, the modem's RF RX
static uint32_t wait_due;
#endif
static hrc_irq_fn pa_isr;	// the glue's PA one-shot, registered and never armed. Then APRS's tones
static uint32_t tones_due;
static bool stream_on;		// the microphone interrupt, which paces the PCM stream
static uint32_t fifo_due;	// the FIFO timer's one-shot, 0 off
void hrc_pin_irq(uint8_t pin, bool on, bool both, bool rising)
{
	assert((pin == HD2_ENCODER_A || pin == HD2_ENCODER_B) && on && both && !rising);
}
uint32_t hrc_gpio_pending(uint32_t bank) { (void)bank; return 0; }
void hrc_gpio_ack(uint32_t bank, uint32_t bits) { (void)bank; (void)bits; }
void hrc_gpio_watch_register(const hrc_gpio_watch_t *w) { knob_isr = w->isr; }
void hrc_gpio_watch_scan(void) {}
void hrc_gpio_watch_stats(hal_encoder_stats_t *st) { (void)st; }
#if defined(HD2_GPS_TEST) || CONFIG_GPS
static hrc_irq_fn gps_irq;
static bool gps_enabled, gps_rx_irq;
static const char *gps_input;
void hrc_uart_rx_irq(uint32_t base, bool on)
{
	assert(base == UART2_BASE);
	gps_rx_irq = on;
}
void hrc_uart_rx_clear(uint32_t base)
{
	assert(base == UART2_BASE && level[HD2_GPS_POWER] == !!CONFIG_GPS);
}
uint32_t hrc_uart_rx_isr(uint32_t base, void (*receive)(uint8_t, bool))
{
	assert(base == UART2_BASE && gps_enabled && gps_rx_irq);
	unsigned n = 0;
	while (*gps_input && n < 64) {
		receive(*gps_input, *gps_input == '!');
		++gps_input;
		++n;
	}
	return n;
}
#endif

void hrc_irq_register(uint8_t source, hrc_irq_fn fn) 
{
	switch (source) {
	#if defined(HD2_GPS_TEST) || CONFIG_GPS
	case IRQ_UART2: gps_irq = fn; break;
#endif
	case IRQ_PCM_WR: mic_isr = fn; break;
	case IRQ_TIMER6: fifo_isr = fn; break;
#if HD2_TRANSMIT
	case IRQ_TIMER4:
		assert(!limit_isr || fn == limit_isr);	// nobody takes the guard's interrupt
		limit_isr = fn;
		break;
	case IRQ_TIMER5: wait_isr = fn; break;
	case IRQ_MODEM_RF_RX: rfrx_isr = fn; break;
#endif
	case IRQ_MODEM_SYS: modem_isr[0] = fn; break;
	case IRQ_MODEM_TS_TX: modem_isr[1] = fn; break;
	case IRQ_MODEM_TS_RX: modem_isr[2] = fn; break;
	case IRQ_MODEM_RF_TX: modem_isr[3] = fn; break;
	case IRQ_TIMER3: pa_isr = fn; break;
	default: assert(0);
	}
}
static bool modem_on;
void hrc_irq_enable(uint8_t source, bool on)
{
#if defined(HD2_GPS_TEST) || CONFIG_GPS
	if (source == IRQ_UART2)
		gps_enabled = on;
#endif
	if (source == IRQ_MODEM_SYS)
		modem_on = on;
	if (source == IRQ_PCM_WR)
		stream_on = on;
}
uint32_t hrc_modem_irqs_mask(void) { return modem_on; }
void hrc_modem_irqs_restore(uint32_t saved) { modem_on = saved; }
static bool list_clears;	// the chip's interrupt list, cleared by the driver before it looks at the clock
uint32_t hrc_micros(void)
{
	if (list_clears)
		REG32(HRC7000_REG_BASE + C7_SYS_INTERP_LIST) = 0;
	return now_us;
}
void hrc_timer_oneshot(uint8_t n, uint32_t us)
{
#if HD2_TRANSMIT
	if (n == TIMER_BOARD) {
		wait_due = now_us + us;
		return;
	}
#endif
	assert(n == TIMER_PCM);	// never the PA one-shot
	fifo_due = now_us + us;
}
#if HD2_TRANSMIT
void hrc_timer_periodic(uint8_t n, uint32_t us)
{
	if (HD2_APRS_TX && n == TIMER_PA) {
		assert(us == 2000);
		tones_due = now_us + us;
		return;
	}
	assert(n == LIMIT_TIMER && us == 1000 && !limit_due && hd2_tx_live());	// started once a transmission, never again
	limit_due = now_us + us;
}

// The data service: what it says is starting or on air
static const char *data_name = "sms";
static bool data_busy, data_waits;
#if HD2_AUTO_REPLY
bool real_data_busy(void);	// tests/real_data.c
bool real_data_pending_own(void);
const char *real_data_name(void);
#else
#define real_data_busy() false
#define real_data_pending_own() false
#define real_data_name() ""
#endif
static bool real_data;		// the core's own service runs (test_calls.h)
bool dmrDataServiceIsBusy(void) { return real_data ? real_data_busy() : data_busy; }
bool dmrDataServicePendingIsOwn(void) { return real_data ? real_data_pending_own() : data_waits; }
const char *dmrDataServiceTxStartingName(void) { return real_data ? real_data_name() : data_name; }
#endif

#if !HD2_TRANSMIT
// What the glue would call to transmit
void hrc_rfburst_init(hrc7000_t *m, const hrc_rfburst_board_t *b) { (void)m; (void)b; assert(!"a burst hook"); }
void hrc_rfburst_switch(bool tx, bool continuous, uint32_t us)
{
	(void)tx; (void)continuous; (void)us;
	assert(!"a burst");
}
#endif

static struct {
	void (*fn)(void *);
	jmp_buf end;
	bool ran, woken;
	uint32_t bits;
} tasks[4], *task_now;		// the DMR glue's, the audio task, the RF task
int test_task_new(void (*fn)(void *), const char *name, TaskHandle_t *task)
{
	unsigned i = !strcmp(name, "gps") ? 3 : !strcmp(name, "audio") ? 1 : !strcmp(name, "dmrrf") ? 2 : 0;
	assert(!tasks[i].fn && (i || !strcmp(name, "dmr")));
	tasks[i].fn = fn;
	*task = &tasks[i];
	return pdPASS;
}
void test_task_wait(void)
{
	if (task_now->ran)
		longjmp(task_now->end, 1);
	task_now->ran = true;
}
static void task_once(unsigned i)
{
	task_now = &tasks[i];
	task_now->ran = task_now->woken = false;
	if (!setjmp(task_now->end))
		task_now->fn(NULL);
}
static void dmr_task_once(void) { task_once(0); }

static bool rf_lost;		// the RF task doesn't run
static void rf_task_run(void)
{
	while (tasks[2].woken && !rf_lost && task_now != &tasks[2]) {
		task_once(2);
		task_now = NULL;
	}
}
void test_notify_bits(TaskHandle_t task, uint32_t bits)
{
	assert(task == &tasks[2]);
	tasks[2].bits |= bits;
	tasks[2].woken = true;
}
int test_notify_wait(uint32_t *bits, uint32_t ms)
{
	uint32_t from = now_us;
	while (!tasks[2].bits) {
		if (ms == portMAX_DELAY)
			longjmp(tasks[2].end, 1);
		if (now_us - from >= ms * 1000)
			return pdFALSE;
		hal_delay_us(10);
	}
	*bits = tasks[2].bits;
	tasks[2].bits = 0;
	return pdTRUE;
}
void test_task_delay(uint32_t ms)
{
	if (task_now == &tasks[3])
		test_task_wait();
	rf_task_run();
	now_us += ms * 1000;
	on_delay_us(0);
}

// The chip clears the list when it is written back; memory can't
void test_task_notify(TaskHandle_t task)
{
	if (task == &tasks[0])
		REG32(HRC7000_REG_BASE + C7_SYS_INTERP_LIST) = 0;
	((__typeof__(&tasks[0]))task)->woken = true;
}
void hrc_timer_stop(uint8_t n)
{
	assert(n == TIMER_PCM || n == TIMER_PA || (HD2_TRANSMIT && (n == TIMER_AFSK || n == TIMER_BOARD)));
	if (n == TIMER_AFSK) {
		assert(!hd2_tx_live());	// never while anything could be up, whoever asks
		limit_due = 0;
	}
	if (n == TIMER_PA)
		tones_due = 0;
#if HD2_TRANSMIT
	if (n == TIMER_BOARD)
		wait_due = 0;
#endif
	if (n == TIMER_PCM)
		fifo_due = 0;
}

static uint16_t adc_raw = 825;
void hrc_adc_init(void) {}
uint16_t hrc_adc_read(uint8_t ch) { assert(ch == HD2_BATTERY_ADC); return adc_raw; }

// --- RF chip ----------------------------------------------------------------------------------------------------------

static uint16_t rf[2][128];
static unsigned rf_page, rf_writes, rf_nack;
static bool rf_deaf;		// no read answers
static unsigned write_takes;	// us
static uint16_t driver_reads;	// what 0x0A gives back instead of what it holds, 0 none
static uint8_t signal_now = 80, noise_now = 35;
static uint16_t flags_now;

extern const i2c_gpio_t hd2_rf_bus;
static bool tx_word(uint16_t value);
static bool tone_on_air(void);
static int16_t trim_now;	// the Freq trim the board has
static inline uint32_t word_of(uint32_t hz) { return at1846s_freq_word(ref_trim_tune_hz(hz, trim_now)); }
static inline uint32_t word_now(void) { return (uint32_t)rf[0][0x29] << 16 | rf[0][0x2a]; }
// The chip's ID is read at the tested speed. After it a build that transmits is faster
// The broadcast receiver, an RDA5807 at 0x11 on the same lines (7.23)
static uint16_t tuner[16];
static bool tuner_dead;
static unsigned tuner_writes, tuner_reads;
static bool tuner_ok(void) { return !level[HD2_FM_RADIO] && !in_air_now() && !hd2_tx_live(); }
static bool turn_ok;	// the DCS turn-off tail may go out within voice
static bool rf_bus_ok(const i2c_gpio_t *b, bool id)
{
	return b->scl == hd2_rf_bus.scl && b->sda == hd2_rf_bus.sda && b->sda_in == hd2_rf_bus.sda_in &&
	       b->half_us == (HD2_TRANSMIT && !id ? 2 : 5);
}
bool i2c_gpio_write(const i2c_gpio_t *bus, uint8_t addr, const uint8_t *p, size_t n)
{
	if (addr == 0x11) {
		assert(rf_bus_ok(bus, false) && n == 3 && p[0] >= 2 && p[0] <= 7 && tuner_ok());
		++tuner_writes;
		tuner[p[0]] = p[1] << 8 | p[2];
		return !tuner_dead;
	}
	assert((rf_bus_ok(bus, false) || (p[0] == 0x7f && rf_bus_ok(bus, true))) && addr == 0x71 && n == 3 && p[0] < 128);
	assert(!amp_heard() || !level[HD2_FM_AUDIO]);	// the speaker never hears the chip being set up
	assert(p[0] != 0x30 || !(p[2] & 0x40) || tx_word(p[1] << 8 | p[2])); // the chip's transmit bit
	if (tone_on_air())
		assert(p[0] == 0x59 || (turn_ok && (p[0] == 0x4a || p[0] == 0x4d || p[0] == 0x30)));	// a tone within voice: this one write, with the carrier up
	else
		safe();
	now_us += write_takes;
	if (write_takes)
		on_delay_us(0);
	if (++rf_writes == rf_nack)
		return false;
	if (p[0] == 0x30 && p[2] == 1)
		rf[0][0x39] = 0xa39;	// soft reset: a value of its own where the driver relies on the chip's
	if (p[0] == 0x7f)
		rf_page = p[2] & 1;
	else
		rf[rf_page][p[0]] = p[1] << 8 | p[2];
	return true;
}

bool i2c_gpio_write_read(const i2c_gpio_t *bus, uint8_t addr, const uint8_t *w, size_t wn, uint8_t *r, size_t rn)
{
	if (addr == 0x11) {
		assert(rf_bus_ok(bus, false) && wn == 1 && rn == 2 && tuner_ok());
		++tuner_reads;
		uint16_t t = *w == 0 ? 0x5804 : *w == 0x0a ? 0x4000 | tuner[3] >> 6 : *w == 0x0b ? 55 << 9 | 0x180 : tuner[*w & 15];
		r[0] = t >> 8;
		r[1] = t & 255;
		return !tuner_dead;
	}
	assert(rf_bus_ok(bus, *w == 0) && addr == 0x71 && wn == 1 && rn == 2 && *w < 128);
	if (rf_deaf)
		return false;
	uint16_t v = *w == 0 ? 0x1846 : *w == 0x1b ? signal_now << 8 | noise_now : *w == 0x1c ? flags_now :
		     *w == 0x0a && driver_reads ? driver_reads : rf[rf_page][*w];
	r[0] = v >> 8;
	r[1] = v & 255;
	return true;
}

static bool fm_heard(void)
{
	return amp_heard() && level[HD2_FM_AUDIO] && level[HD2_RX_EN] && (rf[0][0x30] & 0xa0) == 0x20 &&
	       REG32(SYS_BASE + 0x88) == 0;
}

static bool codec_heard(void)
{
	return amp_heard() && !level[HD2_FM_AUDIO] && REG32(SYS_BASE + 0x88) == 1 &&
	       (REG32(HRC7000_REG_BASE + C7_AUDIO_CONTROL) & C7_AUDIO_RING_PLAY);
}

// --- Storage chip: a W25Q512, 64 MiB, whole sectors of it kept only when touched -----------------------------------------

enum { CHIP_SIZE = 64 << 20, OURS = 0x200000, OURS_END = 0x800000, HIGH_PHYS = 0x2000000, HIGH_PHYS_END = 0x3000000 };
static uint8_t *chip;
static uint8_t chip_id[3] = {0xef, 0x40, 0x20};
static bool chip_4byte, chip_wel, chip_deaf;
static uint8_t chip_high;	// extended address register
static uint8_t cmd[300];
static unsigned cmd_len, erases, programs;
static bool selected;
static bool any_read;	// a test of the driver itself reads elsewhere
static unsigned commands;
static uint64_t bus_bytes, high_read;
static bool timed_scan;
// Faults and cuts, for test_high.h
static bool faulty;			// the register may be left behind when the lock is given
static unsigned fault_in, fault_len;	// from the Nth command on this many fail on the bus
static bool fault_now;
static unsigned bank_ignore, bank_slip;	// writes of the register that do nothing; it moves right after it was read back
static bool bank_wrong, bank_hold;	// it takes another value; it doesn't go back to 0
static bool chip_hang;			// a program or erase never ends
static uint32_t chip_busy;		// status reads until the last one has
static unsigned cut_in;			// the power goes in the middle of the Nth command

static bool chip_ours(uint32_t a)
{
	return (a >= OURS && a < OURS_END) || (a >= HIGH_PHYS && a < HIGH_PHYS_END);
}

// Whoever gives a lock, the chip is on its first 16 MB
static void flash_idle(int by)
{
	assert(by > 0 || !chip_high || faulty);
}

void hrc_ssi_init(uint32_t base, uint16_t baud) { assert(base == SPI0_BASE && baud >= 4); }

static uint32_t chip_addr(void)
{
	return chip_4byte ? (uint32_t)cmd[1] << 24 | cmd[2] << 16 | cmd[3] << 8 | cmd[4]
			  : (uint32_t)chip_high << 24 | cmd[1] << 16 | cmd[2] << 8 | cmd[3];
}

void hrc_ssi_select(uint32_t base, bool active)
{
	assert(base == SPI0_BASE);
	if (active) {
		cmd_len = 0;
		selected = true;
		commands++;
		fault_now = fault_in && --fault_in == 0 && fault_len;
		if (fault_now && --fault_len)
			fault_in = 1;	// the next one too
		return;
	}
	if (!selected || !cmd_len)
		return;
	selected = false;
	bool cut = cut_in && --cut_in == 0;
	if (cut && cmd[0] != 0x02 && cmd[0] != 0x20)
		_exit(42);
	if (chip_busy && cmd[0] != 0x05 && cmd[0] != 0x15 && cmd[0] != 0x35)
		return;		// a busy chip takes nothing else
	if (fault_now) {	// cut short on the bus
		assert(cmd[0] != 0x20 || cmd_len < 4);
		return;
	}
	unsigned head = chip_4byte ? 5 : 4;
	switch (cmd[0]) {
	case 0x06: chip_wel = true; break;
	case 0xe9: chip_4byte = chip_deaf; break;
	case 0xc5:
		assert(chip_wel && cmd_len == 2 && cmd[1] < 4);
		chip_wel = false;
		if (bank_ignore)
			bank_ignore--;
		else if (!(bank_hold && !cmd[1]))
			chip_high = bank_wrong && cmd[1] ? 1 : cmd[1];
		break;
	case 0x20:
		assert(chip_wel && cmd_len == head && !(chip_addr() & 4095));
		assert(chip_ours(chip_addr()) && lock_depth);
		memset(chip + chip_addr(), 0xff, cut ? 1500 : 4096);
		if (cut)
			_exit(42);
		chip_busy = chip_hang ? UINT32_MAX : 2;
		erases++;
		chip_wel = false;
		break;
	case 0x02:
		assert(chip_wel && cmd_len > head && cmd_len <= head + 256);
		for (unsigned i = head; i < cmd_len; ++i) {
			uint32_t a = chip_addr() + i - head;
			assert(chip_ours(a) && a >> 24 == chip_addr() >> 24 && lock_depth);
			if (cut && i == head + (cmd_len - head) / 2) {	// the byte it stops in has some of its bits
				chip[a] &= cmd[i] | 0x33;
				break;
			}
			chip[a] &= cmd[i];
		}
		if (cut)
			_exit(42);
		chip_busy = chip_hang ? UINT32_MAX : 1;
		programs++;
		chip_wel = false;
		break;
	case 0x03: case 0x05: case 0x15: case 0x35: case 0x4b: case 0x9f: case 0xc8: break;
	default: assert(!"unexpected storage command");
	}
}

bool hrc_ssi_xfer(uint32_t base, const uint8_t *tx, uint8_t *rx, uint32_t len)
{
	if (fault_now)
		return false;
	assert(base == SPI0_BASE && selected && !level[HD2_FLASH_CS]);
	bus_bytes += len;
	uint32_t from = chip_addr();
	if (!tx && rx && len && cmd[0] == 0x03 && cmd_len == 4 && !chip_4byte && !chip_busy && from >= HIGH_PHYS && from + len <= HIGH_PHYS_END) {
		memcpy(rx, chip + from, len);	// the same at once: the high window's check reads 16 MiB
		high_read += len;
		if (timed_scan) {
			now_us += len / 2u;	// 2 MB/s, about eight seconds for the first scan
			assert(!watchdog_hung(hal_millis(), 4000u));
		}
		cmd_len += len;
		return true;
	}
	for (uint32_t i = 0; i < len; ++i) {
		unsigned at = cmd_len;
		if (cmd_len < sizeof cmd)
			cmd[cmd_len] = tx ? tx[i] : 0xff;
		cmd_len++;
		uint8_t out = 0xff;
		if (at) {
			switch (cmd[0]) {
			case 0x9f: out = chip_id[(at - 1) % 3]; break;
			case 0x05:
				out = (chip_wel ? 2 : 0) | (chip_busy ? 1 : 0);
				chip_busy -= chip_busy && !chip_hang;
				break;
			case 0x15: out = chip_4byte; break;
			case 0xc8:
				out = chip_busy ? 0xff : chip_high;
				if (bank_slip && chip_high) {
					bank_slip--;
					chip_high = 1;
				}
				break;
			case 0x4b: out = (uint8_t)at; break;
			case 0x03:
				// Of stock's areas the image reads the tuning data's start, once
				assert(at < 4 || any_read || chip_ours(chip_addr() + at - 4) ||
				       (chip_addr() == 0x40 && at - 4 < 150) ||
				       (HD2_TRANSMIT && chip_addr() == 0x40 + 1025 && at - 4 < 76));
				assert(at < 4 || chip_busy || (chip_addr() + at - 4) >> 24 == chip_high);	// no read goes on into the next bank
				out = at >= 4 && !chip_busy ? chip[(chip_addr() + at - 4) % CHIP_SIZE] : 0xff;
				high_read += at >= 4 && chip_high == 2;
				break;
			}
		}
		if (rx)
			rx[i] = out;
	}
	return true;
}

// --- Panel ------------------------------------------------------------------------------------------------------------

static uint16_t screen[128][160];
static uint8_t lcd_cmd, lcd_args[4];
static unsigned lcd_n, x0, x1, y0, y1, px, py, sent;
static bool half;
static uint8_t high_byte;

static void lcd_owned(void)
{
	assert(lock_depth && !(IO_DIPLEX2 & 0xffffu << 3));
}

void hrc_lcdc_start(void) { LCDC_TIMING = 0x010303; }
void hrc_lcdc_drain(void) { lcd_owned(); }

static void lcd_byte(uint8_t v)
{
	sent++;
	if (key_down[KEY_SK2])
		v &= ~1u; // the key holds data line 0
	if (lcd_cmd == 0x2a || lcd_cmd == 0x2b) {
		if (lcd_n < 4)
			lcd_args[lcd_n++] = v;
		if (lcd_n == 4) {
			unsigned from = lcd_args[0] << 8 | lcd_args[1], to = lcd_args[2] << 8 | lcd_args[3];
			if (lcd_cmd == 0x2a) {
				x0 = from;
				x1 = to;
			} else {
				y0 = from;
				y1 = to;
			}
		}
	} else if (lcd_cmd == 0x2c) {
		if (!half) {
			high_byte = v;
		} else {
			if (py < 128 && px < 160)
				screen[py][px] = high_byte << 8 | v;
			if (++px > x1) {
				px = x0;
				py++;
			}
		}
		half = !half;
	}
}

void hrc_lcdc_cmd(uint8_t c)
{
	lcd_owned();
	if (key_down[KEY_SK2])
		c &= ~1u;
	lcd_cmd = c;
	lcd_n = 0;
	half = false;
	px = x0;
	py = y0;
	sent++;
}

void hrc_lcdc_data(const uint8_t *d, uint32_t n)
{
	lcd_owned();
	while (n--)
		lcd_byte(*d++);
}

static void hold(bool down)
{
	key_down[KEY_SK2] = down;
	settle();
}

static unsigned press_after; // pixels until the lower side key goes down
void hrc_lcdc_pixels(const uint16_t *p, uint32_t n)
{
	lcd_owned();
	while (n--) {
		if (press_after && !--press_after)
			hold(true);
		lcd_byte(*p >> 8);
		lcd_byte(*p++ & 255);
	}
}

// --- Tests ------------------------------------------------------------------------------------------------------------

static void set_mark(void);
static void blank_high(void);
static void start_up(void)
{
	blank_high();	// as after the first start with this image
	set_mark();
	level[HD2_ACCESSORY_DETECT] = level[HD2_RF_SDA] = true;
	IO_DIPLEX0 = IO_DIPLEX1 = 0;	// a bootloader that left every pad on its peripheral
	IO_DIPLEX2 = 0;
	board_rf_safe();
	sync_pins();
	safe();
	board_early_init();
	safe();
	assert(output[HD2_POWER_HOLD] && level[HD2_POWER_HOLD]);
	assert(output[HD2_PTC0] && level[HD2_PTC0] && level[HD2_FLASH_CS] && bus_is_gpio());
	assert((IO_DIPLEX0 & 3u << 7) == 3u << 7 && !(IO_DIPLEX1 & 0x3fu << 3) && (IO_DIPLEX1 & 7u << 27) == 7u << 27);
#if defined(HD2_GPS_TEST) || CONFIG_GPS
	IO_DIPLEX0 |= 3u << 11;
#endif
	board_init();
	assert(!!(board.caps & CAP_GPS) == !!CONFIG_GPS && !board_has_gps());
	assert(!board.rx2 && board.dual_hold && board.dual_dwell_ms == 400);
	safe();
}

static void test_storage(void)
{
	const hal_flash_t *f = board.flash;
	uint8_t buf[600], back[600];
	assert(f->size == 24u << 20 && f->map && f->jedec() == 0xef4020);
	const hal_flash_map_t *m = f->map;
	const uint32_t areas[][2] = {
		{m->openfw_eeprom, 0x10000}, {m->settings_addr, m->settings_size}, {m->journal_addr, 0x2000},
		{m->openfw_flash, m->openfw_end - m->openfw_flash}, {m->native_addr, m->native_size},
#if CONFIG_SATELLITE_TLE
		{m->satellite_addr, m->satellite_size},
#endif
	};
	for (unsigned i = 0; i < sizeof areas / sizeof areas[0]; ++i) {
		assert(areas[i][1] && areas[i][0] >= OURS && areas[i][0] + areas[i][1] <= f->size);
		assert(!(areas[i][0] & 4095) && !(areas[i][1] & 4095));
		for (unsigned j = 0; j < i; ++j)
			assert(areas[i][0] >= areas[j][0] + areas[j][1] || areas[j][0] >= areas[i][0] + areas[i][1]);
	}
	assert(!m->calibration_size && !m->staging_size && !!m->satellite_size == !!CONFIG_SATELLITE_TLE);

	for (unsigned i = 0; i < sizeof buf; ++i)
		buf[i] = i * 7;
	const uint32_t good[] = {OURS, OURS + 200, 0x1800000 - 600, m->settings_addr + 4000};
	for (unsigned i = 0; i < 4; ++i) {
		assert(f->erase(good[i]) && f->erase(good[i] + 599) && f->write(good[i], buf, 600));
		assert(f->read(good[i], back, 600) && !memcmp(buf, back, 600));
	}
	// Refused in the driver, before a single command reaches the chip (the chip model would stop the test too).
	unsigned e = erases, p = programs;
	const uint32_t bad[] = {0, 1, 0x1000, OURS - 4096, OURS - 1, 0x16ff000, 0x16fffff, 0x1800000, 0x1800001,
				0x2000000, 0x2700000, 0x3ffffff, 0x4200000, 0xffffffff, 0x80200000};
	for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
		assert(!f->erase(bad[i]));
		assert(!f->write(bad[i], buf, 1) && !f->write(bad[i], buf, 600));
	}
	assert(!f->write(OURS - 1, buf, 2) && !f->write(0x1800000 - 599, buf, 600));
	assert(!f->write(OURS, buf, 0xffffffff) && !f->write(0x1800000 - 1, buf, 0xffffffff));
	assert(e == erases && p == programs);
	any_read = true;
	assert(f->read(0, back, 600) && f->read(0x17fff00, back, 256) && !f->read(0x17fff00, back, 257));
	any_read = false;

	// A chip other firmware left in 4-byte mode, or on another 16 MB, is brought back before use.
	chip_4byte = true;
	chip_high = 2;
	assert(f->init() && !chip_4byte && !chip_high && f->write(OURS + 0x5000, buf, 4));
	// One that won't come back is not used at all.
	chip_4byte = chip_deaf = true;
	assert(!f->init() && !f->write(OURS, buf, 1) && !f->erase(OURS) && !f->read(OURS, back, 1));
	chip_4byte = chip_deaf = false;
	assert(f->init());
}

#include "test_high.h"

static uint32_t press(unsigned key)
{
	key_down[key] = true;
	settle();
	board.input->scan();
	uint32_t held = board.input->scan();
	key_down[key] = false;
	settle();
	board.input->scan();
	assert(board.input->scan() == 0);
	return held;
}

static void knob(bool a, bool b)
{
	level[HD2_ENCODER_A] = a;
	level[HD2_ENCODER_B] = b;
	settle();
	knob_isr();
}

static input_event_t key_events[8];
static unsigned key_event_count;
static void key_event(const input_event_t *ev, void *ctx)
{
	(void)ctx;
	assert(key_event_count < 8);
	key_events[key_event_count++] = *ev;
}

// The top key held for ms and let go, through the scan and the gesture engine: what it sent, one event at most
static input_event_t top_key(const keymap_entry_t *map, uint32_t ms)
{
	static input_engine_t e;
	static uint32_t at;
	input_engine_init(&e, map, board.keymap_len, at);
	key_event_count = 0;
	for (uint32_t t = 0; t < ms + 100; t += 10, at += 10) {
		key_down[KEY_TOP] = t >= 50 && t < ms + 50;
		settle();
		input_engine_step(&e, board.input->scan(), 0, at, key_event, NULL);
	}
	assert(!key_down[KEY_TOP] && key_event_count < 2);
	return key_event_count ? key_events[0] : (input_event_t){0};
}

static void test_top_key(void)
{
	assert(board.side_key_count == 3 && board.side_keys[2] == KEY_TOP && !strcmp(board.side_key_names[2], "Top"));
	for (unsigned i = 0; i < board.keymap_len; ++i)
		assert(board.keymap[i].short_action != ACT_EMERGENCY && board.keymap[i].long_action != ACT_EMERGENCY);
	// A press is the next power level. A hold is digital monitor, once however long, and no power step when let go
	for (unsigned i = 0; i < 2; ++i) {
		input_event_t ev = top_key(board.keymap, 200);
		assert(ev.action == ACT_POWER && ev.gesture == GESTURE_PRESS);
		ev = top_key(board.keymap, i ? 5000 : INPUT_LONG_MS + 50);
		assert(ev.action == ACT_MONITOR_TOGGLE && ev.gesture == GESTURE_LONG);
	}
	// What the user stored wins, each half by itself
	uint16_t slots[KEYASSIGN_SLOTS] = {0};
	keymap_entry_t map[INPUT_KEYS_MAX];
	keyassign_set(slots, 2, false, KEYFN_SCAN);
	keyassign_build(board.keymap, board.keymap_len, board.side_keys, board.side_key_count, slots, map);
	assert(top_key(map, 200).action == ACT_SCAN && top_key(map, 2000).action == ACT_MONITOR_TOGGLE);
	keyassign_set(slots, 2, false, KEYFN_DEFAULT);
	keyassign_set(slots, 2, true, KEYFN_NONE);
	keyassign_build(board.keymap, board.keymap_len, board.side_keys, board.side_key_count, slots, map);
	assert(top_key(map, 200).action == ACT_POWER && top_key(map, 2000).action == ACT_NONE);
}

static void test_input(void)
{
	board.input->init();
	assert(board.input->scan() == 0);
	for (unsigned k = 0; k < KEY_COUNT; ++k) {
		assert(press(k) == 1u << k);
		assert(!(IO_DIPLEX2 & 0x3ffu << 9) && !lock_depth);
	}
	unsigned mapped = 0;
	for (unsigned i = 0; i < board.keymap_len; ++i)
		mapped |= 1u << board.keymap[i].bit;
	assert(mapped == (1u << KEY_COUNT) - 1);
	test_top_key();
	// B first is a click to the right (spec 7.9), two steps a click.
	knob(false, true);
	assert(board.input->encoder() == 0);
	knob(true, true);
	assert(board.input->encoder() == 1);
	knob(false, true);
	knob(false, false);
	assert(board.input->encoder() == -1);
}

static uint8_t fb[10240];
static uint16_t palette[16];

static void expect_screen(unsigned from, unsigned to)
{
	for (unsigned y = from; y < to; ++y)
		for (unsigned x = 0; x < 160; ++x) {
			uint8_t b = fb[(y * 160 + x) / 2];
			assert(screen[y][x] == palette[x & 1 ? b & 15 : b >> 4]);
		}
}

static void fill(unsigned seed)
{
	srand(seed);
	for (unsigned i = 0; i < sizeof fb; ++i)
		fb[i] = rand();
	for (unsigned i = 0; i < 16; ++i)
		palette[i] = rand() | 1; // bit 0 set: a held data line shows
}

static void test_display(void)
{
	const hal_display_t *d = board.display;
	assert(d->width * d->height / 2 == GFX_FB_BYTES);
	fill(1);
	d->flush_indexed(fb, palette, 0, 128);
	assert(!sent);			// not before init
	hold(true);	// held while switching on
	d->init();
	assert(!sent && !lock_depth);
	assert(LCDC_TIMING == 0x050505 && REG32(LCDC_BASE + 0x14) == 0x050505);
	d->flush_indexed(fb, palette, 0, 128);
	board.input->scan();
	assert(!sent);
	hold(false);
	board.input->scan();
	expect_screen(0, 128);

	fill(2);
	d->flush_indexed(fb, palette, 0, 128);
	expect_screen(0, 128);
	unsigned was = sent;
	board.input->scan();
	assert(sent == was);

	fill(3);
	hold(true);
	d->flush_indexed(fb, palette, 10, 20);
	d->flush_indexed(fb, palette, 60, 70);
	assert(sent == was);
	hold(false);
	board.input->scan();
	expect_screen(10, 70);

	fill(4);
	press_after = 5000;		// goes down in the middle of a frame
	d->flush_indexed(fb, palette, 0, 128);
	assert(key_down[KEY_SK2]);
	board.input->scan();
	hold(false);
	board.input->scan();
	expect_screen(0, 128);
	assert(!lock_depth);

	d->set_backlight(40);
	assert(REG32(PWM_BASE + 8) == 16800 && REG32(PWM_BASE + 12) == 6720 && !(IO_DIPLEX0 & 1u << 17));
	d->set_backlight(0);
	assert(REG32(PWM_BASE) == 0 && !level[HD2_BACKLIGHT_PIN]);
}

static void test_power(void)
{
	const hal_power_t *p = board.power;
	assert(p->battery_mv() == 8000 && p->battery_pct() == 100); // raw 825 (spec 7.5)
	adc_raw = 619;
	for (unsigned i = 0; i < 100; ++i) {
		now_us += 600000;
		p->battery_mv();
	}
	assert(p->battery_mv() <= 6010 && p->battery_pct() <= 1);
	adc_raw = 825;
	assert(p->volume() == -1 && p->switch_on());
	level[HD2_POWER_SENSE] = true;
	settle();
	assert(p->switch_on());
	now_us += 509000;
	assert(p->switch_on());
	level[HD2_POWER_SENSE] = false; // a bounce starts again
	settle();
	assert(p->switch_on());
	level[HD2_POWER_SENSE] = true;
	settle();
	assert(p->switch_on());
	now_us += 510000;
	assert(!p->switch_on());
	level[HD2_POWER_SENSE] = false;
	settle();
}

// --- The PCM stream, as core/radio/beep.c and core/dmr/ambe/ambeVoice.c use it ------------------------------------------

static unsigned lead;		// silent blocks before the tone
static bool voice;		// blocks from the vocoder, else a tone

static void block(const int16_t *mic, int16_t *spk, void *ctx)
{
	const uint8_t bits[VOCODER_BITS] = {0};
	(void)mic;
	assert(ctx == &lead);
	if (voice && board.vocoder->present())
		board.vocoder->decode(bits, spk);
	else
		for (unsigned i = 0; i < AUDIO_BLOCK_SAMPLES; ++i)
			spk[i] = voice || lead ? 0 : i & 4 ? 9000 : -9000;
	lead -= lead != 0;
}

static void play(bool a_voice)
{
	voice = a_voice;
	lead = a_voice ? 0 : (board.audio->speaker_lead_ms + 19) / 20;
	assert(board.audio->start(block, &lead));
	board.audio->speaker_pcm(true);
}

static void play_end(void)
{
	board.audio->stop();
	board.audio->speaker_pcm(false);
}

static int fifo_peak(void)
{
	const uint8_t *fifo = (const uint8_t *)(uintptr_t)(HRC7000_BUF_BASE + C7_PROMPT_FIFO);
	int peak = 0;
	for (unsigned k = 0; k < C7_PROMPT_CHUNK; ++k) {
		int v = abs((int16_t)(fifo[2 * k] | fifo[2 * k + 1] << 8));
		peak = v > peak ? v : peak;
	}
	return peak;
}

static void fifo_clear(void)
{
	memset((void *)(uintptr_t)(HRC7000_BUF_BASE + C7_PROMPT_FIFO), 0, 2 * C7_PROMPT_CHUNK);
}

static uint32_t next_poll;	// the radio task's rx_watch
static void run(unsigned ms)
{
	static unsigned half;	// 100 us steps to the next 10 ms of microphone samples
	for (unsigned i = 0; i < ms * 10; ++i) {
		now_us += 100;
		on_delay_us(0);
		if (fifo_due && (int32_t)(now_us - fifo_due) >= 0)
			fifo_isr();
		if (stream_on && ++half >= 100) {
			half = 0;
			mic_isr();
		}
		if (tasks[1].woken)
			task_once(1);
		if ((int32_t)(now_us - next_poll) >= 0)
			next_poll = now_us + board.radio->rx_watch() * 1000;
	}
}

static uint32_t openings(void)
{
	hd2_pcm_stats_t st;
	hd2_pcm_stats(&st);
	return st.opened;
}

// The output held open after a key, on an FM channel with the squelch closed
static void test_warm(void)
{
	const hal_audio_t *a = board.audio;
	assert(a->speaker_warm && a->speaker_hang_s == 5 && a->speaker_lead_ms == HD2_LEAD);
	uint32_t was = openings();
	a->speaker_warm(true);
	assert(codec_heard() == false && amp_heard() && !level[HD2_FM_AUDIO] && REG32(SYS_BASE + 0x88) == 1);
	for (unsigned i = 0; i < 5; ++i) {	// beeps and tunes: one opening for all
		play(false);
		lead = 1;
		run(100);
		assert(codec_heard() && fifo_peak() == 9000);
		assert(board.radio->rx(i & 1 ? 162400000 : 162475000, RADIO_BW_25K, NULL));
		play_end();
		run(50);
		assert(amp_heard());
	}
	assert(openings() == was + 1);
	board.radio->audio(true);	// the squelch opens: FM at once
	assert(fm_heard());
	fifo_clear();
	play(false);
	lead = 1;
	while (!fifo_peak()) {
		assert(amp_heard());
		run(1);
	}
	assert(codec_heard());		// changed over before the beep's first sound
	play_end();
	run(5);
	assert(fm_heard());
	board.radio->audio(false);
	assert(amp_heard() && !level[HD2_FM_AUDIO]);
	a->speaker_warm(false);		// the hang is over
	assert(!amp_heard() && REG32(SYS_BASE + 0x88) == 0);

	// An RF fault ends it, until the next beep
	radio_status_t st;
	a->speaker_warm(true);
	rf_deaf = true;
	board.radio->status(&st);
	sync_pins();
	run(50);
	assert(!amp_heard());
	rf_deaf = false;
	play(false);
	run(21);
	assert(codec_heard());
	play_end();
	run(21);
	assert(amp_heard());
	a->speaker_warm(false);
	assert(!amp_heard());
	now_us += 5000000;
	board.radio->status(&st);
	assert(hd2_rf_ok());
}

static void put_centers(const char *tag, const uint16_t *v)
{
	memcpy(chip + 0x40 + 134, tag, 4);
	for (unsigned i = 0; i < 6; ++i) {
		chip[0x40 + 138 + 2 * i] = v[i] >> 8;
		chip[0x40 + 139 + 2 * i] = v[i];
	}
}

#if HD2_TRANSMIT
// A made-up table: 0.5 W is base, then base + 2 every other point. Low 21, Mid 30 and 32, High 45 and 47
static void put_power(const char *tag, uint8_t base)
{
	memcpy(chip + 0x40, tag, 4);
	for (unsigned i = 0; i < 24; ++i) {
		const uint8_t row[] = {21, 30 + 2 * (i & 1), 45 + 2 * (i & 1)};
		memcpy(chip + 0x44 + 4 * i, row, 3);
		chip[0x44 + 4 * i + 3] = base + 2 * (i & 1);
	}
}
#endif

static void test_cal(void)
{
	const struct {
		const char *tag;
		uint16_t v[6];
		uint8_t center;
	} cases[] = {
		{"FERR", {100, 100, 100, 100, 100, 100}, 100}, {"FERR", {64, 64, 64, 64, 64, 64}, 64},
		{"FERR", {192, 192, 192, 192, 192, 192}, 192}, {"FERR", {63, 63, 63, 63, 63, 63}, 0},
		{"FERR", {193, 193, 193, 193, 193, 193}, 0}, {"FERR", {356, 356, 356, 356, 356, 356}, 0},
		{"FERR", {100, 100, 100, 100, 100, 101}, 0}, {"FERX", {100, 100, 100, 100, 100, 100}, 0},
		{"\xff\xff\xff\xff", {0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff}, 0}
	};
	for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
		put_centers(cases[i].tag, cases[i].v);
		hd2_cal_load();
		assert(hd2_cal.center_ok == (cases[i].center != 0));
		assert(hd2_cal.center == (cases[i].center ? cases[i].center : 0x80));
	}
	put_centers(cases[0].tag, cases[0].v);	// for the rest of the test
#if HD2_TRANSMIT
	put_power("TPWR", 10);
	hd2_cal_load();
#endif
}

static void test_radio(void)
{
	const hal_radio_t *r = board.radio;
	const subtone_t none = {TONE_NONE, 0}, ctcss = {TONE_CTCSS, 1000};
	radio_status_t st;
	r->init();
	safe();
	assert(hd2_rf_ok() && !amp_heard() && !level[HD2_RX_EN]);
	r->status(&st);
	assert(st.noise == UINT8_MAX);

	assert(!r->rx(135999999, RADIO_BW_25K, &none) && !r->rx(300000000, RADIO_BW_25K, &none));
	const struct {
		uint32_t hz;
		bool uhf;
	} at[] = {{136000000, false}, {162475000, false}, {174000000, false}, {400000000, true}, {480000000, true}};
	for (unsigned i = 0; i < 5; ++i)
		for (int bw = RADIO_BW_12K5; bw <= RADIO_BW_25K; ++bw) {
			assert(r->rx(at[i].hz, bw, &none));
			uint32_t word = (uint32_t)rf[0][0x29] << 16 | rf[0][0x2a];
			assert(word == at1846s_freq_word(at[i].hz));
			assert(rf[0][0x30] == (bw == RADIO_BW_25K ? 0x70a6 : 0x60a6)); // receiving, muted
			assert(level[HD2_RX_EN] && level[HD2_UHF] == at[i].uhf && !amp_heard());
			assert(rf[0][0x58] == 0x8005 && rf[0][0x44] == 0x0aaf && rf[0][0x41] == 0x431e &&
			       rf[0][0x33] == 0x44a5 && rf[0][0x0a] == 0x4380 && rf[0][0x39] == 0x0b24);
			safe();
		}
	r->status(&st);
	assert(st.noise == 35 && st.rssi_dbm == 80 - 151 && st.tone_ok);

	// Transmit: refused for every request, and nothing moves.
	bool before[96];
	memcpy(before, level, sizeof level);
	unsigned writes = rf_writes;
	for (uint32_t hz = 0; hz < 1000000000; hz += 12500 * 101)
		for (int power = 0; power < 256; power += 51)
			assert(!r->tx(hz, RADIO_BW_25K, power, &ctcss) && !r->tx(hz, RADIO_BW_12K5, power, NULL));
	r->tx_off();
	assert(!memcmp(before, level, sizeof level) && writes == rf_writes);
	assert(board_can_tx() == HD2_TRANSMIT && !r->tx_tone == !HD2_APRS_TX && !r->tx_dtmf == !HD2_APRS_TX && !r->tx_tail == !HD2_APRS_TX && !r->tx_drive && !r->tx_drive_now);
	safe();

	// Sub-audio
	assert(r->rx(162475000, RADIO_BW_25K, &ctcss));
	assert(rf[0][0x4d] == 10000);
	r->status(&st);
	assert(!st.tone_ok);
	flags_now = AT1846S_FLAG_CTCSS2 | AT1846S_FLAG_SQ;
	r->status(&st);
	assert(st.tone_ok && st.carrier);

	// Sound: both outputs, and a change of output while it plays
	r->audio(true);
	assert(fm_heard() && !level[HD2_SPEAKER_AMP] && rf[0][0x30] == 0x7026);
	level[HD2_ACCESSORY_DETECT] = false;
	settle();
	r->rx_watch();
	assert(fm_heard() && !level[HD2_ACCESSORY_AMP] && level[HD2_SPEAKER_AMP]);
	level[HD2_ACCESSORY_DETECT] = true;
	settle();
	r->rx_watch();
	assert(fm_heard() && !level[HD2_SPEAKER_AMP]);

	// A beep over it, then back to FM once it is over
	play(false);
	run(21);	// open before the lead is over
	assert(codec_heard() && (rf[0][0x30] & 0x80) && lead);
	run(240);
	assert(fifo_peak() == 9000);
	play_end();
	run(21);
	assert(fm_heard());
	r->audio(false);
	assert(!amp_heard() && (rf[0][0x30] & 0x80));
	play(false);
	run(21);
	assert(codec_heard());
	assert(r->rx(162400000, RADIO_BW_25K, &none)); // a tune doesn't cut it
	assert(codec_heard());
	play_end();
	run(21);
	assert(!amp_heard());
	test_warm();

	// Every bus failure during a tune ends silent and off, and the radio finds its way back.
	r->audio(true);
	rf_writes = 0;
	assert(r->rx(162475000, RADIO_BW_25K, &none));
	unsigned all = rf_writes;
	assert(all > 10);
	for (unsigned n = 1; n <= all; ++n) {
		now_us += 100000;
		r->rx_watch();
		rf_writes = 0;
		rf_nack = n;
		bool ok = r->rx(n & 1 ? 162475000 : 162400000, RADIO_BW_25K, &none);
		sync_pins();
		rf_nack = 0;
		safe();
		if (ok)
			continue;	// fewer writes than the first time
		assert(!amp_heard() && !level[HD2_RX_EN] && !hd2_rf_ok());
		r->rx_watch();
		assert(!amp_heard());
		r->status(&st);
		assert(st.noise == UINT8_MAX && !level[HD2_RX_EN]);
		now_us += 5000000;
		r->status(&st);
		assert(hd2_rf_ok() && st.noise == noise_now && level[HD2_RX_EN]);
		r->rx_watch();
		assert(fm_heard());
	}
}

#define MODEM(reg) REG32(HRC7000_REG_BASE + (reg))
static unsigned calls_seen, code_seen, lc_seen;

static void on_dmr(const dmr_event_t *ev, void *ctx)
{
	assert(ctx == &calls_seen);
	assert(ev->kind != DMR_EV_TX_SLOT_STARTED && ev->kind != DMR_EV_TX_SLOT_ENDED && ev->kind != DMR_EV_TX_DONE);
	if (ev->kind == DMR_EV_BURST_RX && ev->burst->kind == DMR_BURST_VOICE_LC_HEADER) {
		calls_seen++;
		code_seen = ev->burst->cc;
		lc_seen = ev->burst->lc_valid;
	}
}

static void lc_header(unsigned color_code)
{
	MODEM(C7_RX_TYPE_INFO) = DMR_BURST_VOICE_LC_HEADER << 8 | color_code << 4 | 1u << 2 | 2u;
	MODEM(C7_SYS_INTERP_LIST) = 1u << 3;	// a burst deframed
	modem_isr[0]();
	MODEM(C7_SYS_INTERP_LIST) = 0;
	dmr_task_once();
}

static void diag_has(const char *text)
{
	char line[40];
	for (uint8_t i = 0; board.diag_line(i, line, sizeof line); ++i) {
		assert(strlen(line) < 40);
		if (strstr(line, text))
			return;
	}
	fprintf(stderr, "no diagnostics line with %s\n", text);
	assert(0);
}

// The modem's audio bias on channel C alone. safe() holds channel B at 0 and off everywhere
static void expect_bias(bool on)
{
	safe();
	assert(DAC_DATA_A == 0 && DAC_DATA_C == (on ? 1825 : 0) && DAC_PD_MODE_EN == 0);
	assert(DAC_PD_CTRL == (DAC_A_OFF | DAC_B_OFF | (on ? 0 : DAC_C_OFF)));
}

// Receiving FM exactly as before DMR existed, whatever ran in between
static void expect_fm(const uint16_t want[2][128])
{
	for (unsigned p = 0; p < 2; ++p)
		for (unsigned i = 0; i < 128; ++i)
			if (rf[p][i] != want[p][i]) {
				printf("RF register %u:%02x is %04x, was %04x\n", p, i, rf[p][i], want[p][i]);
				assert(0);
			}
	expect_bias(false);
	assert(level[HD2_RX_EN] && !modem_on && MODEM(C7_WORK_MODE) == C7_WORK_MODE_FM);
	safe();
}

static void to_fm_and_back(void)
{
	const subtone_t none = {TONE_NONE, 0};
	play_end();	// the core stops the voice before a mode change
	board.radio->set_mode(RADIO_MODE_FM);
	assert(!amp_heard());
	assert(board.radio->rx(446000000, RADIO_BW_25K, &none));
	board.radio->audio(true);
	run(21);
	assert(fm_heard());
	board.radio->set_mode(RADIO_MODE_DMR);
	assert(!amp_heard());
	assert(board.radio->rx(446000000, RADIO_BW_12K5, &none));
}

// On a DMR channel, with a codec in the slot or without
static void test_voice(bool codec)
{
	const hal_vocoder_t *v = board.vocoder;
	int16_t pcm[VOCODER_FRAME_SAMPLES] = {1, 2, 3};
	uint8_t bits[VOCODER_BITS];
	radio_status_t st;
	assert(v->present() == codec);
	assert(codec ? !strcmp(v->profile(), "hd2v3-321") : !v->profile());
	memset(bits, 1, sizeof bits);
	v->encode(pcm, bits);	// with HD2_TX=dmr only, else never reaches the codec, whose encoder stops this test
	for (unsigned i = 0; i < sizeof bits; ++i)
		assert(bits[i] == (HD2_TRANSMIT && codec && !i));	// the stand-in encoder sets the first bit
#if !HD2_TRANSMIT
	hrc_vocoder.encode(pcm, bits);
#endif
	board.diag_reset();
	diag_has(codec ? "codec 321 frames0" : "codec none frames0");

	// A call: the amplifier opens as the first sound starts to play and closes at the end
	for (unsigned call = 0; call < 3; ++call) {
		fifo_clear();
		play(true);
		unsigned ms = 0;
		while (codec && !fifo_peak() && ms++ < 200) {
			assert(!amp_heard() || codec_heard());
			run(1);
		}
		assert(codec_heard() == codec);	// open before the first syllable plays
		assert(ms < 200);
		run(5);
		assert(codec_heard() == codec && amp_heard() == codec);
		assert(!codec || !level[HD2_SPEAKER_AMP]);
		level[HD2_ACCESSORY_DETECT] = false;
		settle();
		run(500);
		assert(codec_heard() == codec && amp_heard() == codec && fifo_peak() == (codec ? 0x1000 : 0));
		assert(!codec || !level[HD2_ACCESSORY_AMP]);
		level[HD2_ACCESSORY_DETECT] = true;
		settle();
		play_end();
		run(21);
		assert(!amp_heard() && !level[HD2_FM_AUDIO] && REG32(SYS_BASE + 0x88) == 0);
	}
	diag_has(codec ? "codec 321 frames8" : "codec none frames0");

	// Held open: only with a codec, across a mode change, and a call opens nothing again
	board.audio->speaker_warm(true);
	assert(amp_heard() == codec);
	uint32_t was = openings();
	play(true);
	run(200);
	assert(codec_heard() == codec && openings() == was);
	play_end();
	run(21);
	assert(amp_heard() == codec);
	board.audio->speaker_warm(false);
	assert(!amp_heard());

	// The channel changes during a call
	play(true);
	run(200);
	assert(amp_heard() == codec);
	to_fm_and_back();
	run(200);
	assert(!amp_heard());

	// The RF bus fails during a call: silent at once, for the rest of it. The next call is heard
	play(true);
	run(200);
	assert(amp_heard() == codec);
	rf_deaf = true;
	board.radio->status(&st);
	sync_pins();
	assert(!amp_heard() && !level[HD2_RX_EN]);
	run(200);
	assert(!amp_heard());
	rf_deaf = false;
	now_us += 5000000;
	board.radio->status(&st);
	assert(hd2_rf_ok() && level[HD2_RX_EN]);
	run(200);
	assert(!amp_heard());
	play_end();
	run(21);
	play(true);
	run(200);
	assert(amp_heard() == codec);
	play_end();
	run(21);
	assert(!amp_heard());
	safe();
}

// Stock's start-up steps (spec 7.15), seen at each pause
static unsigned pauses, busy_ms;
static void at_pause(uint32_t ms)
{
	const uint8_t *c = (const uint8_t *)(uintptr_t)(HRC7000_BUF_BASE + C7_CODEC);
	unsigned vic = c[C7_CODEC_CR_VIC] & 3;
	assert(!amp_heard() && !(MODEM(C7_SYS_SOFT_RSTN) & 0x10));
	if (ms == 10) {
		assert(pauses == 3 && c[C7_CODEC_CR_DAC] & 0x80 && !(c[C7_CODEC_CR_DAC] & 0x10));
		busy_ms -= busy_ms ? 10 : 0;
		if (!busy_ms)
			MODEM(C7_LINEOUT_CTRL) &= ~(1u << 31);
		return;
	}
	switch (pauses++) {
	case 0: assert(ms >= 2 && vic == 3); break;
	case 1: assert(ms >= 100 && vic == 2); break;
	case 2:
		assert(ms >= 100 && vic == 0 && c[C7_CODEC_CR_CK] == 0x40 && !c[C7_CODEC_CR_MIC1]);
		assert(c[C7_CODEC_CR_MIC2] & 0x40 && c[C7_CODEC_AICR_ADC] == 0xc0 && (c[C7_CODEC_CR_ADC] & 0x90) == 0x80);
		break;
	case 3:
		assert(ms >= 100 && !(c[C7_CODEC_CR_ADC] & 0x90) && !(c[C7_CODEC_CR_DAC] & 0x90));
		assert(c[C7_CODEC_AICR_DAC] == 0xc0);
		break;
	default: assert(0);
	}
}

static void test_codec_start(void)
{
	uint8_t *c = (uint8_t *)(uintptr_t)(HRC7000_BUF_BASE + C7_CODEC);
	const uint32_t want = HD2_CODEC_START_FULL ? 0x1fc : 0x190;
	// As the radio's start-up left it
	assert(MODEM(C7_SYS_SOFT_RSTN) == want && MODEM(C7_LINEOUT_CTRL) == 0 && hd2_codec.ready);
	assert(c[C7_CODEC_GCR_DACL] == 0xb9 && c[C7_CODEC_GCR_ADCL] == 0x8e);
	board.radio->audio(false);
	const struct {
		unsigned busy, waited;
	} tries[] = {{0, 0}, {120, 120}, {100000, 500}};
	for (unsigned i = 0; i < 3; ++i) {
		c[C7_CODEC_CR_ADC] = c[C7_CODEC_CR_DAC] = 0xff;	// what the steps must clear
		MODEM(C7_SYS_SOFT_RSTN) = 0xfffffff3;	// what is out of reset stays out
		MODEM(C7_LINEOUT_CTRL) = tries[i].busy ? 1u << 31 : 0;
		busy_ms = tries[i].busy;
		pauses = 0;
		on_delay = at_pause;
		hd2_codec_start();
		on_delay = NULL;
		assert(pauses == 4 && hd2_codec.ms == tries[i].waited && hd2_codec.ready == (i < 2));
		assert(MODEM(C7_SYS_SOFT_RSTN) == (0xffffffe3u | want) && MODEM(C7_LINEOUT_CTRL) == 0);
	}
	MODEM(C7_SYS_SOFT_RSTN) = want;
	safe();
}

// The third page, on a radio that has played something. Reading it changes nothing
static void test_sound_page(void)
{
	static uint32_t before[0x600 / 4], after[0x600 / 4];
	char line[40];
	memcpy(before, (void *)(uintptr_t)HRC7000_REG_BASE, sizeof before);
	for (unsigned i = 0; i < 11; ++i) {
		assert(board.diag_line(24 + i, line, sizeof line) && line[0] && strlen(line) <= 36);
	}
#if defined(HD2_GPS_TEST) || CONFIG_GPS
	assert(board.diag_line(35, line, sizeof line) && !line[0]);
	assert(board.diag_line(HD2_APRS_TX ? 48 : 36, line, sizeof line) && strstr(line, "GPS UART2"));
	assert(!HD2_APRS_TX || (board.diag_line(37, line, sizeof line) && strstr(line, "tx ")));	// the transmitter's page is whole
#else
	assert(board.diag_line(35, line, sizeof line) == (HD2_TRANSMIT || CONFIG_APRS_RX));
#endif
	assert(board.diag_line(23, line, sizeof line) && !line[0]);
	memcpy(after, (void *)(uintptr_t)HRC7000_REG_BASE, sizeof after);
	assert(!memcmp(before, after, sizeof after));
}

static void test_dmr(bool codec)
{
	const hal_radio_t *r = board.radio;
	const subtone_t none = {TONE_NONE, 0};
	const dmr_config_t cfg = {.own_id = 1234567, .cc = 5, .repeater = true};
	radio_status_t st;
	static uint16_t fm[2][2][128];
	assert(board.caps & CAP_DMR && board.dmr == (HD2_TRANSMIT ? HD2_MODEM : &hrc_dmr) && board.vocoder == &hd2_vocoder && board.audio == &hd2_pcm && (board.air == &hrc_air) == !HD2_AIR_TX && !!board.afsk == CONFIG_APRS_RX);
#if CONFIG_APRS_RX
	const hal_afsk_t *af = board.afsk;
	assert(!!af->tx_start == HD2_APRS_TX && !!af->tx_stop == HD2_APRS_TX && !!af->tx_busy == HD2_APRS_TX && af->rx_ungated);
#if RFOUNDRY_AFSK_KEY
	assert(!!af->tx_key == HD2_APRS_TX);
#endif
	assert(r->rx(144390000, RADIO_BW_25K, &none));
	r->audio(false);
	assert(af->rx_start() && modem_on && !amp_heard() && !(rf[0][0x30] & 0x80));
	expect_bias(true);
	assert(!af->rx_start());
	MODEM(C7_FM_ADDR_SW) = 1;
	hd2_modem.buf[C7_FM_RX_AUDIO] = 0x12;
	hd2_modem.buf[C7_FM_RX_AUDIO + 1] = 0x34;
	MODEM(C7_SYS_INTERP_LIST) = 1u << 14;
	modem_isr[0]();
	MODEM(C7_SYS_INTERP_LIST) = 0;
	int16_t samples[HRC7000_FM_RX_SAMPLES];
	assert(af->rx_read(samples, HRC7000_FM_RX_SAMPLES) == HRC7000_FM_RX_SAMPLES && samples[0] == 0x1234);
	r->audio(true);
	assert(fm_heard());
	r->audio(false);
	assert(!amp_heard() && !(rf[0][0x30] & 0x80));
	// The host register model never clears the pending bit. Each ISR pass sees it again.
	uint32_t blocks, lost;
	af->rx_stats(&blocks, &lost);
	assert(blocks > 0 && lost == 0);
	diag_has("APRS blocks ");
	diag_has("peak 1234 fail 0");
	diag_has("frames 3 fcs 1");
	af->rx_stop();
	assert(!modem_on && (rf[0][0x30] & 0x80));
	expect_bias(false);
	safe();
#endif
	assert(!r->dmr_tx_end == !HD2_TRANSMIT);

	for (int bw = RADIO_BW_12K5; bw <= RADIO_BW_25K; ++bw) {
		assert(r->rx(446000000, bw, &none));
		memcpy(fm[bw == RADIO_BW_25K], rf, sizeof rf);
	}
	r->audio(true);
	assert(fm_heard());
	assert(!board.dmr->start(&cfg, on_dmr, &calls_seen));	// not in DMR

	// FM to DMR: silent, the RF chip's output open to the modem, the source on the codec
	uint32_t dacs[64];
	IO_DIPLEX2 |= 7u << 27;
	uint32_t mux = IO_DIPLEX2;
	r->set_mode(RADIO_MODE_DMR);
	expect_bias(true);
	assert(IO_DIPLEX2 == (mux & ~IO_DIPLEX2_DAC_C));	// channel B's pin isn't routed
	memcpy(dacs, (void *)(uintptr_t)DAC_BASE, sizeof dacs);
	assert(!amp_heard());
	assert(r->rx(446000000, RADIO_BW_12K5, &none));
	assert(rf[0][0x30] == 0x6026 && level[HD2_RX_EN] && level[HD2_UHF] && !level[HD2_FM_AUDIO]);
	uint32_t word = (uint32_t)rf[0][0x29] << 16 | rf[0][0x2a];
	assert(word == at1846s_freq_word(446000000));
#if HD2_DMR_STOCK_WORDS
	assert(rf[0][0x58] == 0xbcfd && rf[0][0x44] == 0x0ad1 && rf[0][0x41] == 0x470f && rf[0][0x39] == 0x0f24);
#else
	assert(rf[0][0x58] == 0x9cdd && rf[0][0x44] == 0x07ef && rf[0][0x41] == 0x4122 && rf[0][0x40] == 0x0031);
	assert(rf[0][0x33] == 0x44a5 && rf[0][0x0a] == 0x7c20 && rf[0][0x39] == 0xa39);
#endif
	assert(MODEM(C7_WORK_MODE) == C7_WORK_MODE_DMR && modem_on);
	assert((MODEM(C7_RF_MODE) & ~(1u << 12)) == (0x034c9860u & ~(1u << 12)));	// bit 12: the engine's
	r->status(&st);
	assert(st.rssi_dbm == 80 + 5 - 151 && st.tone_ok); // the driver adds 5 at 12.5 kHz

	// A call's header reaches the stack and the diagnostics. FM sound stays off, whoever asks
	assert(board.dmr->start(&cfg, on_dmr, &calls_seen));
	board.dmr->set_cc_filter(-1);
	lc_header(5);
	assert(calls_seen == 1 && code_seen == 5);
	diag_has("cc5 ");
	diag_has("H1 ");
	r->audio(true);
	for (unsigned i = 0; i < 10; ++i) {
		r->rx_watch();
		modem_isr[1]();
		modem_isr[2]();
		modem_isr[3]();
		dmr_task_once();
		assert(!amp_heard() && !level[HD2_FM_AUDIO]);
	}
	MODEM(0x128) = 0x04c0u << 16 | 0x3b83;	// +1216 and -1149
	r->rx_watch();
	MODEM(0x128) = 10u << 16 | 0x3ff6;
	r->rx_watch();
	diag_has("af hi10 lo-10");
	diag_has("swing2365 max1216 min-1149");
	diag_has("rf s85 n35 lost");
	diag_has(" t100 cal ok");
	assert(MODEM(C7_SIG_CENTER) == (100u << 24 | 100u << 16) && MODEM(C7_RF_MOD_BIAS) >> 16 == 100 + 384);
	diag_has(HD2_DMR_STOCK_WORDS ? "mode 034C8860 rf stock bias1825" : "mode 034C8860 rf shared bias1825");	// any color code: bit 12 off

	// Transmit: refused at every door, and nothing moves
	unsigned writes = rf_writes;
	bool before[96];
	uint32_t modem[0x600 / 4];
	memcpy(before, level, sizeof level);
	memcpy(modem, (void *)(uintptr_t)HRC7000_REG_BASE, sizeof modem);
	const dmr_tx_burst_t burst = {.kind = DMR_BURST_VOICE_LC_HEADER, .len = 12};
	const uint8_t lc[9] = {0};
	const hal_dmr_modem_t *m = board.dmr;
	assert(!r->tx(446000000, RADIO_BW_12K5, 0, &none) && !r->tx(162475000, RADIO_BW_12K5, 0, NULL));
	for (int timing = DMR_TIMING_OWN; timing <= DMR_TIMING_ASAP; ++timing)
		for (int access = DMR_ACCESS_IMPOLITE; access <= DMR_ACCESS_POLITE_ALL; ++access)
			for (int8_t ts = 0; ts <= 2; ++ts) {
				assert(!m->tx_begin(timing, ts, access));
				assert(!m->tx_queue(&burst) && (HD2_TRANSMIT || m->tx_queue_space() == 0) && m->tx_fill(&burst) == -1);
				m->set_embedded_lc(lc);
				m->set_burst_f(NULL);
				m->tx_listen();
				assert(!m->tx_listen_split() && !m->is_transmitting());
				m->tx_end();
				m->tx_abort();
			}
	assert(!hrc_dmr_tx_end() && !hrc_dmr_tx_active());
	r->tx_off();
	assert(!memcmp(modem, (void *)(uintptr_t)HRC7000_REG_BASE, sizeof modem));
	hrc_dmr_tx_drop();	// restarts the receiver, no more
	for (unsigned i = 0; i < 200; ++i) {
		now_us += 30000;
		modem_isr[i % 4]();
		dmr_task_once();
		safe();
	}
	assert(!memcmp(before, level, sizeof level) && writes == rf_writes);
	assert(!memcmp(dacs, (void *)(uintptr_t)DAC_BASE, sizeof dacs));

	// A beep in DMR sounds, and leaves silence
	r->audio(false);
	play(false);
	run(300);
	assert(codec_heard() && MODEM(C7_WORK_MODE) == C7_WORK_MODE_DMR);
	play_end();
	run(21);
	assert(!amp_heard() && REG32(SYS_BASE + 0x88) == 0);
	r->audio(true);
	test_voice(codec);

	// Back to FM on either bandwidth: every register as it was, and FM is heard again
	for (unsigned i = 0; i < 4; ++i) {
		bool wide = i & 1;
		board.dmr->stop();
		r->set_mode(RADIO_MODE_FM);
		assert(!amp_heard());
		assert(r->rx(446000000, wide ? RADIO_BW_25K : RADIO_BW_12K5, &none));
		fm[wide][0][0x49] = rf[0][0x49];	// written once, by the first tune ever
		expect_fm(fm[wide]);
		r->audio(true);
		assert(fm_heard());
		r->audio(false);
		r->audio(true);
		r->set_mode(RADIO_MODE_DMR);
		assert(!amp_heard() && r->rx(446000000, RADIO_BW_12K5, &none));
		r->rx_watch();
		assert(!amp_heard() && rf[0][0x30] == 0x6026 && modem_on);
	}

	// Every bus failure during a DMR tune: receiver off, silent, then found again, still in DMR
	rf_writes = 0;
	assert(r->rx(162475000, RADIO_BW_12K5, &none));
	unsigned all = rf_writes;
	for (unsigned n = 1; n <= all; ++n) {
		rf_writes = 0;
		rf_nack = n;
		bool ok = r->rx(n & 1 ? 446000000 : 162475000, RADIO_BW_12K5, &none);
		sync_pins();
		rf_nack = 0;
		safe();
		if (ok)
			continue;
		assert(!hd2_rf_ok() && !level[HD2_RX_EN]);
		r->rx_watch();
		lc_header(5);	// the modem runs on
		assert(!amp_heard());
		play(false);	// and so do beeps
		run(300);
		assert(codec_heard());
		play_end();
		now_us += 5000000;
		r->status(&st);
		r->rx_watch();
		assert(hd2_rf_ok() && st.noise == noise_now && level[HD2_RX_EN] && !amp_heard());
		assert(rf[0][0x30] == 0x6026 && MODEM(C7_WORK_MODE) == C7_WORK_MODE_DMR);
	}
	expect_bias(true);
	// A mode change that no tune follows is made good by the next status
	r->set_mode(RADIO_MODE_FM);
	r->status(&st);
	assert(MODEM(C7_WORK_MODE) == C7_WORK_MODE_FM && (rf[0][0x30] & 0x80) && level[HD2_RX_EN]);
	assert(rf[0][0x58] == 0x8005);
	test_sound_page();
	board.diag_reset();
	diag_has("V0 H0 ");
	assert(r->rx(162475000, RADIO_BW_25K, &none));
	safe();
}

static unsigned air_events;
#if HD2_AIR_TX
static bool trunked;
bool radio_p25_trunked(void) { return trunked; }
static unsigned started_air, done_air;
static void voice_event(const air_event_t *ev, void *ctx)
{
	(void)ctx;
	assert(ev->kind != AIR_EV_TX_UNDERRUN);
	started_air += ev->kind == AIR_EV_TX_STARTED;
	done_air += ev->kind == AIR_EV_TX_DONE;
}
#endif
static void on_air(const air_event_t *ev, void *ctx)
{
	(void)ctx;
	assert(ev->kind != AIR_EV_TX_STARTED && ev->kind != AIR_EV_TX_SPACE && ev->kind != AIR_EV_TX_DONE &&
	       ev->kind != AIR_EV_TX_UNDERRUN);
	air_events++;
}

// Air profiles: the shared soft modem on the modem's receive copy, the board in DMR mode (hal_radio.h)
static void test_air(void)
{
	const hal_radio_t *r = board.radio;
	const hal_air_t *air = board.air;
	const subtone_t none = {TONE_NONE, 0};
	const dmr_config_t cfg = {.own_id = 1234567, .cc = 5, .repeater = true};
	const air_mode_t *const modes[] = {&p25_air_mode, &nxdn_air_mode, &nxdn_air_mode_9600, &ysf_air_mode,
#if CONFIG_DSTAR
		&dstar_air_mode,
#endif
	};
	const unsigned count = sizeof modes / sizeof modes[0];
	const air_tx_chunk_t chunk = {.nsyms = 144};
	static uint16_t fm[2][128];
	radio_status_t st;

	assert(r->rx(162475000, RADIO_BW_25K, &none));
	memcpy(fm, rf, sizeof fm);
	assert(!air->open(&p25_air_mode.profile, on_air, NULL));	// not in FM

	for (unsigned i = 0; i < 3 * count; ++i) {
		const air_profile_t *p = &modes[i % count]->profile;
		uint32_t fit = air->fit(p);
		assert((fit & AIR_FIT_RX) && !!(fit & AIR_FIT_TX) == HD2_AIR_TX && (fit & AIR_FIT_UNTESTED));
		// From FM, or in the third round straight from a DMR call
		r->set_mode(RADIO_MODE_DMR);
		assert(r->rx(446000000, RADIO_BW_12K5, &none));
		if (i >= 2 * count) {
			assert(board.dmr->start(&cfg, on_dmr, &calls_seen));
			lc_header(5);
			board.dmr->stop();
		}
		MODEM(C7_LAYER2_TXRX_CTRL) = 0;
		uint32_t control = MODEM(C7_RF_CONTROL), bias = MODEM(C7_RF_MOD_BIAS), mask = MODEM(C7_SYS_INTERP_MASK);
		assert(air->open(p, on_air, NULL) && !air->open(p, on_air, NULL));
		assert(MODEM(C7_WORK_MODE) == C7_WORK_MODE_FM && MODEM(C7_SYS_INTERP_MASK) & C7_SYS_FM_RX);
		assert(rf[0][0x30] == 0x6026 && modem_on);
		expect_bias(true);

		// A second of the receive copy: noise, or a tone of whole symbols
		volatile uint8_t *copy = (volatile uint8_t *)(uintptr_t)(HRC7000_BUF_BASE + C7_FM_RX_AUDIO);
		for (unsigned half = 0; half < 32; ++half) {
			for (unsigned k = 0; k < HRC7000_FM_RX_SAMPLES * 4; k += 2) {
				int v = half < 16 ? rand() % 4000 - 2000 : k / 2 % 10 < 5 ? 1500 : -1500;
				copy[k] = (uint8_t)(v >> 8);
				copy[k + 1] = (uint8_t)v;
			}
			now_us += HRC7000_FM_RX_SAMPLES * 125;
			MODEM(C7_FM_ADDR_SW) = 1 + half % 2;
			MODEM(C7_SYS_INTERP_LIST) = C7_SYS_FM_RX;
			modem_isr[0]();
			MODEM(C7_SYS_INTERP_LIST) = 0;
			modem_isr[1 + half % 3]();	// a slot or RF TX interrupt that shouldn't come
			dmr_task_once();
			r->rx_watch();
			safe();
			assert(!amp_heard());	// no call, no voice
		}
		air_rx_counts_t n;
		assert(air->rx_counts(&n) && n.halves == 32 && !n.overruns && !n.copy_restarts);

		// Transmit refused, and nothing of it set up
		unsigned writes = rf_writes;
		assert(!air->tx_begin() && air->tx_queue(&chunk) == HD2_AIR_TX && !!air->tx_space() == HD2_AIR_TX);
		air->tx_end();
		air->tx_abort();
		assert(!air->tx_begin() && !r->tx(446000000, RADIO_BW_12K5, 0, &none) && !hrc_dmr_tx_active());
		assert(!board.dmr->tx_begin(DMR_TIMING_OWN, 1, DMR_ACCESS_IMPOLITE));
		r->tx_off();
		assert(writes == rf_writes && MODEM(C7_RF_CONTROL) == control && MODEM(C7_RF_MOD_BIAS) == bias);

		if (i % 4 == 1) {	// the RF bus fails meanwhile
			rf_deaf = true;
			r->status(&st);
			sync_pins();
			assert(!level[HD2_RX_EN] && !amp_heard());
			rf_deaf = false;
			now_us += 5000000;
			r->status(&st);
			assert(hd2_rf_ok() && level[HD2_RX_EN] && rf[0][0x30] == 0x6026);
		}
		if (i % 3 == 2) {	// straight to FM, then the session ends
			r->set_mode(RADIO_MODE_FM);
			air->close();
		} else {
			air->close();
			assert(MODEM(C7_WORK_MODE) == C7_WORK_MODE_DMR && MODEM(C7_SYS_INTERP_MASK) == mask);
			unsigned was = calls_seen;	// DMR receives again
			assert(board.dmr->start(&cfg, on_dmr, &calls_seen));
			lc_header(5);
			assert(calls_seen == was + 1);
			board.dmr->stop();
			r->set_mode(RADIO_MODE_FM);
		}
		assert(!air->tx_begin() && r->rx(162475000, RADIO_BW_25K, &none));
		expect_fm(fm);
		assert(MODEM(C7_SYS_INTERP_MASK) == mask);
		r->audio(true);
		assert(fm_heard());
		r->audio(false);
	}
}

// Speaker mute, the scope and the trim: nothing here transmits
static void test_receive_hooks(void)
{
	const hal_radio_t *r = board.radio;
	const subtone_t none = {TONE_NONE, 0};
	(void)r;
	(void)none;
#if CONFIG_APRS_RX
	// Mute: the amplifiers alone. The decoder's audio goes on, a beep is heard, and the squelch works on unheard
	assert(r->rx(162550000, RADIO_BW_25K, &none) && board.afsk->rx_start());
	r->audio(true);
	assert(fm_heard());
	r->speaker_mute(true);
	assert(!amp_heard() && !(rf[0][0x30] & 0x80) && modem_on && level[HD2_RX_EN]);
	run(100);
	assert(!amp_heard());
	play(false);
	run(41);
	assert(codec_heard() && !(rf[0][0x30] & 0x80));
	play_end();
	run(41);
	assert(!amp_heard());
	r->audio(false);
	r->audio(true);
	assert(!amp_heard());
	r->speaker_mute(false);
	assert(fm_heard());
	board.afsk->rx_stop();
	assert(fm_heard());
	r->speaker_mute(true);	// with no decoder the RF chip is muted too
	assert(!amp_heard() && (rf[0][0x30] & 0x80));
	r->audio(false);
	r->speaker_mute(false);
	assert(!amp_heard());
#endif
#if CONFIG_SPECTRUM_SCOPE
	static uint16_t was[2][128];
	for (unsigned i = 0; i < 2 + CONFIG_APRS_RX; ++i) {	// FM, DMR, FM with a decoder listening
		uint32_t home = i == 1 ? 446000000 : 146520000;
		r->set_mode(i == 1 ? RADIO_MODE_DMR : RADIO_MODE_FM);
		assert(r->rx(home, i == 1 ? RADIO_BW_12K5 : RADIO_BW_25K, &none));
		r->audio(false);
#if CONFIG_APRS_RX
		assert(i < 2 || board.afsk->rx_start());
#endif
		memcpy(was, rf, sizeof was);
		int now = signal_now + (i == 1 ? AT1846S_RSSI_COMP_12K5 : 0);	// as status() has it
		static const uint32_t at[] = {136000000, 146520000, 174000000, 400000000, 446000000, 480000000};
		for (unsigned k = 0; k < sizeof at / sizeof at[0]; ++k) {
			assert(r->scope_tune(at[k]) && word_now() == word_of(at[k]) && level[HD2_UHF] == (at[k] >= 400000000) && level[HD2_RX_EN]);
			assert((rf[0][0x30] & 0xe0) == 0xa0 && !amp_heard());	// receiving, muted
			assert(r->scope_level() == (at[k] >= 400000000 ? now - 151 : -164 + now * 32 / 27));
			r->audio(true);		// not from a swept frequency
			assert(!amp_heard() && (rf[0][0x30] & 0x80));
			r->audio(false);
			run(50);
			assert(!amp_heard());
			for (unsigned g = 0; g < 128; ++g)
				assert(g == 0x29 || g == 0x2a || g == 0x30 || rf[0][g] == was[0][g]);
		}
		assert(!r->scope_tune(135999999) && !r->scope_tune(174000001) && !r->scope_tune(399999999) && !r->scope_tune(480000001));
		r->scope_end();
		assert(!memcmp(was, rf, sizeof was) && level[HD2_UHF] == (home >= 400000000));
		unsigned writes = rf_writes;
		r->scope_end();
		assert(writes == rf_writes);
		// A tune ends it as well
		assert(r->scope_tune(446000000) && r->rx(home, i == 1 ? RADIO_BW_12K5 : RADIO_BW_25K, &none) && !memcmp(was, rf, sizeof was));
		// A bus fault: off and silent, and the scope's own tune finds the way back
		rf_nack = rf_writes + 3;
		assert(!r->scope_tune(446000000));
		rf_nack = 0;
		sync_pins();
		assert(!level[HD2_RX_EN] && !amp_heard() && r->scope_level() == INT16_MIN && !r->scope_tune(446000000));
		r->scope_end();
		now_us += 5000000;
		assert(r->scope_tune(446000000));
		r->scope_end();
		assert(word_now() == word_of(home) && level[HD2_RX_EN]);
#if CONFIG_APRS_RX
		board.afsk->rx_stop();
#endif
	}
	r->set_mode(RADIO_MODE_FM);
	assert(r->rx(146520000, RADIO_BW_25K, &none));
	safe();
#else
	assert(!r->scope_tune);
#endif
#if CONFIG_REF_TRIM
	static const int16_t steps[] = {-10000, -100, 100, 2500, 10000};
	for (unsigned i = 0; i < sizeof steps / sizeof steps[0]; ++i) {
		unsigned before = rf_writes;
		assert(r->ref_trim(steps[i]) && rf_writes == before);	// from any task: the chip only at the next tune
		trim_now = steps[i];
		static const uint32_t at[] = {136000000, 162550000, 174000000, 400000000, 480000000};	// the edges as without it
		for (unsigned k = 0; k < sizeof at / sizeof at[0]; ++k)
			assert(r->rx(at[k], RADIO_BW_25K, &none) && word_now() == word_of(at[k]) && (abs(steps[i]) < 1000 || word_now() != at1846s_freq_word(at[k])));	// one count is 62.5 Hz
		assert(!r->rx(135999999, RADIO_BW_25K, &none) && !r->rx(480000001, RADIO_BW_25K, &none));
		r->set_mode(RADIO_MODE_DMR);
		assert(r->rx(446000000, RADIO_BW_12K5, &none) && word_now() == word_of(446000000));
#if CONFIG_SPECTRUM_SCOPE
		assert(r->scope_tune(444000000) && word_now() == word_of(444000000));
		r->scope_end();
		assert(word_now() == word_of(446000000));
#endif
		r->set_mode(RADIO_MODE_FM);
	}
	assert(r->ref_trim(0));
	trim_now = 0;
	assert(r->rx(146520000, RADIO_BW_25K, &none) && word_now() == at1846s_freq_word(146520000));
#else
	assert(!r->ref_trim);
#endif
}

#if !HD2_TRANSMIT
static void on_delay_us(uint32_t us) { (void)us; }
static void tx_pin(uint8_t pin, bool high) { (void)pin; (void)high; assert(!"a transmitter pin"); }
static bool tx_word(uint16_t value) { (void)value; return false; }
static bool tone_on_air(void) { return false; }
static void test_carrier(bool codec) { (void)codec; assert(!limit_isr && !limit_due); }
#else
#define LIMIT_MS 180000u
#define CUT "cut by timer"
static char trace[600];		// the transmitter's steps, a letter each
#ifdef HD2_FM_BENCH
enum { POWER_STEP = 0 }; // bench profiles replace the everyday adjustments
#else
enum { POWER_STEP = 100 };
#endif
static uint32_t expected, drive_seen, pins_at;	// the frequency a key-up may use, 0 none
static unsigned delays, act_at;	// the count of delays, and the one where act() runs
static void (*act)(void);

static void note(char c)
{
	size_t n = strlen(trace);
	assert(n + 1 < sizeof trace);
	trace[n] = c;
	trace[n + 1] = 0;
}

static bool key_narrow;
static uint32_t pa_from, pa_cut;	// a burst's pins, and how long after them the guard cut
static uint8_t key_level;
static int key_mic;
static subtone_t key_tone = {TONE_CTCSS, 1000};

static bool burst_word(uint16_t value);
static void burst_pin(uint8_t pin, bool high);
static void modem_irqs(void);
static void packet_time(void);
static bool packet_word(uint16_t value);
static void packet_pin(uint8_t pin, bool high);

static bool in_air(void)
{
	return level[HD2_PA_EN] || level[HD2_TX_ON];
}

static bool tone_on_air(void)
{
	return on_tone && in_air();
}

static bool tx_word(uint16_t value)
{
	if (on_call)
		return burst_word(value);
	if (on_packet)
		return packet_word(value);
	if (turn_ok && in_air()) {	// the turn-off tail's bit, on or off, with everything else as it is
		assert((value & ~0x800) == (key_narrow ? 0x6046 : 0x7046) && !level[HD2_FM_AUDIO] && !(rf[0][0x59] >> 6) && !amp_heard());
		assert((rf[0][0x30] | 0x800) == (value | 0x800));
		return true;
	}
	assert(expected && value == (key_narrow ? 0x6046 : 0x7046) && !level[HD2_RX_EN] && !amp_heard());
	assert(level[HD2_FM_AUDIO] );	// the microphone
	uint32_t word = (uint32_t)rf[0][0x29] << 16 | rf[0][0x2a];
	assert(word == word_of(expected) && rf[0][0x30] == (value & ~0x40));
	assert(rf[0][0x0a] == 0x4380 && rf[0][0x44] == 0x0aaf);	// stock's driver, whatever came before
	const hd2_mic_t *m = &hd2_cal.mic;
	bool dcs = key_tone.type == TONE_DCS || key_tone.type == TONE_DCS_INV, none = key_tone.type == TONE_NONE;
	assert((rf[0][0x4e] & 0x600) == (dcs ? 0x400 : none ? 0 : 0x600));
	assert(rf[0][0x4a] == (dcs ? 0x3480 : none ? 0 : key_tone.value * 10));
	assert(rf[0][0x59] == (m->deviation << 6 | (dcs ? m->dcs : m->ctcss)) && rf[0][0x41] == (0x4300 | (m->gain + key_mic > 60 ? 60 : m->gain + key_mic)));
	assert(rf[0][0x58] == (none ? 0x840d : 0x8085) && (rf[0][0x3a] & 0x7000) == 0x4000);
	safe();
	note('T');
	return true;
}

static void tx_pin(uint8_t pin, bool high)
{
	if (on_call) {
		burst_pin(pin, high);
		return;
	}
	if (on_packet) {
		packet_pin(pin, high);
		return;
	}
	if (high) {
		assert(expected && limit_due && rf[0][0x30] == (key_narrow ? 0x6046 : 0x7046) && !level[HD2_RX_EN] && DAC_DATA_B == 0);
		assert(!(DAC_PD_CTRL & DAC_B_OFF) && !(IO_DIPLEX2 & IO_DIPLEX2_DAC_B));
		if (pin == HD2_TX_ON)
			assert(level[HD2_PA_EN] && level[HD2_UHF] == (expected >= 400000000));
		else
			pins_at = now_us;
	} else {
		assert(DAC_DATA_B == 0);
	}
	note(pin == HD2_PA_EN ? high ? 'P' : 'p' : high ? 'X' : 'x');
}

static void on_delay_us(uint32_t us)
{
	if (us && in_air()) {
		assert(DAC_DATA_B <= 2129 && level[HD2_PA_EN] && level[HD2_TX_ON]);
		if (!on_call && !on_tone)
			note(DAC_DATA_B > drive_seen ? 'u' : DAC_DATA_B < drive_seen ? 'd' : '=');
		drive_seen = DAC_DATA_B;
	}
	if (us && act && ++delays == act_at)
		act();
	modem_irqs();
	if (wait_due && (int32_t)(now_us - wait_due) >= 0)
		wait_isr();
	packet_time();
	while (limit_due && (int32_t)(now_us - limit_due) >= 0) {
		bool was = hd2_tx_live();
		limit_due += 1000;
		limit_isr();
		sync_pins();
		if (was && !hd2_tx_live())
			pa_cut = now_us - pa_from;
		if (was && !hd2_tx_live() && !on_call)
			note('L');
	}
}

static void all_rounds(void)
{
	for (unsigned i = 0; i < LIMIT_MS && hd2_tx_live(); ++i)
		limit_isr();
	assert(!hd2_tx_live());
}

static const char *result(void)
{
	static hd2_tx_diag_t t;
	hd2_tx_diag(&t);
	return t.result;
}

static void ptt(bool down)
{
	key_down[KEY_PTT] = down;
	settle();
}

// The codeplug's power trim, as Settings > Advanced stores it
static int8_t stored_trim[2];
int codeplug_kv_get(uint16_t at, void *buf, uint16_t max)
{
	if (at != CODEPLUG_KEY_KE_POWER_TRIM || max < 2)
		return -1;
	memcpy(buf, stored_trim, 2);
	return 2;
}

// PTT up for long enough, and the rest after the last transmission over
static void ready(void)
{
	ptt(false);
	now_us += 3000000;
	run(150);
	assert(!in_air());
	safe();
	trace[0] = 0;
	drive_seen = 0;
}

static bool key(uint32_t hz)
{
	power_trim_use();	// as the core's key_tx does
	expected = hz;
	bool ok = board.radio->tx(hz, key_narrow ? RADIO_BW_12K5 : RADIO_BW_25K, key_level, &key_tone);
	expected = 0;
	sync_pins();
	return ok;
}

// Off the air, receiving FM as before, and the drive's pad as it was
static void expect_rest(const uint16_t fm[2][128])
{
	assert(!in_air() && !hd2_tx_live() && !limit_due && IO_DIPLEX2 & IO_DIPLEX2_DAC_B);
	safe();
	expect_fm(fm);
}

#if CONFIG_POWER_TRIM
// One FM key-up at a level with the trim stored: the drive in hundredths of a percent, as it reached the DAC
static unsigned trimmed(const uint16_t fm[2][128], uint32_t hz, uint8_t n, int vhf, int uhf)
{
	hd2_tx_diag_t t;
	stored_trim[0] = (int8_t)vhf;
	stored_trim[1] = (int8_t)uhf;
	ready();
	key_level = n;
	ptt(true);
	assert(key(hz));
	hd2_tx_diag(&t);
	assert(t.drive == t.percent100 * 4095u / 10000u && DAC_DATA_B == t.drive && t.drive <= 2129);
	board.radio->tx_off();
	expect_rest(fm);
	return t.percent100;
}

// Settings > Advanced > Power trim (radio/power_trim.h), on the synthetic table that the caller loaded
static void test_trim(const uint16_t fm[2][128])
{
	hd2_cal_t factory = hd2_cal;
	const uint32_t hz[] = {146550000, 446050000};
#ifdef HD2_FM_BENCH
	assert(board.radio->power_trim == NULL);
	for (unsigned b = 0; b < 2; ++b)
		for (unsigned n = 0; n < HD2_LEVELS; ++n)
			assert(trimmed(fm, hz[b], n, 40, 40) == hd2_cal_power(hz[b], n));
#else
	static const int8_t steps[] = {-128, -30, -28, -2, 0, 2, 10, 24, 40, 127};
	for (unsigned b = 0; b < 2; ++b)
		for (unsigned i = 0; i < sizeof steps; ++i) {
			int pct = steps[i] < -30 ? -30 : steps[i] > 40 ? 40 : steps[i];
			unsigned below = 0;
			for (unsigned n = 0; n < HD2_LEVELS; ++n) {
				unsigned plain = hd2_cal_power(hz[b], n) + POWER_STEP, least = hd2_cal_power(hz[b], HD2_HALF_WATT);
				unsigned want = plain * (unsigned)(100 + pct) / 100;
				want = want > 5200 ? 5200 : want < least ? least : want;
				// Each band has its own: the other one's says nothing
				unsigned got = trimmed(fm, hz[b], n, b ? -steps[i] / 2 : steps[i], b ? steps[i] : -steps[i] / 2);
				assert(got == want && got >= below && (pct || got == plain));
				below = got;
				// DMR and the continuous modes take the same drive. No ID stops this one before the RF chip
				ready();
				ptt(true);
				assert(!hd2_tx_start_dmr(hz[b], (uint8_t)n, 0, false));
				hd2_tx_diag_t d;
				hd2_tx_diag(&d);
				assert(d.percent100 == want);
			}
		}
	assert(trimmed(fm, hz[0], HD2_HIGH, 40, 0) == 5200);

	// A low battery: up is ignored, down still counts
	unsigned low = hd2_cal_power(hz[0], HD2_LOW), half = hd2_cal_power(hz[0], HD2_HALF_WATT);
	adc_raw = 733;
	assert(trimmed(fm, hz[0], HD2_HIGH, 40, 0) == low && trimmed(fm, hz[0], HD2_HALF_WATT, 40, 0) == half);
	assert(trimmed(fm, hz[0], HD2_HIGH, -10, 0) == low * 90 / 100);
	adc_raw = 825;

	// An incomplete table: up is ignored. Down counts while the half watt is known, and never raises
	hd2_cal.levels_ok &= (uint8_t)~(1u << HD2_HIGH);
	assert(trimmed(fm, hz[0], HD2_MID, 40, 0) == hd2_cal_power(hz[0], HD2_MID));
	assert(trimmed(fm, hz[0], HD2_MID, -10, 0) == hd2_cal_power(hz[0], HD2_MID) * 90 / 100);
	hd2_cal.levels_ok = 1u << HD2_MID | 1u << HD2_HIGH;
	assert(trimmed(fm, hz[0], HD2_MID, -10, 0) == hd2_cal_power(hz[0], HD2_MID));
	hd2_cal = factory;
	hd2_cal.levels_ok = 1u << HD2_HALF_WATT | 1u << HD2_MID;
	hd2_cal.power[1][HD2_HALF_WATT] = hd2_cal.power[2][HD2_HALF_WATT] = 20;
	hd2_cal.power[1][HD2_MID] = hd2_cal.power[2][HD2_MID] = 16;
	assert(trimmed(fm, hz[0], HD2_MID, -30, 0) == 1600);
	hd2_cal = factory;

	// Changed between two key-ups: the next one has it, and the factory table is as it was
	assert(trimmed(fm, hz[1], HD2_MID, 0, 10) > trimmed(fm, hz[1], HD2_MID, 0, 0));
#endif
	stored_trim[0] = stored_trim[1] = 0;
	power_trim_use();
	assert(!memcmp(&factory, &hd2_cal, sizeof factory));
	key_level = HD2_HALF_WATT;
}
#endif

static void refused(uint32_t hz, const char *why)
{
	unsigned writes = rf_writes;
	bool before[96];
	ptt(true);
	memcpy(before, level, sizeof level);
	assert(!board.radio->tx(hz, RADIO_BW_25K, 0, NULL));
	if (strcmp(result(), why)) {
		fprintf(stderr, "%u Hz: refused with %s, not %s\n", hz, result(), why);
		assert(0);
	}
	assert(rf_writes == writes && !memcmp(before, level, sizeof level) && !limit_due);
	safe();
	ptt(false);
}

static void cut_now(void)
{
	all_rounds();
	sync_pins();
	note('L');
	safe();
	assert(!in_air());
}

static void cut_dmr(void)
{
	all_rounds();
	sync_pins();
	assert(!in_air() && DAC_DATA_B == 0);
}

static void power_off_now(void)
{
	hd2_tx_power_off();
	sync_pins();
	safe();
	assert(!in_air());
}

// FM and DMR receive hold the same registers after a transmission as before it, whatever was sent and heard
static void test_voice_tx(void)
{
	const hal_radio_t *r = board.radio;
	const subtone_t tones[] = {{TONE_NONE, 0}, {TONE_CTCSS, 885}, {TONE_DCS, 023}, {TONE_DCS_INV, 0754}};
	static uint16_t before[2][128], dmr[2][128];
	for (unsigned i = 0; i < 4 * 4 * 2 * 2; ++i) {
		const subtone_t *heard = &tones[i & 3];
		bool narrow = i & 32;
		key_tone = tones[i >> 2 & 3];
		key_narrow = i & 16;
		assert(r->rx(146520000, narrow ? RADIO_BW_12K5 : RADIO_BW_25K, heard));
		r->set_mode(RADIO_MODE_DMR);
		assert(r->rx(446000000, RADIO_BW_12K5, &tones[0]));
		memcpy(dmr, rf, sizeof dmr);
		r->set_mode(RADIO_MODE_FM);
		assert(r->rx(146520000, narrow ? RADIO_BW_12K5 : RADIO_BW_25K, heard));
		memcpy(before, rf, sizeof before);
		ready();
		ptt(true);
		assert(key(446000000) && level[HD2_FM_AUDIO] && !amp_heard());
		hd2_tx_diag_t t;
		hd2_tx_diag(&t);
		assert(t.words[0] == 0x431b && t.words[1] == 0x09d0 && t.words[2] == (key_tone.type ? 0x8085 : 0x840d));
		r->tx_off();
		sync_pins();
		assert(!level[HD2_FM_AUDIO]);
		expect_fm(before);
		// ... and straight into DMR
		ready();
		ptt(true);
		assert(key(146520000));
		r->set_mode(RADIO_MODE_DMR);
		sync_pins();
		assert(!in_air() && !level[HD2_FM_AUDIO]);
		assert(r->rx(446000000, RADIO_BW_12K5, &tones[0]));
		for (unsigned p = 0; p < 2; ++p)
			for (unsigned g = 0; g < 128; ++g)
				if (rf[p][g] != dmr[p][g]) {
					fprintf(stderr, "DMR %u:%02x is %04x, was %04x\n", p, g, rf[p][g], dmr[p][g]);
					assert(0);
				}
		r->set_mode(RADIO_MODE_FM);
		assert(r->rx(146520000, RADIO_BW_25K, &tones[0]));
	}
	key_tone = (subtone_t){TONE_CTCSS, 1000};
	key_narrow = false;

	// The tuning data's microphone record: the radio's own if all agree and make sense, else stock's
	const uint8_t own[5] = {30, 0, 41, 14, 18}, stock[5] = {27, 0, 39, 16, 16};
	for (unsigned i = 0; i < 12; ++i) {
		static const uint8_t wrong[][2] = {{0, 0}, {0, 61}, {1, 1}, {2, 9}, {2, 81}, {3, 0}, {3, 41}, {4, 0}, {4, 41}};
		uint8_t *d = chip + 0x40 + 100;
		memcpy(d, i == 1 ? "TDEX" : "TDEV", 4);
		for (unsigned k = 0; k < 6; ++k) {
			memcpy(d + 4 + 5 * k, own, 5);
			if (i >= 3)
				d[4 + 5 * k + wrong[i - 3][0]] = wrong[i - 3][1];
		}
		if (i == 2)
			d[4 + 25]++;
		hd2_cal_load();
		const uint8_t *want = i ? stock : own;
		assert(hd2_cal.mic_ok == !i && hd2_cal.mic.gain == want[0] && hd2_cal.mic.deviation == want[2] &&
		       hd2_cal.mic.ctcss == want[3] && hd2_cal.mic.dcs == want[4]);
		if (i < 2) {	// tx_word checks that these are what is sent
			ready();
			ptt(true);
			assert(key(146520000));
			r->tx_off();
		}
	}
	memset(chip + 0x40 + 100, 0xff, 4);
	hd2_cal_load();
}

static uint32_t call_hz, call_rx, pa_longest, next_slot, rftx_at, rfrx_at, rfrx_next;
static unsigned bursts_seen, voices, tx_done;
static bool no_rftx, no_rfrx, no_slots, feed;
static bool continuous_voice;

static bool burst_word(uint16_t value)
{
	assert(value == 0x4046 && rf[0][0x30] == 0x4006 && hd2_tx_live() && limit_due);
	assert(!level[HD2_RX_EN] && !level[HD2_FM_AUDIO] && !amp_heard() && REG32(SYS_BASE + 0x88) == 0);
	uint32_t word = (uint32_t)rf[0][0x29] << 16 | rf[0][0x2a];
	assert(word == word_of(call_hz) && rf[0][0x0a] == 0x4381 && rf[0][0x44] == 0x0ad1);
	assert(rf[0][0x40] == 0x30 && !(rf[0][0x59] >> 6) && rf[0][0x58] == 0xbcfd && rf[0][0x41] == 0x471b);
	return true;
}

static void burst_pin(uint8_t pin, bool high)
{
	assert(DAC_DATA_B == 0);
	if (high) {
		assert(hd2_tx_live() && limit_due && rf[0][0x30] == 0x4046 && !level[HD2_RX_EN]);
		assert(!(DAC_PD_CTRL & DAC_B_OFF) && !(IO_DIPLEX2 & IO_DIPLEX2_DAC_B));
	}
	if (pin == HD2_TX_ON && high) {
		assert(level[HD2_PA_EN] && level[HD2_UHF] == (call_hz >= 400000000));
		pa_from = now_us;
		bursts_seen++;
	} else if (pin == HD2_TX_ON) {
		pa_longest = now_us - pa_from > pa_longest ? now_us - pa_from : pa_longest;
	}
}

static void on_call_event(const dmr_event_t *ev, void *ctx)
{
	assert(ctx == &tx_done);
	tx_done += ev->kind == DMR_EV_TX_DONE;
}

// The modem's slots every 30 ms, its RF TX interrupt the lead before a burst, and RF RX 2.6 ms before its slot ends
static void modem_irqs(void)
{
	if ((!on_call && !real_data) || !next_slot)
		return;
	if ((int32_t)(now_us - next_slot) >= 0) {
		next_slot += 30000;
		if (!no_slots) {
			modem_isr[1]();
			modem_isr[2]();
			if (MODEM(C7_LAYER2_TXRX_CTRL) & 0x80) {
				rftx_at = next_slot - hd2_modem.rf_tx_lead * 100;
				rfrx_next = next_slot + 30000 - 2600;
			}
		}
	}
	if (rftx_at && (int32_t)(now_us - rftx_at) >= 0) {
		rftx_at = 0;
		rfrx_at = rfrx_next;
		if (!no_rftx)
			modem_isr[3]();
	}
	if (rfrx_at && (int32_t)(now_us - rfrx_at) >= 0) {
		rfrx_at = 0;
		if (!no_rfrx)
			rfrx_isr();
	}
}

// Time on a DMR channel: the interrupts, the tasks, the radio's watch
static void pass(unsigned ms)
{
	static uint32_t poll;
	const hal_dmr_modem_t *m = board.dmr;
	for (uint32_t end = now_us + ms * 1000; (int32_t)(end - now_us) > 0;) {
		now_us += 50;
		on_delay_us(0);
		while (feed && m->tx_queue_space() > 4) {
			dmr_tx_burst_t b = {.kind = DMR_BURST_VOICE, .voice_index = voices % 6, .len = 27};
			if (!m->tx_queue(&b))
				break;
			voices++;
		}
		rf_task_run();
		sync_pins();
		if (now_us - poll >= 10000) {
			poll = now_us;
			dmr_task_once();
			task_now = NULL;
			board.radio->rx_watch();
			sync_pins();
		}
		assert(!amp_heard() || !hd2_tx_live());
		if (!in_air())
			assert(DAC_DATA_B == 0);
		else
			assert(now_us - pa_from < (continuous_voice ? 180001000u : 36100u));
	}
}

static uint16_t dmr_regs[2][128];
static uint32_t dmr_modem_words[4];
static void modem_words(uint32_t *w)
{
	w[0] = MODEM(C7_RF_CONTROL);
	w[1] = MODEM(C7_RF_MOD_BIAS);
	w[2] = MODEM(C7_SIG_CENTER);
	w[3] = ((const uint8_t *)(uintptr_t)(HRC7000_BUF_BASE + C7_CODEC))[C7_CODEC_GCR_ADCL];
}

static uint8_t call_level;
static bool call_key(uint32_t hz)
{
	next_slot = now_us + 30000;
	rftx_at = rfrx_at = 0;
	bursts_seen = voices = 0;
	pa_longest = 0;
	call_hz = hz;
	on_call = true;
	bool ok = board.radio->tx(hz, RADIO_BW_12K5, call_level, NULL);
	sync_pins();
	on_call = ok;
	return ok;
}

static bool call_start(uint32_t hz)
{
	if (!call_key(hz))
		return false;
	const dmr_tx_burst_t header = {.kind = DMR_BURST_VOICE_LC_HEADER, .len = 12};
	assert(board.dmr->tx_begin(DMR_TIMING_OWN, 1, DMR_ACCESS_IMPOLITE) && board.dmr->tx_queue(&header));
	feed = true;
	return true;
}

// The core's end of a call, once the stack is off the air or the board has cut it
static void call_end(void)
{
	feed = false;
	board.radio->tx_off();
	sync_pins();
	on_call = false;
	assert(!in_air() && !hd2_tx_live() && !limit_due && IO_DIPLEX2 & IO_DIPLEX2_DAC_B);
	safe();
	expect_bias(true);
	uint32_t now[4];
	modem_words(now);
	assert(!memcmp(now, dmr_modem_words, sizeof now) && MODEM(C7_WORK_MODE) == C7_WORK_MODE_DMR && modem_on);
	for (unsigned p = 0; p < 2; ++p)
		for (unsigned g = 0; g < 128; ++g)
			if (rf[p][g] != dmr_regs[p][g]) {
				fprintf(stderr, "DMR %u:%02x is %04x, was %04x\n", p, g, rf[p][g], dmr_regs[p][g]);
				assert(0);
			}
	assert(level[HD2_RX_EN] && level[HD2_UHF] == (call_rx >= 400000000));
}

static void dmr_ready(void)
{
	ptt(false);
	pass(3200);
	assert(!in_air() && !hd2_tx_live());
	no_rftx = no_rfrx = no_slots = rf_lost = false;
}

static void lose_task(void) { rf_lost = true; }

static void test_dmr_tx(void)
{
	const hal_radio_t *r = board.radio;
	const hal_dmr_modem_t *m = board.dmr;
	const subtone_t none = {TONE_NONE, 0};
	dmr_config_t cfg = {.own_id = 1234567, .cc = 1, .repeater = false};
	hd2_tx_diag_t t;
	radio_status_t st;
	char line[40];
	static uint16_t fm[2][128];
	write_takes = 430;
	assert(m == &hd2_dmr);
	assert(r->rx(146520000, RADIO_BW_25K, &none));
	memcpy(fm, rf, sizeof fm);
	r->set_mode(RADIO_MODE_DMR);
	call_rx = 440000000;
	assert(r->rx(call_rx, RADIO_BW_12K5, &none));
	memcpy(dmr_regs, rf, sizeof rf);
	modem_words(dmr_modem_words);

	// No ID, or no stack: refused. So is all but voice, and voice without PTT
	dmr_ready();
	ptt(true);
	assert(!call_start(446000000) && !strcmp(result(), "no DMR ID"));
	cfg.own_id = 0;
	assert(m->start(&cfg, on_call_event, &tx_done));
	dmr_ready();
	ptt(true);
	assert(!call_start(446000000) && !strcmp(result(), "no DMR ID"));
	cfg.own_id = 1234567;
	m->configure(&cfg);
	assert(!hd2_dmr_own_id());	// configured without one: the stack is started again
	m->stop();
	assert(m->start(&cfg, on_call_event, &tx_done));
	dmr_ready();
	hd2_tx_diag(&t);
	uint32_t blocked = t.blocked;
	assert(!call_start(446000000) && !strcmp(result(), "no DMR ID") && !m->tx_begin(DMR_TIMING_OWN, 1, DMR_ACCESS_IMPOLITE));
	hd2_tx_diag(&t);
	assert(t.blocked == blocked + 1);
	const uint32_t bad[] = {144000000, 148000000, 162475000, 420000000, 450000000, 462562500};
	for (unsigned i = 0; i < 6; ++i) {
		dmr_ready();
		ptt(true);
		assert(!call_start(bad[i]) && !strcmp(result(), "band"));
	}
	dmr_ready();
	ptt(true);
	driver_reads = 0x7c21;
	assert(!call_start(446000000) && !strcmp(result(), "driver") && !bursts_seen);
	driver_reads = 0;
	call_end();

	// A call on both bands, through a repeater's split too: every burst keyed, on time, and the end after PTT
	const uint32_t good[] = {446000000, 146520000, 445000000};
	for (unsigned i = 0; i < 3; ++i) {
		dmr_ready();
		ptt(true);
		tx_done = 0;
		call_level = i + 1;
		assert(call_start(good[i]));
		for (unsigned kind = 0; kind < 32; ++kind) {	// what may not go out, even now
			dmr_tx_burst_t b = {.kind = (uint8_t)kind, .len = 12, .payload = {0x9f}};
			if (kind != DMR_BURST_VOICE && kind != DMR_BURST_VOICE_LC_HEADER && kind != DMR_BURST_TERMINATOR_LC &&
			    kind != DMR_BURST_PI_HEADER)
				assert(!m->tx_queue(&b));
		}
		uint32_t words[4];
		modem_words(words);
		assert(words[2] == dmr_modem_words[2] && words[3] == 0x84 && words[1] >> 16 == dmr_modem_words[1] >> 16);
		assert((words[1] & 0xff) == (words[1] >> 8 & 0xff) && (words[1] & 0xff) >= (i == 1 ? 80 : 25));
		pass(2000);
		r->status(&st);
		assert(st.noise == UINT8_MAX && !m->tx_begin(DMR_TIMING_OWN, 1, DMR_ACCESS_IMPOLITE));	// one at a time
		hd2_tx_diag(&t);
		assert(bursts_seen >= 31 && bursts_seen <= 34 && t.bursts == bursts_seen && t.late == 0 && t.control == 0x4046);
		assert(t.percent100 == hd2_cal_power(good[i], t.level) + POWER_STEP);
		assert(t.drive == t.percent100 * 4095u / 10000u);
		assert(t.driver == 0x4381 && t.level == i + 1 && t.write_us >= 430 && t.write_us < 440);
		assert(t.up_max <= t.lead * 100u + 850 && t.up_min > 2000 && t.lead <= 30);
		pass(600);
		ptt(false);
		feed = false;
		m->tx_end();
		assert(!m->tx_begin(DMR_TIMING_OWN, 1, DMR_ACCESS_IMPOLITE));
		pass(1000);
		assert(tx_done == 1 && !in_air() && pa_longest > 27500 && pa_longest < 31000);
		call_end();
		assert(!strcmp(result(), "sent"));
		for (unsigned k = 0; k < 7; ++k)
			assert(board.diag_line(36 + k, line, sizeof line) && line[0] && strlen(line) <= 34);
		assert(board.diag_line(43, line, sizeof line) == HD2_APRS_TX && (!HD2_APRS_TX || !line[0]));
		diag_has("bursts");
	}

	call_level = 0;
	// PTT up and a stack that goes on: cut after a second. PTT held: cut by the timer
	dmr_ready();
	ptt(true);
	assert(call_start(446000000));
	pass(515);	// in the middle of a burst
	ptt(false);
	core_released = 0;
	pass(900);
	assert(hd2_tx_live());
	pass(200);
	assert(!hd2_tx_live() && !in_air() && !strcmp(result(), "PTT up") && core_released);
	call_end();
	dmr_ready();
	ptt(true);
	assert(call_start(446000000));
	pass(179900);
	assert(hd2_tx_live());
	pass(200);
	assert(!hd2_tx_live() && !in_air() && !strcmp(result(), CUT));
	unsigned n = bursts_seen;
	pass(500);
	assert(bursts_seen == n);
	call_end();
	ptt(true);
	assert(!call_start(446000000));

	// Interrupts that don't come: no RF TX, no bursts. No RF RX, the slot ends the burst. Neither, the burst's own timer
	dmr_ready();
	ptt(true);
	no_rftx = true;
	assert(call_start(446000000));
	pass(500);
	assert(!bursts_seen && !in_air());
	call_end();
	dmr_ready();
	ptt(true);
	no_rfrx = true;
	assert(call_start(446000000));
	pass(1000);
	assert(bursts_seen >= 14 && pa_longest < 33000 && hd2_tx_live());
	call_end();
	for (unsigned i = 0; i < 2; ++i) {	// the slots stop, or the RF task is lost, while a burst is up
		dmr_ready();
		ptt(true);
		assert(call_start(446000000));
		pass(400);
		while (!in_air())
			pass(1);
		if (i)
			lose_task();
		else
			no_slots = no_rfrx = true;
		pass(60);
		assert(!in_air() && !hd2_tx_live() && !strcmp(result(), "burst over 35 ms"));
		rf_lost = false;
		assert(pa_cut >= 35000 && pa_cut < 36200);
		no_slots = false;
		pass(100);
		assert(!in_air());
		call_end();
	}

	// The RF chip fails at any write of the call, or is silent
	for (unsigned k = 1; k <= 60; ++k) {
		dmr_ready();
		ptt(true);
		rf_writes = 0;
		rf_nack = k;
		bool ok = call_start(446000000);
		if (ok)
			pass(400);
		rf_nack = 0;
		assert(!in_air() && !hd2_tx_live() && !hd2_rf_ok() && !strcmp(result(), "RF chip failed"));
		feed = on_call = false;
		safe();
		now_us += 5000000;
		r->status(&st);
		assert(hd2_rf_ok());
		call_end();
	}
	dmr_ready();
	ptt(true);
	assert(call_start(446000000));
	rf_deaf = true;
	pass(200);
	rf_deaf = false;
	assert(!in_air() && !strcmp(result(), "RF chip lost") && bursts_seen == 1);
	feed = on_call = false;
	now_us += 5000000;
	r->status(&st);
	call_end();

	// A cut in the ramps, then the mode changes in the middle of a burst
	for (unsigned k = 1; k <= 130; k += 3) {
		dmr_ready();
		ptt(true);
		assert(call_start(446000000));
		while (!rftx_at)
			pass(1);
		delays = 0;
		act_at = k;
		act = cut_dmr;
		pass(110);
		act = NULL;
		// Whichever of the guard's counts ends first: a burst's, if one is up
		assert(!in_air() && !hd2_tx_live() && (!strcmp(result(), CUT) || !strcmp(result(), "burst over 35 ms")));
		call_end();
	}
	// Switched off in the middle of a burst: off at once, for good. In a copy of the test, since there is no way back
	fflush(NULL);
	pid_t copy = fork();
	assert(copy >= 0);
	if (!copy) {
		dmr_ready();
		ptt(true);
		assert(call_start(446000000));
		pass(200);
		while (!in_air())
			pass(1);
		power_off_now();
		sync_pins();
		assert(!in_air() && DAC_DATA_B == 0 && (DAC_PD_CTRL & DAC_B_OFF));
		unsigned was = bursts_seen;
		pass(1000);
		assert(bursts_seen == was && !in_air() && DAC_DATA_B == 0);
		_exit(0);
	}
	int left = 1;
	assert(waitpid(copy, &left, 0) == copy && !left);
	dmr_ready();
	ptt(true);
	assert(call_start(446000000));
	pass(200);
	while (!in_air())
		pass(1);
	feed = false;
	r->set_mode(RADIO_MODE_FM);
	sync_pins();
	on_call = false;
	assert(!in_air() && !hd2_tx_live());
	safe();
	write_takes = 0;
	assert(r->rx(146520000, RADIO_BW_25K, &none));
	expect_fm(fm);

	// What the user asked for goes without PTT. What the core sends by itself doesn't, and leaves no trace but a count
	r->set_mode(RADIO_MODE_DMR);
	assert(r->rx(440000000, RADIO_BW_12K5, &none));
	call_rx = 440000000;
	memcpy(dmr_regs, rf, sizeof rf);
	write_takes = 430;
	assert(m->start(&cfg, on_call_event, &tx_done));
	hd2_tx_diag(&t);
	blocked = t.blocked;
	data_busy = true;
	// An option's names are refused without it, and sent as the user's own with it
	static const char *const own[] = {"other", HD2_OPT_ARS ? "other" : "ars", HD2_OPT_ARS ? "other" : HD2_AUTO_REPLY ? "lrrp" : "reply",
					  HD2_OPT_EMERGENCY ? "other" : "emergency", "udp", "mesh", "sms", "sms"};
	for (unsigned i = 0; i < 8; ++i) {
		dmr_ready();
		data_name = own[i];
		data_waits = i == 6 || (CONFIG_MM_MESH && i == 5);	// not started yet
		data_busy = i != 7;	// over: a stale name
		unsigned writes = rf_writes;
		assert(!call_key(446000000) && !m->tx_begin(DMR_TIMING_OWN, 1, DMR_ACCESS_IMPOLITE) && rf_writes == writes);
		hd2_tx_diag(&t);
		assert(t.blocked == ++blocked);
	}
	static const char *const users[] = {"sms", "ip", "signal",
#if HD2_OPT_ARS
		"ars", "lrrp",
#endif
#if HD2_OPT_EMERGENCY
		"emergency",
#endif
	};
	data_busy = true;
	for (unsigned i = 0; i < sizeof users / sizeof users[0]; ++i) {
		static const uint8_t kinds[] = {DMR_BURST_CSBK, DMR_BURST_DATA_HEADER, DMR_BURST_RATE_12_DATA, DMR_BURST_RATE_34_DATA,
						DMR_BURST_TERMINATOR_LC};
		dmr_ready();
		data_name = users[i];
		tx_done = 0;
		assert(call_key(446000000) && m->tx_begin(DMR_TIMING_OWN, 1, DMR_ACCESS_IMPOLITE));
		const dmr_tx_burst_t speech = {.kind = DMR_BURST_VOICE, .len = 27}, header = {.kind = DMR_BURST_VOICE_LC_HEADER, .len = 12};
		assert(!m->tx_queue(&speech) && !m->tx_queue(&header));
		for (unsigned n = 0; n < 40; ++n) {	// 2.4 s, longer than a call may last after PTT
			dmr_tx_burst_t b = {.kind = kinds[n < 4 ? 0 : n % 4 + (n == 39)], .len = 12, .payload = {0xbd}};
			while (!m->tx_queue_space())
				pass(10);
			assert(m->tx_queue(&b));
		}
		m->tx_end();
		data_busy = false;
		pass(1200);
		assert(tx_done == 1 && bursts_seen == 40 && hd2_tx_live());
		assert(!m->tx_begin(DMR_TIMING_OWN, 1, DMR_ACCESS_IMPOLITE));	// nothing of the core's own on the same key-up
		call_end();
		assert(!strcmp(result(), "sent"));
		data_busy = true;
	}
	dmr_ready();	// data that never ends: 30 s
	assert(call_key(446000000));
	pass(29900);
	assert(hd2_tx_live());
	pass(200);
	assert(!hd2_tx_live() && !strcmp(result(), CUT));
	call_end();
	data_busy = false;

	// A repeater is woken and waited for, with the values of plain reception. Then the call. The first look comes before any burst
	dmr_ready();
	ptt(true);
	tx_done = 0;
	assert(call_key(446000000));
	pass(50);
	for (unsigned i = 0; i < 2; ++i) {
		assert(!memcmp(dmr_regs, rf, sizeof rf) && level[HD2_RX_EN] && level[HD2_UHF] && hd2_tx_live() && !amp_heard());
		if (i)
			break;
		const dmr_tx_burst_t wake = {.kind = DMR_BURST_CSBK, .host_crc = true, .len = 12, .payload = {0xb8}};
		assert(m->tx_begin(DMR_TIMING_OWN, 1, DMR_ACCESS_IMPOLITE) && m->tx_queue(&wake));
		m->tx_end();
		pass(400);
		assert(tx_done == 1 && bursts_seen == 1);
	}
	const dmr_tx_burst_t start = {.kind = DMR_BURST_VOICE_LC_HEADER, .len = 12};
	assert(m->tx_begin(DMR_TIMING_OWN, 1, DMR_ACCESS_IMPOLITE) && m->tx_queue(&start));
	feed = true;
	pass(600);
	assert(bursts_seen >= 9 && hd2_tx_live());	// burst_word saw the transmit values
	call_end();

	// Key-ups slower than thought: the next lead covers the slowest, up to a limit. The Mic gain setting in dB
	uint8_t leads[4];
	for (unsigned i = 0; i < 4; ++i) {
		dmr_ready();
		ptt(true);
		r->mic_gain(i == 1 ? 10 : i == 2 ? -10 : 0);
		assert(call_start(446000000));
		uint32_t words[4];
		modem_words(words);
		assert(words[3] == (i == 1 ? 0x8e : i == 2 ? 0x80 : 0x84));
		write_takes = i == 0 ? 700 : i == 1 ? 1000 : 430;
		pass(300);
		write_takes = 430;
		call_end();
		hd2_tx_diag(&t);
		leads[i] = t.lead;
	}
	assert(leads[0] < leads[1] && leads[1] < leads[2] && leads[2] == 35 && leads[3] == 35);
	write_takes = 0;
	m->stop();

	// Return to the digital modem after DMR voice
	r->set_mode(RADIO_MODE_DMR);
	assert(r->rx(446000000, RADIO_BW_12K5, &none));
	// Once more a call, then a received one and a beep are heard
	call_rx = 446000000;
	memcpy(dmr_regs, rf, sizeof rf);
	write_takes = 430;
	assert(m->start(&cfg, on_call_event, &tx_done));
	dmr_ready();
	ptt(true);
	assert(call_start(446000000));
	pass(500);
	call_end();
	ptt(false);
	write_takes = 0;
	for (unsigned i = 0; i < 2; ++i) {
		fifo_clear();
		play(!i);
		run(300);
		assert(amp_heard() == (i || hrc_vocoder.present()));
		play_end();
		run(600);
		assert(!amp_heard());
	}
	m->stop();
#if HD2_AIR_TX
	const hal_air_t *air = board.air;
	const air_mode_t *const modes[] = {&p25_air_mode, &ysf_air_mode, &nxdn_air_mode, &nxdn_air_mode_9600,
#if CONFIG_DSTAR
		&dstar_air_mode,
#endif
	};
	trunked = true;
	assert(!(air->fit(&p25_air_mode.profile) & AIR_FIT_TX));
	assert(air->open(&p25_air_mode.profile, on_air, NULL));
	ready();
	ptt(true);
	assert(!call_key(446000000) && !air->tx_begin());
	air->close();
	trunked = false;
	continuous_voice = true;
	call_level = HD2_HIGH;
	for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; ++i) {
		const air_profile_t *profile = &modes[i]->profile;
#if CONFIG_DSTAR
		if (profile == &dstar_air_mode.profile)
			assert(air->fit(profile) & AIR_FIT_SHAPE_APPROX);
#endif
		assert(air->open(profile, voice_event, NULL));
		air_tx_chunk_t chunk = {.nsyms = 144};
		ready();
		assert(!call_key(446000000));
		ptt(true);
		assert(!call_key(450000000));
		ready();
		adc_raw = 721;	// 6.99 V
		ptt(true);
		assert(!call_key(446000000) && !strcmp(result(), "battery") && !in_air());
		adc_raw = 825;
		// Every power on each band, then Mid and High held down to Low at 7.1 V.
		for (unsigned k = 0; k < 2 * HD2_LEVELS + 2; ++k) {
			bool weak = k >= 2 * HD2_LEVELS;
			uint32_t hz = k < HD2_LEVELS ? 146520000 : 446000000;
			call_level = weak ? HD2_MID + k - 2 * HD2_LEVELS : k % HD2_LEVELS;
			uint8_t applied = weak ? HD2_LOW : call_level;
			ready();
			adc_raw = weak ? 733 : 825;
			ptt(true);
			for (unsigned j = 0; j < 4; ++j) {
				chunk.flags = j == 3 ? AIR_TX_LAST : 0;
				assert(air->tx_queue(&chunk));
			}
			assert(!air->tx_begin());
			assert(call_key(hz));
			hd2_tx_diag(&t);
			assert(t.level == applied && t.held == weak && !hd2_tx_may_begin(true));
			assert(t.percent100 == hd2_cal_power(hz, applied) + (weak ? 0 : POWER_STEP));
			assert(t.drive == t.percent100 * 4095u / 10000u && t.drive <= 2129);
			started_air = done_air = 0;
			assert(air->tx_begin());
			pass(100);
			assert(in_air() && DAC_DATA_B == t.drive);
			pass(400);
			assert(started_air == 1 && done_air == 1 && bursts_seen == 1 && pa_longest > 35000 && !in_air());
			r->tx_off();
			sync_pins();
			on_call = false;
			assert(!hd2_tx_live() && !limit_due && level[HD2_RX_EN] && MODEM(C7_WORK_MODE) == C7_WORK_MODE_FM);
			safe();
			assert(!call_key(hz));
		}
		adc_raw = 825;
		air->close();
	}
	// Keep feeding a session past release or the independent guard deadline.
	for (unsigned held = 0; held < 2 + CONFIG_DSTAR; ++held) {
		const air_profile_t *profile = &p25_air_mode.profile;
#if CONFIG_DSTAR
		if (held == 2)
			profile = &dstar_air_mode.profile;
#endif
		unsigned limit = LIMIT_MS;
		assert(air->open(profile, voice_event, NULL));
		dmr_ready();
		ptt(true);
		const air_tx_chunk_t c = {.nsyms = 144};
		assert(air->tx_queue(&c) && call_key(146520000) && air->tx_begin());
		for (unsigned ms = 0; ms < limit + 200 && hd2_tx_live(); ms += 10) {
			while (air->tx_space())
				assert(air->tx_queue(&c));
			pass(10);
			if (ms == 500) {
				assert(in_air());
				if (!held)
					ptt(false);
			}
		}
		assert(!in_air() && !hd2_tx_live());
		pass(20);	// after a timer cut the next radio poll records the result and restores receive
		assert(!hd2_tx_live() && !in_air() && !strcmp(result(), held ? CUT : "PTT up"));
		hd2_tx_diag(&t);
		assert(t.ms > (held ? limit - 100 : 1400u) && t.ms <= (held ? limit : 1650u));
		r->tx_off();
		sync_pins();
		on_call = false;
		safe();
		air->close();
	}
	call_level = HD2_HALF_WATT;
	continuous_voice = false;
#else
	assert(board.air->open(&p25_air_mode.profile, on_air, NULL) && !(board.air->fit(&p25_air_mode.profile) & AIR_FIT_TX));
	ready();
	ptt(true);
	assert(!r->tx(446000000, RADIO_BW_12K5, 0, NULL) && !strcmp(result(), "no DMR ID") && !board.air->tx_begin());
	board.air->close();
#endif
	r->set_mode(RADIO_MODE_FM);
	assert(r->rx(146520000, RADIO_BW_25K, &none));

	// The radio's own DMR levels, or stock's
	uint8_t *d = chip + 0x40 + 1025, gain, first, second;
	for (unsigned i = 0; i < 7; ++i) {
		static const uint8_t wrong[][3] = {{64, 50, 50}, {8, 9, 9}, {8, 111, 110}, {8, 50, 56}, {8, 56, 50}};
		memcpy(d, i == 1 ? "DTDX" : "DTDE", 4);
		for (unsigned k = 0; k < 24; ++k) {
			d[4 + 3 * k] = 8;
			d[5 + 3 * k] = 40 + 10 * (k & 1);
			d[6 + 3 * k] = 42 + 10 * (k & 1);
		}
		if (i >= 2)
			memcpy(d + 4 + 3 * 23, wrong[i - 2], 3);
		hd2_cal_load();
		hd2_cal_dmr(445000000, &gain, &first, &second);
		assert(hd2_cal.dmr_ok == !i && (i ? gain == 4 && first == second && first == 27 :
						    gain == 8 && first == 45 && second == 47));
	}
	memset(d, 0xff, 4);
	hd2_cal_load();
	hd2_cal_dmr(136000000, &gain, &first, &second);
	assert(first == 87);
	hd2_cal_dmr(173800000, &gain, &first, &second);
	assert(first == 66);
}

#if !HD2_APRS_TX
static void packet_time(void) {}
static bool packet_word(uint16_t value) { (void)value; assert(!"a packet"); return false; }
static void packet_pin(uint8_t pin, bool high) { (void)pin; (void)high; }
#else
#include "aprs/afsk.h"
#include "aprs/hdlc.h"

// --- An APRS packet (spec 7.20) ---------------------------------------------------------------------------------------

static uint32_t packet_hz, packet_from, packet_longest, fifo_play;
static unsigned fifo_held, pushes;
static bool tones_dead;		// the tones' timer gives no interrupts
static bool fifo_stuck;		// the modem plays nothing
static int16_t heard[4096 * 8];
static unsigned heard_n;
static uint8_t packet_level;

static uint8_t *fifo_at(void) { return (uint8_t *)(uintptr_t)(HRC7000_BUF_BASE + C7_PROMPT_FIFO); }

static const uint8_t *codec_at(void) { return (const uint8_t *)(uintptr_t)(HRC7000_BUF_BASE + C7_CODEC); }

// Nothing of the microphone: its switch to the RF chip shut, the RF chip's own deviation at 0, and before the modem's
// transmitter is on, its input zeroed in the codec's mix (the last mix write: MIX_2's record bit)
static void mic_shut(void)
{
	assert(!level[HD2_FM_AUDIO] && !amp_heard() && REG32(SYS_BASE + 0x88) == 0);
	assert(!(rf[0][0x59] >> 6) && (rf[0][0x3a] & 0x7000) == 0);
	assert(codec_at()[C7_CODEC_GCR_ADCL] == 0x80 && codec_at()[C7_CODEC_GCR_DACL] == 0x80);
	if (MODEM(C7_FM_PTT))
		assert((codec_at()[C7_CODEC_CR_MIX] & 0xBF) == 0x82 && codec_at()[C7_CODEC_DR_MIX]);
}

static bool packet_word(uint16_t value)
{
	assert(value == 0x4046 && rf[0][0x30] == 0x4006 && hd2_tx_live() && limit_due && !level[HD2_RX_EN]);
	uint32_t word = (uint32_t)rf[0][0x29] << 16 | rf[0][0x2a];
	assert(word == word_of(packet_hz) && rf[0][0x0a] == 0x4381 && rf[0][0x44] == 0x0ad1 && rf[0][0x33] == 0x45f5);
	assert(rf[0][0x40] == 0x30 && rf[0][0x58] == 0xbcfd && rf[0][0x41] == 0x471b && rf[0][0x39] == 0x0f24);
	assert(!MODEM(C7_FM_PTT) && DAC_DATA_C == 1825 && MODEM(C7_RF_MODE) == 0x034c9860 && !modem_on);
	uint8_t gain, first, second;
	hd2_cal_dmr(packet_hz, &gain, &first, &second);
	assert((MODEM(C7_RF_MOD_BIAS) & 0xffff) == (uint32_t)(second << 8 | first) && MODEM(C7_SIG_CENTER) >> 24 == hd2_cal.center);
	mic_shut();
	note('T');
	return true;
}

static void packet_pin(uint8_t pin, bool high)
{
	assert(DAC_DATA_B == 0);
	if (high)
		assert(hd2_tx_live() && limit_due && rf[0][0x30] == 0x4046 && !level[HD2_RX_EN] && !(DAC_PD_CTRL & DAC_B_OFF));
	if (pin == HD2_TX_ON && high) {
		assert(level[HD2_PA_EN] && level[HD2_UHF] == (packet_hz >= 400000000));
		packet_from = now_us;
	}
	note(pin == HD2_PA_EN ? high ? 'P' : 'p' : high ? 'X' : 'x');
}

static void fifo_look(void);
// The prompt FIFO: two chunks, 4 ms each. A push shows as new bytes, looked for before the next one is written
static void packet_time(void)
{
	static bool inside;	// interrupts don't nest
	fifo_look();
	if ((!on_packet && !on_tone) || inside)
		return;
	inside = true;
	if (on_packet && in_air()) {
		mic_shut();
		uint32_t up = now_us - packet_from;
		packet_longest = up > packet_longest ? up : packet_longest;
	}
	for (;;) {
		uint32_t *audio = (uint32_t *)(uintptr_t)(HRC7000_REG_BASE + C7_AUDIO_CONTROL);
		uint32_t ptt = MODEM(C7_FM_PTT);
		if (fifo_held && !fifo_stuck && (int32_t)(now_us - fifo_play) >= 0) {
			fifo_held--;
			fifo_play += 4000;
		}
		*audio = fifo_held >= 2 ? *audio | C7_AUDIO_RING_FULL : *audio & ~C7_AUDIO_RING_FULL;
		assert(!ptt || hd2_tx_packet_live() || !hd2_tx_live() || (on_tone && !level[HD2_FM_AUDIO] && !(rf[0][0x59] >> 6) &&
		       (codec_at()[C7_CODEC_CR_MIX] & 0xBF) == 0x82 && codec_at()[C7_CODEC_DR_MIX]));	// nothing of the microphone
		if (tones_dead || !tones_due || (int32_t)(now_us - tones_due) < 0)
			break;
		tones_due += 2000;
		pa_isr();
	}
	inside = false;
}

// hal_delay_us before each push: take the one before it out of the FIFO's bytes
static void fifo_look(void)
{
	uint8_t *f = fifo_at();
	bool fresh = false;
	for (unsigned i = 0; i < 2 * C7_PROMPT_CHUNK; ++i)
		fresh |= f[i] != 0xa5;
	if ((!on_packet && !on_tone) || !fresh)
		return;
	for (unsigned i = 0; i < C7_PROMPT_CHUNK && heard_n < sizeof heard / sizeof heard[0]; ++i)
		heard[heard_n++] = (int16_t)(f[2 * i] | f[2 * i + 1] << 8);
	memset(f, 0xa5, 2 * C7_PROMPT_CHUNK);
	pushes++;
	assert((MODEM(C7_AUDIO_CONTROL) & C7_AUDIO_RING_PLAY) || !hd2_tx_live());
	if (!fifo_held++)
		fifo_play = now_us + 4000;
	if (fifo_held >= 2)
		*(uint32_t *)(uintptr_t)(HRC7000_REG_BASE + C7_AUDIO_CONTROL) |= C7_AUDIO_RING_FULL;
}

static uint8_t packet_tones[512];
static uint16_t packet_bits;
static const uint8_t packet_text[] = "made-up test bytes, no address and no position";

static void packet_make(unsigned flags)
{
	hdlc_enc_t e;
	hdlc_enc_init(&e, packet_tones, sizeof packet_tones);
	assert(hdlc_enc_flags(&e, flags) && hdlc_enc_frame(&e, packet_text, sizeof packet_text) && hdlc_enc_flags(&e, 3));
	packet_bits = (uint16_t)e.nbits;
}

static bool packet_key(uint32_t hz)
{
	packet_hz = hz;
	packet_longest = fifo_held = pushes = heard_n = 0;
	memset(fifo_at(), 0xa5, 2 * C7_PROMPT_CHUNK);
	on_packet = true;
	bool ok = board.afsk->tx_key(hz, true, packet_level, packet_bits);
	sync_pins();
	if (!ok)
		on_packet = false;
	return ok;
}

static bool packet_send(void)
{
	return board.afsk->tx_start(packet_tones, packet_bits, 1200, 1200, 2200, 50);
}

// As radio_sm.c ends it. The channel's registers are back
static void packet_end(bool started, const uint16_t fm[2][128])
{
	if (started)
		board.afsk->tx_stop();
	assert(!tones_due && !MODEM(C7_FM_PTT) && (codec_at()[C7_CODEC_CR_MIX] & 0x80) == 0);
	board.radio->tx_off();
	sync_pins();
	on_packet = false;
	assert(codec_at()[C7_CODEC_GCR_ADCL] == 0x8e && codec_at()[C7_CODEC_GCR_DACL] == 0xb9);
	if (fm) {
		expect_rest(fm);
	} else {	// APRS listens: the copy and the bias are on again
		expect_bias(true);
		assert(modem_on && level[HD2_RX_EN] && !hd2_tx_live() && !limit_due && !amp_heard());
	}
}

static hd2_packet_diag_t packet_diag(void)
{
	hd2_packet_diag_t d;
	hd2_tx_packet_diag(&d);
	return d;
}

static void packet_refused(uint32_t hz, uint16_t bits, const char *why)
{
	unsigned writes = rf_writes;
	uint16_t keep = packet_bits;
	uint32_t refusals = packet_diag().refused;
	bool before[96];
	memcpy(before, level, sizeof level);
	packet_bits = bits;
	assert(!packet_key(hz));
	packet_bits = keep;
	if (strcmp(result(), why)) {
		fprintf(stderr, "packet on %u Hz: refused with %s, not %s\n", hz, result(), why);
		assert(0);
	}
	assert(rf_writes == writes && !memcmp(before, level, sizeof level) && !limit_due && !MODEM(C7_FM_PTT) && !in_air());
	assert(!packet_send() && !board.afsk->tx_busy());	// nor do tones start without a carrier
	assert(packet_diag().refused == refusals + 1 && !strcmp(packet_diag().result, why));
	safe();
}

static unsigned packets_decoded;
static void on_frame(const uint8_t *d, size_t n, void *ctx)
{
	(void)ctx;
	packets_decoded += n == sizeof packet_text && !memcmp(d, packet_text, n);
}

static void cut_packet(void)
{
	all_rounds();
	sync_pins();
	assert(!in_air() && DAC_DATA_B == 0);
}

static void test_packet(void)
{
	const hal_radio_t *r = board.radio;
	const hal_afsk_t *af = board.afsk;
	const subtone_t none = {TONE_NONE, 0};
	static uint16_t fm[2][128], quiet[2][128];
	hd2_tx_diag_t t;
	uint32_t modem_was[4], modem_is[4];
	radio_status_t st;
	assert(af && board.afsk->tx_key && limit_isr != pa_isr);
	assert(r->rx(144390000, RADIO_BW_25K, &none));
	r->audio(false);
	memcpy(quiet, rf, sizeof fm);
	modem_words(modem_was);
	packet_make(45);
	hd2_diag_reset();

	// Whole packets on both bands, with the receive path taken away and given back. No PTT anywhere
	const uint32_t good[] = {144390000, 144000001, 446000000, 420000001};
	for (unsigned i = 0; i < 4; ++i) {
		packet_level = i;
		assert(af->rx_start());
		memcpy(fm, rf, sizeof fm);
		ready();
		assert(af->tx_ready());
		uint32_t sent = packet_diag().sent;
		assert(packet_key(good[i]) && in_air() && !af->tx_ready());
		// The chip, the pins, 60 steps up: at that point no tone, no microphone
		assert(!strncmp(trace, "TPX=", 4) && strlen(trace) == 3 + 60 && !strchr(trace, 'd') && !MODEM(C7_FM_PTT));
		hd2_tx_diag(&t);
		assert(t.level == i && t.control == 0x4046 && t.driver == 0x4381 && DAC_DATA_B == t.drive && t.drive <= 2129);
		assert(!modem_on);	// no more receive copies while the modem sends
		run(25);
		assert(in_air() && packet_send() && MODEM(C7_FM_PTT) == 1 && !packet_send());
		assert(MODEM(C7_FM_BANDWIDTH) == 0x5f);
		uint32_t from = now_us;
		while (af->tx_busy()) {
			run(25);
			assert(in_air() && now_us - from < 1200000);
		}
		r->status(&st);
		assert(st.noise == UINT8_MAX);
		packet_end(true, NULL);
		assert(!memcmp(fm, rf, sizeof fm));
		assert(!strcmp(result(), "sent") && !strcmp(packet_diag().result, "sent") && packet_diag().sent == sent + 1);
		uint32_t tones_ms = packet_bits * 1000 / 1200;
		assert(packet_diag().ms >= tones_ms && packet_diag().ms < tones_ms + 150);
		// What the FIFO got is the packet, at the level asked for
		int peak = 0;
		for (unsigned k = 0; k < heard_n; ++k)
			peak = abs(heard[k]) > peak ? abs(heard[k]) : peak;
		assert(peak > 50 * HD2_APRS_AMP * 9 / 10 && peak <= 50 * HD2_APRS_AMP);
		static afsk_demod_t demod;
		packets_decoded = 0;
		assert(afsk_demod_init(&demod, 8000, on_frame, NULL));
		afsk_demod(&demod, heard, heard_n);
		assert(packets_decoded == 1);
		modem_words(modem_is);
		assert(modem_is[1] == modem_was[1] && modem_is[2] == modem_was[2]);
		// The receive path runs again without the core having asked
		assert(modem_on && !af->rx_start());
		af->rx_stop();
	}
	packet_level = 0;
	diag_has("pkt sent 4 ref 0 cut 0");
	diag_has("air ms ");
	assert(r->rx(144390000, RADIO_BW_25K, &none));
	memcpy(fm, rf, sizeof fm);

	// Every gate, with nothing touched
	const uint32_t bad[] = {0, 143999999, 144000000, 148000000, 162475000, 222000000, 420000000, 450000000, 462562500, 0xffffffff};
	for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
		ready();
		packet_refused(bad[i], packet_bits, "band");
	}
	ready();
	packet_refused(144390000, 0, "length");
	packet_refused(144390000, 4097, "length");
	ptt(true);
	assert(!af->tx_ready());
	packet_refused(144390000, packet_bits, "PTT down");
	ready();
	adc_raw = 721;
	packet_refused(144390000, packet_bits, "battery");
	adc_raw = 825;
	put_power("TPWX", 10);	// no table
	hd2_cal_load();
	packet_refused(144390000, packet_bits, "no level");
	put_power("TPWR", 10);
	hd2_cal_load();
	packet_level = 7;
	packet_refused(144390000, packet_bits, "no level");
	packet_level = 0;
	r->set_mode(RADIO_MODE_DMR);
	assert(r->rx(446000000, RADIO_BW_12K5, &none));
	packet_refused(446000000, packet_bits, "not in FM");
	r->set_mode(RADIO_MODE_FM);
	assert(r->rx(144390000, RADIO_BW_25K, &none));
	expect_fm(fm);
	// A low battery takes Mid and High down to Low
	ready();
	adc_raw = 733;
	packet_level = 3;
	assert(packet_key(144390000));
	hd2_tx_diag(&t);
	assert(t.held && t.level == 1);
	adc_raw = 825;
	packet_level = 0;
	packet_end(false, fm);
	assert(!strcmp(packet_diag().result, "stopped"));	// a carrier without tones isn't a packet sent
	run(10);
	assert(!af->tx_ready());
	packet_refused(144390000, packet_bits, "wait");
	ready();
	driver_reads = 0x7c20;
	assert(!packet_key(144390000) && !strcmp(result(), "driver") && !strchr(trace, 'P'));
	driver_reads = 0;
	expect_rest(fm);

	// Voice needs its own press as before: a packet neither uses one up nor stands for one
	ready();
	assert(packet_key(144390000));
	packet_end(false, fm);
	now_us += 3000000;
	expected = 144390000;
	assert(!r->tx(144390000, RADIO_BW_25K, 0, NULL) && !strcmp(result(), "no fresh PTT") && !in_air());
	expected = 0;
	r->tx_off();
	expect_rest(fm);

	// PTT in the middle: the core stops the tones and unkeys, then the voice takes a press of its own after the rest
	ready();
	assert(packet_key(144390000));
	run(25);
	assert(packet_send());
	run(100);
	uint32_t sent = packet_diag().sent, cuts = packet_diag().cut;
	ptt(true);
	run(20);
	packet_end(true, fm);
	assert(!strcmp(packet_diag().result, "stopped") && packet_diag().sent == sent && packet_diag().cut == cuts);
	assert(packet_diag().ms < 200);
	ready();
	ptt(true);
	assert(key(146520000) && level[HD2_FM_AUDIO]);
	r->tx_off();
	expect_rest(fm);

	// A tone driver that stalls: its timer dead, or the modem's FIFO never playing. The guard ends the carrier by itself, with the radio
	// task stuck too, at this packet's own limit. The core never sees it as sent
	for (unsigned i = 0; i < 3; ++i) {
		ready();
		assert(packet_key(144390000));
		run(25);
		assert(packet_send());
		tones_dead = i != 1;
		fifo_stuck = i == 1;
		core_released = 0;
		if (i == 2) {
			for (unsigned k = 0; k < 60000 && in_air(); ++k) {
				trace[0] = 0;
				hal_delay_us(100);	// nothing but interrupts
			}
			assert(af->tx_busy() && !core_released);
		}
		run(3000);
		assert(!in_air() && !hd2_tx_live() && core_released && !strcmp(result(), CUT));
		assert(packet_longest <= packet_bits * 1000u / 1200 * 1000 + 701000 && packet_longest > packet_bits * 1000u / 1200 * 1000 + 500000);
		assert(af->tx_busy() && !tones_due && packet_diag().cut == cuts + i + 1);
		packet_end(true, fm);
		tones_dead = fifo_stuck = false;
	}
	// The longest there is: 4.2 s, below the core's own 6 s
	ready();
	uint16_t bits = packet_bits;
	packet_bits = 4096;
	assert(packet_key(144390000));
	run(5000);
	assert(!in_air() && packet_longest < 4116000 && packet_longest > 4000000);
	packet_end(false, fm);
	packet_bits = bits;

	// The guard at any point of the key-up: off, and nothing comes up again. The microphone's checks run at each step
	for (unsigned n = 1; n <= 60; ++n) {
		ready();
		delays = 0;
		act_at = n;
		act = cut_packet;
		assert(!packet_key(144390000) && !strcmp(result(), "cut in key-up"));
		act = NULL;
		expect_rest(fm);
	}
	// The RF chip fails at any write, or goes silent on air
	ready();
	rf_writes = 0;
	assert(packet_key(144390000));
	unsigned all = rf_writes;
	packet_end(false, fm);
	for (unsigned n = 1; n <= all; ++n) {
		ready();
		rf_writes = 0;
		rf_nack = n;
		bool ok = packet_key(144390000);
		rf_nack = 0;
		if (ok) {
			packet_end(false, fm);
			continue;
		}
		assert(!in_air() && !strchr(trace, 'P') && !strcmp(result(), "RF chip failed") && !hd2_rf_ok());
		safe();
		now_us += 5000000;
		r->status(&st);
		assert(hd2_rf_ok());
		expect_fm(fm);
	}
	ready();
	assert(packet_key(144390000));
	run(25);
	assert(packet_send());
	rf_deaf = true;
	run(260);
	rf_deaf = false;
	assert(!in_air() && !strcmp(result(), "RF chip lost") && af->tx_busy() && !tones_due);
	af->tx_stop();
	on_packet = false;
	now_us += 5000000;
	r->status(&st);
	assert(hd2_rf_ok());
	expect_fm(fm);
	// A mode or channel change under it, and the beep that was playing
	ready();
	assert(packet_key(144390000));
	run(25);
	assert(packet_send());
	run(50);
	assert(r->rx(144390000, RADIO_BW_25K, &none));
	sync_pins();
	on_packet = false;
	assert(!in_air() && !tones_due && !MODEM(C7_FM_PTT));
	expect_rest(fm);

	// DMR after packets: its bursts, their limit and its receiver as ever
	r->set_mode(RADIO_MODE_DMR);
	call_rx = 440000000;
	assert(r->rx(call_rx, RADIO_BW_12K5, &none));
	memcpy(dmr_regs, rf, sizeof rf);
	modem_words(dmr_modem_words);
	write_takes = 430;
	const dmr_config_t cfg = {.own_id = 1234567, .cc = 1};
	assert(board.dmr->start(&cfg, on_call_event, &tx_done));
	for (unsigned i = 0; i < 2; ++i) {
		dmr_ready();
		ptt(true);
		assert(call_start(446000000));
		pass(1000);
		assert(bursts_seen >= 14 && hd2_tx_live());
		if (i) {	// the RF task lost in a burst
			while (!in_air())
				pass(1);
			lose_task();
			pass(60);
			assert(!in_air() && !strcmp(result(), "burst over 35 ms"));
			rf_lost = false;
		}
		call_end();
	}
	write_takes = 0;
	ptt(false);
	board.dmr->stop();
	r->set_mode(RADIO_MODE_FM);
	assert(r->rx(146520000, RADIO_BW_25K, &none));

	// Switched off in the middle: off at once, for good. In a copy of the test
	fflush(NULL);
	pid_t copy = fork();
	assert(copy >= 0);
	if (!copy) {
		ready();
		assert(packet_key(144390000));
		run(25);
		assert(packet_send());
		run(50);
		power_off_now();
		run(200);
		assert(!in_air() && DAC_DATA_B == 0 && !af->tx_ready());
		af->tx_stop();
		r->tx_off();
		sync_pins();
		assert(!in_air() && !tones_due && !MODEM(C7_FM_PTT));
		_exit(0);
	}
	int left = 1;
	assert(waitpid(copy, &left, 0) == copy && !left);
}
#endif

#if HD2_AUTO_REPLY
static void bt_queued(uint8_t kind);
#include "test_calls.h"
#endif
#if CONFIG_BT_AUDIO
#include "test_bt.h"
#elif HD2_AUTO_REPLY
static void bt_queued(uint8_t kind) { (void)kind; }
#endif

#if HD2_FM_TONES
// The strength of hz in what the FIFO got from sample `from` on, as an amplitude
static int32_t strength(unsigned hz, unsigned from, unsigned n)
{
	int64_t c = 0, q = 0;
	assert(from + n <= heard_n);
	for (unsigned i = 0; i < n; ++i) {
		uint32_t ph = (uint32_t)(((uint64_t)hz << 32) / 8000 * i);
		q += heard[from + i] * afsk_sine(ph);
		c += heard[from + i] * afsk_sine(ph + 0x40000000u);
	}
	q /= 32767;
	c /= 32767;
	int64_t p = (q * q + c * c) * 4 / n / n, a = 0;
	while ((a + 1) * (a + 1) <= p)
		++a;
	return (int32_t)a;
}

static int32_t loudest(unsigned from)
{
	int32_t top = 0;
	for (unsigned i = from; i < heard_n; ++i)
		top = heard[i] > top ? heard[i] : -heard[i] > top ? -heard[i] : top;
	return top;
}

static void watch_tones(void)
{
	fifo_held = pushes = heard_n = 0;
	memset(fifo_at(), 0xa5, 2 * C7_PROMPT_CHUNK);
	on_tone = true;
}

static uint16_t as_keyed[128];
static uint32_t keyed_drive;
static bool carrier_same(bool tone)	// everything but the voice deviation and the microphone's switch
{
	for (unsigned g = 0; g < 128; ++g)
		if (rf[0][g] != (g == 0x59 && tone ? as_keyed[g] & 0x3f : as_keyed[g]))
			return false;
	return in_air() && level[HD2_PA_EN] && level[HD2_TX_ON] && !level[HD2_RX_EN] && DAC_DATA_B == keyed_drive && !(DAC_PD_CTRL & DAC_B_OFF) &&
	       level[HD2_FM_AUDIO] == !tone && MODEM(C7_FM_PTT) == tone && !!tones_due == tone && !amp_heard();
}

static void talk_fm(uint32_t hz)
{
	ready();
	ptt(true);
	assert(key(hz));
	memcpy(as_keyed, rf[0], sizeof as_keyed);
	keyed_drive = DAC_DATA_B;
	assert(keyed_drive && !MODEM(C7_FM_PTT) && carrier_same(false));
	watch_tones();
}

static void over(const uint16_t fm[2][128])
{
	on_tone = false;
	assert(!MODEM(C7_FM_PTT) && !tones_due && codec_at()[C7_CODEC_GCR_ADCL] == 0x8e && codec_at()[C7_CODEC_GCR_DACL] == 0xb9);
	expect_rest(fm);
	assert(!level[HD2_FM_AUDIO]);
}

#if CONFIG_FREQ_SEARCH
// The frequency search: the receiver swept, silent, a point every 5 ms or so, and home after it
static void test_search(void)
{
	const hal_radio_t *r = board.radio;
	const hal_freq_search_t *f = board.freq_search;
	const subtone_t none = {TONE_NONE, 0};
	static uint16_t was[2][128];
	const uint32_t home = 162400000;
	fs_tone_read_t tone;
	uint32_t hz = 0;
	int quiet = signal_now;
	assert(r->rx(home, RADIO_BW_25K, &none));
	r->audio(true);
	memcpy(was, rf, sizeof was);
	assert(f && f->available() && !f->tone(&tone) && f->count_poll(&hz) == -1);
	static const uint32_t on[] = {146520000, 446006250};
	for (unsigned i = 0; i < 3; ++i) {	// the last: nothing on air
		assert(f->count_start());
		int8_t got = 0;
		uint32_t from = now_us;
		while (!got && now_us - from < 30000000) {
			uint32_t word = word_now();
			signal_now = 20;
			for (int32_t off = -15000; i < 2 && off <= 15000; off += 1250)
				if (word == word_of(on[i] + off))
					signal_now = 120 - (abs(off) > 7500 ? abs(off) - 7500 : 0) / 1250 * 4;
			run(1);
			radio_status_t st;
			got = f->count_poll(&hz);
			r->status(&st);
			assert(got || (st.rssi_dbm == -140 && !amp_heard() && !in_air() && level[HD2_RX_EN]));
		}
		if (i == 2)
			assert(got == -1 && now_us - from > 23000000 && now_us - from < 27000000);
		else
			assert(got == 1 && hz == on[i] && now_us - from < 11000000);
		assert(word_now() == word_of(home) && f->count_poll(&hz) == -1);
		run(41);
		assert(fm_heard());
	}
	signal_now = quiet;
	// A tune, a change of mode and an end by the core stop it where they put the receiver
	for (unsigned i = 0; i < 3; ++i) {
		assert(f->count_start());
		run(30);
		assert(word_now() != word_of(home) && !amp_heard());
		if (i == 0)
			f->count_stop();
		else if (i == 1)
			assert(r->rx(home, RADIO_BW_25K, &none));
		else
			r->set_mode(RADIO_MODE_DMR);
		assert(f->count_poll(&hz) == -1);
		if (i == 2) {
			assert(!f->count_start());	// FM only
			r->set_mode(RADIO_MODE_FM);
			assert(r->rx(home, RADIO_BW_25K, &none));
		}
		run(41);
		assert(word_now() == word_of(home) && fm_heard());
	}
	// A key-up in between goes out on its own frequency
	assert(f->count_start());
	run(30);
	ready();
	assert(f->count_start());
	run(30);
	ptt(true);
	assert(key(146550000) && !f->count_start() && f->count_poll(&hz) == -1);
	run(50);
	sync_pins();
	assert(in_air() && word_now() == word_of(146550000));
	r->tx_off();
	sync_pins();
	ptt(false);
	run(150);
	assert(word_now() == word_of(home));
	r->audio(false);
}
#endif

// The turn-off tail of a DCS transmission (7.23)
static void test_turn_off(void)
{
	const hal_radio_t *r = board.radio;
	const subtone_t none = {TONE_NONE, 0};
	static const subtone_t tones[] = {{TONE_DCS, 023}, {TONE_DCS_INV, 0754}, {TONE_CTCSS, 1000}, {TONE_NONE, 0}};
	static uint16_t fm[2][128];
	assert(r->tx_tail && RADIO_SUBTONE_TAIL_MS == 300);
	assert(r->rx(146520000, RADIO_BW_25K, &none));
	r->audio(false);
	memcpy(fm, rf, sizeof fm);
	ready();
	assert(!r->tx_tail(true) && !in_air());
	ptt(true);
	assert(!r->tx_tail(true) && !in_air());
	enum { WHOLE, NEVER_STARTED, NEVER_ENDED, AGAIN, CUT_OFF, TX_OFF, LOST, WAYS };
	for (unsigned i = 0; i < 4; ++i)
		for (unsigned way = 0; way < WAYS; ++way) {
			key_tone = tones[i];
			key_narrow = i & 1;
			turn_ok = false;
			talk_fm(446050000);
			run(100);
			assert(!r->tx_tail(true) && carrier_same(false));	// PTT is down
			ptt(false);
			uint32_t let_go = now_us;
			if (i > 1) {	// no code: PTT is the end
				run(11);
				assert(!in_air() && !r->tx_tail(true));
				sync_pins();
				over(fm);
				break;
			}
			run(30);
			assert(in_air() && !level[HD2_FM_AUDIO] && !(rf[0][0x59] >> 6));
			if (way == NEVER_STARTED) {
				run(135);
				assert(!in_air() && !r->tx_tail(true));
				sync_pins();
				over(fm);
				continue;
			}
			turn_ok = true;
			assert(r->tx_tail(true) && !r->tx_tail(true) && !r->tx_tone(1750));
			assert(rf[0][0x4a] == 0x3480 && rf[0][0x4d] == 0x3480 && rf[0][0x30] == (key_narrow ? 0x6846 : 0x7846) && DAC_DATA_B == keyed_drive);
			run(way == WHOLE ? RADIO_SUBTONE_TAIL_MS : 100);
			assert(in_air());
			if (way == NEVER_ENDED) {
				while (in_air())
					run(1);
				assert(now_us - let_go < 445000);
			} else if (way == AGAIN) {
				ptt(true);
				run(11);
				assert(in_air() && !level[HD2_FM_AUDIO] && r->tx_tail(false) && carrier_same(false));
				turn_ok = false;
				r->tx_off();
			} else if (way == CUT_OFF) {
				cut_now();
				run(11);
				assert(!in_air() && !strcmp(result(), CUT));
			} else if (way == LOST) {
				rf[0][0x30] &= ~0x40;
				run(262);
				assert(!in_air() && !strcmp(result(), "RF chip lost"));
			} else {
				if (way == WHOLE)
					assert(r->tx_tail(false) && rf[0][0x4a] == as_keyed[0x4a] && rf[0][0x4d] == as_keyed[0x4d] &&
					       rf[0][0x30] == as_keyed[0x30] && !level[HD2_FM_AUDIO]);
				r->tx_off();
				assert(now_us - let_go < 400000);
			}
			turn_ok = false;
			sync_pins();
			over(fm);
		}
	key_tone = (subtone_t){TONE_CTCSS, 1000};
	key_narrow = false;
}

#if CONFIG_BATTERY_SAVE
static bool chip_sleeps(void) { return !(rf[0][0x30] & 4); }
// The receiver's sleep: everything that asks for the chip wakes it first, and what listens keeps it awake
static void test_sleep(void)
{
	const hal_radio_t *r = board.radio;
	const subtone_t none = {TONE_NONE, 0};
	static uint16_t fm[2][128];
	radio_status_t st;
	assert(r->rx_sleep && !r->rx_sleep_dmr);
	assert(r->rx(146520000, RADIO_BW_25K, &none));
	r->audio(false);
	run(41);
	memcpy(fm, rf, sizeof fm);
	r->rx_sleep(false);
	enum { WAKE, STATUS, RX, AUDIO, SCOPE, SEARCH, LISTEN, KEY, PACKET, MODE, WAYS };
	for (unsigned way = 0; way < WAYS; ++way) {
		ready();
		r->rx_sleep(true);
		assert(chip_sleeps() && (rf[0][0x30] | 4) == (fm[0][0x30] | 0x80));
		run(way & 1 ? 100 : 1);
		assert(chip_sleeps());
		uint32_t from = now_us;
		if (way == WAKE)
			r->rx_sleep(false);
		else if (way == STATUS)
			r->status(&st);
		else if (way == RX)
			assert(r->rx(146520000, RADIO_BW_25K, &none));
		else if (way == AUDIO)
			r->audio(true);
		else if (way == SCOPE)
			assert(r->scope_tune(146600000));
		else if (way == SEARCH) {
#if CONFIG_FREQ_SEARCH
			assert(board.freq_search->count_start());
#else
			r->rx_sleep(false);
#endif
		} else if (way == LISTEN)
			assert(board.afsk->rx_start());
		else if (way == KEY) {
			ptt(true);
			assert(key(146550000));
		} else if (way == PACKET) {
			packet_level = 0;
			assert(packet_key(144390000));
		} else
			r->set_mode(RADIO_MODE_DMR);
		assert(!chip_sleeps() && now_us - from >= 20000 && now_us - from < 100000);
		if (way == KEY) {
			r->tx_off();
			sync_pins();
			ptt(false);
		} else if (way == PACKET)
			packet_end(false, fm);
		else if (way == MODE) {
			r->rx_sleep(true);
			assert(!chip_sleeps());		// FM alone
			r->set_mode(RADIO_MODE_FM);
		} else if (way == SCOPE) {
			r->rx_sleep(true);
			assert(!chip_sleeps());
			r->scope_end();
		} else if (way == SEARCH) {
#if CONFIG_FREQ_SEARCH
			r->rx_sleep(true);
			assert(!chip_sleeps());
			board.freq_search->count_stop();
#endif
		} else if (way == LISTEN) {
			r->rx_sleep(true);
			assert(!chip_sleeps());
			board.afsk->rx_stop();
		} else if (way == AUDIO) {
			run(41);
			r->rx_sleep(true);
			assert(!chip_sleeps() && fm_heard());
			r->audio(false);
		}
		assert(r->rx(146520000, RADIO_BW_25K, &none));
		run(150);
		assert(!memcmp(rf, fm, sizeof fm));
	}
	// A wake that fails: no receiver, then the chip is started again as after any fault
	r->rx_sleep(true);
	rf_nack = rf_writes + 1;
	r->rx_sleep(false);
	rf_nack = 0;
	r->status(&st);
	sync_pins();
	assert(st.rssi_dbm == -140 && !level[HD2_RX_EN]);
	now_us += 5000000;
	r->status(&st);
	assert(st.rssi_dbm > -140 && !chip_sleeps() && level[HD2_RX_EN] && !memcmp(rf, fm, sizeof fm));
}
#endif

#if CONFIG_BCAST_FM
static bool station_heard(void)
{
	return amp_heard() && !level[HD2_FM_AUDIO] && !level[HD2_FM_RADIO] && REG32(SYS_BASE + 0x88) == 0 && (tuner[2] & 0x4001) == 0x4001 &&
	       (rf[0][0x30] & 0x80);
}

static void test_bcast(void)
{
	const hal_radio_t *r = board.radio;
	const hal_bcast_t *b = board.bcast;
	const subtone_t none = {TONE_NONE, 0};
	static uint16_t fm[2][128];
	bcast_status_t st;
	assert(board.caps & CAP_BCAST_FM && b && b->lo_khz == 76000 && b->hi_khz == 108000);
	assert(board_in_band(99500000, false) && !board_in_band(99500000, true) && !board_in_band(75900000, false));
	assert(r->rx(146520000, RADIO_BW_25K, &none));
	r->audio(true);
	run(41);
	assert(fm_heard());
	memcpy(fm, rf, sizeof fm);
	// No answer: as without one, and the RF chip isn't hurt
	r->audio(false);
	tuner_dead = true;
	assert(!b->power(true) && !b->tune(99500) && !b->status(&st) && level[HD2_FM_RADIO] && hd2_rf_ok());
	tuner_dead = false;
	for (unsigned i = 0; i < 2; ++i) {
		assert(b->power(true) && !b->tune(75950) && !b->tune(108050) && b->tune(99500));
		assert(tuner[3] == ((99500 - 76000) / 50 << 6 | 0x18 | 2) && (tuner[2] & 0x8071) == 0x8001 && (tuner[5] & 15) == 15);
		run(41);
		assert(!amp_heard() && b->status(&st) && st.khz == 99500 && !st.tuning && st.station && st.rssi == 55);
		b->audio(true);
		run(41);
		assert(station_heard());
		b->volume(3);
		assert((tuner[5] & 15) == 15 && b->tune(101100) && tuner[3] >> 6 == (101100 - 76000) / 50);
		// A key's beep goes over it and it comes back
		play(false);
		run(200);
		assert(codec_heard());
		play_end();
		run(41);
		assert(station_heard());
		// No transmission from here: PTT is refused on its frequency, and nothing of ours touches the tuner while one is on
		ready();
		ptt(true);
		unsigned writes = rf_writes;
		assert(!r->tx(99500000, RADIO_BW_25K, 0, &none) && !in_air() && !strcmp(result(), "band"));
		assert(rf_writes >= writes);
		ptt(false);
		run(150);
		if (i == 0) {
			b->audio(false);
			assert(!amp_heard());
			assert(b->power(false) && level[HD2_FM_RADIO] && !(tuner[2] & 1) && !b->status(&st));
		} else {	// a packet keys while it plays: silent, and the core's off waits for the end
			packet_level = 0;
			assert(packet_key(144390000));
			assert(!amp_heard());
			writes = tuner_writes + tuner_reads;
			b->audio(true);
			assert(!b->status(&st) && !b->power(true) && b->power(false) && writes == tuner_writes + tuner_reads && !level[HD2_FM_RADIO]);
			r->tx_off();
			sync_pins();
			on_packet = false;
			run(21);
			assert(level[HD2_FM_RADIO] && !(tuner[2] & 1));
		}
		run(41);
		assert(!amp_heard());
		assert(r->rx(146520000, RADIO_BW_25K, &none));
		r->audio(true);
		run(41);
		assert(fm_heard());
		r->audio(false);
	}
}
#endif

#if CONFIG_MDC
// An MDC-1200 burst within FM voice (hal_afsk_t.tx_gen_start), as the core sends one
static uint16_t burst_gen(int16_t *out, uint16_t n, void *ctx) { return mdc_gen_samples(ctx, out, n); }
static mdc_gen_t burst_state;

static bool burst_go(uint16_t id)
{
	mdc_msg_t m = { MDC_OP_PTT_ID, MDC_ANI_ARG, id };
	mdc_gen_begin(&burst_state, &m, 8000, MDC_FM_AMP, 400);
	return board.afsk->tx_gen_start(burst_gen, &burst_state);
}

static uint16_t burst_read(void)	// what went to the modulator, through the decoder
{
	static mdc_rx_t rx;
	mdc_frame_t f = {0};
	mdc_rx_init(&rx, 8000);
	bool ok = false;
	for (unsigned i = 0; i + 32 <= heard_n; i += 32) {
		int16_t pcm[32];
		for (unsigned k = 0; k < 32; ++k)
			pcm[k] = (int16_t)heard[i + k];
		ok |= mdc_rx_feed(&rx, pcm, 32, 0, &f);
	}
	return ok ? f.id : 0;
}

static void test_burst(void)
{
	const hal_radio_t *r = board.radio;
	const hal_afsk_t *a = board.afsk;
	const subtone_t none = {TONE_NONE, 0};
	static uint16_t fm[2][128];
	assert(a->tx_gen_start && MDC_FM_AMP <= 50 * HD2_APRS_AMP);
	assert(r->rx(146520000, RADIO_BW_25K, &none));
	r->audio(false);
	memcpy(fm, rf, sizeof fm);

	// Keys nothing: not at rest, not in a packet
	ready();
	ptt(true);
	assert(!burst_go(1) && !in_air() && !tones_due && !hd2_tx_live());
	ptt(false);
	ready();
	packet_level = 0;
	assert(packet_key(144390000));
	run(25);
	assert(!burst_go(1) && packet_send() && !burst_go(1));
	packet_end(true, fm);

	// At the press, and with PTT let go during it: the carrier waits for its end
	for (unsigned i = 0; i < 2; ++i) {
		mdc_tail = i;
		talk_fm(446050000);
		assert(burst_go(0x2216) && carrier_same(true) && a->tx_busy() && !r->tx_tone(1750) && !r->tx_dtmf('1'));
		if (i) {
			run(300);
			ptt(false);
		}
		for (unsigned ms = 0; a->tx_busy() && ms < 900; ++ms)
			run(1);
		assert(!a->tx_busy() && in_air() && loudest(0) <= 50 * HD2_APRS_AMP && burst_read() == 0x2216);
		mdc_tail = false;
		a->tx_stop();
		if (i)
			assert(!level[HD2_FM_AUDIO] && !(rf[0][0x59] >> 6));	// no microphone after PTT
		else
			assert(carrier_same(false));
		r->tx_off();
		sync_pins();
		over(fm);
	}

	// At the release: due, sent. Not due, or never started: over at once, or soon
	for (unsigned i = 0; i < 3; ++i) {
		talk_fm(446050000);
		run(100);
		mdc_tail = i != 2;
		ptt(false);
		run(30);
		assert(in_air() == (i != 2) && !level[HD2_FM_AUDIO]);
		if (i == 0) {
			watch_tones();
			assert(burst_go(0xABCD));
			for (unsigned ms = 0; a->tx_busy() && ms < 900; ++ms)
				run(1);
			assert(in_air() && burst_read() == 0xABCD);
			a->tx_stop();
			r->tx_off();
		} else {
			run(135);
			assert(!in_air() && !burst_go(1));
		}
		mdc_tail = false;
		sync_pins();
		over(fm);
	}

	// The cutoffs: the core's end, the 3 minutes, a chip that stops, the core that never ends it, and a lost packet before
	for (unsigned i = 0; i < 4; ++i) {
		talk_fm(146550000);
		assert(burst_go(5));
		run(50);
		if (i == 0) {
			r->tx_off();
		} else if (i == 1) {
			cut_now();
			assert(!burst_go(5));
			run(11);
			assert(!strcmp(result(), CUT));
		} else if (i == 2) {
			rf[0][0x30] &= ~0x40;
			run(262);
			assert(!strcmp(result(), "RF chip lost"));
		} else {
			mdc_tail = true;
			ptt(false);
			uint32_t let_go = now_us;
			while (now_us - let_go < 1185000)
				run(1);
			assert(in_air());
			run(40);
			assert(!in_air());
			mdc_tail = false;
		}
		assert(!a->tx_busy());
		a->tx_stop();
		sync_pins();
		over(fm);
	}
}
#endif

static void test_tones(void)
{
	const hal_radio_t *r = board.radio;
	const subtone_t none = {TONE_NONE, 0}, subs[] = {{TONE_NONE, 0}, {TONE_CTCSS, 885}, {TONE_DCS, 023}};
	static uint16_t fm[2][128];
	static const char digits[] = "0123456789*#ABCD";
	assert(r->tx_tone && r->tx_tone_key && r->tx_dtmf && !r->tx_tone_side && !CONFIG_PAGER && !user_set.roger_beep);
	assert(r->rx(146520000, RADIO_BW_25K, &none));
	r->audio(false);
	memcpy(fm, rf, sizeof fm);

	// Never without a voice transmission: not at rest, PTT held or not, not in a packet, not in DMR
	for (unsigned i = 0; i < 2; ++i) {
		ready();
		ptt(i);
		unsigned writes = rf_writes;
		assert(!r->tx_tone(1750) && !r->tx_tone(0) && !r->tx_tone_key(true) && !r->tx_dtmf('5') && !r->tx_dtmf(0));
		run(100);
		assert(rf_writes == writes && !tones_due && !MODEM(C7_FM_PTT) && !in_air() && !hd2_tx_live());
		expect_fm(fm);
	}
	ready();
	packet_level = 0;
	assert(packet_key(144390000));
	run(25);
	assert(!r->tx_tone(1750) && !r->tx_dtmf('1') && packet_send() && !r->tx_tone(1750) && !r->tx_tone(0) && MODEM(C7_FM_PTT));
	packet_end(true, fm);

	// Each sub-audio, width, band and power level: tone and voice by turns on one carrier
	for (unsigned i = 0; i < 24; ++i) {
		uint32_t hz = i & 1 ? 446000000 : 146550000;
		key_tone = subs[i % 3];
		key_narrow = i & 2;
		key_level = i / 6;
		talk_fm(hz);
		run(100);
		assert(!pushes);
		for (unsigned k = 0; k < 2; ++k) {
			watch_tones();
			assert(r->tx_tone(1750) && carrier_same(true) && MODEM(C7_FM_BANDWIDTH) == (key_narrow ? 0x50 : 0x5f));
			run(200);
			assert(carrier_same(true) && heard_n > 1500 && heard_n < 1900);
			assert(loudest(0) <= 50 * HD2_APRS_AMP && strength(1750, 200, 800) > 50 * HD2_APRS_AMP * 97 / 100);
			assert(r->tx_tone(0) && carrier_same(false));	// the microphone as it was
			run(60);
			assert(carrier_same(false));
		}
		r->tx_off();
		sync_pins();
		over(fm);
	}
	key_tone = (subtone_t){TONE_CTCSS, 1000};
	key_narrow = false;
	key_level = 0;

	// Every digit: its two tones evenly, together no louder than one
	talk_fm(146550000);
	for (const char *d = digits; *d; ++d) {
		uint16_t low, high;
		assert(dtmf_pair(*d, &low, &high));
		watch_tones();
		assert(r->tx_dtmf(*d) && carrier_same(true));
		run(140);
		int32_t a = strength(low, 200, 800), b = strength(high, 200, 800), want = 25 * HD2_APRS_AMP;
		assert(loudest(0) <= 50 * HD2_APRS_AMP && a > want * 95 / 100 && a < want * 105 / 100 && b > want * 95 / 100 && b < want * 105 / 100);
		assert(r->tx_dtmf(0) && carrier_same(false));
		run(60);
	}
	assert(!r->tx_dtmf('x') && !r->tx_dtmf('E') && carrier_same(false));
	// Straight from one to the next, and a silent carrier between
	watch_tones();
	assert(r->tx_dtmf('5') && r->tx_dtmf('9') && r->tx_tone(1200));
	run(150);
	assert(strength(1200, 300, 800) > 1300 && r->tx_tone_key(false));
	unsigned from = heard_n + 128;
	run(150);
	assert(carrier_same(true) && !loudest(from) && heard_n > from + 800 && r->tx_tone_key(true));
	from = heard_n + 128;
	run(150);
	assert(strength(1200, from, 800) > 1300 && loudest(0) <= 50 * HD2_APRS_AMP);
	assert(r->tx_tone(0) && !r->tx_tone_key(true) && carrier_same(false));

	// PTT up during a tone ends it with the transmission, at once
	assert(r->tx_tone(1750));
	run(50);
	ptt(false);
	core_released = 0;
	run(11);
	sync_pins();
	assert(core_released && !strcmp(result(), "sent"));
	over(fm);

	// So does each other end: the core's, the 3 minutes, a chip that stops, a write that fails, and a change of mode
	for (unsigned i = 0; i < 5; ++i) {
		talk_fm(146550000);
		if (i != 3) {
			assert(r->tx_dtmf('7'));
			run(50);
		}
		if (i == 0) {
			r->tx_off();
		} else if (i == 1) {
			cut_now();
			assert(!r->tx_tone(1750) && !r->tx_dtmf('1') && !r->tx_tone_key(true));
			run(11);
			assert(!strcmp(result(), CUT));
		} else if (i == 2) {
			rf[0][0x30] &= ~0x40;
			run(262);
			assert(!strcmp(result(), "RF chip lost"));
		} else if (i == 3) {
			rf_nack = rf_writes + 1;
			assert(!r->tx_tone(1750));
			rf_nack = 0;
			sync_pins();
			assert(!in_air() && !hd2_tx_live() && DAC_DATA_B == 0);
			run(11);
			assert(!strcmp(result(), "RF chip failed"));
			now_us += 5000000;
			radio_status_t st;
			r->status(&st);
			memcpy(fm, rf, sizeof fm);	// the chip was started again
		} else {
			r->set_mode(RADIO_MODE_DMR);
			sync_pins();
			assert(!in_air() && !MODEM(C7_FM_PTT) && !tones_due);
			r->set_mode(RADIO_MODE_FM);
			assert(r->rx(146520000, RADIO_BW_25K, &none));
		}
		sync_pins();
		over(fm);
	}
	// A tone starts no new time: the guard cuts at its 3 minutes with one on
	talk_fm(146550000);
	for (unsigned i = 0; i < 170; ++i) {
		run(1000);
		heard_n = 0;
	}
	assert(r->tx_tone(1750) && hd2_tx_live());
	for (unsigned i = 0; i < 11; ++i) {
		run(1000);
		heard_n = 0;
	}
	assert(!in_air() && !strcmp(result(), CUT));
	over(fm);

	// The roger beep, once the user has set it. After PTT the microphone is off and the carrier waits for it, not for long
	for (unsigned i = 0; i < 6; ++i) {
		user_set = (radio_settings_t){.roger_beep = i != 5};
#if CONFIG_SIG_TONES
		user_set.sig_fm[SIG_EV_END] = i == 5 ? SIG_OUT_AIR : SIG_OUT_DEFAULT;
#endif
		talk_fm(446050000);
		run(100);
		ptt(false);
		uint32_t let_go = now_us;
		run(30);
		assert(in_air() && !level[HD2_FM_AUDIO] && !(rf[0][0x59] >> 6) && !MODEM(C7_FM_PTT));
		if (i == 1) {			// the core never starts one
			run(135);
			assert(!in_air());
		} else if (i == 2) {		// nor ends it
			assert(r->tx_tone(1200));
			while (now_us - let_go < 1185000)
				run(1);
			assert(in_air());
			run(40);
			assert(!in_air());
		} else if (i == 3) {		// PTT again: the transmission goes on, the microphone back
			ptt(true);
			run(11);
			assert(carrier_same(false));
			r->tx_off();
		} else if (i == 4) {		// again during the beep: as the core stops it
			assert(r->tx_tone(1200));
			run(20);
			ptt(true);
			run(11);
			assert(carrier_same(true) && r->tx_tone(0) && carrier_same(false));
			r->tx_off();
		} else {
			watch_tones();
			assert(r->tx_tone(1200) && carrier_same(true));
			run(100);
			assert(r->tx_tone(900) && carrier_same(true));
			run(100);
			assert(strength(1200, 100, 400) > 1300 && strength(900, 1000, 400) > 1300);
			assert(r->tx_tone(0) && !level[HD2_FM_AUDIO] && !(rf[0][0x59] >> 6) && !MODEM(C7_FM_PTT));	// no microphone after PTT
			r->tx_off();
		}
		sync_pins();
		over(fm);
	}
	user_set = (radio_settings_t){0};
	// Off again: PTT up is the end, and no tone comes after it
	talk_fm(446050000);
	ptt(false);
	assert(!r->tx_tone(1200) && !MODEM(C7_FM_PTT));
	run(11);
	assert(!in_air());
	sync_pins();
	over(fm);

	// The trim moves what is sent, never what may be sent. The model compares every key-up with it
	r->ref_trim(-10000);
	trim_now = -10000;
	ready();
	ptt(true);
	assert(key(144000001) && word_now() == word_of(144000001) && word_now() < at1846s_freq_word(144000000));
	r->tx_off();
	sync_pins();
	ready();
	refused(148000000, "band");
	ready();
	refused(144000000, "band");
	ready();
	assert(packet_key(144390000));
	board.radio->tx_off();
	sync_pins();
	on_packet = false;
	assert(!in_air() && word_now() == word_of(146520000));
	r->ref_trim(0);
	trim_now = 0;
	assert(r->rx(146520000, RADIO_BW_25K, &none));
	expect_fm(fm);

	// PTT with the scope away: home first, and the channel back afterwards
	assert(r->scope_tune(170000000));
	talk_fm(146550000);
	r->tx_off();
	sync_pins();
	over(fm);
	r->scope_end();
	expect_fm(fm);
}
#endif

#if HD2_APRS_TX
#if HD2_ROLES
static void poll_radio(uint32_t ms)	// the radio task runs while another one waits
{
	(void)ms;
	int was = test_task_id;
	test_task_id = 1;
	board.radio->rx_watch();
	test_task_id = was;
	sync_pins();
}

static void b_unknown(const hal_dmr_modem_t *m)
{
	const dmr_tx_burst_t odd = {.kind = 0x1e, .len = 12};
	assert(!m->tx_queue(&odd));
}

static bool role_up(void) { return hd2_tx_live() && limit_due; }
#endif

// The hotspot, the repeater, the trunking engine and the emergency's microphone. PTT is up in all of it
static void test_by_itself(void)
{
	const hal_radio_t *r = board.radio;
	const hal_dmr_modem_t *m = board.dmr;
	const subtone_t none = {TONE_NONE, 0};
	dmr_config_t cfg = {.own_id = 0, .cc = 1};
	const dmr_tx_burst_t header = {.kind = DMR_BURST_VOICE_LC_HEADER, .len = 12}, speech = {.kind = DMR_BURST_VOICE, .len = 27},
			     csbk = {.kind = DMR_BURST_CSBK, .len = 12, .payload = {0x99}};
	radio_status_t st;
	(void)st;
	static uint16_t fm[2][128];
	write_takes = 430;
	call_level = HD2_HALF_WATT;
	assert(r->rx(146520000, RADIO_BW_25K, &none));
	memcpy(fm, rf, sizeof fm);
	r->set_mode(RADIO_MODE_DMR);
	call_rx = 446000000;
	assert(r->rx(call_rx, RADIO_BW_12K5, &none));
	memcpy(dmr_regs, rf, sizeof rf);
	assert(m->start(&cfg, on_call_event, &tx_done));
	dmr_ready();
	// The core runs none of them: refused, with or without an ID
	assert(!call_key(446000000) && !m->tx_begin(DMR_TIMING_OWN, 2, DMR_ACCESS_IMPOLITE) && !m->tx_queue(&header) && !in_air());
#if HD2_ROLES
	for (unsigned who = 0; who < 2; ++who) {
		hotspot_runs = CONFIG_HOTSPOT && who == 0;
		repeater_runs = CONFIG_SFR && who == 1;
		if (!hotspot_runs && !repeater_runs)
			continue;
		dmr_ready();
		// Armed: nothing moves, the receiver goes on, for as long as it takes
		unsigned writes = rf_writes;
		assert(call_key(446000000) && rf_writes == writes && !hd2_tx_live() && !in_air() && !limit_due);
		pass(200000);
		r->status(&st);
		assert(!hd2_tx_live() && !in_air() && !limit_due && st.noise == noise_now && !memcmp(dmr_regs, rf, sizeof rf));
		assert(!m->tx_queue(&header) && !m->tx_queue(&speech));
		for (unsigned turn = 0; turn < 3; ++turn) {	// one right after the other
			bursts_seen = 0;
			tx_done = 0;
			if (turn == 1) {		// asked for by the cable's task
				test_task_id = 2;
				on_delay = poll_radio;
			}
			next_slot = now_us + 30000;
			assert(m->tx_begin(who ? DMR_TIMING_ALIGNED : DMR_TIMING_OWN, 2, DMR_ACCESS_IMPOLITE) && role_up());
			test_task_id = 1;
			on_delay = NULL;
			m->tx_listen();
			assert(m->tx_queue(&header));
			unsigned back = 0;
			for (unsigned n = 0; n < 30; ++n) {
				static const uint8_t kinds[] = {DMR_BURST_VOICE, DMR_BURST_IDLE, DMR_BURST_DATA_HEADER, DMR_BURST_CSBK};
				dmr_tx_burst_t b = {.kind = kinds[n % 4], .len = n % 4 ? 12 : 27};
				while (!m->tx_queue_space()) {
					pass(5);
					back += !in_air() && level[HD2_RX_EN] && (rf[0][0x30] & 0x60) == 0x20 && word_now() == word_of(446000000);
				}
				assert(m->tx_queue(&b));
			}
			assert(back > 30);	// the other slot is received
			b_unknown(m);
			m->tx_end();
			pass(1500);
			assert(tx_done == 1 && bursts_seen >= 30 && !hd2_tx_live() && !in_air() && !limit_due && !strcmp(result(), "sent"));
			assert(!memcmp(dmr_regs, rf, sizeof rf) && level[HD2_RX_EN]);	// and still armed
			assert(!m->tx_queue(&header));
		}
		// The radio task doesn't come: given up soon, and nothing starts
		test_task_id = 2;
		uint32_t from = now_us;
		assert(!m->tx_begin(DMR_TIMING_OWN, 2, DMR_ACCESS_IMPOLITE) && now_us - from <= 60000 && !hd2_tx_live());
		test_task_id = 1;
		// Never longer than 3 minutes, then 3 s of rest
		feed = true;
		assert(m->tx_begin(DMR_TIMING_OWN, 2, DMR_ACCESS_IMPOLITE) && m->tx_queue(&header));
		pass(179000);
		assert(role_up());
		pass(1100);
		feed = false;
		assert(!hd2_tx_live() && !in_air() && !strcmp(result(), CUT));
		assert(!m->tx_begin(DMR_TIMING_OWN, 2, DMR_ACCESS_IMPOLITE) && !strcmp(result(), "wait"));
		pass(3000);
		// A battery that is low, and an RF chip that fails
		adc_raw = 700;
		assert(!m->tx_begin(DMR_TIMING_OWN, 2, DMR_ACCESS_IMPOLITE) && !strcmp(result(), "battery") && !in_air());
		adc_raw = 825;
		assert(m->tx_begin(DMR_TIMING_OWN, 2, DMR_ACCESS_IMPOLITE) && m->tx_queue(&header));
		feed = true;
		pass(200);
		rf_nack = rf_writes + 1;
		pass(100);
		rf_nack = 0;
		feed = false;
		assert(!hd2_tx_live() && !in_air() && DAC_DATA_B == 0);
		now_us += 5000000;
		r->status(&st);
		assert(st.noise == noise_now);
		memcpy(dmr_regs, rf, sizeof rf);
		pass(3100);
		// The core lets go, in the middle of one: TX inhibit, a new channel, the end of the hotspot
		assert(m->tx_begin(DMR_TIMING_OWN, 2, DMR_ACCESS_IMPOLITE) && m->tx_queue(&header));
		feed = true;
		pass(300);
		feed = false;
		assert(role_up());
		r->tx_off();
		sync_pins();
		assert(!hd2_tx_live() && !in_air() && !limit_due && level[HD2_RX_EN]);
		pass(3100);
		assert(!m->tx_begin(DMR_TIMING_OWN, 2, DMR_ACCESS_IMPOLITE) && !hd2_tx_live());
		assert(call_key(446000000));
		assert(r->rx(446000000, RADIO_BW_12K5, &none));		// so does a tune
		assert(!m->tx_begin(DMR_TIMING_OWN, 2, DMR_ACCESS_IMPOLITE));
		// Out of the bands: not even armed
		assert(!call_key(148000000) && !call_key(450000000) && !call_key(440000000 + 20000000));
		hotspot_runs = repeater_runs = false;
	}
#else
	hotspot_runs = repeater_runs = true;
	assert(!call_key(446000000));
	hotspot_runs = repeater_runs = false;
#endif
	m->stop();
	cfg.own_id = 1234567;
	assert(m->start(&cfg, on_call_event, &tx_done));

	// The trunking engine's own list: control and data, never voice
	dmr_ready();
	trunk_sends = true;
	assert(call_key(446000000) == HD2_OPT_TRUNK);
	if (HD2_OPT_TRUNK) {
		tx_done = 0;
		assert(m->tx_begin(DMR_TIMING_OWN, 1, DMR_ACCESS_IMPOLITE) && m->tx_queue(&csbk) && !m->tx_queue(&speech) && !m->tx_queue(&header));
		trunk_sends = false;
		m->tx_end();
		pass(400);
		assert(tx_done == 1 && bursts_seen == 1);
		call_end();
		trunk_sends = true;	// the next one may be due at once
		assert(call_key(446000000) && m->tx_begin(DMR_TIMING_OWN, 1, DMR_ACCESS_IMPOLITE) && m->tx_queue(&csbk));
		trunk_sends = false;
		pass(200);
		call_end();
		assert(!m->tx_begin(DMR_TIMING_OWN, 1, DMR_ACCESS_IMPOLITE) && !call_key(446000000));
	}
	trunk_sends = false;
	on_call = false;

#if CONFIG_DMR_EMERGENCY
	// The emergency's open microphone. The user started it, for 60 s
	const dmr_emergency_channel_t ch = {.can_transmit = true, .talk_id = 91};
	dmr_emergency_settings_t es;
	dmr_emergency_settings_default(&es);
	es.mode = DMR_EMERGENCY_MODE_CALL;
	es.hot_mic_s = 60;
	dmr_emergency_init(&es);
	dmr_ready();
	assert(!call_key(446000000));
	assert(dmr_emergency_start());
	dmr_emergency_tick(hal_millis(), &ch);
	assert(dmr_emergency_hot_mic());
	assert(call_key(446000000) == HD2_OPT_EMERGENCY);
	if (HD2_OPT_EMERGENCY) {
		tx_done = 0;
		assert(m->tx_begin(DMR_TIMING_OWN, 1, DMR_ACCESS_IMPOLITE) && m->tx_queue(&header) && !m->tx_queue(&csbk));
		feed = true;
		for (unsigned i = 0; i < 590; ++i) {
			pass(100);
			dmr_emergency_tick(hal_millis(), &ch);
		}
		assert(hd2_tx_live() && dmr_emergency_hot_mic());	// past the 30 s of data
		for (unsigned i = 0; i < 20; ++i) {
			pass(100);
			dmr_emergency_tick(hal_millis(), &ch);
		}
		assert(!dmr_emergency_hot_mic());
		pass(1100);		// the core didn't end it: as after PTT
		assert(!hd2_tx_live() && !in_air() && !strcmp(result(), "PTT up"));
		call_end();
		dmr_ready();
		assert(!call_key(446000000));	// the emergency goes on, its microphone is closed
	}
	dmr_emergency_cancel();
	dmr_emergency_tick(hal_millis(), &ch);
#endif
	on_call = feed = false;
	m->stop();
	write_takes = 0;
	r->set_mode(RADIO_MODE_FM);
	assert(r->rx(146520000, RADIO_BW_25K, &none));
	expect_rest(fm);
}
#endif

static void test_carrier(bool codec)
{
	const hal_radio_t *r = board.radio;
	const subtone_t none = {TONE_NONE, 0};
	static uint16_t fm[2][128];
	radio_status_t st;
	IO_DIPLEX2 |= IO_DIPLEX2_DAC_B;
	hd2_tx_init();
	assert(r->rx(146520000, RADIO_BW_25K, &none));
	memcpy(fm, rf, sizeof fm);
	r->audio(true);
	assert(fm_heard() && board.power_count == 4 && board.power_default == 1 && board.power_legacy_count == 1 && board.power_legacy[0] == 1 && board.caps & CAP_BEEP_NOT_IN_FM_TX);

	// The whole order, released after a second. 0.5 W is 10 % at even points of the table and 12 % at odd ones
	const struct {
		uint32_t hz;
		uint16_t percent100;
	} good[] = {{146520000, 1000}, {144000001, 1100}, {145000000, 1100}, {145000001, 1000}, {147999999, 1000}, {446000000, 1100}, {420000001, 1000},
		    {435000000, 1100}, {449999999, 1100}};
	for (unsigned i = 0; i < sizeof good / sizeof good[0]; ++i) {
		hd2_tx_diag_t t;
		ready();
		ptt(true);
		assert(key(good[i].hz) && in_air() && !amp_heard());
		hd2_tx_diag(&t);
		assert(t.percent100 == good[i].percent100 + POWER_STEP && t.drive == t.percent100 * 4095 / 10000);
		assert(DAC_DATA_B == t.drive && t.drive <= 2129 && t.control == 0x7046 && !strcmp(t.result, "on air"));
		// The chip, the pins, then 60 steps up and nothing down
		assert(!strncmp(trace, "TPX=", 4) && strlen(trace) == 3 + 60 && !strchr(trace, 'd'));
		assert(!key(good[i].hz) || !"a second key-up");
		assert(!in_air());	// asked for again while on air: it ends
		ready();
		ptt(true);
		assert(key(good[i].hz));
		r->status(&st);
		assert(st.noise == UINT8_MAX);
		r->audio(true);
		hd2_tx_diag(&t);
		assert(t.before_mv == 8000 && !t.fm_mv);
		adc_raw = 775;
		run(500);
		adc_raw = 825;
		run(500);
		assert(in_air() && !amp_heard() && DAC_DATA_B == t.drive);
		trace[0] = 0;
		ptt(false);
		if (i & 1) {
			r->tx_off();	// the core lets go first, or the board does
			sync_pins();
		} else {
			run(25);
		}
		assert(strlen(trace) >= 61 && !strchr(trace, 'u') && !strchr(trace, 'L'));
		assert(!strcmp(trace + strlen(trace) - 2, "xp") && strchr(trace, 'd'));
		hd2_tx_diag(&t);
		assert(!strcmp(t.result, "sent") && t.ms >= 1000 && t.ms <= 1030);
		assert(t.before_mv == 8000 && t.fm_mv == 7510);
		diag_has("mV pre 8000 FM 7510");
		expect_rest(fm);
		r->tx_off();
		run(25);
		assert(fm_heard());
		r->audio(false);
	}

	// Held: cut at 2 s, by the timer alone when the radio task is stuck, then tidied up
	for (unsigned stuck = 0; stuck < 2; ++stuck) {
		ready();
		ptt(true);
		assert(key(146520000));
		if (stuck) {
			for (unsigned i = 0; i < 5; ++i) {
				now_us += LIMIT_MS * 1000 / 6;
				hal_delay_us(0);
			}
			now_us += LIMIT_MS * 1000 / 6 - 10000;
			hal_delay_us(1000);
			assert(in_air());
			hal_delay_us(9000);
			assert(trace[strlen(trace) - 1] == 'L');
			assert(!in_air() && DAC_DATA_B == 0 && rf[0][0x30] == 0x7046);
			safe();
		}
		run(stuck ? 25 : LIMIT_MS + 100);
		assert(now_us - pins_at < LIMIT_MS * 1000 + 130000 && !strcmp(result(), CUT));
		expect_rest(fm);
		hd2_tx_diag_t t;
		hd2_tx_diag(&t);
		assert(t.ms >= LIMIT_MS - 10 && t.ms <= LIMIT_MS + 4);	// this model looks at the timer only in delays
		assert(core_released);	// the screen stops showing transmit
		core_released = 0;
		// Nothing more while PTT stays down, or within 3 s of the end
		assert(!key(146520000) && !strcmp(result(), "no fresh PTT"));
		run(1000);
		assert(!key(146520000) && !strcmp(result(), "no fresh PTT") && !in_air());
		ptt(false);
		run(150);
		refused(146520000, "wait");
		r->tx_off();
		expect_rest(fm);
	}
	ready();
	ptt(true);
	assert(key(146520000));
	run(100);
	ptt(false);
	run(120);
	refused(146520000, "wait");
	run(120);
	refused(146520000, "wait");
	run(400);
	ptt(true);
	assert(key(146520000));
	r->tx_off();

	// PTT itself: never without it, nor with one stuck since before, nor after a bounce
	ready();
	assert(!key(146520000) && !strcmp(result(), "no fresh PTT"));
	ptt(true);
	assert(!key(146520000));	// the attempt before used the release up
	run(20);
	ptt(false);
	run(60);
	ptt(true);
	run(20);
	assert(!key(146520000) && !strcmp(result(), "no fresh PTT") && !in_air());

	// Frequencies, battery and table
	const uint32_t bad[] = {0, 136000000, 143999999, 144000000, 148000000, 148000001, 162475000, 174000000, 222000000,
				400000000, 419999999, 420000000, 450000000, 450000001, 462562500, 480000000, 0xffffffff};
	for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
		ready();
		refused(bad[i], "band");
	}
	ready();
	adc_raw = 721;	// 6.99 V
	refused(146520000, "battery");
	ready();
	adc_raw = 0;
	refused(146520000, "battery");
	adc_raw = 825;
	const struct {
		const char *tag;
		uint8_t base, point, value;
	} tables[] = {{"TPWX", 10, 0, 10}, {"\xff\xff\xff\xff", 10, 0, 10}, {"TPWR", 3, 0, 5}, {"TPWR", 19, 0, 19},
		      {"TPWR", 10, 17, 21}, {"TPWR", 10, 14, 4}, {"TPWR", 10, 1, 0}, {"TPWR", 10, 2, 255}};
	for (unsigned i = 0; i < sizeof tables / sizeof tables[0]; ++i) {
		put_power(tables[i].tag, tables[i].base);
		chip[0x44 + 4 * tables[i].point + 3] = tables[i].value;
		hd2_cal_load();
		ready();
		refused(146520000, "no level");
	}
	put_power("TPWR", 18);		// 18 to 20 %: the highest a table may ask for
	hd2_cal_load();
	ready();
	ptt(true);
	assert(key(420000001) && DAC_DATA_B == (1800 + POWER_STEP) * 4095u / 10000u);
	r->tx_off();
	ready();
	ptt(true);
	assert(key(449999999) && DAC_DATA_B == (1900 + POWER_STEP) * 4095u / 10000u);
	r->tx_off();
	put_power("TPWR", 10);
	hd2_cal_load();

	// Synthetic TPWR slopes fall from 142 to 148 MHz and rise from 440 to 450 MHz.
	// Check truncation in both directions and the actual simulated DAC write.
	static const char *const labels[] = {"0.5W", "Low", "Mid", "High"};
	static const struct {
		uint32_t hz;
		uint16_t percent[HD2_LEVELS];
	} bench[] = {
		{146550000, {1000, 2100, 3000, 4500}},
		{446050000, {1100, 2100, 3100, 4600}}
	};
	key_level = HD2_HALF_WATT;
	for (unsigned j = 0; j < sizeof bench / sizeof bench[0]; ++j) {
		for (unsigned i = 0; i < HD2_LEVELS; ++i) {
			uint32_t hz = bench[j].hz;
			unsigned expected = bench[j].percent[i] + POWER_STEP;
			assert(key_level == i && !strcmp(board_power_name(key_level, hz), labels[i]));
			hd2_tx_diag_t t;
			ready();
			ptt(true);
			assert(key(hz));
			hd2_tx_diag(&t);
			assert(!t.held && t.level == i && t.percent100 == expected);
			assert(t.drive == expected * 4095u / 10000u && DAC_DATA_B == t.drive);
			r->tx_off();
			expect_rest(fm);
			key_level = board_quick_power_next(key_level);
		}
		assert(key_level == HD2_HALF_WATT);
	}

	// An adjacent level or an incomplete table keeps the original drive.
	for (unsigned i = 0; i < 2; ++i) {
		if (!i)
			hd2_cal.power[1][HD2_LOW] = hd2_cal.power[2][HD2_LOW] = 11;
		else
			hd2_cal.levels_ok &= ~(1u << HD2_HIGH);
		ready();
		ptt(true);
		assert(key(146520000) && DAC_DATA_B == 409);
		r->tx_off();
		expect_rest(fm);
		hd2_cal_load();
	}

	// Cover the supported bands away from the trial channels, including TPWR knots.
	static const uint32_t sweep[] = {144000001, 145500000, 147999999, 420000001, 425000000,
					 430000000, 435000000, 440000000, 445000000, 449999999};
	for (unsigned j = 0; j < sizeof sweep / sizeof sweep[0]; ++j) {
		uint32_t hz = sweep[j];
		for (unsigned n = 0; n < HD2_LEVELS; ++n) {
			unsigned want = hd2_cal_power(hz, n) + POWER_STEP;
			ready();
			key_level = n;
			ptt(true);
			assert(key(hz) && DAC_DATA_B == want * 4095u / 10000u);
			r->tx_off();
			expect_rest(fm);
			ready();
			ptt(true);
			assert(!hd2_tx_start_dmr(hz, n, 0, false));
			hd2_tx_diag_t d;
			hd2_tx_diag(&d);
			assert(!strcmp(d.result, "no DMR ID") && d.percent100 == want);
			assert(d.drive == want * 4095u / 10000u);
		}
	}
	key_level = HD2_HALF_WATT;

#if CONFIG_POWER_TRIM
	test_trim(fm);
#endif

#ifdef HD2_FM_BENCH
	// Synthetic profiles only. Exercise the PTT path on both frequencies.
	for (unsigned j = 0; j < 2; ++j) {
		hd2_fm_profile_t *row = &hd2_trials[j];
		uint32_t hz = bench[j].hz;
		memcpy(row->base, bench[j].percent, sizeof row->base);
		for (unsigned n = 0; n < HD2_HIGH; ++n)
			row->add[n] = 20 * (1 + j + n);
		assert(hd2_cal_fm_bench(hz, HD2_HIGH) == row->base[HD2_HIGH]);
		row->add[HD2_HIGH] = 100;
		for (unsigned n = 0; n < HD2_LEVELS; ++n) {
			unsigned want = row->base[n] + row->add[n];
			ready();
			key_level = n;
			ptt(true);
			assert(key(hz));
			hd2_tx_diag_t t;
			hd2_tx_diag(&t);
			assert(t.percent100 == want && DAC_DATA_B == want * 4095u / 10000u);
			r->tx_off();
			expect_rest(fm);
			assert(hd2_cal_power(hz, n) == row->base[n]);
			assert(hd2_cal_fm_bench(hz + 1, n) == hd2_cal_power(hz + 1, n));
		}
		ready();
		key_level = HD2_HIGH;
		adc_raw = 733;
		ptt(true);
		assert(key(hz));
		assert(DAC_DATA_B == row->base[HD2_LOW] * 4095u / 10000u);
		r->tx_off();
		expect_rest(fm);
		adc_raw = 825;
		// Missing ID stops before RF, after computing the DMR drive.
		ready();
		ptt(true);
		assert(!hd2_tx_start_dmr(hz, HD2_LOW, 0, false));
		hd2_tx_diag_t d;
		hd2_tx_diag(&d);
		assert(!strcmp(d.result, "no DMR ID") && d.percent100 == row->base[HD2_LOW]);
		ready();
		ptt(true);
		assert(!hd2_tx_start_dmr(hz, HD2_HIGH, 0, false));
		hd2_tx_diag(&d);
		assert(d.percent100 == row->base[HD2_HIGH]);
		row->add[HD2_HIGH] = 101;
		assert(hd2_cal_fm_bench(hz, HD2_HIGH) == row->base[HD2_HIGH]);
		assert(hd2_cal_fm_bench(hz, HD2_LOW) == row->base[HD2_LOW]);
		row->add[HD2_HIGH] = 100;
		unsigned point = j ? 16 : 1;
		hd2_cal.power[point][HD2_HIGH] = hd2_cal.power[point + 1][HD2_HIGH] = HD2_POWER_TOP;
		row->base[HD2_HIGH] = HD2_POWER_TOP * 100;
		assert(hd2_cal_fm_bench(hz, HD2_HIGH) == HD2_POWER_TOP * 100);
		assert(hd2_cal_fm_bench(hz, HD2_LOW) == row->base[HD2_LOW]);
		hd2_cal_load();
		row->base[HD2_HIGH] = bench[j].percent[HD2_HIGH];
		row->base[HD2_HIGH]--;
		assert(hd2_cal_fm_bench(hz, 0) == row->base[0]);
		row->base[HD2_HIGH]++;
		row->add[1] = 101;
		assert(hd2_cal_fm_bench(hz, 0) == row->base[0]);
		row->add[1] = 100;
		assert(hd2_cal_fm_bench(hz, 1) == 2200);
		hd2_cal.levels_ok &= ~1u;
		assert(!hd2_cal_fm_bench(hz, 0));
		assert(hd2_cal_fm_bench(hz, 1) == row->base[1]);
		hd2_cal_load();
	}
	memset(hd2_trials, 0, sizeof hd2_trials);
#endif
	// Four levels, and the two higher ones held down to Low on a low battery
	for (unsigned i = 0; i < 8; ++i) {
		static const uint16_t percent[] = {1000, 2100, 3000, 4500};
		hd2_tx_diag_t t;
		ready();
		key_level = i & 3;
		adc_raw = i < 4 ? 825 : 733;	// 7.1 V
		ptt(true);
		assert(key(146520000));
		hd2_tx_diag(&t);
		unsigned as = i > 5 ? 1 : i & 3;
		assert(t.level == as && t.held == (i > 5) && t.percent100 == percent[as] + (i < 4 ? POWER_STEP : 0) && DAC_DATA_B == t.drive);
		r->tx_off();
		expect_rest(fm);
	}
	adc_raw = 825;
	// A level outside its limits, or not above the one below it, is refused. The others go on
	const struct {
		uint8_t point, column, value, ok;
	} rows[] = {{1, 0, 23, 13}, {2, 0, 7, 13}, {14, 0, 10, 13}, {15, 1, 41, 11}, {16, 1, 14, 11}, {17, 2, 53, 7}, {2, 2, 29, 7},
		    {17, 2, 52, 15}, {8, 2, 255, 15}, {1, 1, 21, 11}, {2, 3, 4, 14}};
	for (unsigned i = 0; i < sizeof rows / sizeof rows[0]; ++i) {
		put_power("TPWR", 10);
		chip[0x44 + 4 * rows[i].point + rows[i].column] = rows[i].value;
		hd2_cal_load();
		assert(hd2_cal.levels_ok == rows[i].ok);
		for (unsigned n = 0; n < 6; ++n)
			assert(!hd2_cal_power(446000000, n) == !(rows[i].ok >> n & 1));
	}
	key_level = 3;
	put_power("TPWR", 10);
	for (unsigned i = 1; i < 24; ++i)
		chip[0x44 + 4 * i + 2] = 52;
	hd2_cal_load();
	ready();
	ptt(true);
	assert(key(446000000) && DAC_DATA_B == 2129);
	r->tx_off();
	key_level = 0;
	put_power("TPWR", 10);
	hd2_cal_load();

	// The Mic gain setting: a count a step around the table's value
	for (int db = -16; db <= 16; db += 8) {
		r->mic_gain(db);
		key_mic = db / 2;
		ready();
		ptt(true);
		assert(key(146520000));
		r->tx_off();
		expect_rest(fm);
	}
	r->mic_gain(0);
	key_mic = 0;

	// The chip's own driver: anything but stock's word read back refuses, before its transmit bit and the pins
	const uint16_t drivers[] = {0x7c20, 0x4c20, 0x4381, 0x4300, 0xffff, 1};
	for (unsigned i = 0; i < sizeof drivers / sizeof drivers[0]; ++i) {
		hd2_tx_diag_t t;
		ready();
		driver_reads = drivers[i];
		ptt(true);
		assert(!key(146520000) && !strcmp(result(), "driver") && !trace[0]);
		driver_reads = 0;
		hd2_tx_diag(&t);
		assert(t.driver == drivers[i] && !t.keyed);
		expect_rest(fm);
	}
	// Right after everything that leaves another word in it: DMR, a start-up of the chip after a fault, a write behind the
	// driver's back. tx_word checks the chip at each key-up
	for (unsigned i = 0; i < 3; ++i) {
		ready();
		if (i == 0) {
			r->set_mode(RADIO_MODE_DMR);
			assert(r->rx(446000000, RADIO_BW_12K5, &none) && rf[0][0x0a] != 0x4380);
			r->set_mode(RADIO_MODE_FM);
			assert(r->rx(146520000, RADIO_BW_25K, &none));
		} else if (i == 1) {
			rf_deaf = true;
			r->status(&st);
			rf_deaf = false;
			sync_pins();
			assert(hd2_rf_start() && rf[0][0x0a] == 0x7c20);
			ptt(true);
			assert(!key(146520000) && !strcmp(result(), "RF chip failed") && !trace[0]);	// not tuned yet
			ready();
			assert(r->rx(146520000, RADIO_BW_25K, &none));
		} else {
			rf[0][0x0a] = 0x7c20;
			rf[0][0x44] = 0x06cc;
		}
		ptt(true);
		assert(key(146520000) && rf[0][0x0a] == 0x4380);
		r->tx_off();
		expect_rest(fm);
	}

	// Every RF chip write that fails, and the chip going silent on air
	ready();
	rf_writes = 0;
	ptt(true);
	assert(key(146520000));
	unsigned all = rf_writes;
	r->tx_off();
	assert(all > 10);
	for (unsigned n = 1; n <= all; ++n) {
		ready();
		rf_writes = 0;
		rf_nack = n;
		ptt(true);
		bool ok = key(n & 1 ? 446000000 : 146520000);
		rf_nack = 0;
		if (ok) {	// fewer writes than the first time
			r->tx_off();
			sync_pins();
			continue;
		}
		assert(!in_air() && !strchr(trace, 'P') && !strcmp(result(), "RF chip failed") && !hd2_rf_ok());
		safe();
		assert(IO_DIPLEX2 & IO_DIPLEX2_DAC_B && !limit_due);
		now_us += 5000000;
		r->status(&st);
		assert(hd2_rf_ok() && st.noise == noise_now);
	}
	for (unsigned early = 0; early < 2; ++early) {
		ready();
		ptt(true);
		if (!early)
			assert(key(146520000));
		rf_deaf = true;
		if (early)
			assert(!key(146520000));	// the check after the ramp
		run(260);	// the look at the chip
		sync_pins();
		assert(!in_air() && !strcmp(result(), early ? "RF chip failed" : "RF chip lost"));
		safe();
		rf_deaf = false;
		now_us += 5000000;
		r->status(&st);
		assert(hd2_rf_ok());
	}
	ready();
	ptt(true);
	assert(key(146520000));
	rf[0][0x30] = 0x7006;	// the chip lost its state
	run(260);	// the look at the chip
	assert(!in_air() && !strcmp(result(), "RF chip lost"));

	// The timer at any point of the key-up and the key-down: off at once, and nothing comes up again
	for (unsigned n = 1; n <= 60; ++n) {
		ready();
		ptt(true);
		delays = 0;
		act_at = n;
		act = cut_now;
		assert(!key(146520000) && !strcmp(result(), "cut in key-up"));
		assert(trace[strlen(trace) - 1] == 'L');
		act = NULL;
		expect_rest(fm);

		ready();
		ptt(true);
		assert(key(146520000));
		delays = 0;
		act = cut_now;
		r->tx_off();
		act = NULL;
		assert(trace[strlen(trace) - 1] == 'L' && !strcmp(result(), CUT));
		expect_rest(fm);
	}

	// Only FM: not on a DMR channel, nor when the mode or the channel changes under it
	ready();
	r->set_mode(RADIO_MODE_DMR);
	assert(r->rx(446000000, RADIO_BW_12K5, &none));
	refused(446000000, "no DMR ID");
	r->set_mode(RADIO_MODE_FM);
	assert(r->rx(146520000, RADIO_BW_25K, &none));
	ready();
	ptt(true);
	assert(key(146520000));
	assert(r->rx(146520000, RADIO_BW_25K, &none));
	expect_rest(fm);
	ready();
	ptt(true);
	assert(key(146520000));
	r->set_mode(RADIO_MODE_DMR);
	sync_pins();
	assert(!in_air());
	safe();
	r->set_mode(RADIO_MODE_FM);
	assert(r->rx(146520000, RADIO_BW_25K, &none));
	expect_rest(fm);
	char line[40];
	for (unsigned i = 0; i < 4; ++i)
		assert(board.diag_line(36 + i, line, sizeof line) && line[0]);
	assert(board.diag_line(40, line, sizeof line) && board.diag_line(41, line, sizeof line));
	diag_has("tx Hz 146520000 keyed");
	diag_has(POWER_STEP ? "0.5W 11.00% dac450 ok15" : "0.5W 10.00% dac409 ok15");
	diag_has(" 30=7046 0A=4380");

	test_voice_tx();
	test_dmr_tx();
#if HD2_APRS_TX
	test_by_itself();
	test_packet();
#if HD2_FM_TONES
	test_tones();
	test_turn_off();
#if CONFIG_BATTERY_SAVE
	test_sleep();
#endif
#if CONFIG_BCAST_FM
	test_bcast();
#endif
#if CONFIG_FREQ_SEARCH
	test_search();
#endif
#if CONFIG_MDC
	test_burst();
#endif
#endif
#endif
#if HD2_AUTO_REPLY
#if CONFIG_BT_AUDIO
	bt_calls(true);		// with the headset's microphone set, watched in spy_queue
#endif
	test_calls();
#if CONFIG_BT_AUDIO
	bt_calls(false);
#endif
#endif
#if CONFIG_BT_AUDIO
	test_bt(codec);
	test_bt_mic();
#else
	(void)codec;
#endif
	// Switched off in the middle of the ramp: never again
	ready();
	ptt(true);
	delays = 0;
	act_at = 30;
	act = power_off_now;
	assert(!key(146520000) && !in_air());
	act = NULL;
	ready();
	refused(146520000, "busy");
	safe();
}
#endif

#ifdef HD2_GPS_TEST
static void feed_gps(const char *s)
{
	gps_input = s;
	while (*gps_input)
		gps_irq();
	hd2_gps_watch();
}

// Before modem setup only the GPS page can be queried.
static void gps_has(const char *text)
{
	char line[40];
	for (unsigned i = 36; board.diag_line(i, line, sizeof line); ++i)
		if (strstr(line, text))
			return;
	fprintf(stderr, "GPS page missing %s\n", text);
	assert(0);
}

static void test_gps(void)
{
	assert(gps_irq && gps_enabled && gps_rx_irq && !level[HD2_GPS_POWER]);
	assert(!(IO_DIPLEX0 & (1u << 11)) && (IO_DIPLEX0 & (1u << 12)));
	assert(REG32(UART2_BASE) == 0x22 && REG32(UART2_BASE + 4) == 2);
	assert(REG32(UART2_BASE + 8) == 0x67 && REG32(UART2_BASE + 12) == 3);
	feed_gps("!");
	now_us += 3000000;
	hd2_gps_watch();
	assert(level[HD2_GPS_POWER]);
	gps_has("off ms 3000 bytes 0");
	gps_has("off errors 1");
	now_us += 6000000;
	feed_gps("$GPRMC,bad*FF\r\n");
	gps_has("first pending");
	feed_gps("$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6A\r\n");
	gps_has("first ms 6000");
	now_us += 100000;
	feed_gps("$GNGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*59\r\n");
	gps_has("GPRMC GNGGA");
	gps_has("RMC 1 GGA 1");
	gps_has("fix yes sats 8");
	gps_has("ok 2 bad 1 lost 0");
	now_us += 3000000;
	gps_has("fix no");
	gps_has("first ms 6000");
}
#endif

#if CONFIG_GPS
#include "position/position.h"
static unsigned fixes;
void position_nmea(const char *s, size_t n, bool gps, uint32_t now)
{
	assert(gps && n > 6 && !memcmp(s, "$GPRMC", 6) && now == hal_millis());
	++fixes;
}
void hrc_uart_setup(uint32_t base, uint32_t baud)
{
	assert(base == UART2_BASE && baud == 9600 && !level[HD2_GPS_POWER]);
}
void vTaskDelete(TaskHandle_t task)
{
	assert(!task && task_now == &tasks[3]);
	longjmp(task_now->end, 1);
}
static void gps_poll(void)
{
	task_once(3);
	task_now = NULL;
}
static void test_shared_gps(bool absent)
{
	assert(board.gps && board.gps->running() && !board.gps->present());
	assert(gps_irq && gps_enabled && gps_rx_irq && level[HD2_GPS_POWER]);
	assert((IO_DIPLEX0 & (3u << 11)) == (1u << 12));
	now_us += 4800000;
	gps_poll();
	assert(board.gps->running());
	if (absent) {
		now_us += 200000;
		gps_poll();
		assert(hrc_gps_first_ms() == UINT32_MAX && !board_has_gps());
		assert(!board.gps->running() && !board.gps->present() && !level[HD2_GPS_POWER]);
		return;
	}
	gps_input = "$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6A\r\n";
	while (*gps_input)
		gps_irq();
	gps_poll();
	assert(hrc_gps_first_ms() == 4840 && board_has_gps() && board_gps_running());
	assert(fixes == 1 && board.gps->present() && board.gps->baud() == 9600);
	board_gps_enable(false);
	gps_poll();
	assert(board_has_gps() && !board_gps_running());
	assert(!level[HD2_GPS_POWER] && !gps_enabled && !gps_rx_irq);
	board_gps_enable(true);
	gps_poll();
	assert(board_has_gps() && board_gps_running());
	assert(level[HD2_GPS_POWER] && gps_enabled && gps_rx_irq);
}
#endif

static void test_off(void)
{
	board.radio->audio(true);
	assert(amp_heard());
	board.power->latch(false);
#if CONFIG_GPS
	assert(!level[HD2_GPS_POWER] && !gps_enabled && !gps_rx_irq && !board.gps->running());
#endif
#ifdef HD2_GPS_TEST
	hd2_gps_watch();
	assert(!level[HD2_GPS_POWER] && !gps_enabled && !gps_rx_irq);
#endif
	sync_pins();
	safe();
	assert(!level[HD2_POWER_HOLD] && !amp_heard() && !level[HD2_RX_EN]);
	board.power->latch(true);
	assert(level[HD2_POWER_HOLD]);
}

#ifdef __x86_64__
// A slot in the format of platform/hrc7000/codec_slot.h with the sizes and addresses of spec 7.13. Nothing of a real codec
// but the two signature words every build starts with: its "decoder" fills the block with one value, its encoder traps.
enum { CODE_LEN = 0x1294c, TAB_LEN = 0x2cdc, STOCK_RUN = 0x1c344 };
static uint8_t *const slot_at = (uint8_t *)0x030d6000;
static void make_slot(const char *how)
{
	static const uint8_t back[] = {0xc3}, trap[] = {0x0f, 0x0b},
		one[] = {0x66, 0xc7, 0x07, 0x01, 0x00, 0xc3},	// 1 to the first of RDI
	       
		fill[] = {0x89, 0xf1, 0x66, 0xb8, 0x00, 0x10, 0xf3, 0x66, 0xab, 0xc3}; // ESI times 0x1000 to RDI
	codec_slot_t h = {
		.magic = CODEC_SLOT_MAGIC, .version = CODEC_SLOT_V2, .code_off = sizeof h, .code_len = CODE_LEN,
		.code_ram = STOCK_RUN, .tab_off = sizeof h + CODE_LEN, .tab_len = TAB_LEN, .tab_ram = 0x180010b4,
		.decode = 0x20, .encode = 0x40, .enc_init = HD2_TRANSMIT ? 0x10 : 0x40, .enc_set = HD2_TRANSMIT ? 0x10 : 0x40, .dec_init = 0x10, .dec_set = 0x10,
		.fec_init = 0x10, .stock_tag = 321, .rel_off = sizeof h + CODE_LEN + TAB_LEN, .rel_count = 3
	};
	const uint32_t sig[] = {0x152514d8, 0x74c776cd};
	uint8_t *code = slot_at + h.code_off;
	for (unsigned i = 0; i < CODE_LEN + TAB_LEN; ++i)
		code[i] = i * 5;
	memcpy(code, sig, sizeof sig);
	memcpy(code + 0x10, back, sizeof back);
	memcpy(code + 0x20, fill, sizeof fill);
	memcpy(code + 0x40, trap, sizeof trap);
	if (HD2_TRANSMIT)
		memcpy(code + 0x40, one, sizeof one);
	for (uint32_t i = 0; i < 3; ++i) {
		uint32_t at = 0x100 + 4 * i, to = STOCK_RUN + 0x2000 * i;
		memcpy(code + at, &to, 4);
		memcpy(slot_at + h.rel_off + 4 * i, &at, 4);
	}
	assert(h.rel_off + 12 == 0x156b4);
	h.crc = codec_slot_crc32(code, CODE_LEN + TAB_LEN + 12, 0);
	if (!strcmp(how, "crc"))
		code[0x5000] ^= 1;
	if (!strcmp(how, "tables"))
		h.tab_ram = 0x10b4c;	// where stock has them: our own memory
	if (!strcmp(how, "long"))
		h.code_len += 4;
	if (!strcmp(how, "version"))
		h.version = 1;
	memcpy(slot_at, &h, sizeof h);
}

static void check_codec_place(void)
{
	const uint32_t *run = (const uint32_t *)0x456b4;
	assert(board.vocoder->present());
	for (uint32_t i = 0; i < 3; ++i)
		assert(run[(0x100 + 4 * i) / 4] == 0x456b4 + 0x2000 * i);
	assert(!memcmp((void *)0x180010b4, slot_at + sizeof(codec_slot_t) + CODE_LEN, TAB_LEN));
}
#endif

int main(int argc, char **argv)
{
	bool codec = false;
	const uint32_t pages[] = {
		UART2_BASE, SYS_BASE, LCDC_BASE, GPIOA_BASE, GPIOB_BASE, GPIOC_BASE, PWM_BASE, ADC_BASE, DAC_BASE, TIMER_BASE,
		HRC7000_BUF_BASE, PIC_BASE
	};
	for (unsigned i = 0; i < sizeof pages / sizeof pages[0]; ++i)
		assert(mmap((void *)(uintptr_t)pages[i], 4096, PROT_READ | PROT_WRITE,
			    MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == (void *)(uintptr_t)pages[i]);
	chip = mmap(NULL, CHIP_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	assert(chip != MAP_FAILED);
	const struct {
		uint32_t at, size;
	} places[] = {{0x030d6000, 0x16000}, {0x45000, 0x13000}, {0x18000000, 0x5000}};
	for (unsigned i = 0; i < 3; ++i)
		assert(mmap((void *)(uintptr_t)places[i].at, places[i].size, PROT_READ | PROT_WRITE | (i == 1 ? PROT_EXEC : 0),
			    MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == (void *)(uintptr_t)places[i].at);
	memset((void *)(uintptr_t)places[0].at, 0xff, places[0].size);	// an erased slot
#ifdef __x86_64__
	if (argc > 1) {
		make_slot(argv[1]);
		codec = !strcmp(argv[1], "good");
		assert(board.vocoder->present() == codec);
		if (codec)
			check_codec_place();
	}
#endif
	start_up();
#ifdef HD2_GPS_TEST
	test_gps();
#elif CONFIG_GPS
	test_shared_gps(argc == 1);
#endif
	test_storage();
	if (argc == 1)
		test_high();
	test_input();
	test_display();
	test_power();
	test_cal();
	test_radio();
#if CONFIG_BT_AUDIO
	test_bt_boot();
#endif
	test_codec_start();
	test_dmr(codec);
	test_air();
	test_receive_hooks();
	test_carrier(codec);
	test_off();
#if CONFIG_BT_AUDIO
	test_bt_off();
#endif
#if CONFIG_DSTAR && HD2_AIR_TX
	puts("D-STAR modem RX, continuous TX, selected power and 180 s guard");
#endif
	printf("Full image board files, codec slot %s: ", argc > 1 ? argv[1] : "empty");
	printf("storage limits, keys, screen, power, receive, beeps, DMR, P25, NXDN and YSF receive, %s\n",
	       HD2_AIR_TX ? "P25, YSF, NXDN, FM, DMR and APRS transmit" : HD2_APRS_TX ? "FM, DMR and APRS transmit with all their limits" : HD2_TRANSMIT ? "FM and DMR transmit with all their limits" : "transmit refused");
	return 0;
}
