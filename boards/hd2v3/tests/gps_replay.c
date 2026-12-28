// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// Offline NMEA capture check. Print only counters so reports contain no locations.
#include <stdio.h>
#include "gps/gps_rx/gps_rx.h"
#include "position/nmea.h"

static unsigned fixes, no_fix, other;

static void sentence(const char *s, uint8_t len, uint32_t ms)
{
	(void)ms;
	nmea_fix_t pos;
	if (!nmea_parse(s, len, &pos))
		other++;
	else if (pos.fix)
		fixes++;
	else
		no_fix++;
}

int main(void)
{
	gps_rx_t rx;
	uint32_t good, bad, bytes;
	gps_rx_init(&rx, 0, UINT32_MAX);
	int c;
	while ((c = getchar()) != EOF) {
		gps_rx_byte(&rx, (uint8_t)c);
		if (c == '\n' || rx.bytes % 64u == 0)
			gps_rx_poll(&rx, 0, sentence);
	}
	if (ferror(stdin))
		return 2;
	gps_rx_poll(&rx, 0, sentence);
	if (rx.line.in) {
		// Accept a complete final sentence with no newline. Preserve the input byte count.
		if (nmea_line_feed(&rx.line, '\n'))
			sentence(rx.line.buf, rx.line.len, 0);
	}
	gps_rx_counts(&rx, &good, &bad, &bytes);
	printf("bytes=%u valid=%u bad=%u fix_sentences=%u no_fix=%u other=%u\n",
	       (unsigned)bytes, (unsigned)good, (unsigned)bad, fixes, no_fix, other);
	return good ? 0 : 1;
}
