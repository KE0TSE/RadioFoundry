// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// A trunked system from RadioReference's CSV downloads (static/js/codeplug/rrimport.js), into a codeplug that is
// written and read back the same
import test from "node:test";
import assert from "node:assert/strict";
import { detectRr, parseRrTalkgroups, parseRrSites, importRr, rrCategories, RrError, RR_P25, RR_T3 } from "../static/js/codeplug/rrimport.js";
import { empty, encode, decode, validate } from "../static/js/codeplug/model.js";

// the files as RadioReference writes them (made-up system)
const TGS = `Decimal,Hex,Alpha Tag,Mode,Description,Tag,Category
1001,3e9,"SO Dispatch",D,"Sheriff Dispatch",Law Dispatch,Sheriff
1002,3ea,SO Tac 1,D,Sheriff Tac 1,Law Tac,Sheriff
1003,3eb,SO Narcotics,DE,Narcotics,Law Tac,Sheriff
2001,7d1,FD Dispatch,D,Fire Dispatch,Fire Dispatch,Fire
2002,7d2,FD Fireground Long Name Here,T,Fireground,Fire-Tac,Fire
2003,7d3,FD Analog,A,Old analog,Fire-Talk,Fire
70000,11170,Statewide,D,Too big for P25,Interop,State
`;
const SITES = `RFSS,Site Dec,Site Hex,Site NAC,Description,County Name,Lat,Lon,Range,Frequencies,,,,
1,1,001,293,North Simulcast,El Paso,31.9,-106.4,20,851.0125c,851.2625,852.0125a,853.5000
1,2,002,294,East,El Paso,31.8,-106.2,15,851.5125,852.6250c,,
`;

test("knows the files", () => {
	assert.equal(detectRr(TGS), "talkgroups");
	assert.equal(detectRr(SITES), "sites");
	assert.equal(detectRr("Name,Frequency\nA,146.52\n"), null);
	const tg = parseRrTalkgroups(TGS);
	assert.equal(tg.length, 7);
	assert.deepEqual(tg[0], { id: 1001, alpha: "SO Dispatch", mode: "D", description: "Sheriff Dispatch", tag: "Law Dispatch", category: "Sheriff" });
	const sites = parseRrSites(SITES);
	assert.equal(sites.length, 2);
	assert.equal(sites[0].nac, 0x293);
	assert.deepEqual(sites[0].freqs.map((f) => [f.hz, f.control, f.alternate]),
		[[851012500, true, false], [851262500, false, false], [852012500, false, true], [853500000, false, false]]);
	assert.throws(() => parseRrTalkgroups("a,b\n1,2\n"), RrError);
	assert.deepEqual(rrCategories(tg, RR_P25).map((c) => [c.name, c.heard, c.total]), [["Sheriff", 2, 3], ["Fire", 2, 3], ["State", 1, 1]]);
});

test("a P25 system by category, listen only, round trip", () => {
	const m = empty();
	const r = importRr(m, { type: RR_P25, name: "El Paso P25 System", talkgroups: parseRrTalkgroups(TGS), sites: parseRrSites(SITES), wacn: 0xBEE00, sysid: 0x1A2 });
	// encrypted, analog and the 17-bit ID left out; phase 2 (T) comes in
	assert.deepEqual(r.notes.sort((a, b) => a.code.localeCompare(b.code)), [{ code: "analog", n: 1 }, { code: "encrypted", n: 1 }, { code: "tg_range", n: 1 }]);
	assert.deepEqual(r.counts, { contacts: 4, reused: 0, rxLists: 2, channels: 2, zones: 1, entries: 5 });
	const s = r.system;
	assert.equal(s.tx, false);
	assert.equal(s.name, "El Paso P25 Syst");
	assert.deepEqual(s.entries.filter((e) => e.cls === 0).map((e) => [e.group, e.rxHz]), [[0, 851012500], [0, 852012500], [1, 852625000]]);
	const ch = m.channels.filter((c) => c.system === s);
	assert.deepEqual(ch.map((c) => [c.name, c.kind, c.tagTx, c.rxList.contacts.length]), [["Sheriff", 3, false, 2], ["Fire", 3, false, 2]]);
	assert.equal(ch[0].rxHz, 851012500);	// the record holds the first control channel
	assert.equal(m.zones.at(-1).name, "El Paso P25 Syst");
	assert.deepEqual(validate(m).filter((p) => p.level === "error"), []);
	// written and read back: the same system, entries and channels
	const back = decode(encode(m));
	const s2 = back.systems.find((x) => x.type === 3);
	assert.equal(s2.fields.wacn, 0xBEE00);
	assert.equal(s2.entries.length, 5);
	assert.deepEqual(back.channels.filter((c) => c.kind === 3).map((c) => [c.name, c.system === s2, c.contact?.id, c.rxList?.contacts.length]),
		[["Sheriff", true, 1001, 2], ["Fire", true, 2001, 2]]);
	assert.equal(back.systems.find((x) => x.type === 3).tx, false);
});

test("DMR Tier III, one channel a talkgroup, contacts used again", () => {
	const m = empty();
	m.contacts.push({ number: null, name: "Mine", id: 1001, type: "group", timeslot: 0 });
	const tg = parseRrTalkgroups(TGS);
	const r = importRr(m, { type: RR_T3, name: "Utility T3", talkgroups: tg, sites: parseRrSites(SITES), layout: "talkgroup", categories: new Set(["Sheriff", "State"]) });
	assert.deepEqual([r.counts.contacts, r.counts.reused, r.counts.channels, r.counts.rxLists], [2, 1, 3, 0]);
	assert.ok(r.system.entries.every((e) => e.cls === 0));
	assert.deepEqual(r.system.entries.filter((e) => e.control).map((e) => e.rxHz), [851012500, 852625000]);
	assert.equal(m.channels.filter((c) => c.kind === 1).every((c) => c.tagTx === false), true);
	assert.equal(m.channels.find((c) => c.name === "Statewide").contact.id, 70000);	// fits DMR's 24 bits
	assert.deepEqual(validate(m).filter((p) => p.level === "error"), []);
});

test("long categories split, nothing to bring in says why", () => {
	const rows = ["Decimal,Alpha Tag,Mode,Category", ...Array.from({ length: 70 }, (_, i) => `${100 + i},TG ${i},D,Countywide Operations`)];
	const m = empty();
	const r = importRr(m, { type: RR_P25, name: "Big", talkgroups: parseRrTalkgroups(rows.join("\n")), sites: [] });
	assert.deepEqual(m.rxLists.map((l) => [l.name, l.contacts.length]), [["Countywide Ope 1", 32], ["Countywide Ope 2", 32], ["Countywide Ope 3", 6]]);
	assert.ok(r.notes.some((x) => x.code === "no_control"));
	assert.throws(() => importRr(empty(), { type: RR_P25, name: "x", talkgroups: parseRrTalkgroups("Decimal,Alpha Tag,Mode\n5,Enc,DE\n"), sites: [] }),
		(e) => e instanceof RrError && e.code === "nothing" && e.params.notes[0].code === "encrypted");
});
