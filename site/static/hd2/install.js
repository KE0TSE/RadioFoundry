// SPDX-License-Identifier: MIT
// Copyright (c) 2026 MM ComTech
// The Ailunce / Retevis HD2 V3 over its programming cable: a backup of the program memory, MM ComTech's install and the
// way back to the original firmware. The radio's boot ROM loads the shared HR_C7000 stub into RAM (stub.js); the
// radio's own bootloader stays, so this board can't go through c7000.js, which writes from 0xC000.
// Runs in browsers and in Node (site/tests/hd2install.test.mjs).
//
// The voice codec is never in this site: it comes out of the owner's own backup (docs/spec/codec-placement.md).

import { Stub, univFits } from "../js/flasher/stub.js";
import { be32, concat, crc32, equal, sha256, toHex } from "../js/flasher/bytes.js";

const LOAD = 0x10000, RAM_LO = 0x10000, RAM_HI = 0x58000, SEC = 4096;
export const APP = 0xD000, APP_END = 0xEC000, SIZE = 0x200000, SLOT = 0xD6000;
const PROG = 0x04000000, DATA = 0x140A0000, TABLES = 0x180010B4;
const SLOT_ROOM = APP_END - SLOT;
// The application area's first 909,708 bytes in the firmware a backup may hold: V3.2.1, and V3.2.1 with the 32 channel
// zone change. Both carry the voice codec the map names
export const STOCK_LEN = 909708;
const STOCK = {
	a51f883690cd4cf2df863234393da55e36e156bcca86a5f596e417be12f7384b: "the original firmware, V3.2.1",
	"322f634b6576de256f4d24dc7585e28a3bcfce8f692630832041714acd0c1a0d": "V3.2.1 with 32 channels a zone",
};
const BLANK = new Uint8Array(SEC).fill(255);
const u32 = (b, o) => ((b[o] << 24) | (b[o + 1] << 16) | (b[o + 2] << 8) | b[o + 3]) >>> 0;

// Everything sent to the radio passes here. A write is allowed only to the application area of the program memory, one
// 4 KB block at a time, and only with this firmware's or the owner's own bytes for that very block, or to blank the
// first block so a half-written firmware can't start. The bootloader and the storage chip can't be written.
// file and fw null (a backup): nothing can be written at all
export function allowed(f, phase, file, fw) {
	if (f[0] !== 2) return false;
	if (phase === "rom") {
		if (f[1] === 0x14 && f.length === 4 && f[2] === 0 && f[3] === 3) return true;
		if (f[1] === 0x18 && f.length === 268) { const a = u32(f, 4); return a >= RAM_LO && a + 256 <= RAM_HI; }
		if (f[1] === 0x1B && f.length === 8) return u32(f, 4) === LOAD;
	}
	const n = (f[2] << 8) | f[3];
	if (f[5] !== 3 || f.length !== 6 + n) return false;
	if (f[1] === 0x01) return n === 0;					// hello
	if (f[1] === 0x0D) return n === 16 && f[14] === 255 && f[15] === 255;	// the stub's set-up: no power or key pins
	const prog = n >= 6 && u32(f, 6) === PROG && (f[10] & 1) === 1;
	const data = n >= 6 && u32(f, 6) === DATA && f[10] === 3 && f[11] === 18;
	if (f[1] === 0x07) return n === 12 && (prog || data);			// checksums
	if (f[1] === 0x09) return n === 12 && prog;				// read blocks
	if (data) return f[1] === 0x05 && n === 11 && f[12] === 0 && f[13] === 1 && [0x9F, 0x05, 0x15, 0xC8].includes(f[16]);	// read only
	if (!prog) return false;
	if (f[1] === 0x0E) {
		if (!file || !fw || (n !== 10 && n !== 10 + SEC)) return false;
		const a = u32(f, 12), x = n === 10 ? BLANK : f.subarray(16);
		if (a < APP || a >= APP_END || a % SEC) return false;
		return equal(x, file.subarray(a, a + SEC)) || (a === APP && n === 10)
			|| (fw.blocks.includes((a - APP) / SEC) && equal(x, fw.subarray(a - APP, a - APP + SEC)));
	}
	return f[1] === 0x05 && n === 11 && f[12] === 0 && f[13] === 1 && [0x9F, 0x05, 0x35].includes(f[16]);	// chip ID, status
}

