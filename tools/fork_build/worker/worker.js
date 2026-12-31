// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// The MM ComTech build service: the build API the web flasher's feature picker calls (site/static/js/flasher/app.js
// buildImage), answered by GitHub Actions. A Cloudflare Worker, so the site stays on GitHub Pages and nothing runs
// when nobody builds. Set-up: tools/fork_build/README.md.
//
//   POST /v1/builds            {board, ref, features: [...], options: {...}} -> {id, status: "queued"}
//   GET  /v1/builds/<id>       -> {id, status: queued|running|done|failed, position?, error?, manifest?, image?}
//   GET  /v1/builds/<id>/manifest, /v1/builds/<id>/image   the release manifest and image, from the run's artifact
//   POST /v1/count             {kind: install|update, board} -> 204: one finished flash, for the counter
//   GET  /v1/counts            -> {day: {install, update}, total: {install, update}, boards: {<board>: {install, update}}, since}
//   POST /v1/flashes           {id, ...} -> 204: the flash log (README "The flash log"): a flash begins
//   POST /v1/flashes/<id>/events  {event, result?, reason?} -> 204: a step of it
//   PATCH /v1/flashes/<id>     {result, reason?, trail, ...} -> 204: how it ended
//   GET  /v1/flashes?key=<ADMIN_KEY>       the last flashes (a table in a browser, else JSON); &radio= &result= &days=
//   GET  /v1/flashes/<id>?key=<ADMIN_KEY>  one flash, everything it sent
//   POST /v1/rr                {op, params, username, password} -> the RadioReference answer (text/xml), or
//                              {detail, fault} 502 with RadioReference's own fault
//   GET  /v1/rb/config, POST /v1/rb   RepeaterBook search for the codeplug editor (below, "RepeaterBook")
//   GET  /v1/rb/summary?key=<ADMIN_KEY>, POST /v1/rb/enable?key=<ADMIN_KEY>   its daily totals; back on after a fix
//
//   /v1/reports, /v1/reports/...      Reports from Locals for MM ComTech Prep (below)
//
// RadioReference (README "RadioReference"): the codeplug editor's download from the RadioReference.com Web Service. The
// Worker adds the application key (the secret RR_APP_KEY) to the member's own user name and password, which pass
// through to RadioReference and are never kept or logged, and answers only the read-only calls the editor makes
// (RR_OPS). Without RR_APP_KEY it answers 503.
//
// The flash log needs a D1 binding FLASHES and, to read it, the secret ADMIN_KEY. Without FLASHES it takes the reports
// and keeps nothing. It keeps what the flasher sends and no address; rows older than LOG_DAYS (180) go.
//
// The counter (README "The install counter") is the one thing it keeps: in an optional Workers KV binding COUNTS, an
// hourly tally (kept 8 days) and a running total, numbers only. No address, no id. Without COUNTS, /v1/count does
// nothing and /v1/counts answers {enabled: false}.
//
// It keeps no state of its own. The build's id is the SHA-256 of what it builds (board, commit, switches, options), so
// the same pick is one build: a second request finds the first's run (the workflow is named "custom-build <hash>",
// .github/workflows/custom-build.yml) and its image. The id the page gets adds the time of the request, so a run that
// never shows up ends as a failure instead of a page that waits forever.
//
// Environment: GITHUB_TOKEN (secret: a fine-grained token with Actions read and write on REPO), REPO (owner/name),
// WORKFLOW (custom-build.yml), WORKFLOW_REF (main), ORIGINS (the site's origins, comma separated, or *), MAX_ACTIVE (runs
// queued or building at once; more are refused as busy). Optional LIMITER: a rate limiting binding, keyed by address.

const BOARDS = {
	dm32: "p25-tx-audio", dm36: "p25-tx-audio", hd2v3: "mmcomtech-hd2v3",
	mduv380: "p25-rx-release2", md9600: "p25-rx-release2", d578uv: "p25-rx-release2", d578uva: "p25-rx-release2",
};
const NAME = /^[A-Z][A-Z0-9_]{0,47}$/;
const OPT_NAME = /^[A-Z][A-Z0-9_]{0,31}$/;
const OPT_VALUE = /^[A-Za-z0-9_.-]{1,32}$/;
const SHA = /^[0-9a-f]{40}$/;
const ID = /^([0-9a-f]{24})-([0-9a-z]{1,12})$/;
const START_GRACE_MS = 5 * 60 * 1000;	// a dispatched run that isn't listed by then didn't start
const QUEUED = new Set(["queued", "waiting", "requested", "pending"]);

// ---------------------------------------------------------------------------------------------------------------
// RadioReference

