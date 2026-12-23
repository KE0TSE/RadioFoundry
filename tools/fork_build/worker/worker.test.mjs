// SPDX-License-Identifier: MIT
// The build service against a fake GitHub: node --test tools/fork_build/worker/
import test from "node:test";
import assert from "node:assert/strict";
import { deflateRawSync, crc32 } from "node:zlib";
import worker, { checkRequest, buildHash, unzip, release, HttpError, checkCount, counts, checkRr, rrEnvelope } from "./worker.js";

function makeZip(files) {
	const parts = [], dir = [];
	let off = 0;
	for (const [name, text] of Object.entries(files)) {
		const raw = Buffer.from(text), data = deflateRawSync(raw), nm = Buffer.from(name);
		const h = Buffer.alloc(30);
		h.writeUInt32LE(0x04034b50, 0); h.writeUInt16LE(20, 4); h.writeUInt16LE(8, 8);
		h.writeUInt32LE(crc32(raw), 14); h.writeUInt32LE(data.length, 18); h.writeUInt32LE(raw.length, 22); h.writeUInt16LE(nm.length, 26);
		const c = Buffer.alloc(46);
		c.writeUInt32LE(0x02014b50, 0); c.writeUInt16LE(20, 4); c.writeUInt16LE(20, 6); c.writeUInt16LE(8, 10);
		c.writeUInt32LE(crc32(raw), 16); c.writeUInt32LE(data.length, 20); c.writeUInt32LE(raw.length, 24); c.writeUInt16LE(nm.length, 28); c.writeUInt32LE(off, 42);
		parts.push(h, nm, data); dir.push(c, nm);
		off += 30 + nm.length + data.length;
	}
	const d = Buffer.concat(dir), e = Buffer.alloc(22);
	e.writeUInt32LE(0x06054b50, 0); e.writeUInt16LE(dir.length / 2, 8); e.writeUInt16LE(dir.length / 2, 10); e.writeUInt32LE(d.length, 12); e.writeUInt32LE(off, 16);
	return new Uint8Array(Buffer.concat([...parts, d, e]));
}

const SHA = "a".repeat(40);
const ENV = { GITHUB_TOKEN: "t", REPO: "KE0TSE/RadioFoundry", WORKFLOW: "custom-build.yml", WORKFLOW_REF: "main", ORIGINS: "https://ke0tse.github.io", MAX_ACTIVE: "2" };

// a fake GitHub: runs, dispatches that add a queued run, artifacts behind a redirect
function fakeGitHub() {
	const gh = { runs: [], dispatched: [], zips: {}, calls: [] };
	globalThis.fetch = async (url, init = {}) => {
		const u = String(url);
		gh.calls.push([init.method || "GET", u, init.headers?.Authorization || null]);
		if (u.startsWith("https://storage.example/")) return new Response(gh.zips[u.split("/").pop()]);
		const path = u.replace("https://api.github.com/repos/KE0TSE/RadioFoundry", "");
		if (path.startsWith("/actions/workflows/custom-build.yml/runs")) return Response.json({ workflow_runs: [...gh.runs].reverse() });
		if (path === "/actions/workflows/custom-build.yml/dispatches") {
			const body = JSON.parse(init.body);
			gh.dispatched.push(body);
			gh.runs.push({ id: gh.runs.length + 1, display_title: `custom-build ${body.inputs.build_id}`, status: "queued", created_at: new Date().toISOString() });
			return new Response(null, { status: 204 });
		}
		let m = /^\/actions\/runs\/(\d+)\/artifacts/.exec(path);
		if (m) {
			const run = gh.runs.find((r) => r.id === Number(m[1]));
			const name = `custom-${run.display_title.split(" ")[1]}`;
			return Response.json({ artifacts: gh.zips[run.id] ? [{ id: 500 + run.id, name, expired: false }] : [] });
		}
		m = /^\/actions\/artifacts\/(\d+)\/zip/.exec(path);
		if (m) return new Response(null, { status: 302, headers: { Location: `https://storage.example/${Number(m[1]) - 500}` } });
		return new Response("{}", { status: 404 });
	};
	return gh;
}

