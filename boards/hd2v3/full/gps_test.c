// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// HD2 V3 section 7.17 bench measurement. No GPS commands or position publication.
#ifdef HD2_GPS_TEST
#include <string.h>
#include "hd2_full.h"
#include "hal_time.h"
#include "pins.h"
#include "platform.h"
#include "gps/gps_rx/gps_rx.h"
#include "position/nmea.h"
#define UART_FMT_RD(base, off) REG32((base) + (off))
#define UART_FMT_WR(base, off, v) (REG32((base) + (off)) = (v))
#include "uart_format.h"

#if HD2_TRANSMIT || !CONFIG_POSITION || !CONFIG_DIAG || !CONFIG_DMR
#error GPS diagnostic requires receive-only, position parser and DMR diagnostics
#endif

enum { OFF_MS = 3000, FIX_MS = 3000, IDS = 12 };
static gps_rx_t rx;
static volatile enum { CLOSED, FAILED, OFF, ON } mode;
static struct {
	uint32_t off_bytes, off_errors, off_ms, first_ms, last_fix, rmc, gga, sats;
	bool valid, fix, more;
	char id[IDS][6];
	unsigned count;
} stats;

static void received(uint8_t c, bool bad)
{
	if (bad)
		gps_rx_error(&rx);
	else
		gps_rx_byte(&rx, c);
}

static void interrupt_rx(void)
{
	hrc_uart_rx_isr(UART2_BASE, received);
}

void hd2_gps_init(void)
{
	IO_DIPLEX0 &= ~(1u << 11); // PTA11 RX only. Leave the inferred TX pad alone.
	if (!hrc_uart_format(UART2_BASE, 546)) {
		mode = FAILED;
		return;
	}
	gps_rx_init(&rx, hal_millis(), OFF_MS);
	hrc_irq_register(IRQ_UART2, interrupt_rx);
	mode = OFF;
	hrc_uart_rx_irq(UART2_BASE, true);
	hrc_irq_enable(IRQ_UART2, true);
}

void hd2_gps_stop(void)
{
	uint32_t s = hrc_irq_save();
	hrc_irq_enable(IRQ_UART2, false);
	hrc_uart_rx_irq(UART2_BASE, false);
	mode = CLOSED;
	hrc_pin_write(HD2_GPS_POWER, false);
	hrc_irq_restore(s);
}

static void sentence(const char *line, uint8_t len, uint32_t now)
{
	if (!stats.valid) {
		stats.first_ms = now - rx.start_ms;
		stats.valid = true;
	}
	if (len < 10 || line[6] != ',')
		return;
	for (unsigned i = 1; i <= 5; ++i)
		if (line[i] < 'A' || line[i] > 'Z')
			return;
	unsigned i = 0;
	while (i < stats.count && memcmp(stats.id[i], line + 1, 5))
		++i;
	if (i == IDS)
		stats.more = true;
	else if (i == stats.count) {
		memcpy(stats.id[i], line + 1, 5);
		++stats.count;
	}
	// Keep sentence discovery independent of fix eligibility.
	unsigned fields = 1;
	for (i = 0; i < len; ++i)
		fields += line[i] == ',';
	nmea_fix_t f;
	if (fields < 12 || !nmea_parse(line, len, &f))
		return;
	if (f.kind == NMEA_RMC) {
		++stats.rmc;
		stats.fix = f.fix;
		stats.last_fix = now;
	} else if (f.kind == NMEA_GGA) {
		++stats.gga;
		stats.sats = f.sats;
	}
}

void hd2_gps_watch(void)
{
	uint32_t now = hal_millis();
	if (mode == OFF && now - rx.start_ms >= OFF_MS) {
		uint32_t s = hrc_irq_save();
		if (mode == OFF) {
			stats.off_bytes = rx.bytes;
			stats.off_errors = rx.uart_errors;
			stats.off_ms = now - rx.start_ms;
			hrc_uart_rx_clear(UART2_BASE);
			gps_rx_init(&rx, now, UINT32_MAX);
			hrc_pin_write(HD2_GPS_POWER, true);
			mode = ON;
		}
		hrc_irq_restore(s);
	}
	if (mode == ON)
		gps_rx_poll(&rx, now, sentence);
}

bool hd2_gps_line(uint8_t i, sbuf_t *b)
{
	uint32_t now = hal_millis();
	switch (i) {
	case 0:
		sb_str(b, mode == ON ? "GPS UART2 ON" : mode == FAILED ? "GPS UART2 ERROR" : "GPS UART2 OFF");
		break;
	case 1:
		hd2_number(b, "off ms ", mode == OFF ? now - rx.start_ms : stats.off_ms);
		hd2_number(b, " bytes ", mode == OFF ? rx.bytes : stats.off_bytes);
		break;
	case 2:
		hd2_number(b, "off errors ", mode == OFF ? rx.uart_errors : stats.off_errors);
		break;
	case 3:
		hd2_number(b, "on bytes ", mode == ON ? rx.bytes : 0);
		hd2_number(b, " err ", mode == ON ? rx.uart_errors : 0);
		break;
	case 4:
		hd2_number(b, "ok ", rx.line.good);
		hd2_number(b, " bad ", rx.line.bad);
		hd2_number(b, " lost ", rx.dropped);
		break;
	case 5:
		if (stats.valid)
			hd2_number(b, "first ms ", stats.first_ms);
		else
			sb_str(b, "first pending");
		break;
	case 6:
		hd2_number(b, "RMC ", stats.rmc);
		hd2_number(b, " GGA ", stats.gga);
		break;
	case 7:
		sb_str(b, stats.fix && now - stats.last_fix < FIX_MS ? "fix yes" : "fix no");
		hd2_number(b, " sats ", stats.sats);
		break;
	default:
		if (i >= 11)
			return false;
		for (unsigned j = (i - 8) * 4; j < (unsigned)(i - 7) * 4 && j < stats.count; ++j) {
			sb_str(b, stats.id[j]);
			sb_chr(b, ' ');
		}
		if (i == 10 && stats.more)
			sb_chr(b, '+');
	}
	return true;
}
#endif
