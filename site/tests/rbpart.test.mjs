// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// Repeaters from RepeaterBook (static/js/editor/rbpart.js): places, the service's answers, and repeaters into channels
import { test } from "node:test";
import assert from "node:assert/strict";

import { addRepeaters, rbModes, rbDetailUrl, parseCoords, rbGeocode, rbSearch, RbError, hasRbZone, rbHeld, RB_CREDIT } from "../static/js/editor/rbpart.js";
import { decode, encode, empty, validate } from "../static/js/codeplug/model.js";
import { LIMITS } from "../static/js/codeplug/records.js";

const rep = (o = {}) => ({ stateId: "08", id: "123", call: "W0TST", freq: "146.94000", input: "146.34000", pl: "107.2", tsq: "", city: "Colorado Springs",
	state: "Colorado", fm: true, dmr: false, p25: false, nxdn: false, ...o });
const VHF_UHF = [[136000000, 174000000], [400000000, 480000000]];

test("the credit and a repeater's own RepeaterBook page", () => {
	assert.equal(RB_CREDIT, "Data courtesy of RepeaterBook.com");
	assert.equal(rbDetailUrl(rep()), "https://www.repeaterbook.com/repeaters/details.php?state_id=08&ID=123");
	assert.equal(rbDetailUrl(rep({ id: "1 OR 1" })), "https://www.repeaterbook.com/");
	assert.deepEqual(rbModes(rep({ fm: false })), ["fm"]);
	assert.deepEqual(rbModes(rep({ dmr: true, p25: true })), ["fm", "dmr", "p25"]);
});

test("where: coordinates as typed, a ZIP code, a city and state", async () => {
	assert.deepEqual(parseCoords("38.83, -104.82"), { lat: 38.83, lng: -104.82 });
	assert.equal(parseCoords("80903"), null);
	const asked = [];
	const fetch = async (u) => {
		asked.push(String(u));
		if (String(u).includes("zippopotam")) return Response.json({ places: [{ latitude: "38.83", longitude: "-104.82", "place name": "Colorado Springs", "state abbreviation": "CO" }] });
		return Response.json({ results: [{ name: "Springfield", latitude: 39.8, longitude: -89.6, admin1: "Illinois", admin1_id: 1 },
			{ name: "Springfield", latitude: 37.2, longitude: -93.3, admin1: "Missouri", admin1_id: 2 }] });
	};
	assert.equal((await rbGeocode("80903", fetch)).where, "Colorado Springs, CO 80903");
	assert.equal((await rbGeocode("Springfield, MO", fetch)).lat, 37.2);
	assert.equal((await rbGeocode("38.8,-104.8", fetch)).lng, -104.8);
	assert.equal(asked.length, 2);
	await assert.rejects(rbGeocode("Springfield, WY", fetch), (e) => e instanceof RbError && e.code === "place_unknown");
});

test("the service's refusals as codes, the wait it gave; results only in memory", async () => {
	const fetch = async (u, init) => {
		const q = JSON.parse(init.body);
		assert.equal(init.cache, "no-store");
		if (q.lat === 1) return Response.json({ code: "busy", retryS: 300, detail: "RepeaterBook is busy" }, { status: 503 });
		return Response.json({ count: 1, results: [rep()], credit: RB_CREDIT });
	};
	await assert.rejects(rbSearch("https://w.example/v1/", { lat: 1 }, fetch), (e) => e.code === "busy" && e.params.retryS === 300);
	assert.equal((await rbSearch("https://w.example/v1/", { lat: 2 }, fetch)).count, 1);
	await assert.rejects(rbSearch(null, {}, fetch), (e) => e.code === "service");
	assert.equal(rbHeld(), null);
	assert.equal(typeof globalThis.localStorage, "undefined");
});

test("ticked repeaters into channels and a new zone; their tones, color codes, NACs and RANs", () => {
	const m = empty();
	const r = addRepeaters(m, [rep(), rep({ id: "2", call: "K0DMR", freq: "447.1", input: "442.1", fm: false, dmr: true, cc: "3" }),
		rep({ id: "3", call: "N0P25", freq: "449.3", input: "444.3", fm: true, p25: true, nac: "293", pl: "D023" }),
		rep({ id: "4", call: "W0NX", freq: "448.5", input: "443.5", fm: false, nxdn: true, ran: "7" }),
		rep({ id: "5", call: "W6BIG", freq: "902.5", input: "927.5" })], { features: "FM,DMR,P25,NXDN", bands: VHF_UHF });
	assert.deepEqual(r.counts, { channels: 5, zones: 1 });
	assert.equal(m.zones[0].name, "RepeaterBook");
	assert.ok(hasRbZone(m));
	const [fm, dmr, p25fm, p25, nx] = m.channels;
	assert.deepEqual([fm.name, fm.rxHz, fm.txHz, fm.txTone, fm.rxTone, fm.mode], ["W0TST 146.94", 146940000, 146340000, "107.2", "", "fm"]);
	assert.deepEqual([dmr.name, dmr.mode, dmr.colorCode, dmr.timeslot], ["K0DMR 447.1 D", "dmr", 3, 1]);
	assert.equal(p25fm.txTone, "D023N");
	assert.deepEqual([p25.kind, p25.params.rxNac, p25.params.txNac, p25.name], [2, 0x293, 0x293, "N0P25 449.3 P"]);
	assert.deepEqual([nx.kind, nx.params.rxRan, nx.params.txRan], [4, 7, 7]);
	const codes = Object.fromEntries(r.notes.map((x) => [x.code, x.n]));
	assert.deepEqual(codes, { dmr_talkgroup: 1, out_of_band: 1 });
	// the codeplug writes and reads back with them
	const back = decode(encode(m));
	assert.equal(back.channels.length, 5);
	assert.equal(back.zones[0].name, "RepeaterBook");
	assert.ok(hasRbZone(back));
	assert.deepEqual(validate(m, { bands: VHF_UHF, features: "FM,DMR,P25,NXDN" }).filter((p) => p.level === "error").map((p) => `${p.table} ${p.field} ${p.code}`), []);
});

test("the radio's modes and room decide; nothing changes when nothing fits; zones of 80 and a second RepeaterBook zone", () => {
	const m = empty();
	const r = addRepeaters(m, [rep({ fm: false, p25: true, nac: "" })], { features: "FM,DMR", bands: VHF_UHF });
	assert.equal(r.counts.channels, 0);
	assert.deepEqual(r.notes, [{ code: "no_p25", n: 1 }]);
	assert.equal(m.channels.length, 0);
	const many = Array.from({ length: 100 }, (_, i) => rep({ id: String(i), call: `W${i}`, freq: (145 + i * 0.01).toFixed(3), input: "" }));
	const r2 = addRepeaters(m, many, { features: null, bands: null });
	assert.deepEqual(r2.counts, { channels: 100, zones: 2 });
	assert.equal(m.zones[0].channels.length, LIMITS.zoneChannels);
	addRepeaters(m, [rep({ call: "W0TST" })]);
	assert.deepEqual(m.zones.map((z) => z.name), ["RepeaterBook", "RepeaterBook 2", "RepeaterBook 3"]);
	// the same repeater twice: a second name
	addRepeaters(m, [rep({ call: "W0TST" })]);
	const names = m.channels.map((c) => c.name);
	assert.equal(new Set(names).size, names.length);
	assert.ok(names.every((n) => n.length <= LIMITS.name));
	assert.ok(m.channels.every((c, i, a) => a.findIndex((x) => x.number === c.number) === i));
});