const call = (method, path, body) => worker.fetch(new Request(`https://b.example${path}`, { method, headers: { Origin: "https://ke0tse.github.io", "Content-Type": "application/json" },
	body: body ? JSON.stringify(body) : undefined }), ENV, { waitUntil() {} });

test("checks every request field", () => {
	const ok = checkRequest({ board: "dm32", ref: SHA, features: ["FM", "DMR", "FM"], options: {} });
	assert.deepEqual(ok.features, ["DMR", "FM"]);
	assert.equal(checkRequest({ board: "mduv380", ref: "p25-rx-release2", features: [], options: { POWER: "10w" } }).options.POWER, "10w");
	for (const bad of [{ board: "x", ref: SHA }, { board: "dm32", ref: "main" }, { board: "dm32", ref: "p25-rx-release2" },
		{ board: "dm32", ref: SHA, features: ["fm; rm"] }, { board: "dm32", ref: SHA, options: { POWER: "$(x)" } }])
		assert.throws(() => checkRequest(bad), HttpError);
});

test("the same pick is the same build", async () => {
	const a = await buildHash(checkRequest({ board: "dm32", ref: SHA, features: ["FM", "DMR"] }));
	const b = await buildHash(checkRequest({ board: "dm32", ref: SHA, features: ["DMR", "FM"] }));
	const c = await buildHash(checkRequest({ board: "dm36", ref: SHA, features: ["DMR", "FM"] }));
	assert.equal(a, b);
	assert.notEqual(a, c);
	assert.match(a, /^[0-9a-f]{24}$/);
});

test("unzips an artifact and finds the release", async () => {
	const man = JSON.stringify({ format: "rfoundry-release/1", image: { file: "fw.bin" } });
	const files = await unzip(makeZip({ "result.json": '{"status":"done"}', "fw.json": man, "fw.bin": "IMAGE", SHA256SUMS: "x" }));
	const r = release(files);
	assert.equal(new TextDecoder().decode(r.image), "IMAGE");
	assert.equal(r.result.status, "done");
});

test("a build from request to image", async () => {
	const gh = fakeGitHub();
	const pick = { board: "mduv380", ref: SHA, features: ["FM", "DMR"], options: { POWER: "10w" } };
	let r = await call("POST", "/v1/builds", pick);
	assert.equal(r.status, 201);
	assert.equal(r.headers.get("Access-Control-Allow-Origin"), "https://ke0tse.github.io");
	const first = await r.json();
	assert.equal(first.status, "queued");
	assert.equal(gh.dispatched.length, 1);
	assert.deepEqual(gh.dispatched[0].inputs, { build_id: gh.dispatched[0].inputs.build_id, board: "mduv380", ref: SHA, features: "DMR FM", options: "POWER=10w" });
	// the same pick again: no second run
	await call("POST", "/v1/builds", pick);
	assert.equal(gh.dispatched.length, 1);
	r = await (await call("GET", `/v1/builds/${first.id}`)).json();
	assert.equal(r.status, "queued");
	assert.equal(r.position, 1);
	gh.runs[0].status = "in_progress";
	assert.equal((await (await call("GET", `/v1/builds/${first.id}`)).json()).status, "running");
	const man = JSON.stringify({ format: "rfoundry-release/1", image: { file: "fw.bin" } });
	gh.runs[0].status = "completed"; gh.runs[0].conclusion = "success";
	gh.zips[1] = makeZip({ "result.json": '{"status":"done"}', "fw.json": man, "fw.bin": "IMAGE" });
	r = await (await call("GET", `/v1/builds/${first.id}`)).json();
	assert.equal(r.status, "done");
	const img = await call("GET", `/v1/${r.image}`);
	assert.equal(await img.text(), "IMAGE");
	assert.equal(JSON.parse(await (await call("GET", `/v1/${r.manifest}`)).text()).image.file, "fw.bin");
	// the storage link never gets the token
	assert.ok(gh.calls.filter(([, u]) => u.startsWith("https://storage.example/")).every(([, , auth]) => !auth));
});

