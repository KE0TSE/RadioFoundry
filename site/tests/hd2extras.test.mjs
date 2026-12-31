// SPDX-License-Identifier: MIT
// Copyright (c) 2026 MM ComTech
// The HD2 V3's extra features (hd2extras.js): the remembered picks, and an image from the build service
import test from "node:test";
import assert from "node:assert/strict";

import { customImage, picksFrom } from "../static/js/flasher/hd2extras.js";

const REF = "a".repeat(40), IMAGE = new Uint8Array(100).fill(7);
function server(states, info) {
	const asked = [];
	const call = async (path, init) => {
		asked.push([path, init?.body && JSON.parse(init.body)]);
		if (path.endsWith("/image")) return { arrayBuffer: async () => IMAGE.buffer };
		if (path.endsWith("/manifest")) return { json: async () => info };
		return { json: async () => ({ id: "x-1", ...states.shift() }) };
	};
	return { call, asked };
}
const GOOD = { git: REF, size: 100, built_with: ["HD2_OPT_ARS"] };
const DONE = { status: "done", manifest: "builds/x-1/manifest", image: "builds/x-1/image" };
const run = (s, gone = () => false) => customImage(REF, ["HD2_OPT_ARS"], () => {}, gone, s.call, async () => {});

test("HD2 extras: remembered picks this version no longer has are dropped", () => {
	assert.deepEqual(picksFrom([{ name: "A" }], '["A","B"]'), ["A"]);
	assert.deepEqual(picksFrom([{ name: "A" }], "{broken"), []);
	assert.deepEqual(picksFrom([{ name: "A" }], null), []);
});

test("HD2 extras: asks for the site's commit, waits, returns the image", async () => {
	const s = server([{ status: "queued" }, { status: "running" }, DONE], GOOD), r = await run(s);
	assert.deepEqual(s.asked[0], ["builds", { board: "hd2v3", ref: REF, features: [], options: { HD2_OPT_ARS: "on" } }]);
	assert.equal(r.image.length, 100);
});

test("HD2 extras: too big, another build and leaving", async () => {
	await assert.rejects(run(server([{ status: "failed", error: "too big: FLASH overflowed by 4100 bytes" }])), /don't all fit/);
	await assert.rejects(run(server([DONE], { ...GOOD, built_with: [] })), /another build/);
	assert.equal(await run(server([{ status: "queued" }]), () => true), null);
});
