// SPDX-License-Identifier: MIT
// Copyright (c) 2026 MM ComTech
// The Ailunce / Retevis HD2 V3 over its programming cable (views: hd2ui.js): a backup of the program memory, MM ComTech's
// install and the way back to the original firmware. The radio's boot ROM loads the shared HR_C7000 stub into RAM
// (stub.js); the radio's own bootloader stays, so this board can't go through c7000.js, which writes from 0xC000.
// Runs in browsers and in Node (site/tests/hd2install.test.mjs).
//
// The voice codec is never in this site: it comes out of the radio itself, from an earlier install's slot or from the
// original firmware, or out of the owner's own backup (docs/spec/codec-placement.md).

import { Stub, univFits, ROM_REPEAT, CRASH_SOFT_MARK, CRASH_BOOT_SOFT, WDT_LOCK, WDT_EN, WDT_KEY, QUAD_ENABLE, LCSFC_BAUDR, SYS_SOFT_RSTN, TIMER2_VALUE } from "./stub.js";
import { be32, concat, crc32, equal, sha256, toHex } from "./bytes.js";

const LOAD = 0x10000, RAM_LO = 0x10000, RAM_HI = 0x58000, SEC = 4096;
export const SECTOR = SEC;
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
const u32le = (b, o) => (b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (b[o + 3] << 24)) >>> 0;
const u32 = (b, o) => ((b[o] << 24) | (b[o + 1] << 16) | (b[o + 2] << 8) | b[o + 3]) >>> 0;

// The registers Stub.resetChip() writes to restart the radio, and their values
const RESTART = [[CRASH_SOFT_MARK, CRASH_BOOT_SOFT], [WDT_LOCK, WDT_KEY], [WDT_LOCK, 0], [WDT_EN, 0], [QUAD_ENABLE, 0], [LCSFC_BAUDR, 4], [SYS_SOFT_RSTN, 0]];

// Everything sent to the radio passes here. A write is allowed only to the application area of the program memory, one
// 4 KB block at a time, and only with this firmware's or the owner's own bytes for that very block, or to blank the
// first block so a half-written firmware can't start. The bootloader and the storage chip can't be written.
// file: the owner's backup, or null. fw: what an install writes, null until that is known. Neither: nothing can be written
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
	if (f[1] === 0x02) return n === 6 && u32(f, 6) === TIMER2_VALUE;	// read the clock
	if (f[1] === 0x03) return n === 8 && RESTART.some(([a, v]) => u32(f, 6) === a && u32le(f, 10) === v);	// the restart's
	if (f[1] === 0x0D) return n === 16 && f[14] === 255 && f[15] === 255;	// the stub's set-up: no power or key pins
	const prog = n >= 6 && u32(f, 6) === PROG && (f[10] & 1) === 1;
	const data = n >= 6 && u32(f, 6) === DATA && f[10] === 3 && f[11] === 18;
	if (f[1] === 0x07) return n === 12 && (prog || data);			// checksums
	if (f[1] === 0x09) return n === 12 && prog;				// read blocks
	if (data) return f[1] === 0x05 && n === 11 && f[12] === 0 && f[13] === 1 && [0x9F, 0x05, 0x15, 0xC8].includes(f[16]);	// read only
	if (!prog) return false;
	if (f[1] === 0x0E) {
		if ((!file && !fw) || (n !== 10 && n !== 10 + SEC)) return false;
		const a = u32(f, 12), x = n === 10 ? BLANK : f.subarray(16);
		if (a < APP || a >= APP_END || a % SEC) return false;
		return (a === APP && n === 10) || (!!file && equal(x, file.subarray(a, a + SEC)))
			|| (!!fw && fw.blocks.includes((a - APP) / SEC) && equal(x, fw.subarray(a - APP, a - APP + SEC)));
	}
	return f[1] === 0x05 && n === 11 && f[12] === 0 && f[13] === 1 && [0x9F, 0x05, 0x35].includes(f[16]);	// chip ID, status
}

class Gate {
	constructor(s, file = null, fw = null) { Object.assign(this, { s, file, fw, phase: "rom" }); }
	get buf() { return this.s.buf; }
	get baud() { return this.s.baud; }
	clear() { this.s.clear(); }
	take(n) { return this.s.take(n); }
	get received() { return this.s.received; }
	async write(f) {
		if (!allowed(f, this.phase, this.file, this.fw)) throw new Error("blocked: this page may not send that");
		return this.s.write(f);
	}
}