class Gate {
	constructor(s, file = null, fw = null) { Object.assign(this, { s, file, fw, phase: "rom" }); }
	get buf() { return this.s.buf; }
	get baud() { return this.s.baud; }
	clear() { this.s.clear(); }
	take(n) { return this.s.take(n); }
	async write(f) {
		if (!allowed(f, this.phase, this.file, this.fw)) throw new Error("blocked: this page may not send that");
		return this.s.write(f);
	}
}

const same = async (b, hash) => (await sha256(b)) === hash;
const NOTHING = " Nothing was written.";

// The codec slot from a backup: the stock code and tables, the table addresses moved to where this firmware keeps the
// tables, behind the slot's header (platform/hrc7000/codec_slot.h). m: the codec map
export async function slotFrom(file, m) {
	const part = async (p) => {
		const a = Number(p.flash) - 0x03000000, d = file.slice(a, a + p.len);
		if (!await same(d, p.sha256)) throw new Error("The voice codec in this backup isn't the one from firmware V3.2.1." + NOTHING);
		return d;
	};
	const code = await part(m.code), tab = await part(m.tables), v = new DataView(code.buffer);
	const from = Number(m.tables.run), e = m.entries;
	for (const o of m.table_refs) {
		const w = v.getUint32(o, true);
		if (w < from || w > from + tab.length) throw new Error("The codec map doesn't match the codec." + NOTHING);
		v.setUint32(o, w - from + TABLES, true);
	}
	const rel = new Uint8Array(4 * m.self_refs.length), h = new Uint8Array(128);
	m.self_refs.forEach((o, i) => new DataView(rel.buffer).setUint32(4 * i, o, true));
	const body = concat(code, tab, rel);
	[0x43524444, 2, 128, code.length, Number(m.code.run), 128 + code.length, tab.length, TABLES, e.decode, e.encode, e.dec_init,
		e.dec_set, e.enc_init, e.enc_set, e.fec_init, 321, crc32(body), 128 + code.length + tab.length, m.self_refs.length]
		.forEach((x, i) => new DataView(h.buffer).setUint32(4 * i, x, true));
	const slot = concat(h, body);
	if (slot.length > SLOT_ROOM) throw new Error("The codec doesn't fit." + NOTHING);
	return slot;
}

// Which firmware a backup holds, or an Error when it can't be used here
export async function checkBackup(file, stock = STOCK) {
	if (file.length !== SIZE) throw new Error("That isn't an HD2 program memory backup: it should be exactly 2 MB." + NOTHING);
	const what = stock[await sha256(file.subarray(APP, APP + STOCK_LEN))];
	if (!what) throw new Error("This backup doesn't hold the original V3.2.1 firmware. Update the radio to V3.2.1 with the maker's own tool, then make a new backup here." + NOTHING);
	return what;
}

// The application area as it should be: the image and the slot. blocks: the 4 KB blocks that are ours; slotBlocks: the slot's
export async function target(image, info, file) {
	if (!await same(image, info.sha256) || image.length !== info.size) throw new Error("The firmware download is damaged. Reload the page." + NOTHING);
	if (image.length > SLOT - APP) throw new Error("The firmware is too big." + NOTHING);
	const slot = await slotFrom(file, info.codec), fw = new Uint8Array(APP_END - APP).fill(255);
	fw.set(image);
	fw.set(slot, SLOT - APP);
	const span = (at, n) => Array.from({ length: Math.ceil(n / SEC) }, (_, i) => at / SEC + i);
	fw.slotBlocks = span(SLOT - APP, slot.length);
	fw.blocks = [...span(0, image.length), ...fw.slotBlocks];
	return fw;
}

