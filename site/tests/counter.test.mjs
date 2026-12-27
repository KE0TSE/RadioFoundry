// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// The MM ComTech install counter (static/js/flasher/counter.js): what counts, what is sent, the strip
import test from "node:test";
import assert from "node:assert/strict";
import { flashKind, countFlash, fetchCounts, counterStrip, showCounter } from "../static/js/flasher/counter.js";

// enough of a document for the strip
class El {
	constructor(tag) { this.tagName = tag; this.children = []; this.attrs = {}; this.textContent = ""; this.hidden = true; }
	append(...c) { this.children.push(...c); }
	replaceChildren(...c) { this.children = c; }
	setAttribute(k, v) { this.attrs[k] = v; }
	get text() { return this.textContent + this.children.map((c) => c.text).join("|"); }
}
const doc = { createElement: (t) => new El(t) };

test("what counts", () => {
	assert.equal(flashKind("install", { task: "install" }), "install");
	assert.equal(flashKind("update", { task: "install" }), "update");	// a backend writes as "install" in the update task
	assert.equal(flashKind("backup", { task: "backup" }), null);
	assert.equal(flashKind("restore", { task: "restore" }), null);
});

test("a count sends the kind and the radio only", async () => {
	const sent = [];
	const f = async (url, init) => { sent.push([String(url), init]); return new Response(null, { status: 204 }); };
	await countFlash("https://b.example/v1/", "install", "DM32", f);
	assert.equal(sent[0][0], "https://b.example/v1/count");
	assert.deepEqual(JSON.parse(sent[0][1].body), { kind: "install", board: "dm32" });
	assert.equal(sent[0][1].keepalive, true);
	assert.equal(countFlash(null, "install", "dm32", f), null);		// no service: nothing
	assert.equal(countFlash("https://b.example/v1/", null, "dm32", f), null);
	assert.equal(sent.length, 1);
	// a service that is down never throws into the flash
	await countFlash("https://b.example/v1/", "update", "dm32", async () => { throw new Error("offline"); });
});

test("the strip", async () => {
	const c = { enabled: true, day: { install: 12, update: 3 }, total: { install: 1200, update: 40 }, boards: {} };
	const f = async (url) => (String(url).endsWith("fork-builds.json") ? Response.json({ format: "mmcomtech-fork-builds/1", api: "https://b.example/v1" })
		: String(url) === "https://b.example/v1/counts" ? Response.json(c) : new Response("", { status: 404 }));
	assert.deepEqual(await fetchCounts("https://b.example/v1/", f), c);
	assert.equal(await fetchCounts("https://b.example/v1/", async () => Response.json({ enabled: false })), null);
	assert.equal(await fetchCounts(null, f), null);
	const strip = counterStrip(c, (_k, v) => v, doc);
	assert.match(strip.text, /12\|Installs, 24 h/);
	assert.match(strip.text, /3\|Updates, 24 h/);
	assert.match(strip.text, /1,240\|Flashes in all/);
	const slot = new El("div");
	slot.ownerDocument = doc;
	assert.ok(await showCounter("/", slot, (k, v) => (k === "flash.counter.total" ? "En total" : v), f));
	assert.equal(slot.hidden, false);
	assert.match(slot.text, /En total/);
	// no service in fork-builds.json: the slot stays hidden
	const quiet = new El("div");
	quiet.ownerDocument = doc;
	assert.equal(await showCounter("/", quiet, undefined, async () => Response.json({ format: "mmcomtech-fork-builds/1" })), null);
	assert.equal(quiet.hidden, true);
});
