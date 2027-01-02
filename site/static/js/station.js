// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Device time is independent of the forecast location. Recreate the formatter on each
// minute boundary so changing zones while the tab is open also updates the date.
export function localTime(now) {
	return now.toLocaleString(undefined, {
		weekday: "short", month: "short", day: "numeric", year: "numeric",
		hour: "numeric", minute: "2-digit", timeZoneName: "short"
	});
}

export function startClock(el) {
	let timer;
	function tick() {
		clearTimeout(timer);
		const now = new Date();
		el.dateTime = now.toISOString();
		el.textContent = localTime(now);
		timer = setTimeout(tick, 60000 - Date.now() % 60000);
	}
	tick();
	document.addEventListener("visibilitychange", tick);
}

export function forecastLine(periods, now = Date.now()) {
	const p = periods.find(x => x && Date.parse(x.startTime) <= now && now < Date.parse(x.endTime));
	if (!p || !Number.isFinite(p.temperature)) return "";
	const rain = p.probabilityOfPrecipitation?.value;
	return [p.temperature + "°" + p.temperatureUnit, p.shortForecast,
		p.windSpeed && "Wind " + [p.windDirection, p.windSpeed].filter(Boolean).join(" "),
		Number.isFinite(rain) && rain + "% precip."].filter(Boolean).join(" · ");
}

// Keep only the latest location's forecast. Never display an expired hour as current.
export function weather(area, getPeriods, cacheKey) {
	const place = area.querySelector(".wx-place"), line = area.querySelector(".wx-line");
	let home, token = 0, timer, last;
	try { last = JSON.parse(localStorage.getItem(cacheKey)); } catch { /* optional */ }
	function show(stale) {
		const text = last && last.lat === home.lat && last.lon === home.lon &&
			Array.isArray(last.periods) && forecastLine(last.periods);
		if (!text) return false;
		line.textContent = text + (stale ? " · Saved forecast" : "");
		return true;
	}
	async function update(next) {
		const id = ++token;
		clearTimeout(timer);
		home = next;
		place.textContent = home?.label || (home ? "Local area" : "");
		line.textContent = "";
		if (!home) { last = null; return; }
		if (!show(true)) line.textContent = "Checking forecast…";
		if (navigator.onLine !== false) {
			try {
				const periods = await getPeriods(home);
				if (id !== token) return;
				if (!forecastLine(periods)) throw new Error("No current period");
				last = { lat: home.lat, lon: home.lon, periods: periods.slice(0, 24) };
				show(false);
				try { localStorage.setItem(cacheKey, JSON.stringify(last)); } catch { /* optional */ }
			} catch {
				if (id !== token) return;
				if (!show(true)) line.textContent = "Forecast unavailable · Check your US location or retry.";
			}
		} else if (!show(true)) line.textContent = "Offline · No forecast for this hour";
		if (id === token) timer = setTimeout(refresh, Math.min(900000, 3600000 - Date.now() % 3600000 + 1000));
	}
	function refresh() { if (home) update(home); }
	document.addEventListener("visibilitychange", () => { if (!document.hidden && home && (!Array.isArray(last?.periods) || !forecastLine(last.periods))) refresh(); });
	window.addEventListener("online", refresh);
	window.addEventListener("offline", refresh);
	area.querySelector(".wx-refresh").onclick = refresh;
	return update;
}

// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
async function json(url) {
	const controller = new AbortController();
	const timer = setTimeout(() => controller.abort(), 12000);
	try {
		const r = await fetch(url, { signal: controller.signal, referrerPolicy: "no-referrer" });
		if (!r.ok) throw new Error("Unavailable");
		return await r.json();
	} finally { clearTimeout(timer); }
}

export async function hourly({lat, lon}) {
	const point = await json("https://api.weather.gov/points/" + lat.toFixed(3) + "," + lon.toFixed(3));
	const url = new URL(point.properties.forecastHourly);
	if (url.origin !== "https://api.weather.gov") throw new Error("Invalid forecast source");
	return (await json(url)).properties.periods;
}

