// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 N2UGS
// Copyright (c) 2026 MM ComTech
// Original: N2UGS CPS, https://github.com/einsteine77/n2ugs-cps
// The Map tab: the street map behind the radio's APRS map (docs/spec/aprs-map.md 6 in the firmware). A place and a radius
// become a map from OpenStreetMap (Overpass), built here (aprsmap.js), previewed, saved as an .n2map file or written to
// the radio's last 2 MiB. It is not part of the codeplug file: it is written on its own. Nothing is asked of
// OpenStreetMap's servers until a button is pressed.

import * as amap from "../codeplug/aprsmap.js";

const NOMINATIM = "https://nominatim.openstreetmap.org/search";
const OVERPASS = ["https://overpass-api.de/api/interpreter", "https://overpass.kumi.systems/api/interpreter",
	"https://overpass.private.coffee/api/interpreter"];
const RADII = [5, 10, 20, 30, 50, 75, 100];
// Wider than this (km) the streets are left out: they wouldn't fit, and the download would be hundreds of MB
const STREETS_TO = 50;
const PREFS = "rfoundry-editor-street-map";
// When the map is too big: what to leave out, in this order (classes, aprsmap.js CLS)
const SHED = [[amap.CLS.MINOR], [amap.CLS.STREAM, amap.CLS.PARK], [amap.CLS.STREET]];
// The preview's colors, as the radio draws them (ui_aprs_map.c line_style)
const COLORS = ["#e88034", "#ec9c40", "#f0c450", "#cdb978", "#96969c", "#606268", "#9a9ca2", "#8c8c92", "#408ce6",
	"#5aa0eb", "#5aa0eb", "#46a05a"];

// What the tab remembers between visits (a page reload keeps the settings, not the map)
const S = { lat: null, lon: null, name: "", radius: 30, water: true, rail: true, minor: false, map: null, shed: [] };

function loadPrefs() {
	try {
		Object.assign(S, JSON.parse(localStorage.getItem(PREFS) || "{}"), { map: null, shed: [] });
	} catch {
		// private mode or a bad entry: defaults
	}
}
function savePrefs() {
	try {
		const { lat, lon, name, radius, water, rail, minor } = S;
		localStorage.setItem(PREFS, JSON.stringify({ lat, lon, name, radius, water, rail, minor }));
	} catch {
		// not kept
	}
}
loadPrefs();

const mb = (n) => (n / 1048576).toFixed(2);
const short = (s) => String(s || "").split(",")[0].trim().slice(0, 23);

