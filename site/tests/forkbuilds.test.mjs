// SPDX-License-Identifier: MIT
// The MM ComTech feature picker (static/firmware/fork-builds.json, forkbuilds.js): the fork's own radios offer their
// image's switches, the prebuilt image for the full pick and the fork's build service for any other. Run with
// site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";
import { openPage, fixture } from "./flasherpage.mjs";
import { forkApi, forkBoard, selectionInputs, forkPlan } from "../static/js/flasher/forkbuilds.js";

const RADIOS = fixture("radios.json").radios;
const FEATURES = fixture("features.json").features;
const VARIANTS = fixture("variants.json").variants;
const R = RADIOS.find((r) => r.flash.build_options?.length && r.flash.backend !== "none" && !r.variants?.length);
const O = R.flash.build_options[0];
const GIT = "f".repeat(40);
const API = "https://builds.example/v1/";

// the image's own switches: the site's, and one main doesn't have
const XTRA = { name: "MMCT_XTRA", title: "MM ComTech Extra", group: "MM ComTech extras", help: "only in the fork's image", needs: { all: [], any: [] },
	warning: "Warning: this keys the transmitter by itself." };
const FORK = (api) => ({
	format: "mmcomtech-fork-builds/1", api,
	firmwares: [{ repo: "KE0TSE/RadioFoundry", git: GIT, features: [...FEATURES, XTRA],
		variants: [VARIANTS.find((v) => v.id === "full"), { id: "lite", title: "Lite", summary: "Without the extra.", off: [{ name: "MMCT_XTRA", why: "room" }] }] }],
	boards: { [R.id]: { firmware: 0, required: R.required, unsupported: R.unsupported, not_written: R.not_written, unconfirmed: R.unconfirmed || [],
		default_off: {}, config: { full: [...R.config.full, "MMCT_XTRA"], lite: [...R.config.full] } } },
});
const BUNDLED = { format: "rfoundry-bundled/1", images: O.values.map((v) => ({ name: "MM ComTech", board: R.id, options: { [O.name]: v.id },
	version: `ke0tse-${v.id}`, git: GIT, image: `x-${v.id}.bin`, manifest: `x-${v.id}.json`, size: 4, sha256: "0" })) };

function service(api, built) {
	return (url, init) => {
		if (/static\/firmware\/bundled\.json$/.test(url)) return BUNDLED;
		if (/static\/firmware\/fork-builds\.json$/.test(url)) return FORK(api);
		if (url === `${API}builds` && init.method === "POST") return built;
		return undefined;
	};
}

test("fork data: a board the fork builds gets its image's switches and variants", () => {
	const data = { fork: FORK(API), features: FEATURES, variants: VARIANTS, groups: ["x"] };
	assert.equal(forkApi(data.fork), API);
	assert.equal(forkApi({ api: "http://insecure.example/" }), null);
	assert.equal(forkApi({ api: "" }), null);
	assert.ok(forkBoard(data.fork, R.id));
	assert.equal(forkBoard(data.fork, "nope"), null);
	const inp = selectionInputs(R, data);
	assert.ok(inp.features.some((f) => f.name === "MMCT_XTRA"));
	assert.equal(inp.features.find((f) => f.name === "MMCT_XTRA").warning, XTRA.warning);
	assert.deepEqual(inp.variants.map((v) => v.id), ["full", "lite"]);
	assert.ok(inp.radio.config.full.includes("MMCT_XTRA"));
	assert.equal(inp.radio.name, R.name);
	// another radio keeps the site's data
	const other = RADIOS.find((r) => r.id !== R.id);
	assert.equal(selectionInputs(other, data).features, FEATURES);
});

test("fork plan: the prebuilt image for the full pick, the service for any other", () => {
	const b = BUNDLED.images[0];
	assert.equal(forkPlan({ api: API, bundled: b, full: ["A", "B"], on: new Set(["B", "A"]) }).use, "bundled");
	assert.deepEqual(forkPlan({ api: API, bundled: b, full: ["A", "B"], on: new Set(["A"]) }), { use: "build", api: API, ref: GIT });
	assert.equal(forkPlan({ api: API, bundled: null, full: ["A"], on: new Set(["A"]) }).use, "build");
	assert.equal(forkPlan({ api: null, bundled: b, full: ["A"], on: new Set() }).use, "bundled");
});

test("with the service: the picker shows the image's features, and a custom pick goes to the fork's service", async () => {
	const p = await openPage("", { service: service(API, { id: "abc-1", status: "failed", error: "too big: FLASH overflowed by 2048 bytes" }) });
	await p.press("Install");
	await p.press(R.name);
	await p.press(O.values.at(-1).title);
	// the image's own group and variant (the groups are folded: their names show)
	assert.match(p.text(), /MM ComTech extras/);
	assert.match(p.text(), /Lite/);
	// the switch's warning shows beside it
	const group = p.root.all().find((e) => e.tagName === "DETAILS" && e.textContent.includes("MM ComTech extras"));
	assert.ok(group, "the fork's group");
	const warn = group.all().find((e) => e.attrs?.role === "note");
	assert.ok(warn && /keys the transmitter by itself/.test(warn.textContent), group.textContent.slice(0, 300));
	await p.press("Lite");
	await p.press("Build");
	await p.until(/2 KB/);
	const post = p.calls.find((c) => c.startsWith(`fetch POST ${API}builds`));
	assert.ok(post, p.calls.join("\n"));
	const body = JSON.parse(post.slice(post.indexOf("{")));
	assert.equal(body.board, R.id);
	assert.equal(body.ref, GIT);
	assert.deepEqual(body.options, { [O.name]: O.values.at(-1).id });
	assert.ok(!body.features.includes("MMCT_XTRA"));
	// upstream's build service is never asked
	assert.deepEqual(p.calls.filter((c) => /api\.radiofoundry\.org\S*builds/.test(c)), []);
});

test("with the service: the full pick installs the prebuilt image, nothing built", async () => {
	const p = await openPage("", { service: service(API, undefined) });
	await p.press("Install");
	await p.press(R.name);
	await p.press(O.values.at(-1).title);
	await p.press("Build");
	await p.until(/x-|MM ComTech|image/);
	assert.ok(p.calls.some((c) => c.includes(`static/firmware/x-${O.values.at(-1).id}.bin`)), p.calls.join("\n"));
	assert.deepEqual(p.calls.filter((c) => /POST \S+\/builds/.test(c)), []);
});

test("without the service's address the page offers the prebuilt image alone, as before", async () => {
	const p = await openPage("", { service: service("", undefined) });
	await p.press("Install");
	await p.press(R.name);
	await p.press(O.values.at(-1).title);
	assert.match(p.text(), /comes with MM ComTech/);
	assert.doesNotMatch(p.text(), /MM ComTech extras/);
});
