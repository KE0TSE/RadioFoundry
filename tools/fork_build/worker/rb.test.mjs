// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// The RepeaterBook search (worker.js "RepeaterBook") against a fake RepeaterBook, a fake Turnstile and D1 in memory:
// every limit the approval names. node --test tools/fork_build/worker/
import test from "node:test";
import assert from "node:assert/strict";
import worker, { RB, checkRb, rbQuery, rbResults, rbSearch, rbKeys, rbSummary, rbPurge, postRb, rbConfig } from "./worker.js";

const SQLITE = await import("node:sqlite").catch(() => null);
const skip = !SQLITE && "no node:sqlite";

// D1 on node:sqlite, with the changes count the limits read
function fakeD1() {
	const db = new SQLITE.DatabaseSync(":memory:");
	const stmt = (sql, args = []) => ({
		bind: (...a) => stmt(sql, a),
		run: async () => ({ success: true, meta: { changes: Number(db.prepare(sql).run(...args).changes) } }),
		all: async () => ({ results: db.prepare(sql).all(...args).map((r) => ({ ...r })) }),
		first: async () => { const r = db.prepare(sql).get(...args); return r ? { ...r } : null; },
	});
	return { db, prepare: (sql) => stmt(sql), batch: async (list) => { const out = []; for (const s of list) out.push(await s.run()); return out; } };
}

const UA = "MMComTech-Flasher/1.0 (+https://ke0tse.github.io/RadioFoundry/; test@example.com)";
const env0 = (extra = {}) => ({ RB_ENABLED: "1", RB_APP_TOKEN: "app_secret_token", RB_USER_AGENT: UA, TURNSTILE_SECRET: "ts",
	RB_TURNSTILE_SITEKEY: "0x4AAA", ORIGINS: "https://ke0tse.github.io", ADMIN_KEY: "k".repeat(24), FLASHES: fakeD1(), ...extra });

const row = (o) => ({ "State ID": "08", "Rptr ID": "1", Callsign: "W0TST", Frequency: "146.94000", "Input Freq": "146.34000", PL: "107.2",
	TSQ: "", "Nearest City": "Colorado Springs", Landmark: "Cheyenne Mtn", County: "El Paso", State: "Colorado", Lat: "38.80", Long: "-104.80",
	Use: "OPEN", "Operational Status": "On-air", "FM Analog": "Yes", DMR: "No", "DMR Color Code": "", "APCO P-25": "No", "P-25 NAC": "",
	NXDN: "No", Notes: "a note we never pass on", "AllStar Node": "1234", ...o });

// A fake RepeaterBook: what it was asked, and an answer per call
function fakeRb(answer = () => ({ status: 200, body: { count: 1, results: [row({})] } })) {
	const calls = [];
	const fetch = async (url, init = {}) => {
		const u = String(url);
		if (u.startsWith("https://challenges.cloudflare.com/")) {
			const tok = init.body.get("response");
			return Response.json({ success: tok === "good-turnstile", hostname: "ke0tse.github.io", action: "rb_search" });
		}
		calls.push({ url: u, init });
		const a = answer(calls.length);
		if (a.slow) await a.slow;
		return new Response(a.text ?? JSON.stringify(a.body), { status: a.status, headers: a.headers || {} });
	};
	return { calls, fetch };
}

const req = (body, origin = "https://ke0tse.github.io", ip = "203.0.113.5") => new Request("https://w.example/v1/rb", {
	method: "POST", headers: { Origin: origin, "CF-Connecting-IP": ip, "Content-Type": "application/json" },
	body: JSON.stringify({ turnstile: "good-turnstile", type: "prox", lat: 38.83, lng: -104.82, radius: 25, ...body }) });

// A clock the test moves
const clock = (t = Date.UTC(2026, 11, 25, 12)) => { const c = () => c.t; c.t = t; return c; };

