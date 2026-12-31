// SPDX-License-Identifier: MIT
// Copyright (c) 2026 MM ComTech
// The Ailunce / Retevis HD2 V3 in the flasher: the steps the DM-32UV's install takes (c7000ui.js), over hd2.js. The radio
// isn't in the board registry (radios.json others), so its views are its own. Its image: static/firmware/hd2v3.json,
// tools/bundle_hd2.py's.

import { h, t, ROOT, notice, button, panel, progressBar, logBox, download, filePicker, spinner } from "./dom.js";
import { sleep } from "./bytes.js";
import { SerialStream, Link, probe, serialSupported, serialApi, knownRadioPort, CABLES } from "./link.js";
import { Hd2, APP, APP_END, SIZE, SECTOR, SLOT, BACKUP_NAME, checkBackup, restartRunning } from "./hd2.js";
import { radioTop } from "./radiotop.js";
import { register } from "./backends.js";
import { errorNotice, reportLine } from "../report.js";
import { fromSerialInfo } from "./adapter.js";
import * as diag from "../diag.js";
import { forkApi } from "./forkbuilds.js";
import { customImage, picksFrom } from "./hd2extras.js";

const ROM_WAIT = 180000, RESTART_WAIT = 6000, BOOT_MS = 9000;
let ctx = null;
const S = () => ctx.S;
const LED = { hasLed: false };
const RESTARTED = "The radio answered, then restarted before this page could use it. Turn it on now if it is off: the cable alone can wake the radio's chip for a moment. If it is on already, turn it off, push the cable plug all the way in and turn it on again. If this keeps coming back, charge the battery fully.";

export const isHd2 = (radio) => radio?.flash?.backend === "hd2-rom";
export function init(context) { ctx = context; }

// The visit's cable, the radio in update mode on it, and what is known so far
const session = () => (S().hd2 ||= { stream: null, dev: null, was: null, info: null, image: null, log: logBox(), saved: false });

async function get(name, how) {
	const r = await fetch(`${ROOT}${name}`, { cache: "no-cache" });
	if (!r.ok) throw new Error(`Couldn't load ${name.split("/").pop()} (${r.status}). Reload the page.`);
	return r[how]();
}
const loadInfo = async (c) => (c.info ||= c.site ||= await get("static/firmware/hd2v3.json", "json").catch(() => {
	throw new Error("The HD2 firmware isn't on this site right now. Nothing was written.");
}));
const loadImage = async (c) => (c.image ||= new Uint8Array(await get(`static/firmware/${(await loadInfo(c)).file}`, "arrayBuffer")));

async function drop() {
	const c = S().hd2;
	if (!c) return;
	const s = c.stream;
	c.stream = c.dev = null;
	try { await s?.close(); } catch { /* gone */ }
}

// The cable a check of the radio opened already (the update step), with what answered on it
export function adopt(stream, p) {
	const c = session();
	c.stream = stream;
	c.was = p;
	ctx.useAdapter?.(fromSerialInfo(stream.port?.getInfo?.() || {}));
}

async function openCable(c, any) {
	if (c.stream) return;
	if (!serialSupported()) throw new Error(t("flash.err.no_serial"));
	const known = any ? null : await knownRadioPort(CABLES, (p) => S().radio.codeplug.names.includes(p.board));
	const port = known?.port || await serialApi().requestPort(any ? {} : { filters: CABLES });
	ctx.useAdapter?.(fromSerialInfo(port.getInfo()));
	c.stream = known?.stream || await SerialStream.open(port);
	c.was = known?.probe || null;
}

// Keep the computer awake, and warn before the page is closed, while the radio is read or written
let wake = null;
const leaving = (e) => { e.preventDefault(); e.returnValue = ""; };
async function busy(on) {
	S().writing = on;
	if (on) {
		window.addEventListener("beforeunload", leaving);
		try { wake = await navigator.wakeLock?.request("screen"); } catch { /* not offered */ }
	} else {
		window.removeEventListener("beforeunload", leaving);
		try { await wake?.release(); } catch { /* gone */ }
		wake = null;
	}
}

