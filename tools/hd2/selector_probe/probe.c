// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
// RAM-only passive sampling of GPIO input levels. No flash or serial command interface.
#include "platform.h"
#include "modem/hrc7000/hrc7000.h"

__attribute__((used, section(".probe_id")))
static const char id[] = "HD2 selector samples v1\r\n";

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

typedef struct { uint32_t t, a, b, c; } change_t;
static change_t queue[512];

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
	uint32_t a = 0, b = 0, c = 0, prev = 0, last = 0;
	unsigned count = 0;
	for (;;) {
		uint32_t now = hrc_cycles();
		if (now-prev < HRC_APB_HZ / 5000u)
			continue;
		prev = now;
		uint32_t x = REG32(GPIOA_BASE+GPIO_EXT), y = REG32(GPIOB_BASE+GPIO_EXT), z = REG32(GPIOC_BASE+GPIO_EXT);
		if (x!=a || y!=b || z!=c || now-last >= HRC_APB_HZ) {
			a=x; b=y; c=z; last=now;
			queue[count++] = (change_t){now,a,b,c};
		}
		if (count && (count==512 || now-last > HRC_APB_HZ/18u)) {
			for (unsigned i=0; i<count; i++) {
				byte('P');
				number(queue[i].t); number(queue[i].a); number(queue[i].b); number(queue[i].c);
				byte('\r'); byte('\n');
			}
			count=0;
		}
	}
}