test("the search's limits: radius, place, filters", () => {
	assert.equal(checkRb({ type: "prox", lat: 38.8, lng: -104.8 }).radius, 25);
	assert.equal(checkRb({ type: "prox", lat: 38.8, lng: -104.8, radius: 50 }).radius, 50);
	for (const bad of [{ type: "prox", lat: 38.8, lng: -104.8, radius: 51 }, { type: "prox", lat: 38.8, lng: -104.8, radius: 0 },
		{ type: "prox" }, { type: "prox", lat: 51.5, lng: -0.1 }, { type: "county", state: "08" }, { type: "county", state: "99", county: "El Paso" },
		{ type: "county", state: "08", county: "El%" }, { type: "county", state: "08", county: "*" }, { type: "state", state: "08" },
		{ type: "prox", lat: 38.8, lng: -104.8, band: "gmrs" }, { type: "prox", lat: 38.8, lng: -104.8, mode: "tetra" }, null])
		assert.throws(() => checkRb(bad), (e) => e.status === 422 || e.status === 400, JSON.stringify(bad));
	assert.deepEqual(checkRb({ type: "county", state: "08", county: " El  Paso County " }), { type: "county", state: "08", county: "El Paso", radius: 0, band: "", mode: "" });
});

test("one export.php call: nearby or one county, amateur only, no paging", () => {
	assert.equal(rbQuery(checkRb({ type: "prox", lat: 38.83333, lng: -104.8211, radius: 30, mode: "dmr" })),
		"https://www.repeaterbook.com/api/export.php?qtype=prox&lat=38.833&lng=-104.821&dist=30&dunit=m&mode=DMR");
	assert.equal(rbQuery(checkRb({ type: "county", state: "08", county: "El Paso" })),
		"https://www.repeaterbook.com/api/export.php?state_id=08&county=El+Paso");
	for (const u of [rbQuery(checkRb({ type: "prox", lat: 38, lng: -104 }))]) assert.ok(!/stype|gmrs|page|%25/.test(u));
});

test("the answer: the field whitelist, off-air and GMRS out, band, closest first, 100 at most", () => {
	const q = checkRb({ type: "prox", lat: 38.8, lng: -104.8, band: "2m" });
	const many = Array.from({ length: 150 }, (_, i) => row({ "Rptr ID": String(i), Lat: String(38.8 + i / 100) }));
	const r = rbResults({ results: [row({ "Operational Status": "Off-air", "Rptr ID": "x" }), row({ Frequency: "462.55000", "Rptr ID": "g" }),
		row({ Frequency: "447.10000", "Rptr ID": "u" }), ...many.reverse()] }, q);
	assert.equal(r.length, 100);
	assert.equal(r[0].id, "0");
	assert.ok(r.every((x, i) => i === 0 || x.dist >= r[i - 1].dist));
	assert.ok(!r.some((x) => ["x", "g", "u"].includes(x.id)));
	const keys = new Set(r.flatMap(Object.keys));
	for (const k of keys) assert.ok(["stateId", "id", "call", "freq", "input", "pl", "city", "landmark", "county", "state", "lat", "lng", "use", "status",
		"fm", "dmr", "p25", "nxdn", "dist"].includes(k), k);
	assert.equal(r[0].fm, true);
	assert.equal(r[0].dmr, false);
});

