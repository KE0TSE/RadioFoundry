// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// From radioworks (W2WFP, its docs/spec/w2wfp.md 42), for the DM-32UV and DM-36 images this site installs: the radio clock's time zone, the hours from UTC (key 0x802B) and the daylight saving
// rule in the Home extras' bits 4-5 (key 0x802C), from this computer's

export const DST_US = 16;
export const DST_EU = 32;
export const DST_MASK = DST_US | DST_EU;

// The computer's zone: { offset: hours from UTC in standard time, dst: 0, DST_US or DST_EU }. A zone that shifts in
// summer gets the US rule in the Americas, Europe's elsewhere it shifts; offsets that aren't whole hours round
export function computerZone(year = new Date().getFullYear(), tz = Intl.DateTimeFormat().resolvedOptions().timeZone ?? "") {
	const jan = -new Date(year, 0, 1).getTimezoneOffset() / 60;
	const jul = -new Date(year, 6, 1).getTimezoneOffset() / 60;
	const offset = Math.max(-12, Math.min(14, Math.round(Math.min(jan, jul))));
	if (jan === jul) return { offset, dst: 0 };
	return { offset, dst: /^America\//.test(tz) || /^(US|Canada)\//.test(tz) ? DST_US : DST_EU };
}
