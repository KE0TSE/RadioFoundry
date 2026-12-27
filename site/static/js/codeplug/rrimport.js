// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// A trunked system from RadioReference.com's CSV downloads (docs/user/codeplug-editor.md "From RadioReference"): the
// talkgroups file ("Download CSV File of All Talkgroups") and the sites file ("... All Sites and Frequencies"), both
// for Premium subscribers on a system's page. They become a P25 trunked (type 3) or DMR Tier III (type 1) system,
// listen only, with its sites and control channels, the talkgroups as group contacts, RX group lists by category,
// channels on the system and a zone, in the editor's model. Nothing here talks to RadioReference.

import { parse } from "./csv.js";
import { LIMITS } from "./records.js";
import { MODE_LIMITS, newSystem, setKind, standIn } from "./channelmodes.js";
import { newChannel, newContact, assignNumbers } from "./model.js";

export class RrError extends Error {
	constructor(code, params = {}) {
		super(code);
		this.code = code;
		this.params = params;
	}
}

export const RR_P25 = 3, RR_T3 = 1;	// the system types an import makes
const KIND = { [RR_P25]: 3, [RR_T3]: 1 };	// their channels' kinds
const P25_TG_MAX = 0xFFFF, DMR_TG_MAX = 16777215;

const norm = (s) => String(s ?? "").trim().toLowerCase().replace(/[^a-z0-9]+/g, " ").trim();
const col = (head, ...names) => head.findIndex((h) => names.includes(norm(h)));

// "talkgroups", "sites" or null: which RadioReference file the text is, by its header row
export function detectRr(text) {
	const rows = parse(text);
	const head = rows[0] ?? [];
	if (col(head, "decimal", "dec") >= 0 && col(head, "alpha tag") >= 0) return "talkgroups";
	if (col(head, "site dec", "site") >= 0 && col(head, "rfss") >= 0 && col(head, "frequencies", "frequency") >= 0) return "sites";
	return null;
}

// The talkgroups file: [{id, alpha, mode, description, tag, category}], in file order. Mode as RadioReference writes it:
// D digital, T TDMA (P25 phase 2), A analog, M mixed, E added: encrypted
export function parseRrTalkgroups(text) {
	const rows = parse(text);
	const head = rows[0] ?? [];
	const iDec = col(head, "decimal", "dec"), iAlpha = col(head, "alpha tag");
	if (iDec < 0 || iAlpha < 0) throw new RrError("not_talkgroups");
	const iMode = col(head, "mode"), iDesc = col(head, "description"), iTag = col(head, "tag"), iCat = col(head, "category");
	const out = [];
	for (const r of rows.slice(1)) {
		const id = Number(String(r[iDec] ?? "").trim());
		if (!Number.isInteger(id) || id <= 0) continue;
		out.push({
			id, alpha: String(r[iAlpha] ?? "").trim(), mode: String(iMode >= 0 ? r[iMode] ?? "" : "D").trim().toUpperCase() || "D",
			description: iDesc >= 0 ? String(r[iDesc] ?? "").trim() : "", tag: iTag >= 0 ? String(r[iTag] ?? "").trim() : "",
			category: (iCat >= 0 ? String(r[iCat] ?? "").trim() : "") || "Talkgroups",
		});
	}
	if (!out.length) throw new RrError("no_talkgroups");
	return out;
}

const FREQ = /^(?:(\d{1,4})\s+)?(\d{2,4}(?:\.\d{1,6})?)\s*([ca]?)$/i;