// One step's card: its parts beside the radio's picture. gone(): the user left the step, so nothing may draw any more
function card(title, state) {
	const c = session(), top = radioTop(S().radio, state, LED), body = h("div");
	top.el.classList.add("rt-photo");
	const el = panel(title, h("div", { class: "c7-grid" }, body, top.el), h("details", { class: "small" }, h("summary", {}, t("flash.c7.log")), c.log.el));
	let shown = false;
	const gone = () => {
		if (el.isConnected) shown = true;
		return S().hd2 !== c || typeof S().forward !== "function" || (shown && !el.isConnected);
	};
	return { c, top, el, gone,
		show: (...parts) => { if (!gone()) { body.replaceChildren(...parts.flat().filter(Boolean)); S().forward(null); } },
		act: (...b) => { if (!gone()) S().forward(b); } };
}
const big = (...parts) => h("p", { class: "c7-big" }, ...parts);
const wait = (text) => h("p", { class: "muted c7-big" }, spinner(), " ", text);
const err = (e) => errorNotice(ctx.errorText(e));
const main = (label, f) => button(label, f, { primary: true });

// ---------------------------------------------------------------------------------------------------------------
// update: MM ComTech answered (app.js connectForUpdate); what the update brings

function updateView() {
	const c = session(), to = h("span", {}, spinner()), status = h("div");
	const el = panel(t("flash.update.title"), h("dl", { class: "kv-list" }, h("dt", {}, t("flash.update.radio")), h("dd", {}, S().radio.name),
		h("dt", {}, t("flash.update.version")), h("dd", {}, c.was?.git || S().now?.probe?.git || "?", " → ", to)), status);
	loadInfo(c).then((i) => {
		to.textContent = i.version;
		S().forward?.(main(t("flash.update.go"), () => ctx.next()));
	}, (e) => { to.textContent = "?"; status.replaceChildren(err(e)); });
	return el;
}

// ---------------------------------------------------------------------------------------------------------------
// features: the extras this version can have (hd2v3.json options). None ticked: the site's own image. Else the build
// service (tools/fork_build/worker) builds it from the same commit before the radio is touched

const PICKS = "mmct-hd2-extras";
const saved = (put) => {
	try {
		if (put === undefined) return localStorage.getItem(PICKS);
		localStorage.setItem(PICKS, JSON.stringify(put));
	} catch { /* not kept in this browser */ }
	return null;
};
async function service(path, init) {
	const r = await fetch(new URL(path, forkApi(S().data.fork)), init).catch(() => null);
	if (!r) throw new Error("Couldn't reach the build service. Check your internet connection and try again.");
	if (!r.ok) throw new Error((await r.json().catch(() => null))?.detail || `The build service answered ${r.status}.`);
	return r;
}

function featuresView() {
	const c = session(), body = h("div", {}, spinner()), status = h("div");
	const el = panel("Extra features", body, status);
	const go = (f) => S().forward?.(main(t("flash.nav.to_connect"), f));
	const plain = () => {
		c.info = c.site;
		c.image = null;
		ctx.next();
	};
	(async () => {
		const info = await (c.site ||= await loadInfo(c)), options = info.options || [];
		if (!options.length) {
			body.replaceChildren(h("p", {}, "This version has no extras to choose. Everything it can do is in it."));
			return go(plain);
		}
		const can = forkApi(S().data?.fork) && await service("").then((r) => r.json()).then((j) => j.boards?.includes("hd2v3"), () => false);
		const picks = new Set(c.picks || picksFrom(options, saved()));
		const boxes = options.map((o) => {
			const box = h("input", { type: "checkbox", id: `hd2-${o.name}`, checked: can && picks.has(o.name), disabled: !can,
				onchange: (e) => { picks[e.target.checked ? "add" : "delete"](o.name); } });
			return h("div", { class: "toggle" }, box, h("div", { class: "feature" }, h("label", { for: box.id }, o.title),
				h("span", { class: "why" }, o.help), o.warning ? h("span", { class: "why warn", role: "note" }, o.warning) : null));
		});
		body.replaceChildren(h("p", {}, "Leave these off for the standard firmware. Ticked extras are built for you first, which takes a few minutes."), ...boxes,
			can ? "" : notice("The build service doesn't make HD2 firmware with extras right now. The standard firmware can still be installed.", "info"));
		const build = async () => {
			const names = [...picks].sort();
			c.picks = names;
			if (can) saved(names);
			if (!can || !names.length) return plain();
			boxes.forEach((b) => { b.querySelector("input").disabled = true; });
			S().forward?.(null);
			const gone = () => S().hd2 !== c || !el.isConnected;
			try {
				const r = await customImage(info.git, names, (s) => status.replaceChildren(wait(s === "queued" ? "Waiting for the build to start." : "Building your firmware. This takes a few minutes.")), gone, service);
				if (!r || gone()) return;
				Object.assign(c, r);
				ctx.next();
			} catch (e) {
				if (gone()) return;
				status.replaceChildren(err(e));
				boxes.forEach((b) => { b.querySelector("input").disabled = false; });
				go(build);
			}
		};
		go(build);
	})().catch((e) => body.replaceChildren(err(e)));
	return el;
}