export function initWeather(area) {
	const update = weather(area, hourly, "mmct-flash-forecast");
	const form = area.querySelector("form"), details = form.closest("details");
	const status = area.querySelector(".wx-status"), refresh = area.querySelector(".wx-refresh");
	const key = "mmct-flash-place";
	let request = 0;
	function select(home) {
		request++;
		details.open = false;
		status.textContent = "";
		refresh.hidden = !home;
		details.querySelector("summary").textContent = home ? "Change location" : "Set weather location";
		try {
			if (home) localStorage.setItem(key, JSON.stringify(home));
			else {
				localStorage.removeItem(key);
				localStorage.removeItem("mmct-flash-forecast");
			}
		} catch { /* private browsing */ }
		update(home);
	}
	let saved;
	try { saved = JSON.parse(localStorage.getItem(key)); } catch { /* optional */ }
	if (Number.isFinite(saved?.lat) && Number.isFinite(saved?.lon)) select(saved);
	area.querySelector(".wx-clear").onclick = () => { form.reset(); select(null); };
	form.onsubmit = async event => {
		event.preventDefault();
		const zip = form.elements.zip.value.trim();
		const id = ++request;
		if (!/^\d{5}$/.test(zip)) { status.textContent = "Enter a five-digit US ZIP code."; return; }
		status.textContent = "Finding ZIP code…";
		try {
			const p = (await json("https://api.zippopotam.us/us/" + zip)).places[0];
			if (!Number.isFinite(+p.latitude) || !Number.isFinite(+p.longitude)) throw new Error();
			if (id === request) select({ lat: +p.latitude, lon: +p.longitude, label: p["place name"] + ", " + p["state abbreviation"] });
		} catch { if (id === request) status.textContent = "ZIP lookup failed. Check the code and your connection."; }
	};
	area.querySelector(".wx-locate").onclick = () => {
		const id = ++request;
		const fail = () => { if (id === request) status.textContent = "Location unavailable. Enter a US ZIP code instead."; };
		if (!navigator.geolocation) return fail();
		status.textContent = "Locating…";
		navigator.geolocation.getCurrentPosition(({coords}) => {
			if (id === request) select({ lat: +coords.latitude.toFixed(2), lon: +coords.longitude.toFixed(2), label: "Near me" });
		}, fail, {timeout: 10000, maximumAge: 300000});
	};
}

// The day a firmware was released: its commit's time, or the date in a version like ke0tse-20261231-f064f434
export function releaseDate(image) {
	const d = /(?:^|-)(20\d\d)(\d\d)(\d\d)(?:-|$)/.exec(image.version || "");
	const when = image.git_time ? new Date(image.git_time * 1000) : d ? new Date(+d[1], d[2] - 1, +d[3]) : null;
	return when ? when.toLocaleDateString(undefined, { year: "numeric", month: "short", day: "numeric" }) : "";
}

// One { name, version, date } for each radio with firmware
export function releaseRows(data, selected) {
	const others = data.others || [];	// radios outside the board registry: each brings its image's version
	const names = new Map([...data.radios, ...others].map(r => [r.id, r.name]));
	const images = new Map();
	for (const image of data.releases) if (image.version) images.set(image.board, [image]);
	const bundled = new Map();
	for (const image of data.bundled) if (image.version) bundled.set(image.board, [...(bundled.get(image.board) || []), image]);
	for (const [board, list] of bundled) images.set(board, list);
	for (const r of others) if (r.version) images.set(r.id, [r]);
	// an image the catalog has no radio for is another hardware version's (d578uva: the AT-D578UV from mid-2022 on),
	// of the same release as its radio's
	const keys = selected ? [selected.id] : [...new Set([...bundled.keys(), ...images.keys()])].filter(id => names.has(id));
	return keys.map(id => {
		const list = images.get(id) || [];
		const join = (f) => [...new Set(list.map(f).filter(Boolean))].join(" / ");
		return { name: selected?.name || names.get(id), version: join(i => String(i.version)) || selected?.version || "No published version",
			date: join(releaseDate) };
	});
}

export function showVersions(el, data, selected) {
	const rows = releaseRows(data, selected);
	const body = el.querySelector("div");
	if (!rows.length) { body.textContent = "No published versions"; return; }
	const part = (tag, text) => Object.assign(document.createElement(tag), { textContent: text });
	body.replaceChildren(...rows.map(({ name, version, date }) => {
		const row = part("div", "");
		row.append(part("span", name), part("strong", date || "No date"), part("small", version));
		return row;
	}));
}

// What the list needs of an image that isn't in bundled.json
const pick = (info) => ({ version: info?.version, git_time: info?.git_time });

export async function initStation(area) {
	startClock(area.querySelector("time"));
	initWeather(area);
	const versions = area.querySelector(".mm-versions");
	const draw = () => {
		if (area.releaseData) showVersions(versions, area.releaseData, area.selectedRadio);
	};
	area.addEventListener("mm-release", draw);
	if (document.getElementById("flasher")) {
		draw();
		return;
	}
	const root = document.body.dataset.root;
	const [bundled, radios, releases] = await Promise.all(["static/firmware/bundled.json","data/radios.json","data/releases.json"]
		.map(path => json(root + path).catch(() => null)));
	const others = await Promise.all((radios?.others || []).map(async r => ({ ...r,
		...pick(await json(`${root}static/firmware/${r.id}.json`).catch(() => null)) })));
	showVersions(versions, { bundled: bundled?.images || [], radios: radios?.radios || [], others, releases: releases?.releases || [] });
}