// The stub, running, on the two chips this board has
async function start(g, stubJson, { log, status, progress, wait }) {
	const stub = new Stub(g, { log }), image = Uint8Array.from(atob(stubJson.univ.data), (c) => c.charCodeAt(0));
	if (!await same(image, stubJson.univ.sha256)) throw new Error("The page is damaged. Reload it." + NOTHING);
	univFits(image, LOAD);
	status("Turn the radio ON now. Hold no buttons.", "go");
	const r = await stub.waitForRom(wait, { repeat: 30 });
	status("The radio answered. Loading the flasher into its memory...", "go");
	await stub.loadThroughRom(image, LOAD, (a, b) => progress(a / b * 0.05), r);
	g.phase = "run";
	const ids = [await stub.checkId("progmem"), await stub.checkId("q128")];
	log("chips " + ids.join(" "));
	if (ids[0] !== "c84015" || ids[1] !== "ef4020") throw new Error("This radio's memory chips aren't the ones an HD2 V3 has." + NOTHING);
	return stub;
}

// Read the whole program memory. Nothing can be written (Gate without a file)
export async function backup(raw, stubJson, { log = () => {}, status = () => {}, progress = () => {}, wait = 60000, stock } = {}) {
	const stub = await start(new Gate(raw), stubJson, { log, status, progress, wait });
	stub.size.progmem = SIZE;
	const t0 = Date.now();
	const data = await stub.dump("progmem", 0, SIZE, { progress: (d, t) => {
		progress(0.05 + 0.95 * d / t);
		const left = d ? Math.ceil((Date.now() - t0) / d * (t - d) / 60000) : 0;
		status(`Reading ${Math.floor(d / t * 100)}%. About ${Math.max(1, left)} min left.\nLeave the radio and cable alone.`, "go");
	} });
	return { data, what: await checkBackup(data, stock).catch(() => null) };
}