// The sites file: [{rfss, site, nac, name, county, freqs: [{hz, control, alternate, lcn}]}]. A frequency marked c is
// the site's control channel, a an alternate one; the columns after the first frequency column are frequencies too
export function parseRrSites(text) {
	const rows = parse(text);
	const head = rows[0] ?? [];
	const iRfss = col(head, "rfss"), iSite = col(head, "site dec", "site"), iF = col(head, "frequencies", "frequency");
	if (iSite < 0 || iF < 0) throw new RrError("not_sites");
	const iNac = col(head, "site nac", "nac"), iName = col(head, "description", "name"), iCounty = col(head, "county name", "county");
	const out = [];
	for (const r of rows.slice(1)) {
		const site = parseInt(String(r[iSite] ?? "").trim(), 10);
		if (!Number.isInteger(site)) continue;
		const freqs = [];
		for (const cell of r.slice(iF)) {
			const m = FREQ.exec(String(cell ?? "").trim());
			if (!m) continue;
			const hz = Math.round(Number(m[2]) * 1e6);
			if (hz < 30e6 || hz > 1e9) continue;
			freqs.push({ hz, control: m[3].toLowerCase() === "c", alternate: m[3].toLowerCase() === "a", lcn: m[1] ? Number(m[1]) : null });
		}
		const rfss = iRfss >= 0 ? parseInt(String(r[iRfss] ?? "").trim(), 10) : NaN;
		const nac = iNac >= 0 ? parseInt(String(r[iNac] ?? "").trim(), 16) : NaN;
		out.push({ rfss: Number.isInteger(rfss) ? rfss : null, site, nac: Number.isInteger(nac) ? nac : null,
			name: iName >= 0 ? String(r[iName] ?? "").trim() : "", county: iCounty >= 0 ? String(r[iCounty] ?? "").trim() : "", freqs });
	}
	if (!out.length) throw new RrError("no_sites");
	return out;
}

// Whether a talkgroup of this mode is one the radio can hear on a system of this type (why not: the note's code)
export function tgSkip(tg, type) {
	const m = tg.mode;
	if (m.includes("E")) return "encrypted";
	if (m.startsWith("A")) return "analog";
	return null;	// D and T: phase 2 (TDMA) is received too (docs/spec/p25-phase2.md)
}

const cut = (s, n = LIMITS.name) => String(s).slice(0, n).trim();

// Lists of at most n
const chunks = (list, n) => Array.from({ length: Math.ceil(list.length / n) }, (_, i) => list.slice(i * n, (i + 1) * n));
const numbered = (name, i, count) => (count > 1 ? cut(name, LIMITS.name - String(i + 1).length - 1) + " " + (i + 1) : cut(name));

// The system's entries for the picked sites (P25: a site entry and its control channels; DMR Tier III: the sites'
// channels by LCN, the control ones marked). At most room entries
function siteEntries(type, sites, room, note) {
	const out = [];
	if (type === RR_P25) {
		sites.slice(0, 255).forEach((s, g) => {
			const ctl = s.freqs.filter((f) => f.control || f.alternate);
			const want = 1 + (ctl.length || 0);
			if (out.length + want > room) return note("sites_left_out");
			out.push({ cls: 1, group: g, flags: 0, rfss: s.rfss != null && s.rfss <= 254 ? s.rfss : null, site: s.site <= 254 ? s.site : null, raw: null });
			// the primary first: c before a
			for (const f of [...ctl].sort((a, b) => Number(b.control) - Number(a.control)))
				out.push({ cls: 0, group: g, flags: 0, control: true, iden: 0, chanNo: 0, rxHz: f.hz, txHz: 0, raw: null });
			if (!ctl.length) note("site_no_control");
		});
		return out;
	}
	for (const s of sites) {
		s.freqs.forEach((f, i) => {
			if (out.length >= room) return note("sites_left_out");
			out.push({ cls: 0, group: 0xFF, flags: 0, control: f.control, chan: f.lcn ?? i + 1, rxHz: f.hz, txHz: 0, cc: null, raw: null });
		});
	}
	return out;
}