const same = async (b, hash) => (await sha256(b)) === hash;
const NOTHING = " Nothing was written.";

// The codec slot: the stock code and tables, the table addresses moved to where this firmware keeps the tables, behind
// the slot's header (platform/hrc7000/codec_slot.h). m: the codec map. Null when they aren't the codec the map is for
async function slotOf(stockCode, tab, m) {
	if (!await same(stockCode, m.code.sha256) || !await same(tab, m.tables.sha256)) return null;
	const code = stockCode.slice(), v = new DataView(code.buffer), e = m.entries, rel = new Uint8Array(4 * m.self_refs.length), h = new Uint8Array(128);
	for (const o of m.table_refs) v.setUint32(o, v.getUint32(o, true) - Number(m.tables.run) + TABLES, true);
	m.self_refs.forEach((o, i) => new DataView(rel.buffer).setUint32(4 * i, o, true));
	const body = concat(code, tab, rel);
	[0x43524444, 2, 128, code.length, Number(m.code.run), 128 + code.length, tab.length, TABLES, e.decode, e.encode, e.dec_init,
		e.dec_set, e.enc_init, e.enc_set, e.fec_init, 321, crc32(body), 128 + code.length + tab.length, m.self_refs.length]
		.forEach((x, i) => new DataView(h.buffer).setUint32(4 * i, x, true));
	return concat(h, body);
}
const slotSize = (m) => 128 + m.code.len + m.tables.len + 4 * m.self_refs.length;
const inFlash = (p) => Number(p.flash) - 0x03000000;

// The slot from a program memory read, or an Error
export async function slotFrom(file, m) {
	const part = (p) => file.slice(inFlash(p), inFlash(p) + p.len), slot = await slotOf(part(m.code), part(m.tables), m);
	if (!slot) throw new Error("The voice codec in this backup isn't the one from firmware V3.2.1." + NOTHING);
	return slot;
}

// Whether these bytes, read from the slot's place, are the whole slot an install writes
export async function slotGood(b, m) {
	const code = b.slice(128, 128 + m.code.len), v = new DataView(code.buffer);
	for (const o of m.table_refs) v.setUint32(o, v.getUint32(o, true) - TABLES + Number(m.tables.run), true);
	const slot = await slotOf(code, b.slice(128 + m.code.len, 128 + m.code.len + m.tables.len), m);
	return !!slot && equal(slot, b.slice(0, slot.length));
}

// Which firmware a backup holds, or an Error when it can't be used here
export async function checkBackup(file, stock = STOCK) {
	if (file.length !== SIZE) throw new Error("That isn't an HD2 program memory backup: it should be exactly 2 MB." + NOTHING);
	const what = stock[await sha256(file.subarray(APP, APP + STOCK_LEN))];
	if (!what) throw new Error("This isn't the original V3.2.1 firmware. Update the radio to V3.2.1 with the maker's own tool first." + NOTHING);
	return what;
}

// The application area as it should be: the image and the slot. blocks: the 4 KB blocks to write, in order: the slot's
// first, so an install cut off later finds the codec in the radio. slot null: the radio's own stays
export async function target(image, info, slot) {
	if (!await same(image, info.sha256) || image.length !== info.size) throw new Error("The firmware download is damaged. Reload the page." + NOTHING);
	if (image.length > SLOT - APP || slotSize(info.codec) > SLOT_ROOM) throw new Error("The firmware is too big." + NOTHING);
	const fw = new Uint8Array(APP_END - APP).fill(255);
	fw.set(image);
	if (slot) fw.set(slot, SLOT - APP);
	const span = (at, n) => Array.from({ length: Math.ceil(n / SEC) }, (_, i) => at / SEC + i);
	fw.blocks = [...(slot ? span(SLOT - APP, slot.length) : []), ...span(0, image.length)];
	return fw;
}

// The backup's file name
export const BACKUP_NAME = "HD2-program-memory-PRIVATE.bin";
// MM ComTech's cable programming mode, then its restart: the boot ROM runs again and can be met without a power cycle
export async function restartRunning(raw) {
	await raw.write(new Uint8Array([0x43, 0x00]));
	await new Promise((r) => setTimeout(r, 100));
	await raw.write(new Uint8Array([0x43, 0x06, 0x01]));
}