// back: put the owner's firmware back from the backup. Otherwise install image (info: hd2v3.json).
// ask(text): go on when the radio holds something this page doesn't know
export async function flash(raw, stubJson, { file, image, info, back = false, log = () => {}, status = () => {}, progress = () => {}, ask = async () => false, wait = 60000, stock }) {
	log("backup: " + await checkBackup(file, stock));
	const fw = await target(image, info, file), g = new Gate(raw, file, fw);
	const stub = await start(g, stubJson, { log, status, progress, wait });
	const one = async (mem, c) => (await stub.spi(mem, Uint8Array.of(c), 1))[0];
	const st = [await one("progmem", 0x05), await one("progmem", 0x35), await one("q128", 0x05), await one("q128", 0x15), await one("q128", 0xC8)];
	log("status " + toHex(Uint8Array.from(st)));
	if (st[0] & 0x7F) throw new Error("The program memory reports busy or write-protected." + NOTHING);
	const crcs = (b) => Array.from({ length: b.length / SEC }, (_, i) => crc32(b.subarray(i * SEC, (i + 1) * SEC)));
	const base = APP / SEC, orig = crcs(file), mine = orig.slice(), fwCrc = crcs(fw);
	for (const i of fw.blocks) mine[base + i] = fwCrc[i];
	const read = async (mem, from, to) => {
		const o = [];
		for (let a = from; a < to; a += 16 * SEC) o.push(...(await stub.sums(mem, a, 16)).map((x) => x.crc));
		return o;
	};
	const differs = (now, want) => now.flatMap((c, i) => (c === want[i] ? [] : [i * SEC]));
	status("Comparing the radio with your backup...", "go");
	const now = await read("progmem", 0, SIZE), dOrig = differs(now, orig), blank = crc32(BLANK);
	progress(0.1);
	// Our slot is made from the backup, the same bytes every time, and only our installs write it
	const ours = fw.slotBlocks.every((i) => now[base + i] === fwCrc[i]);
	const had = !dOrig.length ? "the firmware in your backup" : ours ? (now[base] === blank ? "an unfinished MM ComTech install"
		: fw.blocks.every((i) => now[base + i] === fwCrc[i]) ? "this MM ComTech version" : "another MM ComTech version") : "something else";
	log(`the radio holds ${had}, ${dOrig.length} blocks differ from the backup`);
	if (dOrig.some((a) => a < APP || a >= APP_END)) throw new Error("This backup isn't from this radio, or the radio changed outside the firmware area." + NOTHING);
	if (!back) {
		if (!(st[1] & 2)) throw new Error("The program memory isn't set for the fast reads this firmware needs." + NOTHING);
		if (st[3] & 1 || st[4]) throw new Error("The storage chip is in an unexpected mode. Turn the radio off and on and try again." + NOTHING);
		if (!dOrig.length) {
			status("Checking the storage area MM ComTech uses...", "go");
			const used = (await read("q128", 0x200000, 0x800000)).filter((c) => c !== blank).length;
			log(`storage 2 to 8 MB: ${used} blocks in use`);
			if (used && !await ask("MM ComTech's part of the storage isn't empty. That is normal if this radio ran MM ComTech before: its channels and settings are still there and will be used.\nIf it never did, stop here.")) throw new Error("You chose to stop." + NOTHING);
		}
	}
	if (had === "something else" && !await ask("The radio holds neither the firmware in your backup nor a finished MM ComTech install. That is normal if an earlier install was cut off.\nIf not, stop here.")) throw new Error("You chose to stop." + NOTHING);
	await stub.request(0x0D, concat(be32(24000000), be32(24000000), Uint8Array.of(255, 255, 33, 32, 0x7E, 0, 3, 0)));
	await stub.hello({ retries: 5 });
	if (stub.v6?.board !== 0x7E) throw new Error("The flasher didn't take its set-up." + NOTHING);
	stub.configured = { id: 0x7E };
	const src = back ? file.subarray(APP, APP_END) : fw, want = (back ? orig : mine).slice(), t0 = Date.now();
	const todo = back ? Array.from({ length: src.length / SEC }, (_, i) => i) : fw.blocks;
	let done = 0, again = 0;
	const put = async (a, d, crc) => {
		for (let k = 1; await stub.writeSector(a, d) !== crc; k++) {
			log(`0x${a.toString(16)} read back wrong, try ${k}`);
			again++;
			if (k === 4) throw new Error(`Block 0x${a.toString(16)} keeps reading back wrong.`);
		}
	};
	const step = async (i) => {
		status(`${back ? "Putting your original firmware back" : "Installing MM ComTech"}: ${Math.floor(done / todo.length * 100)}%\nDON'T turn the radio off or touch the cable.`, "go");
		await put(APP + i * SEC, src.subarray(i * SEC, (i + 1) * SEC), want[base + i]);
		progress(0.1 + 0.85 * ++done / todo.length);
	};
	try {
		await put(APP, BLANK, blank);	// no start address until everything else is in place
		for (const i of todo) if (i) await step(i);
		await step(0);
	} catch (e) {
		e.partial = true;
		log(`blocks written before the stop: ${done}`);
		throw e;
	}
	status("Checking the whole memory...", "go");
	const end = await read("progmem", 0, SIZE);
	// what an install doesn't use stays as it was
	if (!back) for (let i = base; i < APP_END / SEC; i++) if (!fw.blocks.includes(i - base)) want[i] = now[i];
	const wrong = differs(end, want);
	progress(1);
	return { ok: !wrong.length, back, had, written: done, again, wrong, retried: stub.retried, seconds: Math.round((Date.now() - t0) / 1000) };
}
