// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// The tactical themes' colors read (docs/spec/ui.md 8.1): the contrast (WCAG) of every text color on every color it is
// drawn on, after RGB565 rounding
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "config.h"
#include "ui/gfx.h"
#include "ui/ui_screens.h"
#pragma GCC diagnostic ignored "-Wunused-function"
#include "ui/field_themes.inc"

static int fails;

static double lum(color_t c)
{
	double v[3] = { (c >> 11) / 31.0, ((c >> 5) & 63) / 63.0, (c & 31) / 31.0 };
	for (int i = 0; i < 3; i++)
		v[i] = v[i] <= 0.03928 ? v[i] / 12.92 : pow((v[i] + 0.055) / 1.055, 2.4);
	return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2];
}

static void reads(int theme, const char *what, color_t fg, color_t bg, double least)
{
	double a = lum(fg), b = lum(bg), r = a > b ? (a + 0.05) / (b + 0.05) : (b + 0.05) / (a + 0.05);
	if (r < least) {
		printf("FAIL theme %d %s: %.2f, needs %.1f\n", theme, what, r, least);
		fails++;
	}
}

int main(void)
{
	for (int i = 1; i < UI_FIELD_COUNT; i++) {
		const ui_field_t *t = &field_themes[i - 1];
		const color_t on[] = { t->bg, t->panel, t->bar, t->camo ? t->panel1 : t->panel, t->camo ? t->panel2 : t->panel };
		for (unsigned k = 0; k < sizeof on / sizeof on[0]; k++) {
			reads(i, "ink", t->ink, on[k], 7.0);
			reads(i, "soft", t->soft, on[k], k == 2 ? 3.5 : 4.5);
			if (i == UI_FIELD_BLACKOUT_LIME)
				continue;	// The following colors are fills only on this theme.
			reads(i, "accent", t->accent, on[k], 4.5);
			reads(i, "rx", t->rx, on[k], 4.5);
			reads(i, "tx", t->tx, on[k], 4.5);
			reads(i, "warn", t->warn, on[k], 3.5);
		}
		if (i == UI_FIELD_BLACKOUT_LIME) {
			const color_t fill[] = { t->bg, t->accent, t->rx, t->tx, t->warn, t->camo1, t->camo2 };
			for (unsigned k = 0; k < sizeof fill / sizeof fill[0]; k++)
				reads(i, "lime lettering", t->ink, fill[k], 4.5);
			continue;
		}
		reads(i, "text on accent", t->bg, t->accent, 4.5);
		reads(i, "text on rx", t->bg, t->rx, 4.5);
		reads(i, "text on tx", t->bg, t->tx, 4.5);
		reads(i, "text on warn", t->bg, t->warn, 3.5);
	}
	printf("%s\n", fails ? "fieldThemeTest FAILED" : "fieldThemeTest passed");
	return fails != 0;
}
