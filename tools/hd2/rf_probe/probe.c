// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
// RAM-only receiver diagnostics, muted, PA off. No flash or serial command interface.
#include "platform.h"
#include "modem/hrc7000/hrc7000.h"

__attribute__((used, section(".probe_id")))
static const char id[] = "HD2 RX 462637500 v2\r\n";

static void byte(uint8_t c)
{
	while (!hrc_uart_poll_tx(UART0_BASE, c)) {}
}

static void number(uint32_t n)
{
	byte(' ');
	for (int shift = 28; shift >= 0; shift -= 4)
		byte("0123456789abcdef"[(n >> shift) & 15u]);
}


#include "receiver.h"
#include "bus/i2c_gpio/i2c_gpio.h"

void *memset(void *ptr, int value, size_t n)
{
	uint8_t *out = ptr;
	while (n--) *out++ = (uint8_t)value;
	return ptr;
}
static void us(uint32_t delay)
{
	uint32_t start = hrc_cycles();
	while (hrc_cycles() - start < delay * (HRC_APB_HZ / 1000000u)) {}
}
static void ms(uint32_t delay)
{
	while (delay--) us(1000);
}
static void report(char tag, uint32_t a, uint32_t v)
{
	byte(tag); number(a); number(v); byte(13); byte(10);
}
static unsigned seq;
static unsigned page;
static struct {char tag; unsigned index, value;} events[192];
static void trace(char op, unsigned reg, unsigned v, bool ok)
{
	if (seq < 192) {
		events[seq].tag = ok ? op : (op=='R' ? 'r' : 'w');
		events[seq].index = (seq<<16)|(page<<8)|reg;
		events[seq].value = v;
		seq++;
	}
}
#define SCL 7u
#define SDA 8u
#define RF_ADDR 0x71u
#define ANALOG_PATH 49u	// PTB17
#define AMP_MUTE 36u	// PTB4, high mutes the speaker
#define ROUTE_OFF 42u	// PTB10, low connects the selected source
#define BAT_ADC 2u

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

static i2c_gpio_t i2c = {
	.scl = scl, .sda = sda, .sda_in = data_high, .delay_us = us, .half_us = 5,
};

static bool read_reg(void *ctx, uint8_t reg, uint16_t *value)
{
	(void)ctx;
	uint8_t b[2];
	if (!i2c_gpio_write_read(&i2c, RF_ADDR, &reg, 1, b, sizeof(b))) {
		trace('R',reg,0,false);
		return false;
	}
	*value = (uint16_t)((b[0] << 8) | b[1]);
	trace('R',reg,*value,true);
	return true;
}

static bool write_reg(void *ctx, uint8_t reg, uint16_t value)
{
	(void)ctx;
	uint8_t b[] = { reg, (uint8_t)(value >> 8), (uint8_t)value };
	bool ok = hd2_receive_word(reg, value) && i2c_gpio_write(&i2c, RF_ADDR, b, sizeof(b));
	trace('W',reg,value,ok);
	if (ok && reg==0x7f) page=value;
	return ok;
}

static const at1846s_bus_t bus = { .read = read_reg, .write = write_reg, .delay_ms = ms };
static hd2_receiver_t receiver;
int main(void)
{
	DAC_DATA_B = 0;
	DAC_PD_CTRL |= DAC_B_OFF;
	hrc_clock_init();
	REG32(HRC7000_REG_BASE + C7_FM_PTT) = 0;
	REG32(HRC7000_REG_BASE + C7_LAYER2_TXRX_CTRL) = 0;
	hrc_barrier();
	hrc_host_uart_init();
	TMR_LOAD(TIMER_CLOCK) = UINT32_MAX;
	TMR_CTRL(TIMER_CLOCK) = TMR_CTRL_INT_MASK | TMR_CTRL_EN;
	for (unsigned i = 0; i < sizeof(id)-1; i++)
		byte(id[i]);

	hrc_pin_in(SCL);
	hrc_pin_in(SDA);
	IO_DIPLEX0 |= (1u << SCL) | (1u << SDA);
	hrc_pin_out(AMP_MUTE, true);
	hrc_pin_out(ROUTE_OFF, true);
	hrc_pin_out(ANALOG_PATH, false);
	ms(100);
	if (!hd2_receiver_start(&receiver,&bus)) {
		report('E', receiver.id, receiver.step);
		for (;;) ms(100);
	}
	at1846s_t *chip=&receiver.chip;
	const uint32_t targets[]={145500000u,462637500u,462662500u,462637500u};
	for (unsigned i=0;i<4;i++) {
		uint32_t hz=targets[i];
		report('F',hz,at1846s_freq_word(hz));
		if (!at1846s_set_state(chip,AT1846S_STATE_IDLE) ||
		    !at1846s_set_mode(chip,AT1846S_MODE_FM) ||
		    !at1846s_set_freq(chip,hz,hz) ||
		    !at1846s_set_rx_tone(chip,AT1846S_TONE_NONE,0)) {
			report('E',i,1);
			for (;;) ms(100);
		}
		for (unsigned j=0;j<3;j++) {
			if (j==1 && !at1846s_set_state(chip,AT1846S_STATE_RX)) {
				report('E',i,2);
				for (;;) ms(100);
			}
			ms(j==2 ? 200 : 3);
			const uint8_t regs[]={0x29,0x2a,0x30,0x0d,0x1b,0x1c};
			for (unsigned k=0;k<sizeof(regs);k++) {
				uint16_t v=0;
				bool ok=at1846s_read(chip,0,regs[k],&v);
				report(ok?'V':'X',j*256+regs[k],v);
			}
		}
	}
	for (;;) {
		uint16_t status=0, flags=0, pll=0, ctrl=0;
		if (at1846s_read(chip,0,0x1b,&status) && at1846s_read(chip,0,0x1c,&flags) &&
		    at1846s_read(chip,0,0x0d,&pll) && at1846s_read(chip,0,0x30,&ctrl) &&
		    (ctrl&0x60)==0x20)
			report('S',((uint32_t)pll<<16)|status,((uint32_t)ctrl<<16)|flags);
		else report('E',ctrl,flags);
		ms(80);
	}
}
void *memcpy(void *dst, const void *src, size_t n)
{
	uint8_t *out=dst;
	const uint8_t *in=src;
	while (n--) *out++=*in++;
	return dst;
}
