// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// The RadioReference.com Web Service (SOAP), for "From RadioReference" (editor/rrpart.js): a member's own Premium
// login, through the MM ComTech build service (tools/fork_build/worker, POST /v1/rr), which adds the site's application
// key. A system's details, sites and talkgroups come back in the shapes the CSV import makes (rrimport.js), so the
// same import builds the system. The answers are SOAP XML: a small reader here, so this runs in Node's tests too.

import { RrError, RR_P25, RR_T3 } from "./rrimport.js";

// --- XML ---

const ENT = { lt: "<", gt: ">", amp: "&", quot: '"', apos: "'" };
const unent = (s) => s.replace(/&(#x[0-9a-f]+|#\d+|[a-z]+);/gi, (m, e) => {
	if (e[0] === "#") {
		const n = e[1] === "x" || e[1] === "X" ? parseInt(e.slice(2), 16) : parseInt(e.slice(1), 10);
		return Number.isFinite(n) ? String.fromCodePoint(n) : m;
	}
	return ENT[e] ?? m;
});

// The document as a tree: {name (no prefix), array (a SOAP array), children: [...], text}
export function parseXml(xml) {
	const root = { name: "#root", children: [], text: "" };
	const stack = [root];
	const re = /<!\[CDATA\[([\s\S]*?)\]\]>|<!--[\s\S]*?-->|<\?[\s\S]*?\?>|<(\/?)([A-Za-z_][\w.:-]*)((?:\s+[^\s=/>]+\s*=\s*(?:"[^"]*"|'[^']*'))*)\s*(\/?)>|([^<]+)/g;
	let m;
	while ((m = re.exec(xml))) {
		const top = stack[stack.length - 1];
		if (m[1] !== undefined) top.text += m[1];
		else if (m[6] !== undefined) top.text += unent(m[6]);
		else if (m[3]) {
			const name = m[3].replace(/^.*:/, "");
			if (m[2]) {
				if (stack.length > 1) stack.pop();
			} else {
				const el = { name, array: /arrayType\s*=/.test(m[4] || ""), children: [], text: "" };
				top.children.push(el);
				if (!m[5]) stack.push(el);
			}
		}
	}
	return root;
}

// An element as plain data: a SOAP array (children named item) is an array, an element with children an object, a
// leaf its trimmed text
export function plain(el) {
	if (!el) return null;
	if (el.array || (el.children.length && el.children.every((c) => c.name === "item"))) return el.children.map(plain);
	if (!el.children.length) return el.text.trim();
	const o = {};
	for (const c of el.children) o[c.name] = plain(c);
	return o;
}

const find = (el, name) => {
	if (el.name === name) return el;
	for (const c of el.children) {
		const f = find(c, name);
		if (f) return f;
	}
	return null;
};

// The return of a SOAP answer to op, as plain data
export function soapReturn(xml, op) {
	const resp = find(parseXml(xml), `${op}Response`);
	if (!resp) throw new RrError("rr_answer");
	return plain(resp.children[0]) ?? null;
}

const list = (v) => (Array.isArray(v) ? v : v && typeof v === "object" ? [v] : []);
const int = (v) => {
	const n = parseInt(String(v ?? "").trim(), 10);
	return Number.isFinite(n) ? n : null;
};

// --- The service ---

// The build service's RadioReference call (base: fork-builds.json's api, which ends in /v1/): the return, plain.
// creds {username, password}. Faults are RrErrors: code
// "rr_login" (a wrong login or no Premium subscription), "rr_fault" (another; params.detail RadioReference's words),
// "rr_service" (no service, or it isn't set up), "rr_network"
export async function rrCall(base, op, params, creds, fetchImpl = globalThis.fetch) {
	if (!base) throw new RrError("rr_service");
	let r;
	try {
		r = await fetchImpl(`${base}rr`, { method: "POST", headers: { "Content-Type": "application/json" },
			body: JSON.stringify({ op, params, username: creds.username, password: creds.password }) });
	} catch {
		throw new RrError("rr_network");
	}
	const text = await r.text();
	if (!r.ok) {
		let j = null;
		try {
			j = JSON.parse(text);
		} catch { /* not JSON */ }
		if (r.status === 503 || r.status === 404) throw new RrError("rr_service");
		if (r.status === 429) throw new RrError("rr_busy");
		if (j?.fault === "AUTH" || /password|subscri|premium/i.test(j?.detail || "")) throw new RrError("rr_login", { detail: j?.detail || "" });
		throw new RrError("rr_fault", { detail: j?.detail || `HTTP ${r.status}` });
	}
	return soapReturn(text, op);
}

// The member's account: {username, expires}
export async function rrUser(base, creds, fetchImpl) {
	const u = await rrCall(base, "getUserData", {}, creds, fetchImpl);
	return { username: u?.username || creds.username, expires: u?.subExpireDate || "" };
}

const trsRow = (x) => ({ sid: int(x.sid), name: x.sName || "", type: int(x.sType), city: x.sCity || "" });

// The trunked systems near a ZIP code: the county's, then the state's. {city, county, state, systems: [{sid, name,
// type, city, where: "county" | "state"}]}
export async function rrNear(base, zip, creds, fetchImpl) {
	const z = await rrCall(base, "getZipcodeInfo", { zipcode: zip }, creds, fetchImpl);
	const ctid = int(z?.ctid), stid = int(z?.stid);
	if (!ctid && !stid) throw new RrError("rr_zip");
	const county = ctid ? await rrCall(base, "getCountyInfo", { ctid }, creds, fetchImpl) : null;
	const state = stid ? await rrCall(base, "getStateInfo", { stid }, creds, fetchImpl) : null;
	const seen = new Set(), systems = [];
	for (const [where, src] of [["county", county], ["state", state]]) {
		for (const x of list(src?.trsList)) {
			const row = trsRow(x);
			if (!row.sid || seen.has(row.sid)) continue;
			seen.add(row.sid);
			systems.push({ ...row, where });
		}
	}
	return { city: z?.city || "", county: county?.countyName || "", state: state?.stateName || "", systems };
}

// A RadioReference system type's description as an import's type: P25 trunked or DMR Tier III; null for the others
// (Motorola, EDACS, LTR, NXDN, Capacity Plus...: this editor doesn't build them)
export function rrKind(descr) {
	const d = String(descr || "");
	if (/project\s*25|\bp25\b/i.test(d)) return RR_P25;
	if (/tier\s*(iii|3)/i.test(d) || /^dmr\b/i.test(d) && !/capacity|connect|linked/i.test(d)) return RR_T3;
	return null;
}

// A site as parseRrSites makes it. RadioReference marks a control channel's use with c or d (dedicated) and an
// alternate one with a
export function rrSite(x) {
	const freqs = [];
	for (const f of list(x.siteFreqs)) {
		const mhz = Number(f.freq);
		if (!Number.isFinite(mhz)) continue;
		const hz = Math.round(mhz * 1e6);
		if (hz < 30e6 || hz > 1e9) continue;
		const use = String(f.use || "").trim().toLowerCase();
		freqs.push({ hz, control: /^[cd]/.test(use), alternate: /^a/.test(use), lcn: int(f.lcn) });
	}
	const nac = parseInt(String(x.nac || "").trim(), 16);
	return { rfss: int(x.rfss), site: int(x.siteNumber) ?? 0, nac: Number.isInteger(nac) ? nac : null, name: x.siteDescr || "",
		county: x.siteCt || "", freqs };
}

// A talkgroup as parseRrTalkgroups makes it. A fully encrypted one (enc 2) is marked E whatever its mode says
export function rrTalkgroup(x, cats) {
	let mode = String(x.tgMode || "D").trim().toUpperCase() || "D";
	if (int(x.enc) === 2 && !mode.includes("E")) mode += "E";
	const tag = list(x.tags)[0];
	return { id: int(x.tgDec) ?? 0, alpha: x.tgAlpha || "", mode, description: x.tgDescr || "", tag: tag?.tagDescr || "",
		category: cats.get(int(x.tgCid)) || "Talkgroups" };
}

// A system, ready for importRr: {sid, name, typeDescr, type (RR_P25, RR_T3 or null), wacn, sysid (numbers or null),
// talkgroups, sites}
export async function rrSystem(base, sid, creds, fetchImpl) {
	const call = (op, params) => rrCall(base, op, params, creds, fetchImpl);
	const d = await call("getTrsDetails", { sid });
	if (!d || typeof d !== "object") throw new RrError("rr_no_system", { sid });
	const types = list(await call("getTrsType", { id: int(d.sType) ?? 0 }));
	const typeDescr = types.find((x) => int(x.sType) === int(d.sType))?.sTypeDescr || types[0]?.sTypeDescr || "";
	const [sites, cats, tgs] = [await call("getTrsSites", { sid }), await call("getTrsTalkgroupCats", { sid }),
		await call("getTrsTalkgroups", { sid, tgCid: 0, tgTag: 0, tgDec: 0 })];
	const catNames = new Map(list(cats).map((c) => [int(c.tgCid), c.tgCname || "Talkgroups"]));
	const id = list(d.sysid)[0] || {};
	const hex = (v, max) => {
		const n = parseInt(String(v ?? "").trim(), 16);
		return Number.isInteger(n) && n >= 0 && n <= max ? n : null;
	};
	return {
		sid, name: d.sName || `System ${sid}`, typeDescr, type: rrKind(typeDescr),
		wacn: hex(id.wacn, 0xFFFFF), sysid: hex(id.sysid, 0xFFF),
		talkgroups: list(tgs).map((x) => rrTalkgroup(x, catNames)).filter((t) => t.id > 0),
		sites: list(sites).map(rrSite),
	};
}

// The member's login for this page: the user name kept in the browser when asked, the password only in memory
const KEEP = "rfoundry-rr-user";
let session = null;
export function rrLogin() {
	if (session) return { ...session };
	let username = "";
	try {
		username = globalThis.localStorage?.getItem(KEEP) || "";
	} catch { /* storage refused */ }
	return { username, password: "" };
}
export function rrRemember(creds, keepName) {
	session = { username: creds.username, password: creds.password };
	try {
		if (keepName) globalThis.localStorage?.setItem(KEEP, creds.username);
		else globalThis.localStorage?.removeItem(KEEP);
	} catch { /* storage refused */ }
}
export function rrForget() {
	session = null;
}