test("a failed build says why, too big as the flasher reads it", async () => {
	const gh = fakeGitHub();
	const first = await (await call("POST", "/v1/builds", { board: "dm32", ref: SHA, features: ["FM"] })).json();
	Object.assign(gh.runs[0], { status: "completed", conclusion: "failure" });
	gh.zips[1] = makeZip({ "result.json": JSON.stringify({ status: "failed", error: "too big: FLASH overflowed by 2048 bytes" }) });
	const r = await (await call("GET", `/v1/builds/${first.id}`)).json();
	assert.deepEqual([r.status, r.error], ["failed", "too big: FLASH overflowed by 2048 bytes"]);
});

test("busy, bad picks and runs that never start", async () => {
	const gh = fakeGitHub();
	await call("POST", "/v1/builds", { board: "dm32", ref: SHA, features: ["A"] });
	await call("POST", "/v1/builds", { board: "dm32", ref: SHA, features: ["B"] });
	const busy = await call("POST", "/v1/builds", { board: "dm32", ref: SHA, features: ["C"] });
	assert.equal(busy.status, 503);
	assert.match((await busy.json()).detail, /busy/);
	const bad = await call("POST", "/v1/builds", { board: "dm32", ref: SHA, features: ["bad name"] });
	assert.equal(bad.status, 422);
	assert.match((await bad.json()).detail, /^unknown feature/);
	const old = (Date.now() - 10 * 60 * 1000).toString(36);
	const lost = await (await call("GET", `/v1/builds/${"b".repeat(24)}-${old}`)).json();
	assert.equal(lost.status, "failed");
	assert.equal((await call("GET", "/v1/builds/nonsense")).status, 404);
	assert.equal(gh.dispatched.length, 2);
});

// a Workers KV namespace in memory
function fakeKv() {
	const m = new Map();
	return { m, get: async (k) => (m.has(k) ? m.get(k) : null), put: async (k, v, o) => { m.set(k, v); m.opts = o; } };
}

test("the install counter", async () => {
	fakeGitHub();
	const kv = fakeKv();
	const env = { ...ENV, COUNTS: kv };
	const send = (body) => worker.fetch(new Request("https://b.example/v1/count", { method: "POST",
		headers: { Origin: "https://ke0tse.github.io", "Content-Type": "application/json" }, body: JSON.stringify(body) }), env, { waitUntil() {} });
	for (const b of [{ kind: "install", board: "dm32" }, { kind: "install", board: "dm32" }, { kind: "update", board: "mduv380" }])
		assert.equal((await send(b)).status, 204);
	for (const bad of [{ kind: "erase", board: "dm32" }, { kind: "install", board: "DM32; x" }, { kind: "install" }])
		assert.equal((await send(bad)).status, 422);
	const r = await worker.fetch(new Request("https://b.example/v1/counts", { headers: { Origin: "https://ke0tse.github.io" } }), env, { waitUntil() {} });
	assert.equal(r.headers.get("Access-Control-Allow-Origin"), "https://ke0tse.github.io");
	assert.match(r.headers.get("Cache-Control"), /max-age=60/);
	const c = await r.json();
	assert.deepEqual([c.day, c.total], [{ install: 2, update: 1 }, { install: 2, update: 1 }]);
	assert.deepEqual(c.boards, { dm32: { install: 2, update: 0 }, mduv380: { install: 0, update: 1 } });
	// a day later the hours have gone by; the total stays
	const later = await counts(env, Date.now() + 25 * 3600 * 1000);
	assert.deepEqual([later.day, later.total], [{ install: 0, update: 0 }, { install: 2, update: 1 }]);
	// nothing kept but numbers and the date it began
	for (const v of kv.m.values()) assert.doesNotMatch(v, /\d+\.\d+\.\d+\.\d+|ke0tse/i);
	// without the binding: nothing counted, nothing to show
	assert.equal((await worker.fetch(new Request("https://b.example/v1/count", { method: "POST", body: '{"kind":"install","board":"dm32"}' }), ENV, {})).status, 204);
	assert.deepEqual(await counts(ENV), { enabled: false });
	assert.equal(checkCount({ kind: "update", board: "d578uv" }).board, "d578uv");
});