// ---------------------------------------------------------------------------------------------------------------
// connect: a loader left from an earlier visit, then MM ComTech, restarted into update mode, then a power cycle

function connect(done) {
	const v = card(t("flash.c7.connect.title", { name: S().radio.name }), { screen: "any", note: t("flash.c7.visual.cable") }), { c } = v;
	let stop = null;
	const away = () => {
		const g = v.gone();
		if (g) stop?.abort();
		return g;
	};
	const cable = (why = null) => {
		v.top.set({ screen: "any", note: t("flash.c7.visual.cable") });
		v.show(h("ol", { class: "steps c7-big" }, h("li", {}, t("flash.c7.connect.step_cable")), h("li", {}, t("flash.c7.connect.step_choose"))), why,
			h("p", { class: "small muted" }, t("flash.c7.connect.no_cable"), " ",
				h("a", { href: "#", onclick: (e) => { e.preventDefault(); start(true); } }, t("flash.c7.connect.all_ports"))));
		v.act(main(t("flash.c7.connect.choose"), () => start(false)));
	};
	const start = async (any) => {
		try {
			await openCable(c, any);
		} catch (e) {
			return cable(e?.name === "NotFoundError" ? null : err(e));
		}
		find();
	};
	const device = async () => new Hd2(c.stream, await ctx.stubJson(), { log: (l) => c.log.add(l), known: S().hd2known });
	const find = async () => {
		v.show(wait(t("flash.c7.connect.looking")));
		try {
			if (!c.was) {
				const d = await device();
				if (await d.attach()) return ready(d, t("flash.c7.connect.found_stub"));
				c.was = await probe(new Link(c.stream, { timeout: 1200 }));
			}
			if (away()) return;
			if (!c.was) return turnOff();
			if (!S().radio.codeplug.names.includes(c.was.board)) {
				const text = t("flash.err.wrong_board", { board: c.was.board, name: S().radio.name });
				await drop();
				c.was = null;
				return cable(notice(text, "bad"));
			}
			v.top.set({ screen: "off" });
			v.show(big(h("b", {}, t("flash.c7.connect.rfoundry_found"))), h("p", {}, t("flash.c7.connect.rfoundry_restart")));
			const d = await device();
			await restartRunning(c.stream);
			let r;
			try {
				r = await d.wait(RESTART_WAIT);
			} catch (e) {
				c.log.add("restart: " + e.message);
				return listen(t("flash.c7.connect.rfoundry_restart_failed"), true);
			}
			await load(d, r);
		} catch (e) {
			failed(e);
		}
	};
	const failed = async (e) => {
		if (away()) return;
		c.was = null;
		await drop();
		cable(err(e));
	};
	// other firmware isn't sent the page's answer: the radio is off first
	const turnOff = () => {
		v.top.set({ screen: "off" });
		v.show(h("ol", { class: "steps c7-big" }, h("li", {}, t("flash.c7.connect.step_off"))), notice(t("flash.c7.connect.why_off"), "info"));
		v.act(button(t("flash.c7.connect.cancel"), () => cable(), { quiet: true }), main(t("flash.c7.connect.is_off"), () => listen(null, false)));
	};
	const listen = async (why, on) => {
		if (away()) return;
		stop = new AbortController();
		const ac = stop, t0 = Date.now(), clock = h("p", { class: "small muted" }), hints = h("div");
		v.top.set({ screen: "off", knob: on ? "cycle" : "on" });
		v.show(why && notice(why, "info"), h("ol", { class: "steps c7-big" }, on && h("li", {}, t("flash.c7.connect.step_off")), h("li", {}, t("flash.c7.connect.step_on"))),
			h("p", {}, t("flash.c7.connect.no_keys_noled")), clock, hints);
		v.act(button(t("flash.c7.connect.cancel"), () => { ac.abort(); cable(); }, { quiet: true }));
		const tick = setInterval(() => {
			if (away() || ac.signal.aborted) return clearInterval(tick);
			const s = Math.round((Date.now() - t0) / 1000);
			clock.textContent = t("flash.c7.connect.listening", { s });
			if (s === 25) hints.replaceChildren(h("div", { class: "notice info" }, h("p", {}, h("b", {}, t("flash.c7.connect.hints_title"))),
				h("ul", {}, ["order", "plug", "battery"].map((k) => h("li", {}, t(`flash.c7.connect.hint_${k}`))))));
		}, 1000);
		try {
			const d = await device();
			await load(d, await d.wait(ROM_WAIT, { signal: ac.signal }));
		} catch (e) {
			if (ac.signal.aborted) return;
			// The chip lost its power again: the cable alone feeds it, or the battery is low. The radio can be met once it is on
			if (["rom-restarted", "rom-late"].includes(e?.code)) {
				c.log.add(e.message);
				return listen(RESTARTED, false);
			}
			failed(e);
		} finally {
			clearInterval(tick);
		}
	};
	const load = async (d, r) => {
		if (away()) return;
		const prog = progressBar();
		v.top.set({ screen: "off" });
		v.show(big(h("b", {}, t("flash.c7.connect.rom_found"))), prog.el);
		await d.load(r, (a, b) => prog.set(a, b, t("flash.c7.connect.loader")));
		await ready(d, t("flash.c7.connect.found_rom"));
	};
	const ready = async (d, how) => {
		if (away()) return;
		c.dev = d;
		v.show(big(h("b", {}, how)), h("p", { class: "muted" }, t("flash.c7.connect.led_rom_noled")));
		await sleep(700);
		if (!away()) done(v);
	};
	if (c.dev) {
		v.show(big(t("flash.c7.connect.still")));
		v.act(main(t("flash.c7.connect.continue"), () => done(v)));
	} else if (c.stream) setTimeout(find, 0);
	else cable();
	return v.el;
}