const BASE = APP / SEC, BLANK_CRC = crc32(BLANK);
const crcs = (b) => Array.from({ length: b.length / SEC }, (_, i) => crc32(b.subarray(i * SEC, (i + 1) * SEC)));

// A radio in update mode on the stream raw. attach() or wait() and load() first, then survey().
// has: "mm" (our codec slot is there; cut: its first block is blank, an install stopped halfway), "stock" (the V3.2.1
// codec is there) or "unknown". known: the firmware a backup may hold (checkBackup)
export class Hd2 {
	constructor(raw, stubJson, { log = () => {}, known } = {}) {
		this.gate = new Gate(raw);
		this.stub = new Stub(this.gate, { log });
		this.json = stubJson;
		this.log = log;
		this.known = known;
		this.file = null;
		this.has = null;
		this.cut = false;
	}

	// The loader still running from an earlier visit
	async attach() {
		this.gate.phase = "run";
		if (await this.stub.attach()) {
			await this.identify();
			return true;
		}
		this.gate.phase = "rom";
		return false;
	}

	// The boot ROM's greeting, answered ahead all along (stub.js waitForRom repeat)
	wait(ms, { signal } = {}) { return this.stub.waitForRom(ms, { signal, repeat: ROM_REPEAT }); }

	async load(answer, progress = () => {}) {
		const image = Uint8Array.from(atob(this.json.univ.data), (c) => c.charCodeAt(0));
		if (!await same(image, this.json.univ.sha256)) throw new Error("The page is damaged. Reload it." + NOTHING);
		univFits(image, LOAD);
		await this.stub.loadThroughRom(image, LOAD, progress, answer);
		this.gate.phase = "run";
		await this.identify();
	}

	async identify() {
		this.stub.size.progmem = SIZE;
		const ids = [await this.stub.checkId("progmem"), await this.stub.checkId("q128")];
		this.log("chips " + ids.join(" "));
		if (ids[0] !== "c84015" || ids[1] !== "ef4020") throw new Error("This radio's memory chips aren't the ones an HD2 V3 has." + NOTHING);
	}

	async sums(mem, from, to) {
		const o = [];
		for (let a = from; a < to; a += 16 * SEC) o.push(...(await this.stub.sums(mem, a, 16)).map((x) => x.crc));
		return o;
	}

	// What the radio holds. m: the codec map (hd2v3.json codec)
	async survey(m) {
		const one = async (mem, c) => (await this.stub.spi(mem, Uint8Array.of(c), 1))[0];
		this.st = [await one("progmem", 0x05), await one("progmem", 0x35), await one("q128", 0x05), await one("q128", 0x15), await one("q128", 0xC8)];
		this.log("status " + toHex(Uint8Array.from(this.st)));
		if (this.st[0] & 0x7F) throw new Error("The program memory reports busy or write-protected." + NOTHING);
		this.now = await this.sums("progmem", 0, SIZE);
		this.cut = this.now[BASE] === BLANK_CRC;
		const at = inFlash(m.code);
		this.has = this.now[SLOT / SEC] !== BLANK_CRC && await slotGood(await this.stub.dump("progmem", SLOT, SLOT + slotSize(m)), m) ? "mm"
			: !this.cut && await same(await this.stub.dump("progmem", at, at + m.code.len), m.code.sha256) ? "stock" : "unknown";
		this.log(`the radio holds ${this.has}${this.cut ? ", start blank" : ""}`);
		return this.has;
	}

	// The whole program memory, read and checked by CRC-32
	readAll(progress = () => {}) { return this.stub.dump("progmem", 0, SIZE, { progress }); }

	// The owner's backup for the codec and the way back: the original firmware, and this radio's. Returns its firmware
	async useBackup(file) {
		const what = await checkBackup(file, this.known), orig = crcs(file);
		if (this.now.some((c, i) => c !== orig[i] && (i < BASE || i >= APP_END / SEC)))
			throw new Error("This backup isn't from this radio, or the radio changed outside the firmware area." + NOTHING);
		this.file = this.gate.file = file;
		return what;
	}