export function streetMapTab(api) {
	const { h, t, button, say, download } = api;
	const status = h("p", { class: "small muted amap-status", role: "status" });
	const results = h("ul", { class: "amap-results" });
	const q = h("input", { type: "search", placeholder: t("editor.map.search_hint"), "aria-label": t("editor.map.search") });
	const lat = h("input", { type: "number", step: "0.00001", min: -85, max: 85, value: S.lat ?? "" });
	const lon = h("input", { type: "number", step: "0.00001", min: -180, max: 180, value: S.lon ?? "" });
	const name = h("input", { type: "text", maxlength: 23, value: S.name });
	const radius = h("select", {}, ...RADII.map((r) => h("option", { value: r, selected: r === S.radius }, `${r} km (${Math.round(r / 1.609)} mi)`)));
	const box = (key, label) => {
		const b = h("input", { type: "checkbox", checked: S[key] });
		b.addEventListener("change", () => {
			S[key] = b.checked;
			savePrefs();
		});
		return h("label", { class: "amap-check" }, b, " ", label);
	};
	const canvas = h("canvas", { class: "amap-canvas", width: 480, height: 480, "aria-label": t("editor.map.preview") });
	const summary = h("p", { class: "amap-summary" });
	const sizeBar = h("div", { class: "progress amap-size" }, h("span"));
	const take = () => {
		S.lat = lat.value === "" ? null : Number(lat.value);
		S.lon = lon.value === "" ? null : Number(lon.value);
		S.name = name.value.trim();
		S.radius = Number(radius.value);
		savePrefs();
	};
	[lat, lon, name, radius].forEach((el) => el.addEventListener("change", take));

	const setPlace = (la, lo, label) => {
		lat.value = la.toFixed(5);
		lon.value = lo.toFixed(5);
		if (label) name.value = short(label);
		take();
	};

	async function search() {
		const text = q.value.trim();
		if (!text) return;
		results.replaceChildren();
		status.textContent = t("editor.map.searching");
		try {
			const r = await fetch(`${NOMINATIM}?format=jsonv2&limit=6&q=${encodeURIComponent(text)}`, { headers: { Accept: "application/json" } });
			if (!r.ok) throw new Error(`HTTP ${r.status}`);
			const found = await r.json();
			status.textContent = found.length ? "" : t("editor.map.no_place");
			for (const p of found) {
				const go = button(p.display_name, () => {
					setPlace(Number(p.lat), Number(p.lon), p.name || p.display_name);
					results.replaceChildren();
				}, { quiet: true });
				results.append(h("li", {}, go));
			}
		} catch (e) {
			status.textContent = t("editor.map.search_failed", { error: e.message || String(e) });
		}
	}
	q.addEventListener("keydown", (e) => {
		if (e.key === "Enter") {
			e.preventDefault();
			search();
		}
	});

	const here = button(t("editor.map.here"), () => {
		if (!navigator.geolocation) return (status.textContent = t("editor.map.here_none"));
		status.textContent = t("editor.map.here_wait");
		navigator.geolocation.getCurrentPosition((p) => {
			setPlace(p.coords.latitude, p.coords.longitude, null);
			status.textContent = "";
		}, (e) => (status.textContent = t("editor.map.here_failed", { error: e.message })), { timeout: 15000 });
	}, { quiet: true });

	async function overpass(query, signal) {
		let last = null;
		for (const url of OVERPASS) {
			try {
				const r = await fetch(url, { method: "POST", body: new URLSearchParams({ data: query }), signal });
				if (!r.ok) throw new Error(`HTTP ${r.status}`);
				const json = await r.json();
				// a query that ran out of time or memory comes back as a success with what it had so far
				if (/error/i.test(json.remark || "")) throw new Error(json.remark.slice(0, 120));
				return json;
			} catch (e) {
				if (signal?.aborted) throw e;
				last = e;
			}
		}
		throw last;
	}

	let building = null;
	const buildBtn = button(t("editor.map.build"), async () => {
		take();
		if (S.lat == null || S.lon == null || !Number.isFinite(S.lat) || !Number.isFinite(S.lon))
			return (status.textContent = t("editor.map.need_place"));
		if (building) building.abort();
		const ctrl = (building = new AbortController());
		buildBtn.disabled = true;
		status.textContent = t("editor.map.fetching", { km: S.radius });
		try {
			const area = { lat: S.lat, lon: S.lon, radiusKm: S.radius, name: S.name || short(q.value) || "Map" };
			const json = await overpass(amap.overpassQuery(amap.bbox(S.lat, S.lon, S.radius), { water: S.water, rail: S.rail, minor: S.minor && S.radius < 30, streets: S.radius <= STREETS_TO }), ctrl.signal);
			status.textContent = t("editor.map.building");
			await new Promise((r) => setTimeout(r, 0));	// the status shows before the build holds the page
			let lines = amap.parseOverpass(json);
			let res = amap.build(lines, area);
			const shed = [];
			for (const drop of SHED) {
				if (res.bytes.length <= amap.MAX_BYTES) break;
				lines = lines.filter((l) => !drop.includes(l.cls));
				shed.push(...drop);
				res = amap.build(lines, area);
			}
			if (res.bytes.length > amap.MAX_BYTES) {
				S.map = null;
				status.textContent = t("editor.map.too_big", { mb: mb(res.bytes.length) });
			} else {
				S.map = res.bytes;
				S.shed = shed;
				S.wide = area.radiusKm > STREETS_TO;
				status.textContent = "";
			}
			show();
		} catch (e) {
			if (!ctrl.signal.aborted) status.textContent = t("editor.map.fetch_failed", { error: e.message || String(e) });
		} finally {
			buildBtn.disabled = false;
			if (building === ctrl) building = null;
		}
	}, { primary: true });

	const file = h("input", { type: "file", accept: ".n2map,application/octet-stream", hidden: true });
	file.addEventListener("change", async () => {
		const f = file.files?.[0];
		file.value = "";
		if (!f) return;
		const b = new Uint8Array(await f.arrayBuffer());
		if (!amap.valid(b)) return say(t("editor.map.bad_file", { name: f.name }), "bad");
		S.map = b;
		S.shed = [];
		S.wide = false;
		const hd = amap.readHeader(b);
		name.value = hd.name;
		// its center: the corner plus half its size (kx, ky: meters per 1e-7 degree)
		setPlace((hd.lat0 + hd.height / 2 / hd.ky) / 1e7, (hd.lon0 + hd.width / 2 / hd.kx) / 1e7, null);
		show();
	});
	const openBtn = button(t("editor.map.open_file"), () => file.click(), { quiet: true });
	const saveBtn = button(t("editor.map.save_file"), () => S.map && download(`${(amap.readHeader(S.map).name || "map").replace(/[^\p{L}\p{N} ._-]/gu, "")}.n2map`, S.map), { quiet: true });
	const writeBtn = button(t("editor.map.write"), () => S.map && api.writeMap(S.map), { primary: true });
	const removeBtn = button(t("editor.map.remove"), () => api.confirmDialog(t("editor.map.remove_confirm"), t("editor.map.remove"), () => api.writeMap(null)), { quiet: true });

	function show() {
		const has = !!S.map;
		saveBtn.disabled = writeBtn.disabled = !has;
		sizeBar.hidden = canvas.hidden = !has;
		const ctx = canvas.getContext?.("2d");
		if (!has) {
			summary.textContent = t("editor.map.none");
			ctx?.clearRect(0, 0, canvas.width, canvas.height);
			return;
		}
		const hd = amap.readHeader(S.map);
		const parts = [t("editor.map.summary", { name: hd.name, km: Math.round(hd.width / 2000), mb: mb(S.map.length), max: mb(amap.MAX_BYTES) })];
		if (S.shed.length) parts.push(t("editor.map.shed"));
		if (S.wide) parts.push(t("editor.map.wide", { km: STREETS_TO }));
		summary.textContent = parts.join(" ");
		sizeBar.firstChild.style.width = `${Math.min(100, (100 * S.map.length) / amap.MAX_BYTES).toFixed(1)}%`;
		if (!ctx) return;
		const css = getComputedStyle(canvas);
		ctx.fillStyle = css.getPropertyValue("--amap-paper") || "#f4f1ea";
		ctx.fillRect(0, 0, canvas.width, canvas.height);
		const s = canvas.width / Math.max(hd.width, hd.height);
		const level = hd.width > 60000 ? 1 : 2;	// level 2 of a big map is too fine to see here
		amap.forEachLine(S.map, level, (cls, pts) => {
			ctx.strokeStyle = COLORS[cls] || "#888";
			ctx.lineWidth = cls <= 2 ? 2 : 1;
			ctx.beginPath();
			pts.forEach(([x, y], i) => (i ? ctx.lineTo(x * s, canvas.height - y * s) : ctx.moveTo(x * s, canvas.height - y * s)));
			ctx.stroke();
		});
		// the center, where the map was asked for
		ctx.fillStyle = "#dc2828";
		ctx.beginPath();
		ctx.arc(canvas.width / 2, canvas.height / 2, 5, 0, 2 * Math.PI);
		ctx.fill();
	}

	const field = (label, el, help) => h("label", { class: "amap-field" }, h("span", {}, label), el, help ? h("small", { class: "muted" }, help) : null);
	const el = h("div", { class: "amap" },
		h("h2", {}, t("editor.map.title")),
		h("p", { class: "small muted" }, t("editor.map.lead"), " ",
			h("a", { href: "https://www.openstreetmap.org/copyright", target: "_blank", rel: "noopener" }, t("editor.map.osm"))),
		h("section", { class: "amap-step" },
			h("h3", {}, t("editor.map.where")),
			h("div", { class: "amap-row" }, q, button(t("editor.map.search"), search), here),
			results,
			h("div", { class: "amap-grid" },
				field(t("editor.map.lat"), lat), field(t("editor.map.lon"), lon),
				field(t("editor.map.radius"), radius, t("editor.map.radius_help")),
				field(t("editor.map.name"), name, t("editor.map.name_help")))),
		h("section", { class: "amap-step" },
			h("h3", {}, t("editor.map.what")),
			h("p", { class: "small muted" }, t("editor.map.roads_always")),
			h("div", { class: "amap-row" }, box("water", t("editor.map.water")), box("rail", t("editor.map.rail")), box("minor", t("editor.map.minor")))),
		h("div", { class: "amap-row" }, buildBtn, openBtn, file),
		status,
		h("section", { class: "amap-step" },
			h("h3", {}, t("editor.map.result")),
			summary, sizeBar, canvas,
			h("div", { class: "amap-row" }, writeBtn, saveBtn, removeBtn),
			h("p", { class: "small muted" }, t("editor.map.write_help"))));
	show();
	return el;
}
