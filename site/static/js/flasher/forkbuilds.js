// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// The MM ComTech feature picker on the fork's own radios (static/firmware/fork-builds.json, tools/fork_build/board_data.py).
// The site is built from main, but those radios' images come from other branches and repositories, whose switches
// differ from main's. This file carries each image's own switches, variants and per-board limits, and the address of
// the fork's build service (tools/fork_build/worker). With an address, the build step offers every feature as on
// radiofoundry.org: the prebuilt image when the pick is the full build, a custom build from the same commit otherwise.
// Without one (or without the file) the page installs the prebuilt image, as before.

const BOARD_FIELDS = ["required", "config", "unsupported", "not_written", "unconfirmed", "default_off"];

export async function loadForkBuilds(root, fetchImpl = globalThis.fetch) {
	try {
		const r = await fetchImpl(`${root}static/firmware/fork-builds.json`);
		if (!r.ok) return null;
		const j = await r.json();
		return j && j.format === "mmcomtech-fork-builds/1" ? j : null;
	} catch {
		return null;
	}
}

// The build service's address (ends in /), or null: the picker is off
export function forkApi(fork) {
	const api = fork?.api;
	if (!api || !/^https:\/\//.test(api)) return null;
	return api.endsWith("/") ? api : api + "/";
}

// The fork's record for a board, or null when the fork doesn't build it
export function forkBoard(fork, boardId) {
	const b = fork?.boards?.[boardId];
	if (!b) return null;
	const fw = fork.firmwares?.[b.firmware];
	return fw ? { board: b, firmware: fw } : null;
}

// What a Selection for this radio is made from: the radio with the image's own switches and limits, the image's
// features and variants. tr(feature or variant, field, value): the page's translation, where it has one
export function selectionInputs(radio, data, tr = (_k, v) => v) {
	const fb = forkBoard(data.fork, radio.id);
	if (!fb) return { radio, features: data.features, variants: data.variants, groups: data.groups };
	const rec = { ...radio };
	for (const k of BOARD_FIELDS) if (fb.board[k] !== undefined) rec[k] = fb.board[k];
	const features = fb.firmware.features.map((f) => ({ ...f, title: tr(`feature.${f.name}.title`, f.title), help: tr(`feature.${f.name}.help`, f.help),
		...(f.warning ? { warning: tr(`feature.${f.name}.warning`, f.warning) } : {}) }));
	const variants = fb.firmware.variants.filter((v) => rec.config?.[v.id])
		.map((v) => ({ ...v, title: tr(`variant.${v.id}.title`, v.title), summary: tr(`variant.${v.id}.summary`, v.summary) }));
	return { radio: rec, features, variants, groups: null };
}

// The picker's plan for a pick: the prebuilt image (null when the pick isn't it), or a build from the service at the
// prebuilt image's commit. full: the switches of the full build; on: the pick; bundled: the site's image for the radio
export function forkPlan({ api, bundled, full, on }) {
	const same = full.length === on.size && full.every((n) => on.has(n));
	if (bundled && same) return { use: "bundled" };
	if (!api) return { use: bundled ? "bundled" : "none" };
	return { use: "build", api, ref: bundled?.git || null };
}
