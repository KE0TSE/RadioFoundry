// SPDX-License-Identifier: MIT
// Copyright (c) 2026 MM ComTech
// The HD2 V3 in the flasher (hd2.js) against the simulated radio, with a made-up codec, and the Codeplug
// Editor finding the radio. Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { readFileSync } from "node:fs";
import { join } from "node:path";

import { APP, APP_END, SIZE, SLOT, STOCK_LEN, Hd2, allowed, checkBackup, restartRunning, slotFrom, target } from "../static/js/flasher/hd2.js";
import { FakeC7000 } from "../static/js/flasher/fakec7000.js";
import { randomBytes, rng } from "../static/js/flasher/fake.js";
import { FakeCpsRadio } from "../static/js/codeplug/fakecps.js";
import * as iddb from "../static/js/codeplug/iddb.js";
import { CodeplugImage } from "../static/js/codeplug/image.js";
import { decode, empty, encode, newChannel } from "../static/js/codeplug/model.js";
import { numberingFor } from "../static/js/codeplug/channelmodes.js";
import { CpsSerial } from "../static/js/codeplug/transport.js";

const DATA = process.env.RFOUNDRY_SITE_FIXTURES || "build/site-tests";
const json = (n) => JSON.parse(readFileSync(join(DATA, n), "utf8"));
const STUB = json("c7000-stub.json");
const sha = (b) => createHash("sha256").update(b).digest("hex");
const SEC = 4096;

// A radio's program memory with a made-up codec: 0x4000 bytes of code whose word at 0x100 is an address in the tables
const CODE = 0xCF72C, TAB = 0x93E1C, RUN = 0x10B4C;
const stock = new Uint8Array(SIZE).fill(255);
stock.set(randomBytes(rng(1), APP), 0);
stock.set(randomBytes(rng(2), STOCK_LEN), APP);
new DataView(stock.buffer).setUint32(CODE + 0x100, RUN + 8, true);
const part = (at, len, run) => ({ flash: "0x" + (0x03000000 + at).toString(16), len, run: "0x" + run.toString(16), sha256: sha(stock.subarray(at, at + len)) });
const codec = { code: part(CODE, 0x4000, 0x1C344), tables: part(TAB, 0x400, RUN), self_refs: [0x20], table_refs: [0x100],
	entries: { decode: 0, encode: 4, dec_init: 8, dec_set: 12, enc_init: 16, enc_set: 20, fec_init: 24 } };
const known = { [sha(stock.subarray(APP, APP + STOCK_LEN))]: "the original firmware" };
const build = (seed, size) => { const image = randomBytes(rng(seed), size); return { image, info: { sha256: sha(image), size, version: "t", codec } }; };
const V1 = build(3, 300000), V2 = build(4, 310000);
const CHIPS = { progmem: [0xC8, 0x40, 0x15], data: [0xEF, 0x40, 0x20], status: { 0x35: 2, 0x15: 0x60, 0xC8: 0 } };

// One visit to a radio that is turned on: do(dev) once it is in update mode and looked at. Returns what do returns
async function visit(progmem, act, { chips = CHIPS, before = () => {}, on = (r) => setTimeout(() => r.powerOn(), 50) } = {}) {
	const r = new FakeC7000({ progmem, speed: 5000, romWindow: 50, bootTime: 50, chips });
	before(r);
	const data = sha(r.q128);
	await on(r);
	try {
		const dev = new Hd2(r.stream, STUB, { known });
		await dev.load(await dev.wait(5000));
		await dev.survey(codec);
		return await act(dev, r);
	} finally {
		r.powerOff();
		assert.equal(sha(r.q128), data, "the storage chip is never written");
	}
}
// The install as the page does it: from a radio on its original firmware the whole memory is read first
const install = (p, v = V1, o = {}) => visit(p, async (dev, r) => {
	const had = dev.has;
	if (o.file) await dev.useBackup(o.file);
	else if (had === "stock") await dev.useBackup(await dev.readAll());
	const seen = new Map(), res = await dev.install(v.image, v.info, (a, s) => seen.set(a, s));
	return { ...res, had, cut: dev.cut, seen, r, dev };
}, o);
const restore = (p, file = stock) => visit(p, async (dev) => { await dev.useBackup(file); return dev.restore(); });
const outside = (p) => sha(p.subarray(0, APP)) + sha(p.subarray(APP_END));
const holds = async (p, v) => { const fw = await target(v.image, v.info, await slotFrom(stock, codec)); return fw.blocks.every((i) => sha(p.subarray(APP + i * SEC, APP + (i + 1) * SEC)) === sha(fw.subarray(i * SEC, (i + 1) * SEC))); };