// D1 in memory, on node:sqlite (Node 22.5 and later; the test skips on an older Node)
const SQLITE = await import("node:sqlite").catch(() => null);
async function fakeD1() {
	const { DatabaseSync } = SQLITE;
	const db = new DatabaseSync(":memory:");
	const stmt = (sql, args = []) => ({
		bind: (...a) => stmt(sql, a),
		run: async () => (db.prepare(sql).run(...args), { success: true }),
		all: async () => ({ results: db.prepare(sql).all(...args).map((r) => ({ ...r })) }),
		first: async () => { const r = db.prepare(sql).get(...args); return r ? { ...r } : null; },
	});
	return { db, prepare: (sql) => stmt(sql), batch: async (list) => Promise.all(list.map((s) => s.run())) };
}

test("the flash log", { skip: !SQLITE && "no node:sqlite" }, async () => {
	fakeGitHub();
	const d1 = await fakeD1();
	const env = { ...ENV, FLASHES: d1, ADMIN_KEY: "k".repeat(24) };
	const call = (method, path, body, headers = {}) => worker.fetch(new Request("https://b.example" + path, { method,
		headers: { Origin: "https://ke0tse.github.io", "Content-Type": "application/json", "CF-Connecting-IP": "203.0.113.9", ...headers },
		...(body === undefined ? {} : { body: typeof body === "string" ? body : JSON.stringify(body) }) }), env, { waitUntil() {} });
	const id = "0f8fad5b-d9cb-469f-a165-70867728950e";
	assert.equal((await call("POST", "/v1/flashes", { id, tool: "web", task: "install", radio: "dm32", firmware: "ke0tse-20261222", languages: ["en-US"] })).status, 204);
	assert.equal((await call("POST", `/v1/flashes/${id}/events`, { event: "write" })).status, 204);
	assert.equal((await call("POST", `/v1/flashes/${id}/events`, { event: "verify", result: "success" })).status, 204);
	const patch = await call("PATCH", `/v1/flashes/${id}`, { result: "fail", reason: "the radio stopped answering", trail: ["a", "b"] });
	assert.equal(patch.status, 204);
	assert.match(patch.headers.get("Access-Control-Allow-Methods"), /PATCH/);
	// bad ids and bodies
	assert.equal((await call("POST", "/v1/flashes", { id: "nope" })).status, 422);
	assert.equal((await call("POST", "/v1/flashes", "[1]")).status, 400);
	assert.equal((await call("POST", "/v1/flashes", JSON.stringify({ id, pad: "x".repeat(70000) }))).status, 413);
	// reading it: the key or nothing
	assert.equal((await call("GET", "/v1/flashes")).status, 401);
	assert.equal((await call("GET", "/v1/flashes?key=wrong-key-wrong-key")).status, 401);
	const list = await (await call("GET", `/v1/flashes?key=${env.ADMIN_KEY}`)).json();
	assert.equal(list.flashes.length, 1);
	assert.deepEqual([list.flashes[0].radio, list.flashes[0].task, list.flashes[0].result, list.flashes[0].firmware], ["dm32", "install", "fail", "ke0tse-20261222"]);
	const one = await (await call("GET", `/v1/flashes/${id}`, undefined, { Authorization: `Bearer ${env.ADMIN_KEY}` })).json();
	assert.deepEqual(one.events.map((e) => e.event), ["write", "verify"]);
	assert.deepEqual(one.finish.trail, ["a", "b"]);
	assert.doesNotMatch(JSON.stringify(one), /203\.0\.113\.9/);	// no address kept
	const page = await call("GET", `/v1/flashes?key=${env.ADMIN_KEY}&result=fail`, undefined, { Accept: "text/html" });
	const html = await page.text();
	assert.match(html, /the radio stopped answering/);
	assert.match(html, new RegExp(`flashes/${id}\\?key=`));
	assert.equal((await (await call("GET", `/v1/flashes?key=${env.ADMIN_KEY}&result=success`)).json()).flashes.length, 0);
	// old rows go when a new flash comes
	d1.db.prepare("UPDATE flashes SET started = '2020-01-01T00:00:00.000Z'").run();
	await call("POST", "/v1/flashes", { id: "1f8fad5b-d9cb-469f-a165-70867728950e", task: "update", radio: "mduv380" });
	assert.deepEqual(d1.db.prepare("SELECT radio FROM flashes").all().map((r) => r.radio), ["mduv380"]);
	// without the binding: taken, nothing kept, nothing to read
	assert.equal((await worker.fetch(new Request("https://b.example/v1/flashes", { method: "POST", body: JSON.stringify({ id }) }), ENV, {})).status, 204);
});