// ---------------------------------------------------------------------------------------------------------------
// check: what the radio holds, and the backup before the original firmware is replaced

// The whole program memory with a bar; it is saved as the backup
async function readBackup(v) {
	const { c } = v, prog = progressBar(), t0 = Date.now();
	v.show(big("Backing up your radio's firmware."), h("p", {}, "This takes about 4 minutes. Leave the radio on and the cable plugged in."), prog.el);
	await busy(true);
	try {
		const data = await c.dev.readAll((d, n) => {
			const min = d ? Math.max(1, Math.ceil((Date.now() - t0) / d * (n - d) / 60000)) : 4;
			prog.set(d, n, `About ${min} min left.`);
		});
		return data;
	} finally {
		await busy(false);
	}
}

function checkView() {
	const v = card(t("flash.step.check"), { screen: "off" }), { c } = v;
	const run = async () => {
		if (!c.dev) return lost(v);
		v.show(wait("Checking what's on the radio."));
		try {
			const info = await loadInfo(c), d = c.dev, has = await d.survey(info.codec);
			await loadImage(c);
			if (v.gone()) return;
			// MM ComTech: its codec stays and nothing is asked
			if (has === "mm") return ctx.next();
			if (d.cut || has !== "stock") {
				if (c.backup) {
					await d.useBackup(c.backup);
					return ctx.next();
				}
				return needFile();
			}
			v.show(big(h("b", {}, "This radio needs a backup first.")), h("p", {}, "This page saves the radio's original firmware as a file. You need that file to go back later. Nothing is changed on the radio yet."));
			v.act(main("Back Up", backUp));
		} catch (e) {
			failed(e);
		}
	};
	const failed = (e) => {
		if (v.gone()) return;
		v.show(err(e));
		v.act(main(t("flash.c7.connect.try_again"), run));
	};
	const backUp = async () => {
		try {
			const data = await readBackup(v);
			if (v.gone()) return;
			try {
				await c.dev.useBackup(data);
			} catch (e) {
				return needFile(err(e));	// not the original firmware: a damaged install, or another version
			}
			c.backup = data;	// for a try that starts over
			download(BACKUP_NAME, data);
			c.saved = true;
			await storage(h("div", {}, notice("Backup saved and checked.", "ok"),
				h("p", {}, "It's in your downloads as ", h("b", {}, BACKUP_NAME), ". Make sure it's there before you go on, and keep it private."),
				button("Save the File Again", () => download(BACKUP_NAME, data), { quiet: true })));
		} catch (e) {
			failed(e);
		}
	};
	const storage = async (first) => {
		const used = await c.dev.storageUsed();
		if (v.gone()) return;
		v.show(first, used ? notice("MM ComTech's part of the storage isn't empty. That's normal if this radio ran MM ComTech before: those channels and settings will be used again. If it never did, stop here.", "info") : null);
		v.act(main(t("flash.c7.connect.continue"), () => ctx.next()));
	};
	const needFile = (why = null) => {
		v.show(why, big(h("b", {}, "Your backup file is needed.")),
			h("p", {}, "The voice codec isn't complete on this radio. That's normal if a first install was cut off early. Choose the backup this page saved then, ", h("b", {}, BACKUP_NAME), ", to finish it."),
			h("p", {}, "If the radio has another firmware version, update it to V3.2.1 with the maker's own tool first, then start over here."),
			filePicker("Choose your backup file", ".bin", async (f) => {
				try {
					await c.dev.useBackup(f.data);
					c.backup = f.data;
					await storage(notice("This backup is from this radio.", "ok"));
				} catch (e) {
					needFile(err(e));
				}
			}));
	};
	setTimeout(run, 0);
	return v.el;
}

