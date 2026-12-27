// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// Reports from Locals (worker.js "Reports from Locals") with D1 in memory and a fake Turnstile. The source of both is
// https://github.com/KE0TSE/mmcomtech-prep (service/reports.js, tests/reports.test.mjs). node --test tools/fork_build/worker/
import test from "node:test";
import assert from "node:assert/strict";
import { DatabaseSync } from "node:sqlite";
import { LR, lrCheck, lrHandle, lrUid } from "./worker.js";

// A stand-in for Cloudflare's D1 on Node's own SQLite. ?1-style and ?-style both bind by position
function d1() {
	const db = new DatabaseSync(":memory:");
	const prepare = (sql, args = []) => ({
		bind: (...a) => prepare(sql, a),
		all: async () => ({ results: db.prepare(sql).all(...args) }),
		first: async () => db.prepare(sql).get(...args) ?? null,
		run: async () => ({ meta: { changes: Number(db.prepare(sql).run(...args).changes) } }),
	});
	return { prepare: (s) => prepare(s), batch: async (l) => { for (const s of l) await s.run(); } };
}
const shared = d1();	// the module makes its tables once
let t = Date.parse("2026-12-26T12:00:00Z");
const env = (x = {}) => ({ FLASHES: shared, TURNSTILE_SECRET: "s".repeat(20), RB_TURNSTILE_SITEKEY: "k", ORIGINS: "https://ke0tse.github.io", ADMIN_KEY: "owner-key-of-16-or-more", ...x });
const human = (action) => async () => new Response(JSON.stringify({ success: true, hostname: "ke0tse.github.io", action }));
const call = async (path, body, { ip = "1.1.1.1", e = env(), origin = "https://ke0tse.github.io", fetch } = {}) => {
	const url = `https://w.example${path}`;
	const req = new Request(url, body ? { method: "POST", body: JSON.stringify(body), headers: { Origin: origin, "CF-Connecting-IP": ip } } : {});
	const r = await lrHandle(req, e, new URL(url).pathname, { now: () => t, fetch: fetch || human(path.endsWith("vote") ? "local_vote" : "local_report") });
	return { status: r.status, ...(await r.json()) };
};
const good = { kind: "road", type: "Closed", text: "Tree across both lanes, crews not here yet", where: "Hwy 24 at 31st St", lat: 38.84567, lon: -104.87654, ago: 10, turnstile: "x".repeat(20) };
const post = (over = {}, o = {}) => call("/v1/reports", { ...good, ...over }, o);
const vote = (id, v, ip) => call("/v1/reports/vote", { id, vote: v, turnstile: "x".repeat(20) }, { ip });
const near = () => call("/v1/reports?lat=38.8&lon=-104.8&miles=50");

