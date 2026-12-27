// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// Repeaters from RepeaterBook (docs/user/04-programming.md "Repeaters from RepeaterBook"): the Channels tab's button
// opens a search of RepeaterBook.com through the MM ComTech build service (tools/fork_build/worker, POST /v1/rb), which
// holds the API token and every limit RepeaterBook approved. One search per press of Search, nearby (25 miles, 50 at
// most) or one county, at most 100 repeaters. The results live only in this page's memory: Clear results, a new
// search, a reload or closing the page drops them; nothing is saved to the browser. The repeaters the user ticks
// become channels in a new zone. "Data courtesy of RepeaterBook.com" with a link sits in the search, at the top of the
// results, on each result (its RepeaterBook page), in every no-results and error message, and on the Channels and
// Zones tabs while a zone from RepeaterBook is in the codeplug.

import { register } from "./extensions.js";
import { loadForkBuilds, forkApi } from "../flasher/forkbuilds.js";
import { setKind } from "../codeplug/channelmodes.js";
import { offeredKinds } from "../codeplug/modes.js";
import { parseTone } from "../codeplug/fields.js";
import { LIMITS } from "../codeplug/records.js";

export const RB_CREDIT = "Data courtesy of RepeaterBook.com";
export const RB_HOME = "https://www.repeaterbook.com/";
const KIND_P25 = 2, KIND_NXDN = 4;
const ZONE = "RepeaterBook";

// The US states by FIPS code, for the county search (RepeaterBook's state_id)
export const RB_STATES = [["01", "Alabama"], ["02", "Alaska"], ["04", "Arizona"], ["05", "Arkansas"], ["06", "California"], ["08", "Colorado"],
	["09", "Connecticut"], ["10", "Delaware"], ["11", "District of Columbia"], ["12", "Florida"], ["13", "Georgia"], ["15", "Hawaii"], ["16", "Idaho"],
	["17", "Illinois"], ["18", "Indiana"], ["19", "Iowa"], ["20", "Kansas"], ["21", "Kentucky"], ["22", "Louisiana"], ["23", "Maine"], ["24", "Maryland"],
	["25", "Massachusetts"], ["26", "Michigan"], ["27", "Minnesota"], ["28", "Mississippi"], ["29", "Missouri"], ["30", "Montana"], ["31", "Nebraska"],
	["32", "Nevada"], ["33", "New Hampshire"], ["34", "New Jersey"], ["35", "New Mexico"], ["36", "New York"], ["37", "North Carolina"],
	["38", "North Dakota"], ["39", "Ohio"], ["40", "Oklahoma"], ["41", "Oregon"], ["42", "Pennsylvania"], ["44", "Rhode Island"], ["45", "South Carolina"],
	["46", "South Dakota"], ["47", "Tennessee"], ["48", "Texas"], ["49", "Utah"], ["50", "Vermont"], ["51", "Virginia"], ["53", "Washington"],
	["54", "West Virginia"], ["55", "Wisconsin"], ["56", "Wyoming"], ["60", "American Samoa"], ["66", "Guam"], ["69", "Northern Mariana Islands"],
	["72", "Puerto Rico"], ["78", "U.S. Virgin Islands"]];
const STATE_ABBR = { AL: "01", AK: "02", AZ: "04", AR: "05", CA: "06", CO: "08", CT: "09", DE: "10", DC: "11", FL: "12", GA: "13", HI: "15", ID: "16",
	IL: "17", IN: "18", IA: "19", KS: "20", KY: "21", LA: "22", ME: "23", MD: "24", MA: "25", MI: "26", MN: "27", MS: "28", MO: "29", MT: "30", NE: "31",
	NV: "32", NH: "33", NJ: "34", NM: "35", NY: "36", NC: "37", ND: "38", OH: "39", OK: "40", OR: "41", PA: "42", RI: "44", SC: "45", SD: "46",
	TN: "47", TX: "48", UT: "49", VT: "50", VA: "51", WA: "53", WV: "54", WI: "55", WY: "56", PR: "72" };

// A repeater's own page on RepeaterBook.com, or the home page when its IDs aren't what they should be
export function rbDetailUrl(r) {
	return /^[A-Z0-9]{1,4}$/.test(String(r.stateId ?? "")) && /^\d{1,9}$/.test(String(r.id ?? ""))
		? `${RB_HOME}repeaters/details.php?state_id=${r.stateId}&ID=${r.id}` : RB_HOME;
}

// --- Where: a ZIP code, a city, coordinates, or the device's location ---