// The radio is no longer in update mode for this page: back to the connect step
function lost(v) {
	v.show(notice(t("flash.c7.connect.lost"), "bad"));
	v.act(main(t("flash.c7.connect.try_again"), reconnect));
}
async function reconnect() {
	await drop();
	S().hd2.was = null;
	S().step = Math.max(0, ctx.stepsFor().indexOf("connect"));
	ctx.render();
}

// ---------------------------------------------------------------------------------------------------------------
// write: the same map of the program memory as the other HR_C7000 radios', from this radio's layout

function sectorMap() {
	const first = 0, last = APP_END / SECTOR;
	const cells = Array.from({ length: last - first }, (_, i) => h("span", { "data-s": i * SECTOR < APP ? "boot" : "" }));
	for (let i = SLOT / SECTOR; i < last; i++) cells[i].classList.add("slot");
	const legend = (s, label) => h("li", {}, h("span", { class: "c7-map" }, h("span", { "data-s": s })), label);
	return {
		el: h("div", {}, h("div", { class: "c7-map", role: "img", "aria-label": t("flash.c7.write.map_label") }, cells),
			h("ul", { class: "c7-legend" }, legend("boot", t("flash.c7.write.map_boot")), legend("same", t("flash.c7.write.map_same")), legend("todo", t("flash.c7.write.map_todo")),
				legend("written", t("flash.c7.write.map_written")), legend("", t("flash.c7.write.map_untouched")), h("li", {}, t("flash.c7.write.map_slot")))),
		set(addr, state) { cells[addr / SECTOR].dataset.s = state; },
	};
}

