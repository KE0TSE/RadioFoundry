// SPDX-License-Identifier: MIT
// Copyright (c) 2026 MM ComTech
// The street map behind the APRS map: building, reading back, and writing it to a (simulated) radio without touching the
// codeplug or the ID database below it
import test from "node:test";
import assert from "node:assert/strict";
import * as M from "../static/js/codeplug/aprsmap.js";
import { CpsSerial } from "../static/js/codeplug/transport.js";
import { FakeCpsRadio } from "../static/js/codeplug/fakecps.js";
import { CodeplugImage } from "../static/js/codeplug/image.js";
import * as iddb from "../static/js/codeplug/iddb.js";

const lat = 38.83, lon = -104.82;
const pt = (e, n) => [lat + n / 110574, lon + e / (111320 * Math.cos((lat * Math.PI) / 180))];
function town(km = 6) {
	const L = [];
	for (let k = -20; k <= 20; k++) L.push({ cls: M.CLS.STREET, pts: [pt(k * 200, -4000), pt(k * 200, 4000)] }, { cls: M.CLS.STREET, pts: [pt(-4000, k * 200), pt(4000, k * 200)] });
	L.push({ cls: M.CLS.MOTORWAY, pts: [pt(-5800, 3000), pt(2000, 2900), pt(5800, 2500)] }, { cls: M.CLS.RAIL, pts: [pt(-5800, -5000), pt(5800, 5000)] });
	return M.build(L, { name: "Test Town", lat, lon, radiusKm: km }).bytes;
}
const RADIOS = [{ id: "sim", name: "Sim", codeplug: { base: 0, end: 0xE00000, names: ["DM-1701"] } }];
async function radio(opts = {}) {
	const fake = new FakeCpsRadio({ image: CodeplugImage.blank().bytes, features: "FM,DMR,STREET_MAP", ...opts });
	const tr = new CpsSerial(fake.stream());
	await tr.identify(RADIOS);
	return { fake, tr };
}

test("a map: whole, its levels, a changed byte", () => {
	const b = town(), h = M.readHeader(b);
	assert.ok(M.valid(b) && b.length < M.MAX_BYTES && h.name === "Test Town" && h.levels.length === 3);
	const seen = [0, 1, 2].map((k) => { const s = new Set(); M.forEachLine(b, k, (c) => s.add(c)); return s; });
	assert.ok(!seen[0].has(M.CLS.STREET) && !seen[1].has(M.CLS.STREET) && seen[2].has(M.CLS.STREET) && seen[0].has(M.CLS.MOTORWAY) && seen[1].has(M.CLS.RAIL));
	b[b.length - 1] ^= 1;
	assert.ok(!M.valid(b));
	assert.equal(M.readHeader(new Uint8Array(300)), null);
});

test("what is asked of OpenStreetMap", () => {
	const b = M.bbox(lat, lon, 20);
	assert.match(M.overpassQuery(b), /residential/);
	assert.doesNotMatch(M.overpassQuery(b, { streets: false }), /residential/);
	assert.doesNotMatch(M.overpassQuery(b), /service/);
});

test("written to the radio's last 2 MiB, read back, replaced, removed", async () => {
	const { fake, tr } = await radio();
	assert.ok(tr.streetMap && tr.mapBase === 0xC00000 && await tr.readMap() === null && !await tr.iddbOverMap());
	const before = fake.spi.slice(0, tr.mapBase), map = town();
	const r = await tr.writeMap(map);
	await tr.verify(null, r.plan);
	assert.deepEqual(fake.spi.slice(tr.mapBase, tr.mapBase + map.length), map);
	assert.deepEqual(fake.spi.slice(0, tr.mapBase), before);
	assert.equal((await tr.readMap()).name, "Test Town");
	const other = town(5), r2 = await tr.writeMap(other);
	await tr.verify(null, r2.plan);
	assert.ok(M.valid(fake.spi.slice(tr.mapBase, tr.mapBase + other.length)));
	await tr.verify(null, (await tr.writeMap(null)).plan);
	assert.equal(await tr.readMap(), null);
	assert.deepEqual(fake.spi.slice(0, tr.mapBase), before);
});

test("stopped part way: no map, not a damaged one", async () => {
	const { tr } = await radio();
	await tr.writeMap(town());
	const ctrl = new AbortController();
	await assert.rejects(tr.writeMap(town(5), { signal: ctrl.signal, progress: () => ctrl.abort() }), (e) => e.code === "stopped");
	assert.equal(await tr.readMap(), null);
});

test("no room, too big, and an ID database in the way", async () => {
	const small = [{ ...RADIOS[0], codeplug: { ...RADIOS[0].codeplug, end: 0x300000 } }];
	const s = new CpsSerial(new FakeCpsRadio({ end: 0x300000 }).stream());
	await s.identify(small);
	assert.ok(!s.streetMap && s.mapBase === null);
	await assert.rejects(s.writeMap(town()), (e) => e.code === "map_no_room");
	const { fake, tr } = await radio();
	await assert.rejects(tr.writeMap(new Uint8Array(M.MAX_BYTES + 1)), (e) => e.code === "map_too_big");
	const img = CodeplugImage.blank();
	iddb.write(img, Array.from({ length: 330000 }, (_, i) => ({ id: 1000001 + i, text: `K${i} A Longer Name Than Most Here` })), { format: "N", textLen: 48, end: 0xE00000 });
	assert.ok(iddb.extent(img.bytes) > tr.mapBase);
	fake.spi.set(img.bytes.subarray(0, 0xE00000), 0);
	assert.ok(await tr.iddbOverMap());
});