test("what can't be in a report", () => {
	const no = (text) => assert.throws(() => lrCheck({ ...good, text }), text);
	for (const s of ["see https://bad.example now please", "go to spam-site.com for more", "call me at 719-555-0100 ok", "smoke at 1234 Elm Street right now", "smoke at 12 N Pine Ridge Dr right now", "mail bob@mail.test about it", "too short", "x".repeat(501)]) no(s);
	for (const s of ["Crash at the 800 block of Main St, one lane", "Closed at 8th St and Colorado Ave", "Fire near mile marker 141 on I-25 north", "3 patrol cars at Academy Blvd and Austin Bluffs", "Power out for 200 homes near the park", "2 lanes closed on Woodmen Rd"]) assert.ok(lrCheck({ ...good, text: s }), s);
	assert.throws(() => lrCheck({ ...good, kind: "toString" }));
	assert.throws(() => lrCheck({ ...good, lat: "38" }));
});
test("a report shows nearby, rounded, with nothing about the sender", async () => {
	const r = await post();
	assert.equal(r.status, 201);
	assert.deepEqual([r.report.lat, r.report.lon], [38.85, -104.88]);
	const l = await near();
	assert.equal(l.reports.length, 1);
	assert.ok(!("uid" in l.reports[0]) && !("token" in l.reports[0]) && !("flags" in l.reports[0]));
	assert.equal((await call("/v1/reports?lat=47&lon=-100&miles=50")).reports.length, 0);
	assert.equal((await call("/v1/reports/remove", { id: r.report.id, token: "wrong" })).status, 404);
	assert.equal((await call("/v1/reports/remove", { id: r.report.id, token: r.token })).status, 200);
	assert.equal((await near()).reports.length, 0);
});
test("only from the site, only past the robot check, only when on", async () => {
	assert.equal((await post({}, { origin: "https://evil.example" })).status, 403);
	assert.equal((await post({ turnstile: "" })).status, 403);
	assert.equal((await post({}, { fetch: async () => new Response('{"success":false}') })).status, 403);
	assert.equal((await post({}, { fetch: human("rb_search") })).status, 403);
	assert.equal((await post({}, { e: env({ REPORTS_ENABLED: "0" }) })).status, 503);
	assert.equal((await call("/v1/reports/config", null, { e: env({ FLASHES: undefined }) })).enabled, false);
});
test("limits per connection, repeats, and removing doesn't give another try", async () => {
	const ip = "2.2.2.2";
	const one = await post({ text: "First report of the storm damage" }, { ip });
	assert.equal((await post({ text: "First report of the storm damage" }, { ip })).status, 409);
	await call("/v1/reports/remove", { id: one.report.id, token: one.token }, { ip });
	for (let i = 1; i < LR.hourMax; i++) assert.equal((await post({ text: `Another different report number ${i}` }, { ip })).status, 201);
	assert.equal((await post({ text: "One more than is allowed in an hour" }, { ip })).status, 429);
	assert.equal(await lrUid(env(), "2001:db8:1:2:3:4:5:6"), await lrUid(env(), "2001:0db8:1:2::9"));
	assert.notEqual(await lrUid(env(), "2001:db8:1:2::1"), await lrUid(env(), "2001:db8:1:3::1"));
});
test("still there keeps it up, two all clears end it, three flags hide it", async () => {
	const { report: a } = await post({ text: "Gas smell all along the creek path" }, { ip: "3.0.0.1" });
	assert.equal((await vote(a.id, "still", "3.0.0.1")).status, 409);
	t += 11 * 3600e3;
	assert.ok((await vote(a.id, "still", "3.0.0.2")).report.expires > a.expires);
	assert.equal((await vote(a.id, "still", "3.0.0.2")).status, 409);
	assert.equal((await vote(a.id, "clear", "3.0.0.3")).report.cleared, false);
	await vote(a.id, "clear", "3.0.0.4");
	assert.equal((await vote(a.id, "clear", "3.0.0.5")).report.cleared, true);
	const { report: b } = await post({ text: "Something rude about a neighbor" }, { ip: "3.0.0.6" });
	await vote(b.id, "flag", "3.0.0.7");
	await vote(b.id, "flag", "3.0.0.8");
	assert.equal((await vote(b.id, "flag", "3.0.0.9")).report, null);
	assert.ok(!(await near()).reports.some((r) => r.id === b.id));
	t += 86400e3;
	assert.ok(!(await near()).reports.some((r) => r.id === a.id));
});
test("the owner: key needed, approve first, put back, block", async () => {
	const own = (op, id, key = env().ADMIN_KEY, ip = "9.9.9.9") => call("/v1/reports/owner", { key, op, id }, { ip });
	assert.equal((await own("list", "", "wrong-key-wrong-key")).status, 401);
	const e = env({ REPORTS_APPROVE: "1" });
	const w = await post({ text: "Waiting for the owner to look first" }, { ip: "4.0.0.1", e });
	assert.equal(w.waiting, true);
	assert.ok(!(await near()).reports.some((r) => r.id === w.report.id));
	assert.equal((await own("show", w.report.id)).status, 200);
	assert.ok((await near()).reports.some((r) => r.id === w.report.id));
	for (const n of [1, 2, 3, 4]) await vote(w.report.id, "flag", `4.0.1.${n}`);
	assert.ok((await near()).reports.some((r) => r.id === w.report.id));
	await own("block", w.report.id);
	assert.equal((await post({ text: "Back again with another report here" }, { ip: "4.0.0.1" })).status, 403);
	for (let i = 0; i < LR.keyTries; i++) await own("list", "", "wrong-key-wrong-key", "8.8.8.8");
	assert.equal((await own("list", "", undefined, "8.8.8.8")).status, 429);
});
test("trusted reporters: the owner makes a code, it shows at once with a badge, and turning it off takes the badge", async () => {
	const own = (op, x = {}) => call("/v1/reports/owner", { key: env().ADMIN_KEY, op, ...x }, { ip: "9.9.9.9" });
	const made = await own("code_add", { name: "Pat, Skywarn" });
	assert.match(made.code, /^[A-HJ-NP-Z2-9]{4}-[A-HJ-NP-Z2-9]{4}-[A-HJ-NP-Z2-9]{4}$/);
	assert.ok(!JSON.stringify(await own("list")).includes(made.code));
	assert.equal((await own("code_add", { name: " " })).status, 422);
	const code = made.code.toLowerCase().replaceAll("-", " "), ip = "5.0.0.1";
	assert.equal((await call("/v1/reports/code", { code }, { ip })).ok, true);
	assert.equal((await call("/v1/reports/code", { code: "WRONG" }, { ip })).status, 403);
	assert.equal((await post({ text: "A wrong code is never passed over", code: "WRONG" }, { ip })).status, 403);
	const e = env({ REPORTS_APPROVE: "1" });
	const r = await post({ text: "Trusted report number zero from the ridge", code }, { ip, e });
	assert.equal(r.waiting, false);
	assert.equal(r.report.trusted, true);
	const pub = (await near()).reports.find((x) => x.id === r.report.id);
	assert.equal(pub.trusted, true);
	assert.ok(!JSON.stringify(pub).includes("Pat"));
	for (let i = 1; i < LR.trustHour; i++) assert.equal((await post({ text: `Trusted report number ${i} from the ridge`, code }, { ip: `5.0.1.${i}` })).status, 201);
	assert.equal((await post({ text: "One over the limit for this code now", code }, { ip: "5.0.2.1" })).status, 429);
	for (const n of [1, 2, 3, 4]) await vote(r.report.id, "flag", `5.0.3.${n}`);
	assert.ok((await near()).reports.some((x) => x.id === r.report.id));
	await own("code_off", { id: made.codes[0].id });
	assert.equal((await near()).reports.find((x) => x.id === r.report.id).trusted, false);
	assert.equal((await call("/v1/reports/code", { code }, { ip })).status, 403);
	for (let i = 0; i < LR.keyTries; i++) await call("/v1/reports/code", { code: "NOPE" }, { ip: "7.7.7.7" });
	assert.equal((await call("/v1/reports/code", { code: "NOPE" }, { ip: "7.7.7.7" })).status, 429);
	const two = await own("code_add", { name: "Sam" });
	const b = await post({ text: "Sam goes bad and gets blocked for it", code: two.code }, { ip: "6.0.0.1" });
	assert.equal((await own("block", { id: b.report.id })).codes.length, 0);
	assert.equal((await post({ text: "Sam tries the same code once more", code: two.code }, { ip: "6.0.0.2" })).status, 403);
});