export class RbError extends Error {
	constructor(code, params = {}) {
		super(code);
		this.code = code;
		this.params = params;
	}
}

// "38.83, -104.82" as coordinates; anything else is a place to look up
export function parseCoords(text) {
	const m = /^\s*(-?\d{1,2}(?:\.\d+)?)\s*[, ]\s*(-?\d{1,3}(?:\.\d+)?)\s*$/.exec(text);
	if (!m) return null;
	const lat = Number(m[1]), lng = Number(m[2]);
	return Math.abs(lat) <= 90 && Math.abs(lng) <= 180 ? { lat, lng } : null;
}

// A ZIP code (api.zippopotam.us) or a city, optionally ", ST" (Open-Meteo's geocoder) to coordinates. These lookups
// see only the place typed; RepeaterBook never does
export async function rbGeocode(text, fetchImpl = globalThis.fetch) {
	const s = String(text ?? "").trim();
	const c = parseCoords(s);
	if (c) return { ...c, where: `${c.lat.toFixed(3)}, ${c.lng.toFixed(3)}` };
	try {
		if (/^\d{5}$/.test(s)) {
			const r = await fetchImpl(`https://api.zippopotam.us/us/${s}`);
			if (r.status === 404) throw new RbError("place_unknown", { place: s });
			const j = await r.json();
			const p = j.places?.[0];
			if (!p) throw new RbError("place_unknown", { place: s });
			return { lat: Number(p.latitude), lng: Number(p.longitude), where: `${p["place name"]}, ${p["state abbreviation"]} ${s}` };
		}
		const m = /^(.{2,60}?)(?:,\s*([A-Za-z]{2}))?$/.exec(s);
		if (!m) throw new RbError("place_needed");
		const r = await fetchImpl(`https://geocoding-api.open-meteo.com/v1/search?name=${encodeURIComponent(m[1].trim())}&count=10&language=en&countryCode=US`);
		const j = await r.json();
		const want = m[2] ? STATE_ABBR[m[2].toUpperCase()] : null;
		const list = (j.results || []).filter((x) => !want || x.admin1_id && stateOf(x) === want);
		const p = list[0];
		if (!p) throw new RbError("place_unknown", { place: s });
		return { lat: p.latitude, lng: p.longitude, where: [p.name, p.admin1].filter(Boolean).join(", ") };
	} catch (e) {
		if (e instanceof RbError) throw e;
		throw new RbError("place_network");
	}
}
const stateOf = (x) => {
	const name = String(x.admin1 || "").toLowerCase();
	return RB_STATES.find(([, n]) => n.toLowerCase() === name)?.[0] ?? null;
};

// --- The build service ---

let serviceBase;
const service = async (root) => (serviceBase ??= loadForkBuilds(root).then((f) => forkApi(f)).catch(() => null));

let configHeld = null;
export async function rbConfig(base, fetchImpl = globalThis.fetch) {
	if (!base) throw new RbError("service");
	if (configHeld?.base === base) return configHeld.cfg;
	let r;
	try {
		r = await fetchImpl(`${base}rb/config`, { cache: "no-store" });
	} catch {
		throw new RbError("network");
	}
	if (!r.ok) throw new RbError("service");
	const cfg = await r.json();
	configHeld = { base, cfg };
	return cfg;
}

// One search: {type, lat, lng, radius, state, county, band, mode, turnstile} -> {count, results}. Refusals come back
// as RbError with the service's code and, when it said, how long to wait
export async function rbSearch(base, query, fetchImpl = globalThis.fetch) {
	if (!base) throw new RbError("service");
	let r;
	try {
		r = await fetchImpl(`${base}rb`, { method: "POST", cache: "no-store", headers: { "Content-Type": "application/json" }, body: JSON.stringify(query) });
	} catch {
		throw new RbError("network");
	}
	let j = null;
	try {
		j = await r.json();
	} catch { /* below */ }
	if (!r.ok || !j) throw new RbError(j?.code || (r.status === 404 ? "service" : "error"), { retryS: j?.retryS ?? null, detail: j?.detail || "" });
	return { count: j.count ?? 0, results: Array.isArray(j.results) ? j.results : [] };
}

// --- Into the codeplug ---