// kind: "install" or "restore". facts: rows for the card's list; auto: no button, the user's click started it already
function writer(kind, facts, { auto = false, after }) {
	const v = card(t(kind === "install" ? "flash.c7.write.title" : "flash.restore.title"), { screen: "off" }), { c } = v;
	const map = sectorMap(), prog = progressBar({ stay: false }), status = h("div");
	const list = h("dl", { class: "kv-list" }, facts.flatMap(([k, x]) => [h("dt", {}, k), h("dd", {}, x)]));
	const careful = h("div", { class: "notice" }, h("p", {}, h("b", {}, t("flash.c7.write.careful"))), h("p", {}, t("flash.c7.write.careful_text_noled")));
	const write = async (again = false) => {
		if (!c.dev) return lost(v);
		v.act();
		status.replaceChildren();
		await busy(true);
		const started = ctx.flashStarted({ task: kind, source: "", radio: S().radio.id, firmware: kind === "install" ? c.info.version : "original", variant: "", features: (c.info.built_with || []).join(" "), build: null });
		let todo = 0, done = 0;
		try {
			if (again) {
				if (!await c.dev.attach()) throw new Error(t("flash.c7.write.lost"));
				await c.dev.survey((await loadInfo(c)).codec);
			}
			const on = (a, s) => {
				map.set(a, s);
				if (s === "todo") todo++;
				if (s === "written" && ++done === 1) ctx.flashMark(started, "first_byte");
				prog.set(done, todo + 1, t("flash.c7.write.writing", { done, todo }));	// + 1: the check after the last part
			};
			const r = await (kind === "install" ? c.dev.install(c.image, c.info, on) : c.dev.restore(on));
			ctx.flashMark(started, "last_byte");
			prog.set(1, 1, t("flash.c7.write.verified"));
			ctx.flashFinished(started);
			diag.note("hd2 written", r);
			status.replaceChildren(notice(t("flash.c7.write.ok"), "ok"));
			await sleep(1200);
			await busy(false);
			await c.dev.restart();
			c.dev = null;
			c.was = null;
			c.resetAt = Date.now();
			after(v);
		} catch (e) {
			ctx.flashFinished(started, e);
			await busy(false);
			if (v.gone()) return;
			status.replaceChildren(errorNotice(t("flash.c7.write.failed", { error: ctx.errorText(e) })),
				e.partial ? notice("The radio won't start normally until this finishes. That can be fixed: leave the radio on, check the cable and select Try Again.", "info") : "");
			v.act(main(t("flash.c7.write.again"), async () => {
				const s = c.stream;
				if (!s || s.lost || s.fault || !(await c.dev?.attach().catch(() => false))) return reconnect();
				write(true);
			}));
		}
	};
	v.show(list, careful, prog.el, status, map.el);
	if (auto && !c.auto) {
		c.auto = true;
		setTimeout(() => write(), 0);
	} else setTimeout(() => v.act(main(kind === "install" ? t("flash.c7.write.go") : "Put Original Back", () => write())), 0);
	return v.el;
}

function writeView() {
	const c = session();
	if (!c.info || !c.image || !c.dev) {
		const v = card(t("flash.c7.write.title"), { screen: "off" });
		setTimeout(() => lost(v), 0);
		return v.el;
	}
	const keep = c.dev.has === "mm";
	return writer("install", [[t("flash.c7.write.firmware"), `${c.info.version} (${Math.round(c.image.length / 1024)} KB)`],
		[t("flash.c7.write.codec"), keep ? "The one already on the radio" : "From your radio's original firmware"]],
	{ auto: S().task === "update" && keep, after: () => ctx.next() });
}

// ---------------------------------------------------------------------------------------------------------------
// done: the radio restarted by itself; MM ComTech on it says what it runs