test("HD2: backup, install, update and the original firmware back", async () => {
	const p = stock.slice();
	const data = await visit(p, (dev) => dev.readAll());
	assert.equal(sha(data), sha(stock));
	assert.equal(await checkBackup(data, known), "the original firmware");
	let o = await install(p);
	assert.equal(o.had, "stock");
	assert.ok(await holds(p, V1));
	assert.equal(outside(p), outside(stock));
	// the map on the page: every block of the image and the slot ends written, none else
	assert.equal(o.seen.size, Math.ceil(V1.image.length / SEC) + Math.ceil((128 + 0x4400) / SEC));
	assert.ok([...o.seen].every(([a, s]) => s === "written" && a >= APP && a < APP_END));
	o = await install(p, V2);
	assert.equal(o.had, "mm");
	assert.ok(await holds(p, V2));
	assert.equal(o.written, Math.ceil(V2.image.length / SEC), "the codec slot stays");
	// the same version again writes nothing; one changed block is written with the first block
	assert.equal((await install(p, V2)).written, 0);
	const near = { image: V2.image.slice() };
	near.image[50 * SEC] ^= 1;
	near.info = { ...V2.info, sha256: sha(near.image) };
	o = await install(p, near);
	assert.deepEqual([...o.seen].filter(([, s]) => s === "written").map(([a]) => a), [APP, APP + 50 * SEC]);
	assert.ok(await holds(p, near));
	await assert.rejects(visit(p, (dev) => dev.restore()), /backup file first/);
	await restore(p);
	assert.equal(sha(p), sha(stock));
});

test("HD2: a chip that keeps restarting is told apart, and is met once the radio is on", async () => {
	const p = stock.slice(), r = new FakeC7000({ progmem: p, speed: 5000, romWindow: 50, bootTime: 50, chips: CHIPS });
	// the switch is off: the chip greets on the cable's power, loses it, and greets again without an answer
	const s = r.stream, write = s.write.bind(s), HELLO = [2, 0x24, 0, 3], LEFT = [0, 0x10, 0, 3, 0];
	let weak = true;
	const send = (b) => { s.buf = Uint8Array.from([...s.buf, ...b]); };
	s.write = async (b) => {
		if (!weak) return write(b);
		if (b.length > 8) setTimeout(() => send([...HELLO, ...LEFT]), 5);
	};
	setTimeout(() => send(HELLO), 30);
	try {
		const dev = new Hd2(s, STUB, { known });
		const answer = await dev.wait(3000), from = Date.now();
		await assert.rejects(dev.load(answer), (e) => e.code === "rom-restarted" && /restarted during the load/.test(e.message));
		assert.ok(Date.now() - from < 1500, "no second and third try at a chip that is gone");
		weak = false;
		setTimeout(() => r.powerOn(), 50);
		await dev.load(await dev.wait(5000));
		await dev.survey(codec);
		assert.equal(dev.has, "stock");
	} finally {
		r.powerOff();
	}
});

test("HD2: MM ComTech restarts into update mode by itself, and into the firmware after", async () => {
	const p = stock.slice(), mark = { image: V1.image.slice() };
	mark.image.set(new TextEncoder().encode("RadioFoundry"), 0x1000);
	mark.info = { ...V1.info, sha256: sha(mark.image) };
	await install(p, mark);
	const running = async (r) => {
		r.powerOn();
		while (r.state !== "firmware") await new Promise((z) => setTimeout(z, 5));
		await restartRunning(r.stream);
	};
	const o = await install(p, V2, { before: (r) => { r.cpsRestart = true; }, on: running });
	assert.ok(o.r.events.includes("cps restart"));
	assert.ok(await holds(p, V2));
	await visit(p, async (dev, r) => {
		await dev.restart();
		assert.ok(r.events.includes("reset"));
	});
});