test("a search: the token and User-Agent only to RepeaterBook, no redirects, no-store, nothing kept but numbers", { skip }, async () => {
	const env = env0(), rb = fakeRb(), now = clock();
	const r = await postRb(env, req({}), { fetch: rb.fetch, now });
	assert.equal(r.status, 200);
	assert.equal(r.headers.get("Cache-Control"), "no-store");
	const j = await r.json();
	assert.equal(j.count, 1);
	assert.equal(j.credit, "Data courtesy of RepeaterBook.com");
	assert.equal(j.results[0].call, "W0TST");
	assert.ok(!JSON.stringify(j).includes("a note we never pass on") && !JSON.stringify(j).includes("1234"));
	assert.equal(rb.calls.length, 1);
	const { url, init } = rb.calls[0];
	assert.ok(url.startsWith("https://www.repeaterbook.com/api/export.php?"));
	assert.ok(!url.includes("app_secret_token"));
	assert.equal(init.headers["X-RB-App-Token"], "app_secret_token");
	assert.equal(init.headers["User-Agent"], UA);
	assert.equal(init.redirect, "manual");
	assert.ok(!JSON.stringify(j).includes("app_secret_token"));
	// what the database holds: no address, no location, no repeater
	const db = env.FLASHES.db;
	const all = db.prepare("SELECT name FROM sqlite_master WHERE type = 'table' AND name LIKE 'rb_%'").all().map((t) => t.name)
		.flatMap((t) => db.prepare(`SELECT * FROM ${t}`).all().map((x) => JSON.stringify(x)));
	for (const line of all) assert.ok(!/203\.0\.113|38\.8|104\.8|W0TST|146\.94|Colorado/.test(line), line);
	assert.deepEqual(Object.keys(db.prepare("SELECT * FROM rb_log").get()), ["at", "kind", "radius", "count", "status", "code"]);
});

test("refused before RepeaterBook: the switch, other origins, the Turnstile check, outside the limits", { skip }, async () => {
	const rb = fakeRb(), now = clock();
	const code = async (env, r) => (await (await postRb(env, r, { fetch: rb.fetch, now })).json()).code;
	assert.equal(await code(env0({ RB_ENABLED: "0" }), req({})), "off");
	assert.equal(await code(env0({ TURNSTILE_SECRET: "" }), req({})), "off");
	assert.equal(await code(env0(), req({}, "https://evil.example")), "origin");
	assert.equal(await code(env0(), req({}, "")), "origin");
	assert.equal(await code(env0(), req({ turnstile: "bad-turnstile-token" })), "turnstile");
	assert.equal(await code(env0(), req({ radius: 75 })), "outside");
	assert.equal(await code(env0(), req({ type: "county", state: "08", county: "%" })), "outside");
	assert.equal(rb.calls.length, 0);
	assert.equal(rbConfig(env0({ RB_ENABLED: "0" })).siteKey, null);
	assert.equal(rbConfig(env0()).siteKey, "0x4AAA");
});

test("per user: 6 seconds apart, 10 a minute, 50 a day; the same search refused for 10 minutes", { skip }, async () => {
	const env = env0(), rb = fakeRb(), now = clock();
	const search = async (lat = 38.83, ip) => {
		const r = await postRb(env, req({ lat }, undefined, ip), { fetch: rb.fetch, now });
		return { status: r.status, ...(await r.json()) };
	};
	assert.equal((await search(38.83)).count, 1);
	now.t += 1000;
	assert.equal((await search(38.9)).code, "wait");
	now.t += 6000;
	assert.equal((await search(38.83)).code, "duplicate");
	assert.equal((await search(38.832)).code, "duplicate");	// about half a mile: the same
	assert.equal((await search(38.9)).count, 1);
	// 10 a minute: the 6 second gap keeps a user under it; searches counted another way still stop at 10
	const d = env.FLASHES.db;
	const uid = (await rbKeys("app_secret_token", "203.0.113.5", checkRb({ type: "prox", lat: 38, lng: -100 }))).uid;
	now.t += 7000;
	for (let i = 0; i < 9; i++) d.prepare("INSERT INTO rb_hits (uid, at) VALUES (?, ?)").run(uid, now.t - 30000 - i);
	assert.equal((await search(40)).code, "minute");
	assert.equal(rb.calls.length, 2);
	// after 10 minutes the first search may go again
	now.t += 11 * 60e3;
	assert.equal((await search(38.83)).count, 1);
});