const RR_URL = "https://api.radioreference.com/soap2/index.php?v=latest";
const RR_NS = "http://api.radioreference.com/soap2";
// The calls the editor makes and their parameters, in the WSDL's order (every one an int)
export const RR_OPS = {
	getUserData: [],
	getZipcodeInfo: ["zipcode"],
	getStateInfo: ["stid"],
	getCountyInfo: ["ctid"],
	getTrsDetails: ["sid"],
	getTrsSites: ["sid"],
	getTrsTalkgroupCats: ["sid"],
	getTrsTalkgroups: ["sid", "tgCid", "tgTag", "tgDec"],
	getTrsType: ["id"],
};
const RR_TEXT = /^[^\u0000-\u001f\u007f]{1,128}$/;
const xmlEsc = (s) => String(s).replace(/[<>&'"]/g, (c) => ({ "<": "&lt;", ">": "&gt;", "&": "&amp;", "'": "&apos;", '"': "&quot;" })[c]);

// The checked call: {op, params (ints, in order), username, password}
export function checkRr(body) {
	if (!body || typeof body !== "object") throw new HttpError(400, "a JSON body");
	const names = Object.hasOwn(RR_OPS, body.op) ? RR_OPS[body.op] : null;
	if (!names) throw new HttpError(422, "not a call the editor makes");
	const params = names.map((n) => {
		const v = body.params?.[n] ?? 0;
		if (!Number.isInteger(v) || v < 0 || v > 0x7FFFFFFF) throw new HttpError(422, `bad ${n}`);
		return [n, v];
	});
	const { username, password } = body;
	if (typeof username !== "string" || !RR_TEXT.test(username) || typeof password !== "string" || !RR_TEXT.test(password))
		throw new HttpError(422, "your RadioReference user name and password");
	return { op: body.op, params, username, password };
}

export function rrEnvelope(call, appKey) {
	const args = call.params.map(([n, v]) => `<${n}>${v}</${n}>`).join("");
	const auth = `<authInfo><username>${xmlEsc(call.username)}</username><password>${xmlEsc(call.password)}</password>` +
		`<appKey>${xmlEsc(appKey)}</appKey><version>latest</version><style>rpc</style></authInfo>`;
	return `<?xml version="1.0" encoding="UTF-8"?><SOAP-ENV:Envelope xmlns:SOAP-ENV="http://schemas.xmlsoap.org/soap/envelope/" ` +
		`xmlns:ns1="${RR_NS}"><SOAP-ENV:Body><ns1:${call.op}>${args}${auth}</ns1:${call.op}></SOAP-ENV:Body></SOAP-ENV:Envelope>`;
}

const tagText = (xml, tag) => {
	const m = new RegExp(`<${tag}[^>]*>([^<]*)</${tag}>`).exec(xml);
	return m ? m[1].replace(/&lt;/g, "<").replace(/&gt;/g, ">").replace(/&quot;/g, '"').replace(/&apos;/g, "'").replace(/&amp;/g, "&").trim() : "";
};

async function postRr(env, body, ip) {
	if (!env.RR_APP_KEY) throw new HttpError(503, "RadioReference isn't set up on this build service");
	const call = checkRr(body);
	if (env.LIMITER) {
		const { success } = await env.LIMITER.limit({ key: `rr:${ip || "?"}` });
		if (!success) throw new HttpError(429, "too many RadioReference requests: wait a minute");
	}
	let r;
	try {
		r = await fetch(RR_URL, { method: "POST", body: rrEnvelope(call, env.RR_APP_KEY),
			headers: { "Content-Type": "text/xml; charset=utf-8", SOAPAction: `${RR_NS}#${call.op}` } });
	} catch {
		throw new HttpError(502, "RadioReference didn't answer");
	}
	const xml = await r.text();
	if (xml.includes("Fault>")) {
		const fault = tagText(xml, "faultcode") || "FAULT";
		return json({ detail: tagText(xml, "faultstring").slice(0, 300) || "RadioReference refused", fault: fault.slice(0, 40) }, 502);
	}
	if (!r.ok || !xml.includes(`${call.op}Response`)) throw new HttpError(502, "RadioReference gave no answer");
	return new Response(xml, { headers: { "Content-Type": "text/xml; charset=utf-8", "Cache-Control": "no-store" } });
}

export class HttpError extends Error {
	constructor(status, detail) {
		super(detail);
		this.status = status;
	}
}

// ---------------------------------------------------------------------------------------------------------------
// RepeaterBook (README "RepeaterBook"): the codeplug editor's "Repeaters from RepeaterBook". One export.php search per
// press of Search, to the limits RepeaterBook approved (docs/user/04-programming.md, README "RepeaterBook"; the application kept
// with the owner): amateur repeaters only, a nearby search of 25 miles (50 at most) or one county, at most 100
// results, the fields below and no others, no paging. The token (secret RB_APP_TOKEN) goes only to RepeaterBook in
// X-RB-App-Token, with the registered User-Agent (secret RB_USER_AGENT, as approved character for character), over
// HTTPS, redirects not followed. Answers are marked no-store; nothing of them is kept. The limits live in the D1
// database (RB_DB, else the flash log's FLASHES): numbers, a hash of the address, a hash of the search kept 10
// minutes, and metadata-only logs (time, kind, radius, count, status) kept 7 days. Never a location or a repeater.
//
//   GET  /v1/rb/config                 -> {enabled, siteKey, radius: {default, max}, results, gapMs, credit}
//   POST /v1/rb                        {type: prox|county, lat, lng, radius, state, county, band, mode, turnstile}
//                                      -> {count, results: [...], credit} or {detail, code} with the refusal
//   GET  /v1/rb/summary?key=ADMIN_KEY  the daily totals and flags (7 days), the pause and off state
//   POST /v1/rb/enable?key=ADMIN_KEY   back on after an auth or User-Agent error was fixed (clears the pause too)
//
// Switches: RB_ENABLED "1" (anything else: off for everyone at once, the kill switch); RB_TURNSTILE_SITEKEY (public)
// and the secret TURNSTILE_SECRET (Cloudflare Turnstile, a check on every search); ORIGINS (only the site's own pages).

export const RB = {
	url: "https://www.repeaterbook.com/api/export.php",
	credit: "Data courtesy of RepeaterBook.com",
	radiusDefault: 25, radiusMax: 50, results: 100,
	gapMs: 6000, userMin: 10, userDay: 50, svcMin: 30, svcDay: 500, svcNear: 400,
	svcSlots: 3, slotWaitMs: 10000, slotLeaseMs: 30000, fetchMs: 15000,
	dupMs: 10 * 60e3, pauseMs: 5 * 60e3, pauseMaxMs: 60 * 60e3, retry5xxMs: 30e3,
	blockMs: 24 * 3600e3, sweepCells: 8, sweepMs: 3600e3, refuseMax: 10, refuseMs: 10 * 60e3, logDays: 7,
	// RepeaterBook allows 5,000 unique listings in any 7 days. No listing is kept, so repeats can't be told apart: every
	// listing received counts, and the search stops short by what three searches at once could still bring
	weekListings: 5000, weekMargin: 300,
};
// The fields used, as RepeaterBook names them, and what the browser gets them as. Every other field is dropped here
const RB_FIELDS = {
	"State ID": "stateId", "Rptr ID": "id", Callsign: "call", Frequency: "freq", "Input Freq": "input", PL: "pl", TSQ: "tsq",
	DCS: "dcs", "Nearest City": "city", Landmark: "landmark", County: "county", State: "state", Lat: "lat", Long: "lng",
	Use: "use", "Operational Status": "status", "FM Analog": "fm", DMR: "dmr", "DMR Color Code": "cc", "APCO P-25": "p25",
	"P-25 NAC": "nac", NXDN: "nxdn", "NXDN RAN": "ran",
};
export const RB_MODES = { fm: "analog", dmr: "DMR", p25: "P25", nxdn: "NXDN" };
export const RB_BANDS = { "2m": [144, 148], "1.25m": [222, 225], "70cm": [420, 450], "33cm": [902, 928], "23cm": [1240, 1300] };
// The US states and territories by FIPS code (RepeaterBook's state_id); the county search covers one of their counties
export const RB_STATES = new Set(["01", "02", "04", "05", "06", "08", "09", "10", "11", "12", "13", "15", "16", "17", "18", "19", "20",
	"21", "22", "23", "24", "25", "26", "27", "28", "29", "30", "31", "32", "33", "34", "35", "36", "37", "38", "39", "40", "41",
	"42", "44", "45", "46", "47", "48", "49", "50", "51", "53", "54", "55", "56", "60", "66", "69", "72", "78"]);
const RB_AUTH = new Set(["auth_missing", "auth_invalid", "auth_inactive", "auth_revoked", "auth_scope_denied", "ua_mismatch"]);
const RB_COUNTY = /^[A-Za-z][A-Za-z .'-]{1,39}$/;
const RB_SCHEMA = [
	"CREATE TABLE IF NOT EXISTS rb_hits (uid TEXT NOT NULL, at INTEGER NOT NULL)",
	"CREATE INDEX IF NOT EXISTS rb_hits_at ON rb_hits (at)",
	"CREATE INDEX IF NOT EXISTS rb_hits_uid ON rb_hits (uid, at)",
	"CREATE TABLE IF NOT EXISTS rb_busy (uid TEXT PRIMARY KEY, until INTEGER NOT NULL)",
	"CREATE TABLE IF NOT EXISTS rb_slots (id TEXT PRIMARY KEY, until INTEGER NOT NULL)",
	"CREATE TABLE IF NOT EXISTS rb_fps (fp TEXT PRIMARY KEY, until INTEGER NOT NULL)",
	"CREATE TABLE IF NOT EXISTS rb_cells (uid TEXT NOT NULL, cell TEXT NOT NULL, at INTEGER NOT NULL)",
	"CREATE TABLE IF NOT EXISTS rb_refusals (uid TEXT NOT NULL, at INTEGER NOT NULL)",
	"CREATE TABLE IF NOT EXISTS rb_blocks (uid TEXT PRIMARY KEY, until INTEGER NOT NULL)",
	"CREATE TABLE IF NOT EXISTS rb_retry (uid TEXT PRIMARY KEY, until INTEGER NOT NULL)",
	"CREATE TABLE IF NOT EXISTS rb_state (k TEXT PRIMARY KEY, v TEXT)",
	"CREATE TABLE IF NOT EXISTS rb_log (at INTEGER NOT NULL, kind TEXT, radius INTEGER, count INTEGER, status INTEGER, code TEXT)",
	"CREATE INDEX IF NOT EXISTS rb_log_at ON rb_log (at)",
	"CREATE TABLE IF NOT EXISTS rb_flags (at INTEGER NOT NULL, kind TEXT NOT NULL)",
	"CREATE INDEX IF NOT EXISTS rb_flags_at ON rb_flags (at)",
];

// A refusal: the status, a code the editor words, and a line for anyone else
class RbRefusal extends HttpError {
	constructor(status, code, detail, extra = {}) {
		super(status, detail);
		this.code = code;
		this.extra = extra;
	}
}

// The search the editor sent, checked against the approved limits. Anything outside them is refused here
export function checkRb(body) {
	const out = (why) => new RbRefusal(422, "outside", why);
	if (!body || typeof body !== "object") throw new RbRefusal(400, "bad", "a JSON body");
	const band = body.band ?? "", mode = body.mode ?? "";
	if (band !== "" && !Object.hasOwn(RB_BANDS, band)) throw out("band: one of " + Object.keys(RB_BANDS).join(", "));
	if (mode !== "" && !Object.hasOwn(RB_MODES, mode)) throw out("mode: fm, dmr, p25 or nxdn");
	if (body.type === "prox") {
		const lat = Number(body.lat), lng = Number(body.lng), radius = body.radius == null || body.radius === "" ? RB.radiusDefault : Number(body.radius);
		if (!Number.isFinite(lat) || !Number.isFinite(lng) || lat < 14 || lat > 84 || lng < -180 || lng > -50) throw out("a location in North America");
		if (!Number.isInteger(radius) || radius < 1 || radius > RB.radiusMax) throw out(`radius: 1 to ${RB.radiusMax} miles`);
		return { type: "prox", lat: Math.round(lat * 1000) / 1000, lng: Math.round(lng * 1000) / 1000, radius, band, mode };
	}
	if (body.type === "county") {
		const state = String(body.state ?? "");
		const county = String(body.county ?? "").trim().replace(/\s+/g, " ").replace(/\s+(county|parish|borough)$/i, "");
		if (!RB_STATES.has(state)) throw out("state: a US state");
		if (!RB_COUNTY.test(county)) throw out("county: its name, letters only");
		return { type: "county", state, county, radius: 0, band, mode };
	}
	throw out("type: prox (nearby) or county");
}

export function rbQuery(q) {
	const p = new URLSearchParams();
	if (q.type === "prox") {
		p.set("qtype", "prox");
		p.set("lat", String(q.lat));
		p.set("lng", String(q.lng));
		p.set("dist", String(q.radius));
		p.set("dunit", "m");
	} else {
		p.set("state_id", q.state);
		p.set("county", q.county);
	}
	if (q.mode) p.set("mode", RB_MODES[q.mode]);
	return `${RB.url}?${p}`;
}

const hex = (buf) => [...new Uint8Array(buf)].map((b) => b.toString(16).padStart(2, "0")).join("");
async function hmac(key, text) {
	const k = await crypto.subtle.importKey("raw", new TextEncoder().encode(key), { name: "HMAC", hash: "SHA-256" }, false, ["sign"]);
	return hex(await crypto.subtle.sign("HMAC", k, new TextEncoder().encode(text))).slice(0, 32);
}
// The user (a keyed hash of the address), the search's fingerprint (location rounded to about half a mile, radius,
// filters) and its cell for the sweep check (about 17 miles, or the county): hashes, never the location itself
export async function rbKeys(secret, ip, q) {
	const uid = await hmac(secret, `u:${ip || "?"}`);
	const where = q.type === "prox" ? `${Math.round(q.lat / 0.007)},${Math.round(q.lng / 0.009)}` : `${q.state}/${q.county.toLowerCase()}`;
	const cellAt = q.type === "prox" ? `${Math.round(q.lat * 4)},${Math.round(q.lng * 4)}` : `${q.state}/${q.county.toLowerCase()}`;
	return { uid, fp: await hmac(secret, `f:${uid}:${q.type}:${where}:${q.radius}:${q.band}:${q.mode}`), cell: await hmac(secret, `c:${cellAt}`) };
}

const yes = (v) => /^(yes|y|1|true)$/i.test(String(v ?? "").trim());
const miles = (a, b, c, d) => {
	const r = Math.PI / 180, x = Math.sin(((c - a) * r) / 2) ** 2 + Math.cos(a * r) * Math.cos(c * r) * Math.sin(((d - b) * r) / 2) ** 2;
	return 3958.8 * 2 * Math.asin(Math.sqrt(x));
};
// RepeaterBook's answer as the browser gets it: the whitelisted fields only, off-air and GMRS left out, the band
// filter, closest first. An answer of more than 100 never gets here (rbFetch asks for a smaller search)
export function rbResults(answer, q) {
	const list = Array.isArray(answer?.results) ? answer.results : [];
	const out = [];
	for (const r of list) {
		if (!r || typeof r !== "object") continue;
		const o = {};
		for (const [from, to] of Object.entries(RB_FIELDS)) if (r[from] != null && r[from] !== "") o[to] = String(r[from]).slice(0, 80);
		const f = Number(o.freq);
		if (!Number.isFinite(f) || f <= 0) continue;
		if (/off/i.test(o.status || "")) continue;
		if (f >= 462 && f < 468) continue;	// GMRS: never asked for, never shown
		if (q.band && !(f >= RB_BANDS[q.band][0] && f <= RB_BANDS[q.band][1])) continue;
		for (const k of ["fm", "dmr", "p25", "nxdn"]) if (o[k] != null) o[k] = yes(o[k]);
		if (q.type === "prox" && Number.isFinite(Number(o.lat)) && Number.isFinite(Number(o.lng)))
			o.dist = Math.round(miles(q.lat, q.lng, Number(o.lat), Number(o.lng)) * 10) / 10;
		out.push(o);
	}
	out.sort(q.type === "prox" ? (a, b) => (a.dist ?? 1e9) - (b.dist ?? 1e9) : (a, b) => String(a.city || "").localeCompare(String(b.city || "")) || Number(a.freq) - Number(b.freq));
	return out.slice(0, RB.results);
}

const rbSchemaReady = new WeakMap();	// per database: its tables made once
async function rbDb(env) {
	const d = env.RB_DB || env.FLASHES;
	if (!d) return null;
	if (!rbSchemaReady.has(d)) rbSchemaReady.set(d, d.batch(RB_SCHEMA.map((q) => d.prepare(q))).catch((e) => {
		rbSchemaReady.delete(d);
		throw e;
	}));
	await rbSchemaReady.get(d);
	return d;
}
const changes = (r) => r?.meta?.changes ?? 0;
const dayStart = (now) => now - (now % 86400e3);
const getState = async (d, k) => (await d.prepare("SELECT v FROM rb_state WHERE k = ?").bind(k).first())?.v ?? null;
const setState = (d, k, v) => d.prepare("INSERT INTO rb_state (k, v) VALUES (?, ?) ON CONFLICT(k) DO UPDATE SET v = excluded.v").bind(k, v == null ? null : String(v)).run();
const flag = (d, kind, now) => d.prepare("INSERT INTO rb_flags (at, kind) VALUES (?, ?)").bind(now, kind).run();
// The listings received in the last 7 days, from the counts in the log
const weekCount = async (d, now) => (await d.prepare("SELECT COALESCE(SUM(count), 0) AS n FROM rb_log WHERE at >= ?").bind(now - RB.logDays * 86400e3).first())?.n ?? 0;
const rbLog = (d, now, q, count, status, code) => d.prepare("INSERT INTO rb_log (at, kind, radius, count, status, code) VALUES (?, ?, ?, ?, ?, ?)")
	.bind(now, q?.type ?? null, q?.radius ?? null, count, status, code ?? null).run();

// What is past its time goes: limits after a day, fingerprints after 10 minutes, logs and flags after 7 days
export async function rbPurge(d, now = Date.now()) {
	await d.batch([
		d.prepare("DELETE FROM rb_hits WHERE at < ?").bind(now - 2 * 86400e3),
		d.prepare("DELETE FROM rb_busy WHERE until < ?").bind(now),
		d.prepare("DELETE FROM rb_slots WHERE until < ?").bind(now),
		d.prepare("DELETE FROM rb_fps WHERE until < ?").bind(now),
		d.prepare("DELETE FROM rb_cells WHERE at < ?").bind(now - RB.sweepMs),
		d.prepare("DELETE FROM rb_refusals WHERE at < ?").bind(now - RB.refuseMs),
		d.prepare("DELETE FROM rb_blocks WHERE until < ?").bind(now),
		d.prepare("DELETE FROM rb_retry WHERE until < ?").bind(now),
		d.prepare("DELETE FROM rb_log WHERE at < ?").bind(now - RB.logDays * 86400e3),
		d.prepare("DELETE FROM rb_flags WHERE at < ?").bind(now - RB.logDays * 86400e3),
	]);
}

// A refusal counts against the user: 10 in 10 minutes and they are blocked for a day
async function refuse(d, uid, now, err, flagKind = null) {
	await d.prepare("INSERT INTO rb_refusals (uid, at) VALUES (?, ?)").bind(uid, now).run();
	if (flagKind) await flag(d, flagKind, now);
	const n = (await d.prepare("SELECT COUNT(*) AS n FROM rb_refusals WHERE uid = ? AND at > ?").bind(uid, now - RB.refuseMs).first())?.n ?? 0;
	if (n >= RB.refuseMax) {
		await d.prepare("INSERT INTO rb_blocks (uid, until) VALUES (?, ?) ON CONFLICT(uid) DO UPDATE SET until = excluded.until").bind(uid, now + RB.blockMs).run();
		await flag(d, "refused", now);
	}
	return err;
}

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// One search, start to end. opts: {fetch, now, sleep} for the tests
export async function rbSearch(env, q, keys, opts = {}) {
	const d = await rbDb(env);
	if (!d) throw new RbRefusal(503, "off", "RepeaterBook search isn't set up on this build service");
	const fetchImpl = opts.fetch || globalThis.fetch, wait = opts.sleep || sleep;
	const clock = opts.now || Date.now;
	let now = clock();
	const { uid, fp, cell } = keys;
	await rbPurge(d, now);
	// the service's own state: off after an auth or User-Agent error, paused after a 429
	const off = await getState(d, "off");
	if (off) throw new RbRefusal(503, "off", "RepeaterBook search is off for now");
	const pause = Number(await getState(d, "pause_until")) || 0;
	if (pause > now) throw new RbRefusal(503, "busy", "RepeaterBook is busy, try again later", { retryS: Math.ceil((pause - now) / 1000) });
	const blocked = await d.prepare("SELECT until FROM rb_blocks WHERE uid = ? AND until > ?").bind(uid, now).first();
	if (blocked) throw new RbRefusal(429, "blocked", "searches from here are stopped for a day", { retryS: Math.ceil((blocked.until - now) / 1000) });
	const retry = await d.prepare("SELECT until FROM rb_retry WHERE uid = ? AND until > ?").bind(uid, now).first();
	if (retry) throw await refuse(d, uid, now, new RbRefusal(429, "wait", "wait a little before searching again", { retryS: Math.ceil((retry.until - now) / 1000) }));
	// one search at a time per user
	await d.prepare("DELETE FROM rb_busy WHERE uid = ? AND until < ?").bind(uid, now).run();
	if (!changes(await d.prepare("INSERT OR IGNORE INTO rb_busy (uid, until) VALUES (?, ?)").bind(uid, now + RB.slotLeaseMs).run()))
		throw await refuse(d, uid, now, new RbRefusal(429, "one_at_a_time", "one search at a time"));
	let slot = null;
	try {
		// the same search from the same user within 10 minutes: the results on screen
		const dup = await d.prepare("INSERT INTO rb_fps (fp, until) VALUES (?, ?) ON CONFLICT(fp) DO UPDATE SET until = excluded.until WHERE rb_fps.until < ?")
			.bind(fp, now + RB.dupMs, now).run();
		if (!changes(dup)) throw await refuse(d, uid, now, new RbRefusal(409, "duplicate", "the same search again: use the results on screen"));
		const fpBack = () => d.prepare("DELETE FROM rb_fps WHERE fp = ?").bind(fp).run();
		// the 7-day allowance of listings
		if ((await weekCount(d, now)) >= RB.weekListings - RB.weekMargin) {
			await fpBack();
			await flag(d, "week", now);
			throw new RbRefusal(503, "week", "this week's RepeaterBook allowance is used up: try again in a day or two");
		}
		// the user's and the service's limits, checked and counted in one statement
		const day = dayStart(now);
		const counted = await d.prepare(
			"INSERT INTO rb_hits (uid, at) SELECT ?1, ?2 WHERE " +
			"COALESCE((SELECT MAX(at) FROM rb_hits WHERE uid = ?1), 0) <= ?2 - ?3 AND " +
			"(SELECT COUNT(*) FROM rb_hits WHERE uid = ?1 AND at > ?2 - 60000) < ?4 AND " +
			"(SELECT COUNT(*) FROM rb_hits WHERE uid = ?1 AND at >= ?5) < ?6 AND " +
			"(SELECT COUNT(*) FROM rb_hits WHERE at > ?2 - 60000) < ?7 AND " +
			"(SELECT COUNT(*) FROM rb_hits WHERE at >= ?5) < ?8")
			.bind(uid, now, RB.gapMs, RB.userMin, day, RB.userDay, RB.svcMin, RB.svcDay).run();
		if (!changes(counted)) {
			await fpBack();
			const n = async (sql, ...a) => (await d.prepare(sql).bind(...a).first())?.n ?? 0;
			if ((await n("SELECT COUNT(*) AS n FROM rb_hits WHERE at >= ?", day)) >= RB.svcDay) {
				await flag(d, "cap", now);
				throw new RbRefusal(503, "cap", "today's searches are used up: try again tomorrow");
			}
			if ((await n("SELECT COUNT(*) AS n FROM rb_hits WHERE at > ?", now - 60000)) >= RB.svcMin) {
				await flag(d, "svc_minute", now);
				throw new RbRefusal(503, "busy", "RepeaterBook search is busy: try again in a minute", { retryS: 60 });
			}
			if ((await n("SELECT COUNT(*) AS n FROM rb_hits WHERE uid = ? AND at >= ?", uid, day)) >= RB.userDay)
				throw await refuse(d, uid, now, new RbRefusal(429, "day", "that's the most searches for today"), "limit");
			if ((await n("SELECT COUNT(*) AS n FROM rb_hits WHERE uid = ? AND at > ?", uid, now - 60000)) >= RB.userMin)
				throw await refuse(d, uid, now, new RbRefusal(429, "minute", "too many searches: wait a minute", { retryS: 60 }), "limit");
			throw await refuse(d, uid, now, new RbRefusal(429, "wait", "wait a few seconds between searches", { retryS: Math.ceil(RB.gapMs / 1000) }));
		}
		if ((await d.prepare("SELECT COUNT(*) AS n FROM rb_hits WHERE at >= ?").bind(day).first())?.n === RB.svcNear) await flag(d, "near_cap", now);
		// many places from one user in an hour: a sweep, stopped for a day
		await d.prepare("INSERT INTO rb_cells (uid, cell, at) VALUES (?, ?, ?)").bind(uid, cell, now).run();
		const cells = (await d.prepare("SELECT COUNT(DISTINCT cell) AS n FROM rb_cells WHERE uid = ? AND at > ?").bind(uid, now - RB.sweepMs).first())?.n ?? 0;
		if (cells >= RB.sweepCells) {
			await d.prepare("INSERT INTO rb_blocks (uid, until) VALUES (?, ?) ON CONFLICT(uid) DO UPDATE SET until = excluded.until").bind(uid, now + RB.blockMs).run();
			await flag(d, "sweep", now);
			throw new RbRefusal(429, "blocked", "searches from here are stopped for a day", { retryS: RB.blockMs / 1000 });
		}
		// at most 3 searches at RepeaterBook at once: wait up to 10 seconds for a turn
		const id = `${uid}:${now}`;
		for (let waited = 0; ; waited += 250) {
			now = clock();
			await d.prepare("DELETE FROM rb_slots WHERE until < ?").bind(now).run();
			if (changes(await d.prepare("INSERT INTO rb_slots (id, until) SELECT ?, ? WHERE (SELECT COUNT(*) FROM rb_slots) < ?").bind(id, now + RB.slotLeaseMs, RB.svcSlots).run())) {
				slot = id;
				break;
			}
			if (waited >= RB.slotWaitMs) {
				await rbLog(d, now, q, 0, 503, "slots");
				throw new RbRefusal(503, "busy", "RepeaterBook search is busy: try again in a minute", { retryS: 60 });
			}
			await wait(250);
		}
		try {
			return await rbFetch(env, d, q, uid, fetchImpl, clock);
		} catch (e) {
			await fpBack();	// no answer to reuse: the same search may go again
			throw e;
		}
	} finally {
		if (slot) await d.prepare("DELETE FROM rb_slots WHERE id = ?").bind(slot).run();
		await d.prepare("DELETE FROM rb_busy WHERE uid = ?").bind(uid).run();
	}
}

// The one call to RepeaterBook and what its answer means
async function rbFetch(env, d, q, uid, fetchImpl, clock) {
	let r, text = "";
	const now = clock();
	try {
		r = await fetchImpl(rbQuery(q), {
			method: "GET", redirect: "manual",
			headers: { "X-RB-App-Token": env.RB_APP_TOKEN, "User-Agent": env.RB_USER_AGENT, Accept: "application/json" },
			signal: AbortSignal.timeout(RB.fetchMs),
		});
		text = await r.text();
	} catch {
		await rbLog(d, now, q, 0, 0, "network");
		await d.prepare("INSERT INTO rb_retry (uid, until) VALUES (?, ?) ON CONFLICT(uid) DO UPDATE SET until = excluded.until").bind(uid, now + RB.retry5xxMs).run();
		throw new RbRefusal(502, "error", "RepeaterBook didn't answer: try again in 30 seconds", { retryS: 30 });
	}
	let body = null;
	try {
		body = JSON.parse(text);
	} catch { /* below */ }
	const code = String(body?.code || body?.error || body?.error_code || "").toLowerCase();
	const status = r.status;
	if (status === 429 || code === "rate_limited") {
		// pause everything: Retry-After, else 5 minutes; each 429 within the hour doubles the pause, to 1 hour
		const last = Number(await getState(d, "last429")) || 0, lastPause = Number(await getState(d, "pause_ms")) || 0;
		const after = r.headers.get("Retry-After") || "";	// seconds, or an HTTP date
		const ra = /^\s*\d+\s*$/.test(after) ? Number(after) * 1000 : Date.parse(after) - now;
		let ms = ra > 0 ? ra : RB.pauseMs;
		// the doubling stops at an hour; a longer Retry-After is kept whole
		if (last && now - last < lastPause + 3600e3) ms = Math.max(ms, Math.min(lastPause * 2, RB.pauseMaxMs));
		await setState(d, "pause_until", now + ms);
		await setState(d, "pause_ms", ms);
		await setState(d, "last429", now);
		await flag(d, "429", now);
		await rbLog(d, now, q, 0, 429, "rate_limited");
		throw new RbRefusal(503, "busy", "RepeaterBook is busy, try again later", { retryS: Math.ceil(ms / 1000) });
	}
	if (RB_AUTH.has(code) || status === 401 || status === 403) {
		// the token or the User-Agent: off until the cause is fixed (POST /v1/rb/enable), never retried
		await setState(d, "off", code || `http_${status}`);
		await flag(d, "auth", now);
		await rbLog(d, now, q, 0, status, code || null);
		throw new RbRefusal(503, "off", "RepeaterBook search is off for now");
	}
	if (status >= 300 && status < 400) {
		// not followed, and a stop: off until the owner has looked, as for an auth error
		await setState(d, "off", "redirect");
		await flag(d, "redirect", now);
		await rbLog(d, now, q, 0, status, "redirect");
		throw new RbRefusal(503, "off", "RepeaterBook search is off for now");
	}
	if (status === 422 || code === "response_outside_agreement") {
		await flag(d, "outside", now);
		await rbLog(d, now, q, 0, status, code || null);
		throw new RbRefusal(422, "too_wide", "RepeaterBook wants a smaller search: try a smaller radius");
	}
	if (status === 400) {
		await rbLog(d, now, q, 0, 400, code || null);
		throw new RbRefusal(400, "place", "RepeaterBook couldn't use that state or county: check it");
	}
	if (status !== 200 || !body) {
		await rbLog(d, now, q, 0, status, code || "error");
		await d.prepare("INSERT INTO rb_retry (uid, until) VALUES (?, ?) ON CONFLICT(uid) DO UPDATE SET until = excluded.until").bind(uid, now + RB.retry5xxMs).run();
		throw new RbRefusal(502, "error", "RepeaterBook had a problem: try again in 30 seconds", { retryS: 30 });
	}
	// more than 100: none are shown, the user is asked for a smaller search (the approval)
	const received = Array.isArray(body.results) ? body.results.length : 0;
	if (received > RB.results) {
		await rbLog(d, now, q, received, 200, "too_many");
		throw new RbRefusal(422, "too_wide", "more than 100 repeaters: try a smaller radius or one mode");
	}
	const results = rbResults(body, q);
	await rbLog(d, now, q, received, 200, null);
	return { count: results.length, results, credit: RB.credit };
}

// The owner's view: each day's searches, results and refusals, the flags, and whether the service is off or paused
export async function rbSummary(env, now = Date.now()) {
	const d = await rbDb(env);
	if (!d) return { enabled: false };
	await rbPurge(d, now);
	const since = now - RB.logDays * 86400e3;
	const { results: log } = await d.prepare("SELECT date(at / 1000, 'unixepoch') AS day, status, COUNT(*) AS n, SUM(count) AS results FROM rb_log WHERE at >= ? GROUP BY day, status ORDER BY day").bind(since).all();
	const { results: flags } = await d.prepare("SELECT date(at / 1000, 'unixepoch') AS day, kind, COUNT(*) AS n FROM rb_flags WHERE at >= ? GROUP BY day, kind ORDER BY day").bind(since).all();
	const { results: refused } = await d.prepare("SELECT COUNT(*) AS n FROM rb_refusals").all();
	const today = (await d.prepare("SELECT COUNT(*) AS n FROM rb_hits WHERE at >= ?").bind(dayStart(now)).first())?.n ?? 0;
	const blocked = (await d.prepare("SELECT COUNT(*) AS n FROM rb_blocks WHERE until > ?").bind(now).first())?.n ?? 0;
	const pause = Number(await getState(d, "pause_until")) || 0;
	return {
		enabled: env.RB_ENABLED === "1", off: await getState(d, "off"), pausedUntil: pause > now ? new Date(pause).toISOString() : null,
		today: { searches: today, cap: RB.svcDay }, week: { listings: await weekCount(d, now), allowance: RB.weekListings }, blockedUsers: blocked, refusalsLast10Min: refused[0]?.n ?? 0, days: log, flags,
	};
}

export async function rbEnable(env) {
	const d = await rbDb(env);
	if (!d) return;
	await d.batch([d.prepare("DELETE FROM rb_state WHERE k IN ('off', 'pause_until')")]);
}

// Cloudflare Turnstile: the check on a search, from our own pages
export async function rbTurnstile(env, token, ip, fetchImpl = globalThis.fetch) {
	if (!env.TURNSTILE_SECRET || typeof token !== "string" || token.length < 10 || token.length > 2048) return false;
	const form = new FormData();
	form.set("secret", env.TURNSTILE_SECRET);
	form.set("response", token);
	if (ip) form.set("remoteip", ip);
	try {
		const r = await fetchImpl("https://challenges.cloudflare.com/turnstile/v0/siteverify", { method: "POST", body: form });
		const j = await r.json();
		const hosts = rbOrigins(env).map((o) => new URL(o).hostname);
		return j?.success === true && (!j.hostname || hosts.includes(j.hostname)) && (!j.action || j.action === "rb_search");
	} catch {
		return false;
	}
}

const rbOrigins = (env) => String(env.ORIGINS || "").split(",").map((s) => s.trim()).filter((s) => /^https:\/\//.test(s));

export function rbConfig(env) {
	const on = env.RB_ENABLED === "1" && !!env.RB_APP_TOKEN && !!env.RB_USER_AGENT && !!env.TURNSTILE_SECRET && !!env.RB_TURNSTILE_SITEKEY && !!(env.RB_DB || env.FLASHES);
	return { enabled: on, siteKey: on ? env.RB_TURNSTILE_SITEKEY : null, radius: { default: RB.radiusDefault, max: RB.radiusMax },
		results: RB.results, gapMs: RB.gapMs, credit: RB.credit, bands: Object.keys(RB_BANDS), modes: Object.keys(RB_MODES) };
}

const rbJson = (obj, status = 200) => new Response(JSON.stringify(obj), { status, headers: { "Content-Type": "application/json", "Cache-Control": "no-store" } });

// POST /v1/rb: the switch, our pages only, the search's limits, the Turnstile check, then the search
export async function postRb(env, request, opts = {}) {
	const ip = request.headers.get("CF-Connecting-IP") || "";
	try {
		if (!rbConfig(env).enabled) throw new RbRefusal(503, "off", "RepeaterBook search is off for now");
		const d = await rbDb(env);
		const now = (opts.now || Date.now)();
		const origin = request.headers.get("Origin") || "";
		if (!rbOrigins(env).includes(origin)) {
			await flag(d, "origin", now);
			throw new RbRefusal(403, "origin", "only from the MM ComTech web flasher");
		}
		const text = await request.text();
		if (text.length > 4096) throw new RbRefusal(413, "bad", "too long");
		let body = null;
		try {
			body = JSON.parse(text);
		} catch { /* checkRb */ }
		let q;
		try {
			q = checkRb(body);
		} catch (e) {
			if (e.code === "outside") await flag(d, "outside", now);
			throw e;
		}
		if (!(await rbTurnstile(env, body.turnstile, ip, opts.fetch))) {
			await flag(d, "turnstile", now);
			throw new RbRefusal(403, "turnstile", "the check didn't pass: try again");
		}
		const keys = await rbKeys(env.RB_APP_TOKEN, ip, q);
		return rbJson(await rbSearch(env, q, keys, opts));
	} catch (e) {
		if (e instanceof RbRefusal) return rbJson({ detail: e.message, code: e.code, credit: RB.credit, ...e.extra }, e.status);
		return rbJson({ detail: "the search failed", code: "error", credit: RB.credit }, 500);
	}
}

// ---------------------------------------------------------------------------------------------------------------
// Reports from Locals (MM ComTech Prep, https://github.com/KE0TSE/mmcomtech-prep: service/reports.js is the source).
// What people see near them, shown to others nearby as unverified. Kept in the D1 database FLASHES, in tables of its own.
//
//   GET  /v1/reports/config            -> {enabled, siteKey, approve}
//   GET  /v1/reports?lat=&lon=&miles=  -> {reports: [...]}   what's current, newest first (the page sends a rounded spot)
//   POST /v1/reports                   {kind, type, text, where, lat, lon, ago, turnstile} -> {report, token}
//   POST /v1/reports/vote              {id, vote: still|clear|flag, turnstile} -> {report|null}
//   POST /v1/reports/remove            {id, token}: the sender takes theirs back
//   POST /v1/reports/code              {code} -> {ok}: whether a trusted reporter's code works
//   POST /v1/reports/owner             {key: ADMIN_KEY, op: list|show|hide|delete|block|code_add|code_off, id, name}
//                                      -> {reports, codes, code?}
//
// On when FLASHES (or RB_DB), TURNSTILE_SECRET and RB_TURNSTILE_SITEKEY are set. REPORTS_ENABLED "0" turns it off at once.
// REPORTS_APPROVE "1": a report waits for the owner before anyone sees it.
//
// Trusted reporters: the owner makes a code for a person. A report sent with one shows at once, with a badge, and has
// limits of its own. Only the code's hash is kept, and the person's name is shown to the owner alone. A code turned
// off takes its badge off what it sent.
//
// No address is kept: a keyed hash of it limits how much one sender can do, and goes with the report. Spots are
// rounded to a hundredth of a degree (about half a mile). Everything is deleted LR.keepMs after it stops showing.

export const LR = {
	hourMax: 3, dayMax: 8, voteDay: 60, allDay: 600, flagsHide: 3, clearsDone: 2,
	lifeMaxMs: 3 * 86400e3, clearedMs: 3600e3, keepMs: 2 * 86400e3, blockMs: 30 * 86400e3, dupMs: 6 * 3600e3,
	textMin: 10, textMax: 500, whereMax: 80, listMax: 200, milesMax: 250, keyTries: 10,
	trustHour: 10, trustDay: 30, trustFlags: 6, codesMax: 200,
};
// Each kind: how many hours a report shows unless someone says it's still going on
export const LR_KINDS = { disaster: 24, road: 12, police: 4, government: 12, utility: 12, hazard: 12, other: 12 };
const LR_SCHEMA = [
	"CREATE TABLE IF NOT EXISTS lr_reports (id TEXT PRIMARY KEY, at INTEGER NOT NULL, seen INTEGER NOT NULL, expires INTEGER NOT NULL, kind TEXT NOT NULL, type TEXT," +
		" text TEXT NOT NULL, place TEXT, lat REAL NOT NULL, lon REAL NOT NULL, state TEXT NOT NULL, still INTEGER NOT NULL DEFAULT 0, clear INTEGER NOT NULL DEFAULT 0," +
		" flags INTEGER NOT NULL DEFAULT 0, checked INTEGER NOT NULL DEFAULT 0, uid TEXT NOT NULL, token TEXT NOT NULL)",
	"CREATE INDEX IF NOT EXISTS lr_expires ON lr_reports (expires)",
	"CREATE TABLE IF NOT EXISTS lr_votes (id TEXT NOT NULL, uid TEXT NOT NULL, vote TEXT NOT NULL, at INTEGER NOT NULL, PRIMARY KEY (id, uid, vote))",
	"CREATE TABLE IF NOT EXISTS lr_blocks (uid TEXT PRIMARY KEY, until INTEGER NOT NULL)",
	"CREATE TABLE IF NOT EXISTS lr_codes (id TEXT PRIMARY KEY, name TEXT NOT NULL, hash TEXT NOT NULL UNIQUE, made INTEGER NOT NULL, used INTEGER, off INTEGER NOT NULL DEFAULT 0)",
	"CREATE TABLE IF NOT EXISTS lr_trust (id TEXT PRIMARY KEY, code TEXT NOT NULL)",
	"CREATE TABLE IF NOT EXISTS lr_tries (uid TEXT NOT NULL, what TEXT NOT NULL, at INTEGER NOT NULL)",
];

export class LrRefusal extends Error {
	constructor(status, code, message) {
		super(message);
		Object.assign(this, { status, code });
	}
}

let lrReady = null;
async function lrDb(env) {
	const d = env.FLASHES || env.RB_DB;
	lrReady ||= d.batch(LR_SCHEMA.map((q) => d.prepare(q))).catch((e) => {
		lrReady = null;
		throw e;
	});
	await lrReady;
	return d;
}

export function lrConfig(env) {
	const on = env.REPORTS_ENABLED !== "0" && !!(env.FLASHES || env.RB_DB) && !!env.TURNSTILE_SECRET && !!env.RB_TURNSTILE_SITEKEY;
	return { enabled: on, siteKey: on ? env.RB_TURNSTILE_SITEKEY : null, approve: env.REPORTS_APPROVE === "1" };
}

// A report with the name of the trusted reporter who sent it, while their code is on
const LR_ROW = "SELECT r.*, (SELECT c.name FROM lr_trust x JOIN lr_codes c ON c.id = x.code WHERE x.id = r.id AND c.off = 0) AS who FROM lr_reports r";

const lrHex = (buf) => [...new Uint8Array(buf)].map((b) => b.toString(16).padStart(2, "0")).join("");
const lrSha = async (s) => lrHex(await crypto.subtle.digest("SHA-256", new TextEncoder().encode(s)));

// The sender, as a keyed hash of the address. One home or phone on IPv6 is a /64, so its first four groups
export async function lrUid(env, ip) {
	let a = String(ip || "?").toLowerCase();
	if (a.includes(":")) {
		const [l, r = ""] = a.split("::");
		const left = l ? l.split(":") : [], right = r ? r.split(":") : [];
		const all = a.includes("::") ? [...left, ...Array(Math.max(0, 8 - left.length - right.length)).fill("0"), ...right] : left;
		a = all.slice(0, 4).map((g) => g.replace(/^0+(?=.)/, "")).join(":");
	}
	const key = await crypto.subtle.importKey("raw", new TextEncoder().encode(`lr:${env.TURNSTILE_SECRET}`), { name: "HMAC", hash: "SHA-256" }, false, ["sign"]);
	return lrHex(await crypto.subtle.sign("HMAC", key, new TextEncoder().encode(a))).slice(0, 32);
}

const lrClean = (s) => String(s ?? "").normalize("NFKC").replace(/[\p{Cc}\p{Cf}\u2028\u2029]+/gu, " ").replace(/\s+/g, " ").trim();

// What a public report about a place must not carry: links, and anything that points at one person or home
const LR_NO = [
	[/https?:|www\.|\b[a-z0-9-]+\.(com|net|org|info|io|co|us|me|gov|ly|gg|tv|xyz)\b/i, "Leave out links and web addresses."],
	[/\S+@\S+\.\S+/, "Leave out email addresses."],
	[/(?:\+?1[\s.-]?)?\(?\d{3}\)?[\s.-]\d{3}[\s.-]?\d{4}\b|\b\d{10,}\b/, "Leave out phone numbers."],
	// a number then up to three words then a kind of street, unless a road number or a joining word shows it's something else
	[/(?<!\b(?:hwy|highway|route|rt|us|co|sh|cr|i|interstate|exit|marker|mile|milepost|mp)[\s.-]*)\b\d{1,6}\s+(?!block\b)(?:(?!(?:at|and|on|near|by|to|from|of|in|off|past|between|along|the|closed|miles?|lanes?|cars?|feet|ft|blocks?)\b)[a-z0-9.'-]+\s+){1,3}(?:st|street|ave|avenue|dr|drive|ln|lane|ct|court|cir|circle|pl|place|way|ter|terrace|blvd|boulevard|trl|trail|rd|road)\b/i,
		"Leave out house numbers. Use cross streets, a mile marker or a block, such as \"800 block of Main St\"."],
	[/\b(?:license\s+)?plate\s*(?:#|no\.?|number|is|:)+\s*[a-z0-9-]{4,8}\b/i, "Leave out license plates."],
];

export function lrCheck(body) {
	const bad = (m) => new LrRefusal(422, "bad", m);
	if (!body || typeof body !== "object") throw bad("Fill in the form.");
	if (!Object.hasOwn(LR_KINDS, body.kind)) throw bad("Choose what kind of thing it is.");
	const text = lrClean(body.text), where = lrClean(body.where), type = lrClean(body.type).slice(0, 40);
	if (text.length < LR.textMin) throw bad("Say a little more about what you saw.");
	if (text.length > LR.textMax) throw bad(`Keep it under ${LR.textMax} characters.`);
	if (where.length > LR.whereMax) throw bad("Make the place shorter.");
	for (const [re, m] of LR_NO) if (re.test(text) || re.test(where) || re.test(type)) throw bad(m);
	const lat = body.lat, lon = body.lon;
	if (typeof lat !== "number" || typeof lon !== "number" || !(Math.abs(lat) <= 85) || !(Math.abs(lon) <= 180)) throw bad("Choose the place on the map.");
	const ago = Number.isInteger(body.ago) && body.ago >= 0 && body.ago <= 1440 ? body.ago : 0;
	const round = (v) => Math.round(v * 100) / 100;
	return { kind: body.kind, type, text, where, lat: round(lat), lon: round(lon), ago };
}

const lrOrigins = (env) => String(env.ORIGINS || "").split(",").map((s) => s.trim()).filter((s) => /^https:\/\//.test(s));

async function lrHuman(env, token, action, ip, fetchImpl) {
	if (typeof token !== "string" || token.length < 10 || token.length > 2048) return false;
	const form = new FormData();
	form.set("secret", env.TURNSTILE_SECRET);
	form.set("response", token);
	if (ip) form.set("remoteip", ip);
	try {
		const j = await (await fetchImpl("https://challenges.cloudflare.com/turnstile/v0/siteverify", { method: "POST", body: form })).json();
		const hosts = lrOrigins(env).map((o) => new URL(o).hostname);
		return j?.success === true && (!j.hostname || hosts.includes(j.hostname)) && (!j.action || j.action === action);
	} catch {
		return false;
	}
}

const lrOut = (r) => ({ id: r.id, at: r.at, seen: r.seen, expires: r.expires, kind: r.kind, type: r.type || "", text: r.text, where: r.place || "", lat: r.lat, lon: r.lon,
	still: r.still, clear: r.clear, cleared: r.state === "cleared", trusted: !!r.who });

export async function lrPurge(d, now = Date.now()) {
	await d.batch([
		d.prepare("DELETE FROM lr_votes WHERE id IN (SELECT id FROM lr_reports WHERE expires < ?)").bind(now - LR.keepMs),
		d.prepare("DELETE FROM lr_reports WHERE expires < ?").bind(now - LR.keepMs),
		d.prepare("DELETE FROM lr_trust WHERE id NOT IN (SELECT id FROM lr_reports)"),
		d.prepare("DELETE FROM lr_blocks WHERE until < ?").bind(now),
		d.prepare("DELETE FROM lr_tries WHERE at < ?").bind(now - 86400e3),
	]);
}
export async function lrScheduled(env) {
	if (env.FLASHES || env.RB_DB) await lrPurge(await lrDb(env));
}

export async function lrList(env, url, now = Date.now()) {
	const d = await lrDb(env);
	const lat = parseFloat(url.searchParams.get("lat")), lon = parseFloat(url.searchParams.get("lon"));
	const mi = Math.min(Math.max(parseFloat(url.searchParams.get("miles")) || 100, 1), LR.milesMax);
	const cols = `${LR_ROW} WHERE expires > ? AND state IN ('open', 'cleared')`;
	let q;
	if (Math.abs(lat) <= 85 && Math.abs(lon) <= 180) {
		const dy = mi / 69, dx = mi / (69 * Math.cos(lat * Math.PI / 180));
		q = d.prepare(`${cols} AND lat BETWEEN ? AND ? AND lon BETWEEN ? AND ? ORDER BY at DESC LIMIT ${LR.listMax}`).bind(now, lat - dy, lat + dy, lon - dx, lon + dx);
	} else q = d.prepare(`${cols} ORDER BY at DESC LIMIT ${LR.listMax}`).bind(now);
	return { reports: (await q.all()).results.map(lrOut) };
}

const lrCount = async (d, sql, ...args) => (await d.prepare(sql).bind(...args).first())?.n ?? 0;

async function lrNotBlocked(d, uid, now) {
	if (await lrCount(d, "SELECT COUNT(*) AS n FROM lr_blocks WHERE uid = ? AND until > ?", uid, now)) throw new LrRefusal(403, "blocked", "Reports from this connection are turned off.");
}

// Codes look like K7QM-2WXP-9RTD: no letters or digits that look alike, and typed any way the person likes
const LR_ABC = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
export const lrNorm = (s) => String(s ?? "").toUpperCase().replace(/[^A-Z0-9]/g, "").slice(0, 20);
const lrMakeCode = () => [...crypto.getRandomValues(new Uint8Array(12))].map((b, i) => (i && i % 4 === 0 ? "-" : "") + LR_ABC[b % 32]).join("");

// The person a code belongs to, or null when none was sent. A wrong one is refused, never passed over in silence
export async function lrTrusted(d, code, uid, now) {
	const c = lrNorm(code);
	if (!c) return null;
	if (await lrCount(d, "SELECT COUNT(*) AS n FROM lr_tries WHERE uid = ? AND what = 'code' AND at > ?", uid, now - 3600e3) >= LR.keyTries) throw new LrRefusal(429, "limit", "Too many tries with a code. Wait an hour.");
	const who = await d.prepare("SELECT id, name FROM lr_codes WHERE hash = ? AND off = 0").bind(await lrSha(`code:${c}`)).first();
	if (who) return who;
	await d.prepare("INSERT INTO lr_tries (uid, what, at) VALUES (?, 'code', ?)").bind(uid, now).run();
	throw new LrRefusal(403, "code", "That trusted reporter code doesn't work. It may have been turned off.");
}

export async function lrPost(env, body, uid, now = Date.now()) {
	const d = await lrDb(env), r = lrCheck(body);
	const who = await lrTrusted(d, body.code, uid, now);
	if (!who) await lrNotBlocked(d, uid, now);
	// a trusted reporter's limits go with the code, wherever it's used from
	const by = who ? `code:${who.id}` : uid;
	// lr_tries, not the reports, is counted: taking a report back doesn't give another try
	const [hour, day, all, dup] = await Promise.all([
		lrCount(d, "SELECT COUNT(*) AS n FROM lr_tries WHERE uid = ? AND what = 'post' AND at > ?", by, now - 3600e3),
		lrCount(d, "SELECT COUNT(*) AS n FROM lr_tries WHERE uid = ? AND what = 'post' AND at > ?", by, now - 86400e3),
		lrCount(d, "SELECT COUNT(*) AS n FROM lr_tries WHERE what = 'post' AND at > ?", now - 86400e3),
		lrCount(d, "SELECT COUNT(*) AS n FROM lr_reports WHERE uid = ? AND text = ? AND at > ?", uid, r.text, now - LR.dupMs),
	]);
	if (dup) throw new LrRefusal(409, "dup", "You already sent that one.");
	if (hour >= (who ? LR.trustHour : LR.hourMax) || day >= (who ? LR.trustDay : LR.dayMax)) throw new LrRefusal(429, "limit", "That's the most reports you can send for now. Try again later.");
	if (!who && all >= LR.allDay) throw new LrRefusal(503, "full", "The report board is full for today.");
	const id = crypto.randomUUID(), token = crypto.randomUUID();
	const state = env.REPORTS_APPROVE === "1" && !who ? "waiting" : "open";
	const row = { id, at: now, seen: now - r.ago * 60e3, expires: now + LR_KINDS[r.kind] * 3600e3, kind: r.kind, type: r.type, text: r.text, place: r.where, lat: r.lat, lon: r.lon, state, still: 0, clear: 0, who: who?.name };
	await d.batch([
		d.prepare("INSERT INTO lr_reports (id, at, seen, expires, kind, type, text, place, lat, lon, state, uid, token) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)")
			.bind(id, row.at, row.seen, row.expires, r.kind, r.type, r.text, r.where, r.lat, r.lon, state, uid, await lrSha(token)),
		d.prepare("INSERT INTO lr_tries (uid, what, at) VALUES (?, 'post', ?)").bind(by, now),
		...(who ? [d.prepare("INSERT INTO lr_trust (id, code) VALUES (?, ?)").bind(id, who.id), d.prepare("UPDATE lr_codes SET used = ? WHERE id = ?").bind(now, who.id)] : []),
	]);
	return { report: lrOut(row), waiting: state === "waiting", token };
}

export async function lrVote(env, body, uid, now = Date.now()) {
	const d = await lrDb(env), id = String(body?.id || ""), vote = body?.vote;
	if (!["still", "clear", "flag"].includes(vote)) throw new LrRefusal(422, "bad", "Not a choice.");
	await lrNotBlocked(d, uid, now);
	const r = await d.prepare(`${LR_ROW} WHERE id = ? AND expires > ? AND state IN ('open', 'cleared')`).bind(id, now).first();
	if (!r) throw new LrRefusal(404, "gone", "That report is no longer up.");
	const mine = r.uid === uid;
	if (mine && vote !== "clear") throw new LrRefusal(409, "own", "That's your own report.");
	if (await lrCount(d, "SELECT COUNT(*) AS n FROM lr_tries WHERE uid = ? AND what = 'vote' AND at > ?", uid, now - 86400e3) >= LR.voteDay) throw new LrRefusal(429, "limit", "That's enough for today.");
	const ins = await d.prepare("INSERT OR IGNORE INTO lr_votes (id, uid, vote, at) VALUES (?, ?, ?, ?)").bind(id, uid, vote, now).run();
	if (!ins.meta?.changes) throw new LrRefusal(409, "again", "You already said so.");
	await d.prepare("INSERT INTO lr_tries (uid, what, at) VALUES (?, 'vote', ?)").bind(uid, now).run();
	// Counted from the votes themselves, so two at once can't lose one
	const n = `(SELECT COUNT(*) FROM lr_votes WHERE id = ?1 AND vote = '${vote}')`;
	if (vote === "still") {
		const until = Math.min(r.at + LR.lifeMaxMs, Math.max(r.expires, now + LR_KINDS[r.kind] * 3600e3 / 2));
		await d.prepare(`UPDATE lr_reports SET still = ${n}, state = 'open', expires = MAX(expires, ?2) WHERE id = ?1`).bind(id, until).run();
	} else if (vote === "clear") {
		await d.prepare(`UPDATE lr_reports SET clear = ${n} WHERE id = ?1`).bind(id).run();
		await d.prepare("UPDATE lr_reports SET state = 'cleared', expires = MIN(expires, ?) WHERE id = ? AND state = 'open' AND (? OR clear >= ? + still)")
			.bind(now + LR.clearedMs, id, mine ? 1 : 0, LR.clearsDone).run();
	} else {
		// one the owner has looked at and put back stays up
		await d.prepare(`UPDATE lr_reports SET flags = ${n}, state = CASE WHEN checked = 0 AND ${n} >= ?2 THEN 'hidden' ELSE state END WHERE id = ?1`).bind(id, r.who ? LR.trustFlags : LR.flagsHide).run();
	}
	const after = await d.prepare(`${LR_ROW} WHERE id = ?`).bind(id).first();
	return { report: after && after.state !== "hidden" ? lrOut(after) : null };
}

export async function lrRemove(env, body) {
	const d = await lrDb(env);
	const r = await d.prepare("DELETE FROM lr_reports WHERE id = ? AND token = ?").bind(String(body?.id || ""), await lrSha(String(body?.token || ""))).run();
	if (!r.meta?.changes) throw new LrRefusal(404, "gone", "That report is no longer up.");
	return {};
}

export async function lrOwner(env, body, uid, now = Date.now()) {
	const d = await lrDb(env), key = String(body?.key || "");
	if (await lrCount(d, "SELECT COUNT(*) AS n FROM lr_tries WHERE uid = ? AND what = 'key' AND at > ?", uid, now - 3600e3) >= LR.keyTries) throw new LrRefusal(429, "limit", "Too many tries. Wait an hour.");
	if (!env.ADMIN_KEY || env.ADMIN_KEY.length < 16) throw new LrRefusal(503, "nokey", "The Worker has no ADMIN_KEY secret of 16 characters or more.");
	if ((await lrSha(key)) !== (await lrSha(env.ADMIN_KEY))) {
		await d.prepare("INSERT INTO lr_tries (uid, what, at) VALUES (?, 'key', ?)").bind(uid, now).run();
		throw new LrRefusal(401, "key", "That isn't the owner key.");
	}
	const id = String(body.id || "");
	let code;
	if (body.op === "code_add") {
		const name = lrClean(body.name).slice(0, 40);
		if (!name) throw new LrRefusal(422, "bad", "Say who the code is for.");
		if (await lrCount(d, "SELECT COUNT(*) AS n FROM lr_codes WHERE off = 0") >= LR.codesMax) throw new LrRefusal(422, "bad", "That's the most codes there can be. Turn off one first.");
		code = lrMakeCode();
		await d.prepare("INSERT INTO lr_codes (id, name, hash, made) VALUES (?, ?, ?, ?)").bind(crypto.randomUUID(), name, await lrSha(`code:${lrNorm(code)}`), now).run();
	} else if (body.op === "code_off") await d.prepare("UPDATE lr_codes SET off = 1 WHERE id = ?").bind(id).run();
	else if (body.op === "show") await d.prepare("UPDATE lr_reports SET state = 'open', checked = 1, expires = MAX(expires, ?) WHERE id = ?").bind(now + 3600e3, id).run();
	else if (body.op === "hide") await d.prepare("UPDATE lr_reports SET state = 'hidden' WHERE id = ?").bind(id).run();
	else if (body.op === "delete") await d.batch([d.prepare("DELETE FROM lr_votes WHERE id = ?").bind(id), d.prepare("DELETE FROM lr_reports WHERE id = ?").bind(id)]);
	else if (body.op === "block") {
		const r = await d.prepare("SELECT uid FROM lr_reports WHERE id = ?").bind(id).first();
		// a trusted reporter's code goes off with them, or the block would mean nothing
		if (r) await d.batch([
			d.prepare("UPDATE lr_codes SET off = 1 WHERE id IN (SELECT code FROM lr_trust WHERE id = ?)").bind(id),
			d.prepare("INSERT INTO lr_blocks (uid, until) VALUES (?, ?) ON CONFLICT(uid) DO UPDATE SET until = excluded.until").bind(r.uid, now + LR.blockMs),
			d.prepare("DELETE FROM lr_votes WHERE id IN (SELECT id FROM lr_reports WHERE uid = ?)").bind(r.uid),
			d.prepare("DELETE FROM lr_reports WHERE uid = ?").bind(r.uid),
		]);
	} else if (body.op !== "list") throw new LrRefusal(422, "bad", "Not an owner action.");
	const { results } = await d.prepare(`${LR_ROW} WHERE expires > ? ORDER BY CASE state WHEN 'waiting' THEN 0 WHEN 'hidden' THEN 1 ELSE 2 END, at DESC LIMIT 300`).bind(now).all();
	const codes = (await d.prepare("SELECT id, name, made, used FROM lr_codes WHERE off = 0 ORDER BY name COLLATE NOCASE").all()).results;
	return { reports: results.map((r) => ({ ...lrOut(r), state: r.state, flags: r.flags, who: r.who || "" })), codes, ...(code ? { code } : {}) };
}

export async function lrHandle(request, env, path, opts = {}) {
	const answer = (o, status = 200) => new Response(JSON.stringify(o), { status, headers: { "Content-Type": "application/json", "Cache-Control": "no-store" } });
	try {
		const url = new URL(request.url), cfg = lrConfig(env), now = opts.now?.() ?? Date.now();
		if (path === "/v1/reports/config" && request.method === "GET") return answer(cfg);
		if (!cfg.enabled) throw new LrRefusal(503, "off", "Reports from Locals is off for now.");
		if (path === "/v1/reports" && request.method === "GET") return answer(await lrList(env, url, now));
		if (request.method !== "POST") throw new LrRefusal(405, "bad", "not allowed");
		if (!lrOrigins(env).includes(request.headers.get("Origin") || "")) throw new LrRefusal(403, "origin", "Only from the MM ComTech Prep site.");
		const text = await request.text();
		if (text.length > 8192) throw new LrRefusal(413, "bad", "Too long.");
		let body = null;
		try {
			body = JSON.parse(text);
		} catch { /* the checks refuse it */ }
		const ip = request.headers.get("CF-Connecting-IP") || "", uid = await lrUid(env, ip);
		const human = async (action) => {
			if (!(await lrHuman(env, body?.turnstile, action, ip, opts.fetch || globalThis.fetch))) throw new LrRefusal(403, "check", "The robot check didn't pass. Try again.");
		};
		if (path === "/v1/reports") {
			lrCheck(body);	// a mistake in the form is told before the check is spent
			await human("local_report");
			return answer(await lrPost(env, body, uid, now), 201);
		}
		if (path === "/v1/reports/vote") {
			await human("local_vote");
			return answer(await lrVote(env, body, uid, now));
		}
		if (path === "/v1/reports/code") return answer({ ok: !!(await lrTrusted(await lrDb(env), body?.code, uid, now)) });
		if (path === "/v1/reports/remove") return answer(await lrRemove(env, body));
		if (path === "/v1/reports/owner") return answer(await lrOwner(env, body, uid, now));
		throw new LrRefusal(404, "bad", "not here");
	} catch (e) {
		if (e instanceof LrRefusal) return answer({ detail: e.message, code: e.code }, e.status);
		return answer({ detail: "The report service had a problem. Try again in a minute.", code: "error" }, 500);
	}
}

// ---------------------------------------------------------------------------------------------------------------
// the request

export function checkRequest(body) {
	if (!body || typeof body !== "object") throw new HttpError(400, "a JSON body");
	const { board, ref } = body;
	if (!Object.hasOwn(BOARDS, board)) throw new HttpError(422, `unknown board ${String(board).slice(0, 20)}`);
	if (!(SHA.test(ref) || ref === BOARDS[board])) throw new HttpError(422, `unknown ref ${String(ref).slice(0, 48)}`);
	const features = Array.isArray(body.features) ? body.features : [];
	if (features.length > 400) throw new HttpError(422, "too many features");
	for (const f of features) if (typeof f !== "string" || !NAME.test(f)) throw new HttpError(422, `unknown feature ${String(f).slice(0, 48)}`);
	const options = body.options && typeof body.options === "object" ? body.options : {};
	for (const [k, v] of Object.entries(options))
		if (!OPT_NAME.test(k) || typeof v !== "string" || !OPT_VALUE.test(v)) throw new HttpError(422, `unknown option ${String(k).slice(0, 32)}`);
	return { board, ref, features: [...new Set(features)].sort(), options: Object.fromEntries(Object.entries(options).sort()) };
}

export async function buildHash(req) {
	const text = JSON.stringify([req.board, req.ref, req.features, req.options]);
	const digest = await crypto.subtle.digest("SHA-256", new TextEncoder().encode(text));
	return [...new Uint8Array(digest)].map((b) => b.toString(16).padStart(2, "0")).join("").slice(0, 24);
}

// ---------------------------------------------------------------------------------------------------------------
// GitHub

function gh(env, path, init = {}) {
	return fetch(`https://api.github.com/repos/${env.REPO}${path}`, {
		...init,
		headers: { Authorization: `Bearer ${env.GITHUB_TOKEN}`, Accept: "application/vnd.github+json", "X-GitHub-Api-Version": "2022-11-28",
			"User-Agent": "mmcomtech-build-service", ...(init.headers || {}) },
	});
}

async function ghJson(env, path) {
	const r = await gh(env, path);
	if (!r.ok) throw new HttpError(502, `GitHub answered ${r.status}`);
	return r.json();
}

// The workflow's recent runs, newest first
async function runs(env) {
	const j = await ghJson(env, `/actions/workflows/${env.WORKFLOW}/runs?event=workflow_dispatch&per_page=100`);
	return j.workflow_runs || [];
}

export const runFor = (list, hash) => list.find((r) => r.display_title === `custom-build ${hash}` || r.name === `custom-build ${hash}`) || null;

async function dispatch(env, hash, req) {
	const r = await gh(env, `/actions/workflows/${env.WORKFLOW}/dispatches`, {
		method: "POST",
		headers: { "Content-Type": "application/json" },
		body: JSON.stringify({ ref: env.WORKFLOW_REF || "main", inputs: { build_id: hash, board: req.board, ref: req.ref,
			features: req.features.join(" "), options: Object.entries(req.options).map(([k, v]) => `${k}=${v}`).join(" ") } }),
	});
	if (r.status !== 204) throw new HttpError(502, `GitHub refused the build (${r.status})`);
}

// The run's artifact as a zip (the download URL redirects to storage that must not get the token)
async function artifactZip(env, run, hash) {
	const j = await ghJson(env, `/actions/runs/${run.id}/artifacts?name=custom-${hash}`);
	const a = (j.artifacts || []).find((x) => x.name === `custom-${hash}` && !x.expired);
	if (!a) return null;
	const r = await gh(env, `/actions/artifacts/${a.id}/zip`, { redirect: "manual" });
	const loc = r.headers.get("Location");
	const z = loc ? await fetch(loc) : r;
	if (!z.ok) throw new HttpError(502, `the build's files answered ${z.status}`);
	return new Uint8Array(await z.arrayBuffer());
}

// ---------------------------------------------------------------------------------------------------------------
// zip (what GitHub's artifacts are: stored or deflated entries, a central directory at the end)

export async function unzip(bytes) {
	const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
	let eocd = -1;
	for (let i = bytes.length - 22; i >= Math.max(0, bytes.length - 65557); i--)
		if (dv.getUint32(i, true) === 0x06054b50) { eocd = i; break; }
	if (eocd < 0) throw new Error("not a zip");
	const count = dv.getUint16(eocd + 10, true);
	let p = dv.getUint32(eocd + 16, true);
	const files = {};
	for (let n = 0; n < count; n++) {
		if (dv.getUint32(p, true) !== 0x02014b50) throw new Error("bad zip directory");
		const method = dv.getUint16(p + 10, true), size = dv.getUint32(p + 20, true);
		const nameLen = dv.getUint16(p + 28, true), extraLen = dv.getUint16(p + 30, true), commentLen = dv.getUint16(p + 32, true);
		const local = dv.getUint32(p + 42, true);
		const name = new TextDecoder().decode(bytes.subarray(p + 46, p + 46 + nameLen));
		const start = local + 30 + dv.getUint16(local + 26, true) + dv.getUint16(local + 28, true);
		const data = bytes.subarray(start, start + size);
		files[name] = method === 0 ? data
			: method === 8 ? new Uint8Array(await new Response(new Blob([data]).stream().pipeThrough(new DecompressionStream("deflate-raw"))).arrayBuffer())
			: null;
		p += 46 + nameLen + extraLen + commentLen;
	}
	return files;
}

// The image and manifest out of the artifact's files
export function release(files) {
	const result = files["result.json"] ? JSON.parse(new TextDecoder().decode(files["result.json"])) : null;
	for (const [name, data] of Object.entries(files)) {
		if (!name.endsWith(".json") || name === "result.json" || !data) continue;
		const m = JSON.parse(new TextDecoder().decode(data));
		if (!String(m.format || "").endsWith("-release/1")) continue;
		const image = files[m.image?.file];
		if (image) return { result, manifest: data, image };
	}
	return { result, manifest: null, image: null };
}

// ---------------------------------------------------------------------------------------------------------------
// answers

function status(run, list) {
	if (QUEUED.has(run.status)) {
		const ahead = list.filter((r) => QUEUED.has(r.status) && new Date(r.created_at) <= new Date(run.created_at)).length;
		return { status: "queued", position: ahead };
	}
	if (run.status !== "completed") return { status: "running" };
	return { status: run.conclusion === "success" ? "done" : "failed" };
}

async function cachedFiles(env, run, hash, ctx) {
	const key = new Request(`https://build-cache.invalid/${env.REPO}/${run.id}/${hash}`);
	const cache = globalThis.caches?.default;
	const hit = cache && (await cache.match(key));
	let zip;
	if (hit) zip = new Uint8Array(await hit.arrayBuffer());
	else {
		zip = await artifactZip(env, run, hash);
		if (!zip) return null;
		if (cache) ctx?.waitUntil?.(cache.put(key, new Response(zip, { headers: { "Cache-Control": "max-age=604800" } })));
	}
	return release(await unzip(zip));
}

async function getBuild(env, id, ctx) {
	const m = ID.exec(id);
	if (!m) throw new HttpError(404, "no such build");
	const [, hash, t36] = m;
	const list = await runs(env);
	const run = runFor(list, hash);
	if (!run) {
		const asked = parseInt(t36, 36);
		return Date.now() - asked < START_GRACE_MS ? { id, status: "queued" } : { id, status: "failed", error: "the build didn't start: try again" };
	}
	const s = status(run, list);
	if (s.status === "queued" || s.status === "running") return { id, ...s };
	const files = await cachedFiles(env, run, hash, ctx);
	if (s.status === "done" && files?.image) return { id, status: "done", manifest: `builds/${id}/manifest`, image: `builds/${id}/image` };
	return { id, status: "failed", error: files?.result?.error || `the build ${run.conclusion || "failed"}` };
}

async function postBuild(env, body, ip) {
	if (env.LIMITER) {
		const { success } = await env.LIMITER.limit({ key: ip || "?" });
		if (!success) throw new HttpError(429, "too many builds from this address: try again in a minute");
	}
	const req = checkRequest(body);
	const hash = await buildHash(req);
	const id = `${hash}-${Date.now().toString(36)}`;
	const list = await runs(env);
	const run = runFor(list, hash);
	// the same pick built before (or building): its run answers. A run that GitHub cancelled or that broke outside the
	// build is tried again
	if (run && !(run.status === "completed" && ["cancelled", "timed_out", "startup_failure"].includes(run.conclusion))) {
		const s = status(run, list);
		return { id, ...(s.status === "done" || s.status === "failed" ? { status: "running" } : s) };
	}
	const active = list.filter((r) => r.status !== "completed").length;
	if (active >= Number(env.MAX_ACTIVE || 8)) throw new HttpError(503, "the build service is busy: try again in a few minutes");
	await dispatch(env, hash, req);
	return { id, status: "queued" };
}

// ---------------------------------------------------------------------------------------------------------------
// the install counter

const KINDS = ["install", "update"];
const BOARD_ID = /^[a-z0-9][a-z0-9_-]{0,31}$/;
const HOUR_TTL_S = 8 * 24 * 3600;
const COUNTS_CACHE_S = 60;
const hourKey = (ms) => `h:${new Date(ms).toISOString().slice(0, 13)}`;	// h:2026-12-22T04

export function checkCount(body) {
	if (!body || typeof body !== "object") throw new HttpError(400, "a JSON body");
	if (!KINDS.includes(body.kind)) throw new HttpError(422, "kind: install or update");
	if (typeof body.board !== "string" || !BOARD_ID.test(body.board)) throw new HttpError(422, "unknown board");
	return { kind: body.kind, board: body.board };
}

const blank = () => ({ install: 0, update: 0 });

async function readJson(kv, key) {
	try {
		return JSON.parse((await kv.get(key)) || "null");
	} catch {
		return null;
	}
}

async function postCount(env, body, ip, now = Date.now()) {
	const c = checkCount(body);
	if (!env.COUNTS) return;
	if (env.LIMITER) {
		const { success } = await env.LIMITER.limit({ key: `count:${ip || "?"}` });
		if (!success) throw new HttpError(429, "too many from this address");
	}
	// a read and a write: two flashes in the same moment can count once. Fine for a counter
	const hk = hourKey(now);
	const hour = (await readJson(env.COUNTS, hk)) || { ...blank(), boards: {} };
	hour[c.kind] = (hour[c.kind] || 0) + 1;
	hour.boards ||= {};
	hour.boards[c.board] ||= blank();
	hour.boards[c.board][c.kind]++;
	const total = (await readJson(env.COUNTS, "total")) || { ...blank(), since: new Date(now).toISOString() };
	total[c.kind] = (total[c.kind] || 0) + 1;
	await env.COUNTS.put(hk, JSON.stringify(hour), { expirationTtl: HOUR_TTL_S });
	await env.COUNTS.put("total", JSON.stringify(total));
}

export async function counts(env, now = Date.now()) {
	if (!env.COUNTS) return { enabled: false };
	const keys = Array.from({ length: 24 }, (_, i) => hourKey(now - i * 3600 * 1000));
	const hours = await Promise.all(keys.map((k) => readJson(env.COUNTS, k)));
	const day = blank(), boards = {};
	for (const h of hours.filter(Boolean)) {
		for (const k of KINDS) day[k] += h[k] || 0;
		for (const [b, v] of Object.entries(h.boards || {})) {
			boards[b] ||= blank();
			for (const k of KINDS) boards[b][k] += v[k] || 0;
		}
	}
	const total = (await readJson(env.COUNTS, "total")) || { ...blank(), since: null };
	return { enabled: true, day, total: { install: total.install || 0, update: total.update || 0 }, boards, since: total.since };
}

// ---------------------------------------------------------------------------------------------------------------
// the flash log

const LOG_DAYS = 180;
const LOG_BODY_MAX = 64 * 1024;
const LOG_LIST_MAX = 500;
const UUID = /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/;
const SCHEMA = [
	"CREATE TABLE IF NOT EXISTS flashes (id TEXT PRIMARY KEY, started TEXT NOT NULL, finished TEXT, task TEXT, radio TEXT, firmware TEXT," +
		" result TEXT, reason TEXT, start TEXT, finish TEXT, events TEXT NOT NULL DEFAULT '[]')",
	"CREATE INDEX IF NOT EXISTS flashes_started ON flashes (started)",
];
const str = (v, n = 120) => (typeof v === "string" ? v.slice(0, n) : v == null ? null : String(v).slice(0, n));

async function logBody(request) {
	const text = await request.text();
	if (text.length > LOG_BODY_MAX) throw new HttpError(413, "too long");
	try {
		const o = JSON.parse(text);
		if (o && typeof o === "object" && !Array.isArray(o)) return o;
	} catch { /* below */ }
	throw new HttpError(400, "a JSON object");
}

let schemaReady = null;
async function db(env) {
	if (!env.FLASHES) return null;
	schemaReady ||= env.FLASHES.batch(SCHEMA.map((q) => env.FLASHES.prepare(q))).catch((e) => {
		schemaReady = null;
		throw e;
	});
	await schemaReady;
	return env.FLASHES;
}

export async function logStart(env, body, ip, now = new Date()) {
	if (!UUID.test(String(body.id || ""))) throw new HttpError(422, "id: a UUID");
	const d = await db(env);
	if (!d) return;
	if (env.LIMITER) {
		const { success } = await env.LIMITER.limit({ key: `log:${ip || "?"}` });
		if (!success) throw new HttpError(429, "too many from this address");
	}
	const firmware = body.firmware ?? body.version ?? body.build ?? null;
	await d.batch([
		d.prepare("INSERT OR IGNORE INTO flashes (id, started, task, radio, firmware, start) VALUES (?, ?, ?, ?, ?, ?)")
			.bind(body.id, now.toISOString(), str(body.task, 24), str(body.radio, 32), str(typeof firmware === "object" ? JSON.stringify(firmware) : firmware, 200), JSON.stringify(body)),
		d.prepare("DELETE FROM flashes WHERE started < ?").bind(new Date(now.getTime() - LOG_DAYS * 86400e3).toISOString()),
	]);
}

export async function logEvent(env, id, body, now = new Date()) {
	if (!UUID.test(id)) throw new HttpError(404, "no such flash");
	const d = await db(env);
	if (!d) return;
	const ev = { at: now.toISOString(), event: str(body.event, 40), ...(body.result ? { result: str(body.result, 12), reason: str(body.reason, 300) } : {}) };
	await d.prepare("UPDATE flashes SET events = json_insert(events, '$[#]', json(?)) WHERE id = ? AND json_array_length(events) < 100")
		.bind(JSON.stringify(ev), id).run();
}

export async function logFinish(env, id, body, now = new Date()) {
	if (!UUID.test(id)) throw new HttpError(404, "no such flash");
	const d = await db(env);
	if (!d) return;
	await d.prepare("UPDATE flashes SET finished = ?, result = ?, reason = ?, finish = ? WHERE id = ?")
		.bind(now.toISOString(), str(body.result, 12), str(body.reason, 300), JSON.stringify(body), id).run();
}

function admin(env, url, request) {
	const key = url.searchParams.get("key") || (request.headers.get("Authorization") || "").replace(/^Bearer\s+/i, "");
	if (!env.ADMIN_KEY || key.length < 16 || key !== env.ADMIN_KEY) throw new HttpError(401, "the admin key, please");
}

export async function logList(env, url, now = new Date()) {
	const d = await db(env);
	if (!d) return { enabled: false, flashes: [] };
	const days = Math.min(Math.max(Number(url.searchParams.get("days")) || 7, 1), LOG_DAYS);
	const where = ["started >= ?"], args = [new Date(now.getTime() - days * 86400e3).toISOString()];
	for (const f of ["radio", "result", "task"]) {
		const v = url.searchParams.get(f);
		if (v) {
			where.push(`${f} = ?`);
			args.push(v.slice(0, 32));
		}
	}
	const { results } = await d.prepare(`SELECT id, started, finished, task, radio, firmware, result, reason FROM flashes WHERE ${where.join(" AND ")} ORDER BY started DESC LIMIT ${LOG_LIST_MAX}`)
		.bind(...args).all();
	return { enabled: true, days, flashes: results };
}

export async function logOne(env, id) {
	const d = await db(env);
	const row = d && UUID.test(id) ? await d.prepare("SELECT * FROM flashes WHERE id = ?").bind(id).first() : null;
	if (!row) throw new HttpError(404, "no such flash");
	for (const k of ["start", "finish", "events"]) row[k] = row[k] ? JSON.parse(row[k]) : null;
	return row;
}

const esc = (s) => String(s ?? "").replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]);

// The list for a person: a plain table, each flash linked to everything it sent
export function logPage(list, key) {
	const k = encodeURIComponent(key);
	const tally = {};
	for (const f of list.flashes) tally[f.result || "unfinished"] = (tally[f.result || "unfinished"] || 0) + 1;
	const rows = list.flashes.map((f) => `<tr class="${esc(f.result || "open")}"><td>${esc(f.started.replace("T", " ").slice(0, 19))}</td>` +
		`<td>${esc(f.task)}</td><td>${esc(f.radio)}</td><td>${esc(f.firmware)}</td><td>${esc(f.result || "unfinished")}</td>` +
		`<td>${esc(f.reason)}</td><td><a href="flashes/${esc(f.id)}?key=${k}">details</a></td></tr>`).join("\n");
	return `<!DOCTYPE html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width">
<meta name="robots" content="noindex"><title>MM ComTech flash log</title><style>
body{font:14px system-ui,sans-serif;margin:1.5rem;background:#0b1626;color:#dce7f3}table{border-collapse:collapse;width:100%}
th,td{border-bottom:1px solid #24364d;padding:.35rem .5rem;text-align:left;vertical-align:top}th{color:#9fb6cf}
tr.fail td:nth-child(5){color:#ff8a7a}tr.success td:nth-child(5){color:#6fe3a1}a{color:#7cc4ff}form{margin:1rem 0}
input,select{background:#13243a;color:inherit;border:1px solid #24364d;padding:.25rem}</style></head><body>
<h1>Flash log</h1><p>The last ${list.days} days: ${list.flashes.length} flashes (${Object.entries(tally).map(([r, n]) => `${esc(r)} ${n}`).join(", ") || "none"}). UTC times.</p>
<form method="get"><input type="hidden" name="key" value="${esc(key)}"><label>Days <input name="days" size="3" value="${list.days}"></label>
<label>Radio <input name="radio" size="10"></label> <label>Result <select name="result"><option value="">any</option><option>success</option><option>fail</option></select></label>
<button>Show</button></form><table><thead><tr><th>Started</th><th>Task</th><th>Radio</th><th>Firmware</th><th>Result</th><th>Why</th><th></th></tr></thead>
<tbody>${rows}</tbody></table></body></html>`;
}

async function getFile(env, id, which, ctx) {
	const m = ID.exec(id);
	if (!m) throw new HttpError(404, "no such build");
	const hash = m[1];
	const run = runFor(await runs(env), hash);
	if (!run || run.status !== "completed" || run.conclusion !== "success") throw new HttpError(404, "not built");
	const files = await cachedFiles(env, run, hash, ctx);
	if (!files?.image) throw new HttpError(404, "no image");
	return which === "image"
		? new Response(files.image, { headers: { "Content-Type": "application/octet-stream", "Cache-Control": "public, max-age=86400" } })
		: new Response(files.manifest, { headers: { "Content-Type": "application/json", "Cache-Control": "public, max-age=86400" } });
}

function cors(env, request) {
	const origin = request.headers.get("Origin") || "";
	const allowed = String(env.ORIGINS || "*").split(",").map((s) => s.trim()).filter(Boolean);
	const ok = allowed.includes("*") ? "*" : allowed.includes(origin) ? origin : allowed[0] || "";
	return { "Access-Control-Allow-Origin": ok, "Access-Control-Allow-Methods": "GET, POST, PATCH, OPTIONS",
		"Access-Control-Allow-Headers": "Content-Type", "Access-Control-Max-Age": "86400", Vary: "Origin" };
}

const json = (obj, statusCode = 200) => new Response(JSON.stringify(obj), { status: statusCode, headers: { "Content-Type": "application/json" } });

export async function handle(request, env, ctx) {
	const url = new URL(request.url);
	const path = url.pathname.replace(/\/+$/, "");
	const m = /^\/v1\/builds(?:\/([^/]+))?(?:\/(manifest|image))?$/.exec(path);
	if (request.method === "OPTIONS") return new Response(null, { status: 204 });
	try {
		if (path === "/v1" || path === "") return json({ service: "MM ComTech build service", boards: Object.keys(BOARDS) });
		if (path === "/v1/count" && request.method === "POST") {
			const body = await request.json().catch(() => null);
			await postCount(env, body, request.headers.get("CF-Connecting-IP"));
			return new Response(null, { status: 204 });
		}
		if (path === "/v1/rr" && request.method === "POST") {
			const body = await request.json().catch(() => null);
			return await postRr(env, body, request.headers.get("CF-Connecting-IP"));
		}
		if (path === "/v1/rb" && request.method === "POST") return await postRb(env, request);
		if (path === "/v1/rb/config" && request.method === "GET") return rbJson(rbConfig(env));
		if (path === "/v1/rb/summary" && request.method === "GET") {
			admin(env, url, request);
			return rbJson(await rbSummary(env));
		}
		if (path === "/v1/rb/enable" && request.method === "POST") {
			admin(env, url, request);
			await rbEnable(env);
			return new Response(null, { status: 204 });
		}
		if (path === "/v1/reports" || path.startsWith("/v1/reports/")) return await lrHandle(request, env, path);
		if (path === "/v1/counts" && request.method === "GET") {
			const r = json(await counts(env));
			r.headers.set("Cache-Control", `public, max-age=${COUNTS_CACHE_S}`);
			return r;
		}
		const fl = /^\/v1\/flashes(?:\/([^/]+))?(\/events)?$/.exec(path);
		if (fl) {
			const ip = request.headers.get("CF-Connecting-IP");
			if (request.method === "POST" && !fl[1]) await logStart(env, await logBody(request), ip);
			else if (request.method === "POST" && fl[1] && fl[2]) await logEvent(env, fl[1], await logBody(request));
			else if (request.method === "PATCH" && fl[1] && !fl[2]) await logFinish(env, fl[1], await logBody(request));
			else if (request.method === "GET" && !fl[2]) {
				admin(env, url, request);
				if (fl[1]) return json(await logOne(env, fl[1]));
				const list = await logList(env, url);
				if (!(request.headers.get("Accept") || "").includes("text/html")) return json(list);
				return new Response(logPage(list, url.searchParams.get("key") || ""), { headers: { "Content-Type": "text/html; charset=utf-8", "Cache-Control": "no-store" } });
			} else throw new HttpError(405, "not allowed");
			return new Response(null, { status: 204 });
		}
		if (!m) throw new HttpError(404, "not here");
		if (request.method === "POST" && !m[1]) {
			const body = await request.json().catch(() => null);
			return json(await postBuild(env, body, request.headers.get("CF-Connecting-IP")), 201);
		}
		if (request.method === "GET" && m[1] && m[2]) return await getFile(env, m[1], m[2], ctx);
		if (request.method === "GET" && m[1]) return json(await getBuild(env, m[1], ctx));
		throw new HttpError(405, "not allowed");
	} catch (e) {
		const code = e instanceof HttpError ? e.status : 500;
		return json({ detail: e instanceof HttpError ? e.message : "the build service failed" }, code);
	}
}

export default {
	// a Cron Trigger (README "RepeaterBook"): what is past its time goes even on a day without searches
	async scheduled(event, env) {
		const d = await rbDb(env);
		if (d) await rbPurge(d);
		await lrScheduled(env);
	},
	async fetch(request, env, ctx) {
		const r = await handle(request, env, ctx);
		const headers = new Headers(r.headers);
		for (const [k, v] of Object.entries(cors(env, request))) headers.set(k, v);
		return new Response(r.body, { status: r.status, headers });
	},
};