test("HD2: a loader still running from an earlier visit is used again", async () => {
	await visit(stock.slice(), async (dev, r) => {
		const again = new Hd2(r.stream, STUB, { known });
		assert.equal(await again.attach(), true);
		assert.equal(await again.survey(codec), "stock");
	});
});

test("HD2: the codec's table address moves to this firmware's tables", async () => {
	const fw = await target(V1.image, V1.info, await slotFrom(stock, codec)), v = new DataView(fw.buffer, SLOT - APP);
	assert.equal(v.getUint32(0, true), 0x43524444);
	assert.equal(v.getUint32(128 + 0x100, true), 0x180010B4 + 8);
});

test("HD2: a cut install leaves no start address, and is finished or undone", async () => {
	const p = stock.slice();
	// a first install cut off: some of our image, no slot, the first block blank
	p.set(V1.image.subarray(0, 20 * SEC), APP);
	p.fill(255, APP, APP + SEC);
	const cut = (r) => { const w = r.stream.write; let n = 0; r.stream.write = (d) => { if (d[1] === 0x0E && ++n > 20) { r.powerOff(); return Promise.resolve(); } return w.call(r.stream, d); }; };
	const o = await install(p, V1, { file: stock });
	assert.ok(o.cut && o.had === "unknown" && await holds(p, V1));
	await assert.rejects(install(p, V2, { before: cut }), (e) => e.partial === true);
	assert.ok(p.subarray(APP, APP + SEC).every((x) => x === 255));
	assert.equal((await install(p, V2)).had, "mm");	// an update cut off goes on without the backup
	const hurt = p.slice();	// a damaged codec slot isn't kept
	hurt[SLOT + 0x200] ^= 1;
	await assert.rejects(install(hurt), /isn't the original/);
	await restore(p);
	assert.equal(sha(p), sha(stock));
});

test("HD2: refuses another radio's backup, other firmware, other chips and a damaged download, before any write", async () => {
	const other = stock.slice();
	other[0x100] ^= 1;
	const was = sha(other);
	await assert.rejects(install(other, V1, { file: stock }), /isn't from this radio/);
	assert.equal(sha(other), was);
	const p = stock.slice(), wrong = stock.slice();
	wrong[APP + 5] ^= 1;
	await assert.rejects(install(p, V1, { file: wrong }), /original V3\.2\.1/);
	await assert.rejects(install(p, V1, { file: stock.subarray(0, 0x100000) }), /2 MB/);
	await assert.rejects(install(p, { ...V1, image: V2.image }), /damaged/);
	await assert.rejects(install(p, V1, { chips: { ...CHIPS, data: [0xEF, 0x40, 0x18] } }), /chips/);
	await assert.rejects(install(p, V1, { chips: { ...CHIPS, status: { ...CHIPS.status, 0x35: 0 } } }), /fast reads/);
	assert.equal(sha(p), sha(stock));
});

test("HD2: the gate lets only our bytes into the application area", async () => {
	const fw = await target(V1.image, V1.info, await slotFrom(stock, codec));
	const b32 = (n) => [n >>> 24, (n >>> 16) & 255, (n >>> 8) & 255, n & 255];
	const frame = (op, x) => Uint8Array.from([2, op, x.length >> 8, x.length & 255, 0, 3, ...x]);
	const write = (a, d, bus = [4, 0, 0, 0, 1, 0]) => frame(0x0E, [...bus, ...b32(a), ...d]);
	for (let a = 0; a < SIZE; a += SEC) {
		const app = a >= APP && a < APP_END, own = stock.subarray(a, a + SEC), bad = own.slice();
		bad[9] ^= 4;
		assert.equal(allowed(write(a, own), "run", stock, fw), app);
		assert.equal(allowed(write(a, own), "run", null, null), false);
		assert.equal(allowed(write(a, bad), "run", stock, fw), false);
		assert.equal(allowed(write(a, []), "run", stock, fw), a === APP);
		assert.equal(allowed(write(a, own, [0x14, 0x0A, 0, 0, 3, 18]), "run", stock, fw), false);
	}
	const poke = (a, v) => frame(3, [...b32(a), v & 255, (v >>> 8) & 255, (v >>> 16) & 255, v >>> 24]);
	assert.equal(allowed(poke(0x11000000, 0), "run", stock, fw), true);	// the restart
	assert.equal(allowed(poke(0x11000000, 1), "run", stock, fw), false);
	assert.equal(allowed(poke(0x11000004, 0), "run", stock, fw), false);
	for (let c = 0; c < 256; c++) assert.equal(allowed(frame(5, [4, 0, 0, 0, 1, 0, 0, 1, 0, 1, c]), "run", stock, fw), [0x9F, 0x05, 0x35].includes(c));
});

test("HD2: the Codeplug Editor knows the radio and where its codeplug is", async () => {
	const { radios, others } = json("radios.json");
	const hd2 = others.find((r) => r.id === "hd2v3");
	assert.ok(!radios.some((r) => r.id === "hd2v3"));
	assert.ok(readFileSync(new URL("../" + hd2.frame_image, import.meta.url)).length);
	const fake = new FakeCpsRadio({ board: "HD2-V3", base: hd2.codeplug.base, end: hd2.codeplug.end, size: 0x2000000, cable: true });
	const tr = new CpsSerial(fake.stream(), { cable: true });
	assert.equal((await tr.identify([...radios, ...others])).radio.id, "hd2v3");
	assert.equal(tr.base, 0x200000);
	// a DM-32UV's file, whose modes are numbered as radioworks does (AES is 6), goes on in the HD2's numbers
	const m = empty();
	m.channels.push(newChannel({ number: 1, name: "Repeater", rxHz: 446000000, txHz: 441000000, mode: "dmr", power: 6 }));
	m.numbering = numberingFor("dm32");
	const dm32 = encode(m).bytes, opened = decode(CodeplugImage.from(dm32));
	opened.numbering = numberingFor(tr.radio.id);
	assert.equal(opened.numbering, null);
	const have = await tr.read(), want = encode(opened);
	const res = await tr.write(want, have);
	await tr.verify(want, res.plan);
	await tr.finish();
	assert.ok(fake.writes.length && fake.writes.every(([a, n]) => a >= 0x200000 && a + n <= hd2.codeplug.end));
	const back = decode(await tr.read()).channels[0];
	assert.deepEqual([back.name, back.rxHz, back.txHz, back.mode, back.power], ["Repeater", 446000000, 441000000, "dmr", 6]);
});

test("HD2: a whole RadioID database fits, and is written across 0x700000", async () => {
	const { radios, others } = json("radios.json"), cp = others.find((r) => r.id === "hd2v3").codeplug;
	const end = cp.end - cp.base;
	assert.ok(iddb.capacity(iddb.recordSize(32), end) > 750000);
	const records = Array.from({ length: 260000 }, (_, i) => ({ id: 1000000 + 7 * i, text: `W${(i * 7919) % 100000}X Name${i} City` }));
	const img = CodeplugImage.blank(), res = iddb.write(img, records, { format: "N", textLen: 32, end });
	assert.equal(res.dropped, 0);
	assert.ok(cp.base + res.top > 0x700000);
	const fake = new FakeCpsRadio({ board: "HD2-V3", base: cp.base, end: cp.end, size: 0x2000000, cable: true });
	const tr = new CpsSerial(fake.stream(), { cable: true });
	await tr.identify([...radios, ...others]);
	assert.equal(tr.end, end);
	await tr.write(img, await tr.read({ iddb: false }), { iddb: true });
	assert.ok(fake.writes.some(([a]) => a >= 0x700000) && fake.writes.every(([a, n]) => a + n <= cp.end));
	assert.equal(sha(fake.spi.subarray(cp.base + iddb.AREA2, cp.base + res.top)), sha(img.bytes.subarray(iddb.AREA2, res.top)));
});