const hz = (mhz) => {
	const v = Number(mhz);
	return Number.isFinite(v) && v > 0 ? Math.round(v * 1e5) * 10 : null;
};
// RepeaterBook's PL and TSQ: a CTCSS tone ("107.2") or a DCS code ("D023", "023"); "CSQ" or empty: none
const rbTone = (v) => {
	const s = String(v ?? "").trim().toUpperCase();
	if (!s || s === "CSQ") return "";
	const t = parseTone(/^\d{3}$/.test(s) && !s.includes(".") && Number(s) < 300 ? `D${s}` : s);
	return t ?? "";
};
const nacOf = (v) => {
	const s = String(v ?? "").trim().replace(/^\$|^0x/i, "");
	return /^[0-9a-f]{1,3}$/i.test(s) ? parseInt(s, 16) : null;
};
const ranOf = (v) => {
	const n = Number(String(v ?? "").trim());
	return Number.isInteger(n) && n >= 0 && n <= 63 ? n : null;
};

// The modes a result is on: FM, DMR, P25, NXDN (FM when it names no mode at all)
export function rbModes(r) {
	const out = [];
	if (r.fm) out.push("fm");
	if (r.dmr) out.push("dmr");
	if (r.p25) out.push("p25");
	if (r.nxdn) out.push("nxdn");
	return out.length ? out : ["fm"];
}

const baseChannel = () => ({
	number: null, name: "", rxHz: 0, txHz: 0, mode: "fm", power: 9, tot: 0, rxTone: "", txTone: "", bw: 25, rxOnly: false, allSkip: false,
	zoneSkip: false, vox: false, squelch: 0, colorCode: 1, timeslot: 1, contact: null, rxList: null, aprs: null, dmrId: 0, noBeep: false,
	noEco: false, dmo: false, roam: false, aliasTs1: 0, aliasTs2: 0, useLocation: false, lat: 0, lon: 0, sfr: false, sfrA: 0, sfrB: 0,
	toneBurst: false, acceptBadCrc: false,
});

// The ticked repeaters as channels in new zones named RepeaterBook (then RepeaterBook 2, ...): one channel per mode
// the repeater runs and the radio has. {features, bands} as the editor knows them (null: no radio). Returns
// {counts: {channels, zones}, notes: [{code, n}], zones}; nothing changes when no channel could be made
export function addRepeaters(m, picked, { features = null, bands = null } = {}) {
	const notes = new Map();
	const note = (code, n = 1) => notes.set(code, (notes.get(code) || 0) + n);
	const kinds = new Set(offeredKinds(m, features).map((k) => k.id));
	const inBand = (f) => !bands || bands.some(([lo, hi]) => f >= lo && f <= hi);
	const used = new Set(m.channels.map((c) => c.number));
	let next = 1;
	const number = () => {
		while (used.has(next)) next++;
		used.add(next);
		return next;
	};
	const names = new Set(m.channels.map((c) => c.name));
	const made = [];
	for (const r of picked) {
		const rx = hz(r.freq), tx = hz(r.input) ?? rx;
		if (!rx) {
			note("bad_frequency");
			continue;
		}
		if (!inBand(rx) || !inBand(tx)) {
			note("out_of_band");
			continue;
		}
		for (const mode of rbModes(r)) {
			if ((mode === "p25" && !kinds.has(KIND_P25)) || (mode === "nxdn" && !kinds.has(KIND_NXDN))) {
				note(`no_${mode}`);
				continue;
			}
			if (m.channels.length + made.length >= LIMITS.channels) {
				note("too_many_channels");
				break;
			}
			const c = Object.assign(baseChannel(), { rxHz: rx, txHz: tx });
			const tag = { fm: "", dmr: " D", p25: " P", nxdn: " N" }[mode];
			const call = String(r.call || "RPT").toUpperCase().replace(/[^A-Z0-9/]/g, "").slice(0, 8);
			let name = `${call} ${(rx / 1e6).toFixed(3).replace(/0+$/, "").replace(/\.$/, "")}`.slice(0, LIMITS.name - tag.length) + tag;
			for (let i = 2; names.has(name); i++) name = `${name.slice(0, LIMITS.name - 2)}~${i}`.slice(0, LIMITS.name);
			names.add(name);
			c.name = name;
			if (mode === "fm") {
				c.txTone = rbTone(r.pl);
				c.rxTone = rbTone(r.tsq);
			} else if (mode === "dmr") {
				c.mode = "dmr";
				const cc = Number(r.cc);
				if (Number.isInteger(cc) && cc >= 0 && cc <= 15) c.colorCode = cc;
				else note("no_color_code");
				note("dmr_talkgroup");
			} else {
				c.mode = "fm";
				setKind(m, c, mode === "p25" ? KIND_P25 : KIND_NXDN);
				if (mode === "p25") {
					const nac = nacOf(r.nac);
					if (nac != null) c.params.rxNac = c.params.txNac = nac;
					else note("no_nac");
				} else {
					const ran = ranOf(r.ran);
					if (ran != null) c.params.rxRan = c.params.txRan = ran;
					else note("no_ran");
				}
			}
			c.number = number();
			made.push(c);
		}
	}
	if (!made.length) return { counts: { channels: 0, zones: 0 }, notes: [...notes].map(([code, n]) => ({ code, n })), zones: [] };
	const zones = [];
	let taken = new Set(m.zones.map((z) => z.name));
	for (let i = 0; i < made.length; i += LIMITS.zoneChannels) {
		if (m.zones.length + zones.length >= LIMITS.zones) {
			note("too_many_zones");
			break;
		}
		let name = ZONE;
		for (let n = 2; taken.has(name); n++) name = `${ZONE} ${n}`;
		taken.add(name);
		zones.push({ name, channels: made.slice(i, i + LIMITS.zoneChannels), slot: null, fromRepeaterBook: true });
	}
	const placed = new Set(zones.flatMap((z) => z.channels));
	const kept = made.filter((c) => placed.has(c));
	m.channels.push(...kept);
	m.zones.push(...zones);
	return { counts: { channels: kept.length, zones: zones.length }, notes: [...notes].map(([code, n]) => ({ code, n })), zones };
}

