// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// The MM ComTech install counter (tools/fork_build/README.md "The install counter"): each finished install or update
// adds one to the build service's tally (POST /v1/count, the kind and the radio, nothing else), and the console shows
// the last 24 hours and the total (GET /v1/counts). Only with the service's address in fork-builds.json; never in the
// practice mode or with reporting off (flashStarted gives no started then).

// What a finished flash counts as: the page's task wins (a backend's write in the update task is an update)
export function flashKind(task, what) {
	if (task === "update") return "update";
	if (task === "install" || what?.task === "install") return "install";
	return null;
}

export function countFlash(api, kind, board, fetchImpl = globalThis.fetch) {
	if (!api || !kind || typeof board !== "string" || !board) return null;
	return fetchImpl(new URL("count", api), { method: "POST", keepalive: true, headers: { "Content-Type": "application/json" },
		body: JSON.stringify({ kind, board: board.toLowerCase().slice(0, 32) }) }).catch(() => null);
}

export async function fetchCounts(api, fetchImpl = globalThis.fetch) {
	if (!api) return null;
	try {
		const r = await fetchImpl(new URL("counts", api));
		if (!r.ok) return null;
		const j = await r.json();
		return j && j.enabled && j.day && j.total ? j : null;
	} catch {
		return null;
	}
}

const fmt = (n) => Number(n || 0).toLocaleString();

// The strip: installs and updates in the last 24 hours, and the total. tr(key, fallback): the page's translation.
// Built with plain DOM so the home page needs nothing else of the flasher's
export function counterStrip(c, tr = (_k, v) => v, doc = globalThis.document) {
	const el = doc.createElement("div");
	el.className = "flash-counter";
	el.setAttribute("role", "status");
	const cell = (n, label) => {
		const d = doc.createElement("div");
		const b = doc.createElement("strong");
		b.textContent = fmt(n);
		const s = doc.createElement("span");
		s.textContent = label;
		d.append(b, s);
		return d;
	};
	el.append(cell(c.day.install, tr("flash.counter.installs_24h", "Installs, 24 h")), cell(c.day.update, tr("flash.counter.updates_24h", "Updates, 24 h")),
		cell((c.total.install || 0) + (c.total.update || 0), tr("flash.counter.total", "Flashes in all")));
	return el;
}

// The home console: fill #flash-counter from fork-builds.json's service, or leave it empty (hidden)
export async function showCounter(root, slot, tr, fetchImpl = globalThis.fetch) {
	if (!slot) return null;
	let api = null;
	try {
		const r = await fetchImpl(`${root}static/firmware/fork-builds.json`);
		const j = r.ok ? await r.json() : null;
		api = j?.api && /^https:\/\//.test(j.api) ? (j.api.endsWith("/") ? j.api : j.api + "/") : null;
	} catch { /* no counter */ }
	const c = await fetchCounts(api, fetchImpl);
	if (!c) return null;
	slot.replaceChildren(counterStrip(c, tr, slot.ownerDocument));
	slot.hidden = false;
	return c;
}
