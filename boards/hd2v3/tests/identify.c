// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// Offline only. Each argument group is a GPIO B sample in hexadecimal.
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include "hd2v3.h"

static bool word(const char *s, uint32_t *value)
{
	char *end;
	errno = 0;
	if (!*s || *s == '-' || *s == '+' || *s <= ' ')
		return false;
	unsigned long v = strtoul(s, &end, 16);
	if (*end || errno || v > UINT32_MAX)
		return false;
	*value = (uint32_t)v;
	return true;
}

int main(int argc, char **argv)
{
	hd2_sample_t s[3] = {0};
	if (argc != 10) {
		fprintf(stderr, "Expected MUX1 DDR_B EXT_B in hex for idle, held and released.\n");
		return 2;
	}
	for (unsigned i = 0; i < 3; i++) {
		char **p = argv + 1 + 3 * i;
		if (!word(p[0], &s[i].mux[1]) || !word(p[1], &s[i].direction_b) ||
		    !word(p[2], &s[i].levels_b)) {
			fprintf(stderr, "Invalid 32-bit hex sample %u\n", i + 1);
			return 2;
		}
	}
	int pin = hd2_identify(s, s + 1, s + 2);
	if (pin < 0) {
		puts("Ambiguous sample. No key assigned.");
		return 1;
	}
	printf("Candidate PTB%d, held %s. No key assigned.\n", pin,
	       (s[1].levels_b & (1u << pin)) ? "high" : "low");
	return 0;
}
