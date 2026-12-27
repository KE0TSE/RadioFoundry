// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// The RadioReference Web Service client (static/js/codeplug/rrapi.js) against a fake build service that answers as
// RadioReference's SOAP does, and the system it gives through the CSV import's importRr.
import { test } from "node:test";
import assert from "node:assert/strict";
import { parseXml, plain, soapReturn, rrCall, rrNear, rrSystem, rrKind, rrLogin, rrRemember, rrForget } from "../static/js/codeplug/rrapi.js";
import { importRr, RrError, RR_P25, RR_T3 } from "../static/js/codeplug/rrimport.js";
import { empty } from "../static/js/codeplug/model.js";

const env = (op, inner) => `<?xml version="1.0" encoding="utf-8"?><SOAP-ENV:Envelope xmlns:SOAP-ENV="http://schemas.xmlsoap.org/soap/envelope/" xmlns:SOAP-ENC="http://schemas.xmlsoap.org/soap/encoding/" xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance"><SOAP-ENV:Body><ns1:${op}Response xmlns:ns1="http://api.radioreference.com/soap2">${inner}</ns1:${op}Response></SOAP-ENV:Body></SOAP-ENV:Envelope>`;
const arr = (type, items) => `<return xsi:type="SOAP-ENC:Array" SOAP-ENC:arrayType="tns:${type}[${items.length}]">${items.join("")}</return>`;
const item = (fields) => `<item>${Object.entries(fields).map(([k, v]) => `<${k}>${v}</${k}>`).join("")}</item>`;

const ANSWERS = {
	getZipcodeInfo: () => env("getZipcodeInfo", "<return><zipCode>79901</zipCode><city>El Paso</city><stid>48</stid><ctid>2620</ctid></return>"),
	getCountyInfo: () => env("getCountyInfo", `<return><ctid>2620</ctid><countyName>El Paso</countyName><trsList xsi:type="SOAP-ENC:Array" SOAP-ENC:arrayType="tns:TrsListDef[1]">${item({ sid: 7417, sName: "El Paso P25", sType: 8, sCity: "El Paso" })}</trsList></return>`),
	getStateInfo: () => env("getStateInfo", `<return><stid>48</stid><stateName>Texas</stateName><trsList xsi:type="SOAP-ENC:Array" SOAP-ENC:arrayType="tns:TrsListDef[2]">${item({ sid: 7417, sName: "El Paso P25", sType: 8 })}${item({ sid: 9, sName: "TxWARN", sType: 8 })}</trsList></return>`),
	getTrsDetails: () => env("getTrsDetails", `<return><sName>El Paso P25 &amp; Co</sName><sType>8</sType><sysid xsi:type="SOAP-ENC:Array" SOAP-ENC:arrayType="tns:trsSysidDef[1]">${item({ sysid: "3A1", wacn: "BEE00" })}</sysid></return>`),
	getTrsType: () => env("getTrsType", arr("trsTypeDef", [item({ sType: 8, sTypeDescr: "Project 25 Phase II" })])),
	getTrsSites: () => env("getTrsSites", arr("TrsSite", [
		`<item><siteNumber>1</siteNumber><rfss>1</rfss><nac>3A1</nac><siteDescr>Franklin Mtn</siteDescr><siteCt>El Paso</siteCt><siteFreqs xsi:type="SOAP-ENC:Array" SOAP-ENC:arrayType="tns:TrsSiteFreq[3]">${item({ lcn: 1, freq: "851.0125", use: "d" })}${item({ lcn: 2, freq: "851.5125", use: "a" })}${item({ lcn: 3, freq: "852.0125", use: "" })}</siteFreqs></item>`])),
	getTrsTalkgroupCats: () => env("getTrsTalkgroupCats", arr("TalkgroupCat", [item({ tgCid: 11, tgCname: "Police" }), item({ tgCid: 12, tgCname: "Fire" })])),
	getTrsTalkgroups: () => env("getTrsTalkgroups", arr("Talkgroup", [
		item({ tgDec: 101, tgAlpha: "PD Disp", tgDescr: "Police Dispatch", tgMode: "D", enc: 0, tgCid: 11 }),
		item({ tgDec: 102, tgAlpha: "PD Tac", tgDescr: "Police Tac", tgMode: "D", enc: 2, tgCid: 11 }),
		`<item><tgDec>201</tgDec><tgAlpha>FD Disp</tgAlpha><tgMode>T</tgMode><enc>0</enc><tgCid>12</tgCid><tags xsi:type="SOAP-ENC:Array" SOAP-ENC:arrayType="tns:tag[1]"><item><tagId>3</tagId><tagDescr>Fire Dispatch</tagDescr></item></tags></item>`])),
	getUserData: () => env("getUserData", "<return><username>ke0tse</username><subExpireDate>2027-12-01</subExpireDate></return>"),
};

function fakeService(answers = ANSWERS) {
	const calls = [];
	const f = async (url, init) => {
		const body = JSON.parse(init.body);
		calls.push({ url, ...body });
		if (body.password === "bad")
			return new Response(JSON.stringify({ detail: "Invalid Username or Password.", fault: "AUTH" }), { status: 502 });
		const a = answers[body.op];
		return a ? new Response(a(body), { headers: { "Content-Type": "text/xml" } }) : new Response("{}", { status: 422 });
	};
	return { f, calls };
}
const CREDS = { username: "ke0tse", password: "pw" };
const BASE = "https://svc.example/v1/";

