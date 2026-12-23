// SPDX-License-Identifier: MIT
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
	dm32: "p25-tx-audio", dm36: "p25-tx-audio",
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
	async fetch(request, env, ctx) {
		const r = await handle(request, env, ctx);
		const headers = new Headers(r.headers);
		for (const [k, v] of Object.entries(cors(env, request))) headers.set(k, v);
		return new Response(r.body, { status: r.status, headers });
	},
};
