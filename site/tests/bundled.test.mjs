// SPDX-License-Identifier: MIT
// The fork's own images (static/firmware/bundled.json, tools/bundle_firmware.py): the build step offers the image for
// the radio and its build options, and asks the build service for nothing. Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";
import { openPage, fixture } from "./flasherpage.mjs";

const RADIOS = fixture("radios.json").radios;
const R = RADIOS.find((r) => r.flash.build_options?.length && r.flash.backend !== "none" && !r.variants?.length);
const O = R.flash.build_options[0];
const BUNDLED = { format: "rfoundry-bundled/1", images: O.values.map((v) => ({ name: "Fork Firmware", board: R.id, options: { [O.name]: v.id },
	version: `fork-${v.id}`, git: "0", image: `x-${v.id}.bin`, manifest: `x-${v.id}.json`, size: 4, sha256: "0" })) };
const service = (url) => (/static\/firmware\/bundled\.json$/.test(url) ? BUNDLED : undefined);

test("bundled images: the build step asks for the build option, then offers the matching image without a build", async () => {
	const p = await openPage("", { service });
	await p.press("Install");
	await p.press(R.name);
	assert.match(p.text(), new RegExp(O.title));
	assert.doesNotMatch(p.text(), /comes with Fork Firmware/);
	const v = O.values.at(-1);
	await p.press(v.title);
	assert.match(p.text(), new RegExp(`comes with Fork Firmware fork-${v.id} for the`));
	assert.deepEqual(p.calls.filter((c) => /POST \S+\/builds/.test(c)), []);
});

test("bundled images for another radio leave this radio's build step as it was", async () => {
	const other = RADIOS.find((r) => r.id !== R.id && !r.flash.build_options?.length && !r.variants?.length && r.flash.backend !== "none");
	const p = await openPage("", { service });
	await p.press("Install");
	await p.press(other.name);
	assert.doesNotMatch(p.text(), /comes with Fork Firmware/);
	assert.match(p.text(), /Build Firmware|Full/);
});

test("DMR AES is opt-in and a mislabeled download cannot advance the installer", async () => {
	const base = BUNDLED.images[0];
	const images = [{ ...base, aes: true, version: "protected", image: "aes.bin", manifest: "aes.json" },
		{ ...base, aes: false, version: "standard" }];
	const p = await openPage("", { service: (url) => {
		if (service(url)) return { ...BUNDLED, images };
		if (url.endsWith("/aes.json")) return { features: "DMR,DMR_PRIVACY", image: { sha256: base.sha256 } };
		if (url.endsWith("/aes.bin")) return { size: 4 };
	} });
	await p.press("Install");
	await p.press(R.name);
	await p.press(O.values[0].title);
	assert.match(p.text(), /Fork Firmware standard/);
	await p.press("Include AES-256");
	assert.match(p.text(), /Fork Firmware protected/);
	assert.match(p.text(), /only where authorized/);
	await p.press("Next");
	assert.match(p.text(), /on this site is damaged/);
	await p.press("Standard (no AES)");
	assert.match(p.text(), /Fork Firmware standard/);
	assert.doesNotMatch(p.text(), /on this site is damaged/);
	assert.deepEqual(p.calls.filter((c) => /POST .*builds/.test(c)), []);
});