// Whether the codeplug has a zone from RepeaterBook (made here this session, or named so)
export const hasRbZone = (m) => m.zones.some((z) => z.fromRepeaterBook || /^RepeaterBook( \d+)?$/.test(z.name));

// --- The page ---

// The results of the last search, in this page's memory only (never in storage); null after Clear results
let held = null;
export const rbHeld = () => held;
export const rbClear = () => {
	held = null;
};

function credit(h, t, extra = "") {
	return h("p", { class: "small ed-rb-credit" }, `${RB_CREDIT.replace("RepeaterBook.com", "")}`,
		h("a", { href: RB_HOME, target: "_blank", rel: "noopener" }, "RepeaterBook.com"), extra ? ` ${extra}` : "");
}

register({
	tableActions(tab, api) {
		return tab === "channels" ? [api.button(api.t("editor.rb.button"), () => rbDialog(api))] : [];
	},
	tableNotes(tab, api) {
		if ((tab !== "channels" && tab !== "zones") || !hasRbZone(api.model)) return [];
		return [api.h("div", { class: "notice info ed-rb-zone" }, api.h("p", {}, api.t("editor.rb.zone_note")), credit(api.h, api.t))];
	},
});

let turnstileScript = null;
const loadTurnstile = () => (turnstileScript ??= new Promise((ok, bad) => {
	const s = document.createElement("script");
	s.src = "https://challenges.cloudflare.com/turnstile/v0/api.js?render=explicit";
	s.async = true;
	s.onload = () => ok(globalThis.turnstile);
	s.onerror = () => {
		turnstileScript = null;
		bad(new RbError("network"));
	};
	document.head.append(s);
}));

const fmtMhz = (v) => {
	const n = Number(v);
	return Number.isFinite(n) ? n.toFixed(4).replace(/0{1,2}$/, "") : String(v ?? "");
};
const toneText = (r) => [r.pl && `PL ${r.pl}`, r.tsq && `TSQ ${r.tsq}`].filter(Boolean).join(" ");