test("50 a day per user, 500 a day and 30 a minute for the service", { skip }, async () => {
	const env = env0(), rb = fakeRb(), now = clock(), d = env.FLASHES.db;
	const day0 = now.t - (now.t % 86400e3);
	const uid = (await rbKeys("app_secret_token", "203.0.113.5", checkRb({ type: "prox", lat: 1 + 14, lng: -100 }))).uid;
	await postRb(env, req({}, undefined, "198.51.100.1"), { fetch: rb.fetch, now });	// makes the tables
	const put = d.prepare("INSERT INTO rb_hits (uid, at) VALUES (?, ?)");
	for (let i = 0; i < RB.userDay; i++) put.run(uid, day0 + i);	// 50 today: the 51st is refused
	now.t += 61e3;
	let r = await (await postRb(env, req({ lat: 40 }), { fetch: rb.fetch, now })).json();
	assert.equal(r.code, "day");
	// the service: 500 a day
	d.prepare("DELETE FROM rb_hits").run();
	for (let i = 0; i < 500; i++) put.run(`u${i}`, day0 + 1000 + i);
	r = await (await postRb(env, req({ lat: 41 }, undefined, "198.51.100.9"), { fetch: rb.fetch, now })).json();
	assert.equal(r.code, "cap");
	// 30 a minute
	d.prepare("DELETE FROM rb_hits").run();
	for (let i = 0; i < 30; i++) put.run(`m${i}`, now.t - 1000 - i);
	r = await (await postRb(env, req({ lat: 42 }, undefined, "198.51.100.10"), { fetch: rb.fetch, now })).json();
	assert.equal(r.code, "busy");
	assert.equal(rb.calls.length, 1);
});

test("one search at a time per user, three at RepeaterBook for the service, a turn waited for up to 10 seconds", { skip }, async () => {
	const env = env0(), now = clock();
	let release;
	const gate = new Promise((r) => (release = r));
	const rb = fakeRb(() => ({ status: 200, body: { results: [row({})] }, slow: gate }));
	let slept = 0;
	const opts = { fetch: rb.fetch, now, sleep: async (ms) => { slept += ms; now.t += ms; await new Promise((r) => setImmediate(r)); } };
	const go = (ip, lat) => postRb(env, req({ lat }, undefined, ip), opts).then(async (r) => ({ status: r.status, ...(await r.json()) }));
	const a = [go("10.0.0.1", 38), go("10.0.0.2", 39), go("10.0.0.3", 40)];
	await new Promise((r) => setTimeout(r, 50));
	const sameUser = await go("10.0.0.1", 41);
	assert.equal(sameUser.code, "one_at_a_time");
	const fourth = await go("10.0.0.4", 42);	// waits its 10 seconds, then busy
	assert.equal(fourth.code, "busy");
	assert.ok(slept >= RB.slotWaitMs);
	release();
	for (const r of await Promise.all(a)) assert.equal(r.count, 1);
	assert.equal(rb.calls.length, 3);
});