function doneView() {
	const v = card(t("flash.done.title"), { screen: "off" }), { c } = v;
	let tries = 0;
	const check = async () => {
		v.top.set({ screen: "off" });
		v.show(h("p", {}, t("flash.c7.done.lead")), wait(t("flash.c7.done.restarting")),
			tries ? null : h("p", { class: "small muted" }, "The first start of a new version can take up to 15 seconds longer."));
		await sleep(Math.max(0, (c.resetAt || 0) + BOOT_MS - Date.now()));
		let p = null;
		for (const until = Date.now() + 20000; !p && Date.now() < until && c.stream && !v.gone();) p = await probe(new Link(c.stream, { timeout: 1000 }));
		tries++;
		if (v.gone()) return;
		if (!p) {
			v.top.set({ screen: "off", knob: "cycle" });
			v.show(notice(t("flash.c7.done.no_answer"), tries > 1 ? "bad" : ""), tries > 1 ? reportLine() : null);
			return v.act(main(t("flash.c7.done.check"), check));
		}
		const good = c.info?.git?.startsWith(p.git.replace(/-dirty$/, "")) !== false;
		v.top.set({ screen: "rfoundry" });
		v.show(h("dl", { class: "kv-list" }, h("dt", {}, t("flash.now.firmware")), h("dd", {}, p.git)),
			good ? notice(t("flash.c7.done.ready"), "ok") : notice(`The radio answers, but it runs ${p.git}, not ${c.info.version}. Install again.`, "bad"),
			c.saved ? h("p", { class: "small muted" }, t("flash.c7.done.backup_kept")) : null);
		v.act(main(t("flash.nav.finish"), () => ctx.reset()));
		await drop();
	};
	setTimeout(check, 0);
	return v.el;
}

// ---------------------------------------------------------------------------------------------------------------
// the other tasks: back up, put the original firmware back, leave update mode

const restarted = async (v) => {
	const { c } = v;
	if (c.dev) await c.dev.restart().catch(() => {});
	await drop();
	c.was = null;
};

function backupView() {
	return connect(async (v) => {
		try {
			const data = await readBackup(v);
			download(BACKUP_NAME, data);
			const what = await checkBackup(data, S().hd2known).catch(() => null);
			await restarted(v);
			v.show(notice("Backup saved and checked.", "ok"), h("p", {}, what ? `It holds ${what}.` : "It doesn't hold the original V3.2.1 firmware, so it can't be used to go back to that.",
				" It's in your downloads as ", h("b", {}, BACKUP_NAME), ". Keep it private."), h("p", {}, t("flash.c7.restart.wait")));
			v.act(main(t("flash.nav.finish"), () => ctx.reset()));
		} catch (e) {
			if (v.gone()) return;
			v.show(err(e));
			v.act(main(t("flash.c7.connect.try_again"), reload));
		}
	});
}
const reload = async () => { await drop(); S().hd2.was = null; ctx.render(); };

function restartView() {
	return connect(async (v) => {
		await restarted(v);
		v.show(notice(t("flash.c7.restart.done"), "ok"), h("p", {}, t("flash.c7.restart.wait")));
		v.act(main(t("flash.nav.finish"), () => ctx.reset()));
	});
}

// A file picked in the Restore task: this radio's backup with its original firmware
export const ownsFile = (data) => data.length === SIZE && checkBackup(data, S().hd2known).then(() => true, () => false);

function restoreView() {
	const c = session();
	if (c.dev?.file) return writer("restore", [[t("flash.c7.write.firmware"), "Your radio's original firmware, from your backup"]], { after: (v) => {
		drop();
		v.show(notice("Your radio's original firmware is back and checked. The radio is restarting.", "ok"), h("p", {}, t("flash.c7.restart.wait")));
		v.act(main(t("flash.nav.finish"), () => ctx.reset()));
	} });
	return connect(async (v) => {
		v.show(wait("Checking that this backup is from this radio."));
		try {
			await c.dev.survey((await loadInfo(c)).codec);
			await c.dev.useBackup(S().hd2file);
			ctx.render();
		} catch (e) {
			if (v.gone()) return;
			v.show(err(e));
			v.act(main(t("flash.c7.connect.try_again"), reload));
		}
	});
}

register({
	id: "hd2-rom",
	available: () => true,
	steps: (task) => (task === "install" ? ["radio", "features", "connect", "check", "write", "done"] : task === "update" ? ["update", "features", "connect", "check", "write", "done"] : null),
	stepLabel: (step) => (step === "done" ? "c7_done" : step === "features" ? "build" : step),
	noBack: (step) => step === "write" && S().hd2?.dev?.has === "mm",
	views: { update: updateView, features: featuresView, connect: () => connect(() => ctx.next()), check: checkView, write: writeView, done: doneView, backup: backupView, restore: restoreView, restart: restartView },
	recovery: { first: "fix", stock: "restore", reach: null, stockText: "flash.help.fix.stock_c7" },
	release: async () => { await drop(); S().hd2 = null; },
});