export function rbDialog(api) {
	const { t, h } = api;
	const msg = h("div", { class: "small ed-rb-msg", role: "status" });
	const how = h("select", { "aria-label": t("editor.rb.how") },
		h("option", { value: "prox" }, t("editor.rb.how_near")), h("option", { value: "county" }, t("editor.rb.how_county")));
	const place = h("input", { type: "text", maxlength: "64", placeholder: t("editor.rb.place_hint"), autocomplete: "postal-code" });
	const here = api.button(t("editor.rb.here"), () => {
		if (!navigator.geolocation) return say("place_device");
		navigator.geolocation.getCurrentPosition((p) => {
			place.value = `${p.coords.latitude.toFixed(4)}, ${p.coords.longitude.toFixed(4)}`;
		}, () => say("place_device"), { maximumAge: 600000, timeout: 15000 });
	}, { quiet: true });
	const radius = h("select", { "aria-label": t("editor.rb.radius") }, ...[5, 10, 25, 50].map((n) => h("option", { value: String(n), selected: n === 25 }, t("editor.rb.miles", { n }))));
	const state = h("select", { "aria-label": t("editor.rb.state") }, ...RB_STATES.map(([id, name]) => h("option", { value: id, selected: id === "08" }, name)));
	const county = h("input", { type: "text", maxlength: "40", placeholder: "El Paso" });
	const band = h("select", { "aria-label": t("editor.rb.band") }, h("option", { value: "" }, t("editor.rb.any_band")),
		...["2m", "1.25m", "70cm", "33cm", "23cm"].map((b) => h("option", { value: b }, b)));
	const mode = h("select", { "aria-label": t("editor.rb.mode") }, h("option", { value: "" }, t("editor.rb.any_mode")),
		...[["fm", "FM"], ["dmr", "DMR"], ["p25", "P25"], ["nxdn", "NXDN"]].map(([v, l]) => h("option", { value: v }, l)));
	const nearRow = h("div", { class: "ed-rr-ids" }, h("label", {}, t("editor.rb.place"), place), here, h("label", {}, t("editor.rb.radius"), radius));
	const countyRow = h("div", { class: "ed-rr-ids", hidden: true }, h("label", {}, t("editor.rb.state"), state), h("label", {}, t("editor.rb.county"), county));
	how.addEventListener("change", () => {
		nearRow.hidden = how.value !== "prox";
		countyRow.hidden = how.value !== "county";
	});
	const check = h("div", { class: "ed-rb-check" });
	let token = null, widget = null, cooling = false, inFlight = false;
	const searchBtn = api.button(t("editor.rb.search"), () => search(), { primary: true });
	const clearBtn = api.button(t("editor.rb.clear"), () => {
		rbClear();
		drawResults();
		msg.replaceChildren();
	}, { quiet: true });
	const sync = () => {
		searchBtn.disabled = inFlight || cooling || !token;
		clearBtn.disabled = !held;
	};
	const list = h("div", { class: "ed-rb-results" });

	// A message, with the credit and a pointer to RepeaterBook.com when it's a no-results or an error
	function say(code, params = {}, kind = "bad") {
		const text = t(`editor.rb.err.${code}`, { retry: params.retryS ?? "", ...params });
		msg.replaceChildren(h("p", { class: `notice ${kind}` }, text), kind === "bad" || code === "none" ? credit(h, t, t("editor.rb.search_there")) : "");
	}

	function drawResults() {
		sync();
		if (!held) return list.replaceChildren();
		const { results, where } = held;
		if (!results.length) {
			list.replaceChildren();
			return say("none", { where }, "warn");
		}
		const all = h("input", { type: "checkbox", "aria-label": t("editor.rb.all") });
		const rows = results.map((r, i) => {
			const box = h("input", { type: "checkbox", value: String(i) });
			const modes = rbModes(r).map((x) => ({ fm: "FM", dmr: `DMR${r.cc != null ? " CC" + r.cc : ""}`, p25: `P25${r.nac ? " NAC " + r.nac : ""}`, nxdn: `NXDN${r.ran != null ? " RAN " + r.ran : ""}` })[x]);
			const off = r.input && Number(r.input) !== Number(r.freq) ? ` (${Number(r.input) > Number(r.freq) ? "+" : "−"}${Math.abs(Number(r.input) - Number(r.freq)).toFixed(3).replace(/0+$/, "").replace(/\.$/, "")})` : "";
			return h("label", { class: "ed-rr-row ed-rb-row" }, box, " ",
				h("a", { href: rbDetailUrl(r), target: "_blank", rel: "noopener", title: t("editor.rb.on_rb") }, `${r.call || "?"} ${fmtMhz(r.freq)}`),
				`${off} `,
				h("span", { class: "small muted" }, [modes.join(", "), toneText(r), [r.city, r.state].filter(Boolean).join(", "), r.dist != null ? t("editor.rb.dist", { n: r.dist }) : "", r.use && r.use !== "OPEN" ? r.use : ""].filter(Boolean).join(" · ")));
		});
		all.addEventListener("change", () => rows.forEach((row) => (row.querySelector("input").checked = all.checked)));
		list.replaceChildren(
			h("div", { class: "ed-rb-head" }, h("p", { class: "small" }, t("editor.rb.count", { n: results.length, where })), credit(h, t),
				h("label", { class: "small" }, all, " ", t("editor.rb.all"))),
			h("div", { class: "ed-rb-list" }, ...rows));
	}

	async function search() {
		if (inFlight || cooling || !token) return;
		const q = { type: how.value, band: band.value, mode: mode.value, turnstile: token };
		let where;
		inFlight = true;
		sync();
		rbClear();	// a new search drops the old results
		drawResults();
		try {
			if (q.type === "prox") {
				if (!place.value.trim()) throw new RbError("place_needed");
				msg.replaceChildren(h("p", { class: "small" }, t("editor.rb.finding")));
				const g = await rbGeocode(place.value);
				Object.assign(q, { lat: g.lat, lng: g.lng, radius: Number(radius.value) });
				where = t("editor.rb.within", { n: radius.value, where: g.where });
			} else {
				if (!/^[A-Za-z][A-Za-z .'-]{1,39}$/.test(county.value.trim())) throw new RbError("county_needed");
				Object.assign(q, { state: state.value, county: county.value.trim() });
				where = `${county.value.trim()}, ${RB_STATES.find(([id]) => id === state.value)?.[1] ?? ""}`;
			}
			msg.replaceChildren(h("p", { class: "small" }, t("editor.rb.searching")));
			const base = await service(api.root);
			const { results } = await rbSearch(base, q);
			held = { results, where };
			msg.replaceChildren();
			drawResults();
		} catch (e) {
			if (!(e instanceof RbError)) throw e;
			say(e.code, { ...e.params, where: where || "" });
		} finally {
			inFlight = false;
			// one Turnstile token per search; the button rests 6 seconds after each
			token = null;
			if (widget != null) globalThis.turnstile?.reset(widget);
			cooling = true;
			sync();
			setTimeout(() => {
				cooling = false;
				sync();
			}, 6000);
		}
	}

	function add() {
		if (!held?.results.length) return say("pick", {}, "warn");
		const picked = [...list.querySelectorAll(".ed-rb-list input:checked")].map((x) => held.results[Number(x.value)]).filter(Boolean);
		if (!picked.length) return say("pick", {}, "warn");
		let result = null;
		api.change(t("editor.rb.undo", { n: picked.length }), () => {
			result = addRepeaters(api.model, picked, { features: api.features, bands: api.radio?.bands_hz || null });
			if (!result.counts.channels) return false;
		});
		if (!result.counts.channels) return say("none_made");
		close?.();
		const added = t("editor.rb.added", { n: result.counts.channels, zone: result.zones.map((z) => z.name).join(", ") });
		api.say(added, result.notes.length ? "warn" : "ok");
		api.dialog(t("editor.rb.added_title"), [
			h("p", {}, added),
			result.notes.length ? h("ul", {}, ...result.notes.map((x) => h("li", {}, t(`editor.rb.note.${x.code}`, { n: x.n })))) : "",
			h("p", { class: "small muted" }, t("editor.rb.from_rb")), credit(h, t), h("p", { class: "small muted" }, t("editor.rb.undo_hint"))],
		null, null, () => {}, { cancel: t("editor.close") });
	}

	let close = null;
	// the dialog's title is the section's heading, and the credit sits right under it
	const body = [h("div", { class: "ed-rr-form ed-rb-form" },
		credit(h, t),
		h("p", { class: "small" }, t("editor.rb.intro")),
		h("div", { class: "ed-rr-ids" }, h("label", {}, t("editor.rb.how"), how), h("label", {}, t("editor.rb.band"), band), h("label", {}, t("editor.rb.mode"), mode)),
		nearRow, countyRow,
		h("p", { class: "small muted" }, t("editor.rb.limits")),
		check,
		h("div", { class: "ed-rr-ids" }, searchBtn, clearBtn),
		msg, list,
		h("p", { class: "small muted" }, t("editor.rb.privacy")))];
	const d = api.dialog(t("editor.rb.title"), body, t("editor.rb.add"), (c) => {
		close = c;
		add();
	});
	sync();
	drawResults();
	(async () => {
		try {
			const base = await service(api.root);
			const cfg = await rbConfig(base);
			if (!cfg.enabled || !cfg.siteKey) throw new RbError("off");
			const ts = await loadTurnstile();
			if (!d.isConnected) return;
			widget = ts.render(check, { sitekey: cfg.siteKey, action: "rb_search", size: "flexible",
				callback: (tok) => { token = tok; sync(); }, "expired-callback": () => { token = null; sync(); },
				"error-callback": () => { token = null; sync(); } });
		} catch (e) {
			if (!(e instanceof RbError)) throw e;
			say(e.code);
		}
	})();
}