	// 4 KB blocks in use in the part of the storage chip MM ComTech keeps its channels and settings in
	async storageUsed() {
		const used = (await this.sums("q128", 0x200000, 0x800000)).filter((c) => c !== BLANK_CRC).length;
		this.log(`storage 2 to 8 MB: ${used} blocks in use`);
		return used;
	}

	// Install image (info: hd2v3.json). The codec already in the radio stays, else it comes from the backup.
	// on(addr, state): each block, "same" | "todo" first, then "writing", "retry", "written"
	async install(image, info, on = () => {}) {
		if (this.has !== "mm" && !this.file) throw new Error("The voice codec isn't in the radio, so the backup file is needed." + NOTHING);
		if (!(this.st[1] & 2)) throw new Error("The program memory isn't set for the fast reads this firmware needs." + NOTHING);
		if (this.st[3] & 1 || this.st[4]) throw new Error("The storage chip is in an unexpected mode. Turn the radio off and on and try again." + NOTHING);
		const fw = this.gate.fw = await target(image, info, this.has === "mm" ? null : await slotFrom(this.file, info.codec));
		return this.write(fw, fw.blocks, on);
	}

	// The backup's firmware back
	async restore(on = () => {}) {
		if (!this.file) throw new Error("Choose your backup file first." + NOTHING);
		const n = (APP_END - APP) / SEC;
		return this.write(this.file.subarray(APP, APP_END), Array.from({ length: n }, (_, i) => i), on);
	}

	async write(src, blocks, on) {
		const crc = crcs(src), want = this.now.slice(), stub = this.stub, t0 = Date.now();
		for (const i of blocks) want[BASE + i] = crc[i];	// all else stays as it was
		const todo = blocks.filter((i) => i && want[BASE + i] !== this.now[BASE + i]);
		if (todo.length || want[BASE] !== this.now[BASE]) todo.push(0);	// the first block last: it holds the start address
		for (const i of blocks) on(APP + i * SEC, todo.includes(i) ? "todo" : "same");
		const out = { written: 0, same: blocks.length - todo.length, again: 0 };
		if (!todo.length) return { ...out, seconds: 0 };
		if (stub.v6?.board !== 0x7E) {
			// the APB clock, measured: 24 MHz after a power-on, and a restart may leave another
			const hz = Math.round(await stub.timerHz(300) / 1e6) * 1e6;
			this.log(`clock ${hz}`);
			if (!(hz >= 1e6 && hz < 4e8)) throw new Error("The radio's clock couldn't be measured." + NOTHING);
			await stub.request(0x0D, concat(be32(hz), be32(hz), Uint8Array.of(255, 255, 33, 32, 0x7E, 0, 3, 0)));
			await stub.hello({ retries: 5 });
			if (stub.v6?.board !== 0x7E) throw new Error("The flasher didn't take its set-up." + NOTHING);
		}
		stub.configured = { id: 0x7E };
		const put = async (a, d, c) => {
			for (let k = 1; await stub.writeSector(a, d) !== c; k++) {
				this.log(`0x${a.toString(16)} read back wrong, try ${k}`);
				on(a, "retry");
				out.again++;
				if (k === 4) throw new Error(`Block 0x${a.toString(16)} keeps reading back wrong.`);
			}
		};
		try {
			if (this.now[BASE] !== BLANK_CRC) await put(APP, BLANK, BLANK_CRC);	// no start address until everything else is in place
			for (const i of todo) {
				const a = APP + i * SEC;
				on(a, "writing");
				await put(a, src.subarray(i * SEC, (i + 1) * SEC), crc[i]);
				out.written++;
				on(a, "written");
			}
			this.now = await this.sums("progmem", 0, SIZE);
		} catch (e) {
			e.partial = true;
			this.log(`blocks written before the stop: ${out.written}`);
			throw e;
		}
		const wrong = this.now.filter((c, i) => c !== want[i]).length;
		if (wrong) throw Object.assign(new Error(`${wrong} blocks don't match.`), { partial: true });
		out.seconds = Math.round((Date.now() - t0) / 1000);
		this.log(`${out.written} blocks written, ${out.same} unchanged, ${out.again} again, ${out.seconds} s, all checked`);
		return out;
	}

	// The radio starts what it holds
	restart() { return this.stub.resetChip(); }
}