test("429: everything pauses for Retry-After or 5 minutes, doubling within the hour to 1 hour, never retried", { skip }, async () => {
	const env = env0(), now = clock();
	let n = 0;
	const rb = fakeRb(() => (++n <= 3 ? { status: 429, body: { code: "rate_limited" }, headers: n === 1 ? { "Retry-After": "120" } : {} } : { status: 200, body: { results: [] } }));
	const go = async (lat, ip = `10.1.0.${lat}`) => (await postRb(env, req({ lat }, undefined, ip), { fetch: rb.fetch, now })).json();
	let r = await go(38);
	assert.equal(r.code, "busy");
	assert.equal(r.retryS, 120);
	assert.equal(rb.calls.length, 1);
	assert.equal((await go(39)).code, "busy");	// paused: not asked
	assert.equal(rb.calls.length, 1);
	now.t += 121e3;
	r = await go(40);
	assert.equal(r.retryS, 300);	// no Retry-After: 5 minutes, at least twice the last
	now.t += 301e3;
	r = await go(41);
	assert.equal(r.retryS, 600);
	now.t += 601e3;
	const ok = await go(42);
	assert.equal(ok.count, 0);
	assert.equal(rb.calls.length, 4);
	// doubling stops at an hour
	const env2 = env0(), now2 = clock();
	const rb2 = fakeRb(() => ({ status: 429, body: {}, headers: { "Retry-After": "3000" } }));
	await postRb(env2, req({ lat: 30 }, undefined, "1.1.1.1"), { fetch: rb2.fetch, now: now2 });
	now2.t += 3001e3;
	const r2 = await (await postRb(env2, req({ lat: 31 }, undefined, "1.1.1.2"), { fetch: rb2.fetch, now: now2 })).json();
	assert.equal(r2.retryS, 3600);
	// a Retry-After over an hour is kept whole, in seconds or as a date
	for (const after of ["7200", (t) => new Date(t + 7200e3).toUTCString()]) {
		const e = env0(), c = clock();
		const rb3 = fakeRb(() => ({ status: 429, body: {}, headers: { "Retry-After": typeof after === "string" ? after : after(c.t) } }));
		const go3 = async (ip, lat) => (await postRb(e, req({ lat }, undefined, ip), { fetch: rb3.fetch, now: c })).json();
		assert.equal((await go3("1.1.1.3", 32)).retryS, 7200);
		c.t += 3700e3;
		assert.equal((await go3("1.1.1.4", 33)).code, "busy");
		assert.equal(rb3.calls.length, 1);
	}
});

test("more than 100 repeaters: none shown, a smaller search asked for", { skip }, async () => {
	const rows = (n) => Array.from({ length: n }, (_, i) => row({ "Rptr ID": String(i) }));
	let n = 101;
	const rb = fakeRb(() => ({ status: 200, body: { results: rows(n) } })), env = env0(), now = clock();
	const go = async (lat) => (await postRb(env, req({ lat }, undefined, `10.4.0.${lat}`), { fetch: rb.fetch, now })).json();
	const r = await go(30);
	assert.equal(r.code, "too_wide");
	assert.equal(r.results, undefined);
	n = 100;
	assert.equal((await go(31)).count, 100);
});

test("the 7-day allowance of listings: stops short of 5,000, back as days pass", { skip }, async () => {
	const rows = Array.from({ length: 100 }, (_, i) => row({ "Rptr ID": String(i) }));
	const rb = fakeRb(() => ({ status: 200, body: { results: rows } })), env = env0(), now = clock();
	const go = async (i) => (await postRb(env, req({ lat: 20 + i }, undefined, `10.5.0.${i}`), { fetch: rb.fetch, now })).json();
	const fits = (RB.weekListings - RB.weekMargin) / 100;
	for (let i = 0; i < fits; i++) {
		now.t += 7000;
		assert.equal((await go(i)).count, 100);
	}
	now.t += 7000;
	assert.equal((await go(50)).code, "week");
	assert.equal(rb.calls.length, fits);
	assert.deepEqual((await rbSummary(env, now.t)).week, { listings: RB.weekListings - RB.weekMargin, allowance: 5000 });
	now.t += 7 * 86400e3;
	assert.equal((await go(51)).count, 100);
});