test("RadioReference: only the editor's calls, the key added, the member's login passed through", async () => {
	assert.throws(() => checkRr({ op: "fccGetCallsign", params: {}, username: "a", password: "b" }), HttpError);
	assert.throws(() => checkRr({ op: "getTrsSites", params: { sid: -1 }, username: "a", password: "b" }), HttpError);
	assert.throws(() => checkRr({ op: "getTrsSites", params: { sid: 1 }, username: "", password: "b" }), HttpError);
	assert.throws(() => checkRr({ op: "getTrsSites", params: { sid: 1 }, username: "a\nb", password: "b" }), HttpError);
	const call = checkRr({ op: "getTrsTalkgroups", params: { sid: 7417 }, username: "ke0tse", password: "p<&>" });
	assert.deepEqual(call.params, [["sid", 7417], ["tgCid", 0], ["tgTag", 0], ["tgDec", 0]]);
	const env = rrEnvelope(call, "KEY");
	assert.match(env, /<ns1:getTrsTalkgroups><sid>7417<\/sid><tgCid>0<\/tgCid><tgTag>0<\/tgTag><tgDec>0<\/tgDec><authInfo>/);
	assert.match(env, /<password>p&lt;&amp;&gt;<\/password><appKey>KEY<\/appKey><version>latest<\/version>/);

	const sent = [];
	let answer = '<?xml version="1.0"?><SOAP-ENV:Envelope><SOAP-ENV:Body><ns1:getTrsSitesResponse><return></return></ns1:getTrsSitesResponse></SOAP-ENV:Body></SOAP-ENV:Envelope>';
	let status = 200;
	globalThis.fetch = async (url, init) => {
		sent.push([String(url), init.body, init.headers.SOAPAction]);
		return new Response(answer, { status });
	};
	const post = (body, env = { ...ENV, RR_APP_KEY: "KEY" }) => worker.fetch(new Request("https://w.example/v1/rr", { method: "POST",
		headers: { "Content-Type": "application/json", Origin: "https://ke0tse.github.io" }, body: JSON.stringify(body) }), env, {});
	const ask = { op: "getTrsSites", params: { sid: 7417 }, username: "ke0tse", password: "pw" };
	assert.equal((await post(ask, ENV)).status, 503, "no key: not set up");
	assert.equal(sent.length, 0);
	let r = await post(ask);
	assert.equal(r.status, 200);
	assert.equal(r.headers.get("Content-Type"), "text/xml; charset=utf-8");
	assert.equal(r.headers.get("Access-Control-Allow-Origin"), "https://ke0tse.github.io");
	assert.match(await r.text(), /getTrsSitesResponse/);
	assert.equal(sent[0][0], "https://api.radioreference.com/soap2/index.php?v=latest");
	assert.equal(sent[0][2], "http://api.radioreference.com/soap2#getTrsSites");
	assert.match(sent[0][1], /<appKey>KEY<\/appKey>/);
	// RadioReference's fault: its words, 502
	answer = '<SOAP-ENV:Envelope><SOAP-ENV:Body><SOAP-ENV:Fault><faultcode>AUTH</faultcode><faultstring>Invalid Username or Password.</faultstring></SOAP-ENV:Fault></SOAP-ENV:Body></SOAP-ENV:Envelope>';
	status = 500;
	r = await post(ask);
	assert.equal(r.status, 502);
	assert.deepEqual(await r.json(), { detail: "Invalid Username or Password.", fault: "AUTH" });
	assert.equal((await post({ ...ask, op: "getUserFeedBroadcasts" })).status, 422);
});