test("the XML reader: arrays, objects, entities, prefixes, empty arrays", () => {
	const r = plain(parseXml('<a:x><y>1 &amp; 2</y><z t="SOAP-ENC:Array" SOAP-ENC:arrayType="q[0]"/><w><item><v>a</v></item><item><v>b</v></item></w></a:x>').children[0]);
	assert.deepEqual(r, { y: "1 & 2", z: [], w: [{ v: "a" }, { v: "b" }] });
	assert.deepEqual(soapReturn(env("getTrsSites", arr("TrsSite", [])), "getTrsSites"), []);
	assert.throws(() => soapReturn("<x/>", "getTrsSites"), RrError);
});

test("the call goes to the build service with the member's login; faults become RrErrors", async () => {
	const { f, calls } = fakeService();
	const u = await rrCall(BASE, "getUserData", {}, CREDS, f);
	assert.equal(u.username, "ke0tse");
	assert.equal(calls[0].url, "https://svc.example/v1/rr");
	assert.deepEqual([calls[0].op, calls[0].username, calls[0].password], ["getUserData", "ke0tse", "pw"]);
	await assert.rejects(rrCall(BASE, "getUserData", {}, { username: "x", password: "bad" }, f), (e) => e.code === "rr_login");
	await assert.rejects(rrCall(null, "getUserData", {}, CREDS, f), (e) => e.code === "rr_service");
	const down = async () => new Response('{"detail":"RadioReference isn\'t set up"}', { status: 503 });
	await assert.rejects(rrCall(BASE, "getUserData", {}, CREDS, down), (e) => e.code === "rr_service");
	const off = async () => { throw new TypeError("offline"); };
	await assert.rejects(rrCall(BASE, "getUserData", {}, CREDS, off), (e) => e.code === "rr_network");
});

test("a ZIP code gives the county's systems, then the state's, each once", async () => {
	const { f } = fakeService();
	const near = await rrNear(BASE, 79901, CREDS, f);
	assert.equal(near.city, "El Paso");
	assert.equal(near.state, "Texas");
	assert.deepEqual(near.systems.map((s) => [s.sid, s.where]), [[7417, "county"], [9, "state"]]);
});

test("system types: P25 and DMR Tier III, nothing else", () => {
	assert.equal(rrKind("Project 25 Phase II"), RR_P25);
	assert.equal(rrKind("Project 25 Phase I"), RR_P25);
	assert.equal(rrKind("DMR Tier III"), RR_T3);
	assert.equal(rrKind("DMR Capacity Plus"), null);
	assert.equal(rrKind("Motorola Type II Smartnet"), null);
	assert.equal(rrKind("EDACS Standard"), null);
});

test("a system comes back as the CSV import's talkgroups and sites, and imports", async () => {
	const { f } = fakeService();
	const sys = await rrSystem(BASE, 7417, CREDS, f);
	assert.equal(sys.name, "El Paso P25 & Co");
	assert.equal(sys.type, RR_P25);
	assert.equal(sys.wacn, 0xBEE00);
	assert.equal(sys.sysid, 0x3A1);
	assert.deepEqual(sys.talkgroups.map((t) => [t.id, t.mode, t.category]), [[101, "D", "Police"], [102, "DE", "Police"], [201, "T", "Fire"]]);
	assert.equal(sys.talkgroups[2].tag, "Fire Dispatch");
	assert.deepEqual(sys.sites[0].freqs.map((x) => [x.hz, x.control, x.alternate, x.lcn]),
		[[851012500, true, false, 1], [851512500, false, true, 2], [852012500, false, false, 3]]);
	assert.equal(sys.sites[0].nac, 0x3A1);
	const m = empty();
	const r = importRr(m, { type: sys.type, name: sys.name.slice(0, 16), talkgroups: sys.talkgroups, sites: sys.sites, categories: null,
		wacn: sys.wacn, sysid: sys.sysid });
	assert.equal(r.counts.contacts, 2, "the encrypted talkgroup stays out");
	assert.equal(r.system.fields.wacn, 0xBEE00);
	assert.deepEqual(r.system.entries.filter((e) => e.control).map((e) => e.rxHz), [851012500, 851512500]);
});

test("the login: the user name kept when asked, the password only for the page", () => {
	const store = new Map();
	globalThis.localStorage = { getItem: (k) => store.get(k) ?? null, setItem: (k, v) => store.set(k, v), removeItem: (k) => store.delete(k) };
	rrForget();
	assert.deepEqual(rrLogin(), { username: "", password: "" });
	rrRemember({ username: "ke0tse", password: "pw" }, true);
	assert.deepEqual(rrLogin(), { username: "ke0tse", password: "pw" });
	assert.ok(![...store.values()].includes("pw"), "the password is never stored");
	rrForget();
	assert.deepEqual(rrLogin(), { username: "ke0tse", password: "" });
	rrRemember({ username: "ke0tse", password: "pw" }, false);
	rrForget();
	assert.deepEqual(rrLogin(), { username: "", password: "" });
	delete globalThis.localStorage;
});