test("auth or User-Agent errors turn the search off until enabled again; 5xx waits 30 s, the search may repeat", { skip }, async () => {
	const env = env0(), now = clock();
	let n = 0;
	const rb = fakeRb(() => (++n === 1 ? { status: 403, body: { code: "ua_mismatch" } } : n === 2 ? { status: 500, text: "oops" } : { status: 200, body: { results: [row({})] } }));
	assert.equal((await (await postRb(env, req({}), { fetch: rb.fetch, now })).json()).code, "off");
	now.t += 3600e3;
	assert.equal((await (await postRb(env, req({ lat: 39 }), { fetch: rb.fetch, now })).json()).code, "off");
	assert.equal(rb.calls.length, 1);
	const enable = await worker.fetch(new Request(`https://w.example/v1/rb/enable?key=${"k".repeat(24)}`, { method: "POST" }), env);
	assert.equal(enable.status, 204);
	assert.equal((await (await postRb(env, req({ lat: 39 }), { fetch: rb.fetch, now })).json()).code, "error");
	now.t += 10e3;
	assert.equal((await (await postRb(env, req({ lat: 39 }), { fetch: rb.fetch, now })).json()).code, "wait");
	now.t += 25e3;
	assert.equal((await (await postRb(env, req({ lat: 39 }), { fetch: rb.fetch, now })).json()).count, 1);	// the same search: no answer was kept
	// a redirect is a stop
	const rb3 = fakeRb(() => ({ status: 302, text: "", headers: { Location: "http://www.repeaterbook.com/" } }));
	const env3 = env0();
	assert.equal((await (await postRb(env3, req({}), { fetch: rb3.fetch, now })).json()).code, "off");
	now.t += 3600e3;
	assert.equal((await (await postRb(env3, req({ lat: 39 }), { fetch: rb3.fetch, now })).json()).code, "off");
	assert.equal(rb3.calls.length, 1);
	// too wide for the agreement
	const rb4 = fakeRb(() => ({ status: 422, body: { code: "response_outside_agreement" } }));
	assert.equal((await (await postRb(env0(), req({}), { fetch: rb4.fetch, now })).json()).code, "too_wide");
});

test("a sweep of places, or refusal after refusal, stops a user for a day", { skip }, async () => {
	const env = env0(), rb = fakeRb(), now = clock();
	const go = async (lat, ip = "10.2.0.1") => (await (await postRb(env, req({ lat }, undefined, ip), { fetch: rb.fetch, now })).json());
	for (let i = 0; i < RB.sweepCells - 1; i++) {
		now.t += 7000;
		assert.equal((await go(30 + i)).count, 1);
	}
	now.t += 7000;
	assert.equal((await go(45)).code, "blocked");
	now.t += 3600e3;
	assert.equal((await go(30)).code, "blocked");
	now.t += 24 * 3600e3;
	assert.equal((await go(30)).count, 1);
	// refusals
	const env2 = env0();
	const go2 = async () => (await (await postRb(env2, req({ lat: 33 }, undefined, "10.3.0.1"), { fetch: rb.fetch, now })).json());
	await go2();
	for (let i = 0; i < RB.refuseMax; i++) {
		now.t += 100;
		await go2();
	}
	now.t += 11 * 60e3;
	assert.equal((await go2()).code, "blocked");
});

test("the owner's summary and the 7 days", { skip }, async () => {
	const env = env0(), rb = fakeRb(), now = clock();
	await postRb(env, req({}), { fetch: rb.fetch, now });
	const s = await rbSummary(env, now.t);
	assert.equal(s.today.searches, 1);
	assert.equal(s.days[0].n, 1);
	const denied = await worker.fetch(new Request("https://w.example/v1/rb/summary?key=wrong"), env);
	assert.equal(denied.status, 401);
	const ok = await worker.fetch(new Request(`https://w.example/v1/rb/summary?key=${"k".repeat(24)}`), env);
	assert.equal(ok.status, 200);
	await rbPurge(env.FLASHES, now.t + 8 * 86400e3);
	assert.equal(env.FLASHES.db.prepare("SELECT COUNT(*) AS n FROM rb_log").get().n, 0);
	const cfg = await (await worker.fetch(new Request("https://w.example/v1/rb/config"), env)).json();
	assert.deepEqual([cfg.enabled, cfg.radius.max, cfg.results, cfg.credit], [true, 50, 100, "Data courtesy of RepeaterBook.com"]);
});