// Bring a system into model m. opts: {type: RR_P25 | RR_T3, name, talkgroups (parseRrTalkgroups), sites
// (parseRrSites, picked ones; may be empty), categories: Set of the categories to bring in (null: all), layout:
// "category" (a channel per category, listening to its talkgroups) or "talkgroup" (one per talkgroup), wacn, sysid,
// ccNac (P25; null = any)}. Returns {system, counts: {contacts, reused, rxLists, channels, zones, entries}, notes}.
// The system and its channels are listen only. Throws RrError when nothing fits
export function importRr(m, opts) {
	const { type, layout = "category" } = opts;
	if (type !== RR_P25 && type !== RR_T3) throw new RrError("type");
	const notes = new Map();
	const note = (code) => notes.set(code, (notes.get(code) || 0) + 1);
	const max = type === RR_P25 ? P25_TG_MAX : DMR_TG_MAX;
	// the talkgroups the radio can hear, in the picked categories
	const tgs = [];
	for (const tg of opts.talkgroups) {
		if (opts.categories && !opts.categories.has(tg.category)) continue;
		const why = tgSkip(tg, type) || (tg.id > max ? "tg_range" : null);
		if (why) note(why);
		else tgs.push(tg);
	}
	if (!tgs.length) throw new RrError("nothing", { notes: [...notes].map(([code, n]) => ({ code, n })) });
	if (m.systems.length >= MODE_LIMITS.systems) throw new RrError("systems_full");

	// the system, listen only
	const s = newSystem(m, type, cut(opts.name || "RadioReference"));
	s.tx = false;
	if (type === RR_P25) Object.assign(s.fields, { wacn: opts.wacn ?? null, sysid: opts.sysid ?? null, ccNac: opts.ccNac ?? null, skipEnc: true });
	const usedEntries = m.systems.reduce((n, x) => n + x.entries.length, 0);
	s.entries = siteEntries(type, opts.sites ?? [], MODE_LIMITS.entries - usedEntries, note);
	if (!s.entries.some((e) => e.control)) note("no_control");
	m.systems.push(s);
	assignNumbers(m.systems, MODE_LIMITS.systems);

	// the talkgroups as group contacts: one the codeplug has already (the same ID) is used again
	let made = 0, reused = 0;
	const contactOf = new Map();
	for (const tg of tgs) {
		let c = m.contacts.find((x) => x.type === "group" && x.id === tg.id);
		if (c) reused++;
		else {
			if (m.contacts.length >= LIMITS.contacts) {
				note("contacts_full");
				continue;
			}
			c = newContact({ name: cut(tg.alpha || tg.description || String(tg.id)), id: tg.id, type: "group" });
			m.contacts.push(c);
			made++;
		}
		contactOf.set(tg, c);
	}
	assignNumbers(m.contacts, LIMITS.contacts);
	const heard = tgs.filter((tg) => contactOf.has(tg));

	// channels: by category, each with its RX list (32 talkgroups a list), or one per talkgroup
	const plans = [];
	if (layout === "talkgroup") {
		for (const tg of heard) plans.push({ name: cut(contactOf.get(tg).name), contact: contactOf.get(tg), list: null });
	} else {
		const cats = [...new Set(heard.map((tg) => tg.category))];
		for (const cat of cats) {
			const parts = chunks(heard.filter((tg) => tg.category === cat).map((tg) => contactOf.get(tg)), LIMITS.rxListContacts);
			parts.forEach((part, i) => plans.push({ name: numbered(cat, i, parts.length), contact: part[0], list: part }));
		}
	}
	const lists = [], channels = [];
	for (const p of plans) {
		if (m.channels.length >= LIMITS.channels) {
			note("channels_full");
			break;
		}
		let list = null;
		if (p.list) {
			if (m.rxLists.length >= LIMITS.rxLists) note("rx_lists_full");
			else {
				list = { number: null, name: p.name, contacts: p.list };
				m.rxLists.push(list);
				lists.push(list);
			}
		}
		const c = newChannel({ name: p.name, contact: p.contact, rxList: list, rxOnly: true });
		m.channels.push(c);
		setKind(m, c, KIND[type]);
		c.system = s;
		c.tagTx = false;
		Object.assign(c, standIn(m, c));
		channels.push(c);
	}
	assignNumbers(m.rxLists, LIMITS.rxLists);
	assignNumbers(m.channels, LIMITS.channels);

	// a zone named after the system: 80 channels a zone
	const zoneParts = chunks(channels, LIMITS.zoneChannels);
	let zones = 0;
	zoneParts.forEach((part, i) => {
		if (m.zones.length >= LIMITS.zones) return note("zones_full");
		m.zones.push({ name: numbered(s.name, i, zoneParts.length), channels: part, slot: null });
		zones++;
	});
	return {
		system: s,
		counts: { contacts: made, reused, rxLists: lists.length, channels: channels.length, zones, entries: s.entries.length },
		notes: [...notes].map(([code, n]) => ({ code, n })),
	};
}

// The categories of a talkgroups file, each with how many talkgroups the radio can hear on this type
export function rrCategories(talkgroups, type) {
	const out = new Map();
	for (const tg of talkgroups) {
		const c = out.get(tg.category) ?? { name: tg.category, heard: 0, total: 0 };
		c.total++;
		if (!tgSkip(tg, type)) c.heard++;
		out.set(tg.category, c);
	}
	return [...out.values()];
}
