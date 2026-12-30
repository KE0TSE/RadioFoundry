// SPDX-License-Identifier: MIT
// Copyright (c) 2026 MM ComTech
// The HD2 V3 page (index.html): the buttons, the cable and the report around install.js

import { SerialStream } from "../js/flasher/link.js";
import { backup, flash } from "./install.js";

const $ = (i) => document.getElementById(i);
const BUTTONS = ["backup", "install", "back", "report", "file"];
const get = async (url, how) => {
	const r = await fetch(url, { cache: "no-cache" });
	if (!r.ok) throw new Error(`Couldn't load ${url.split("/").pop()} (${r.status}). Reload the page.`);
	return r[how]();
};
const show = (text, cls = "") => { $("box").textContent = text; $("box").className = cls; };
const save = (data, name, type) => {
	const a = document.createElement("a");
	a.href = URL.createObjectURL(new Blob([data], { type }));
	a.download = name;
	a.click();
};
let info = null, busy = false, lines = [], reply = null, result = "";

const ask = async (text) => {
	show(text, "bad");
	$("choice").hidden = false;
	const v = await new Promise((r) => { reply = r; });
	$("choice").hidden = true;
	return v;
};
const hold = (v) => {
	busy = v;
	for (const i of BUTTONS) $(i).disabled = v;
	$("install").disabled = v || !info;
	$("report").disabled = v || !lines.length;
};

async function run(what) {
	const pick = $("file").files[0];
	if (what !== "backup" && !pick) return show("First choose your backup file.", "bad");
	lines = [];
	hold(true);
	$("bar").value = 0;
	const log = (m) => lines.push(m), progress = (f) => { $("bar").value = f; };
	let port, s;
	try {
		if (!("serial" in navigator)) throw new Error("This browser can't use the cable. Open the page in Chrome or Edge on a computer.");
		port = await navigator.serial.requestPort();	// first: it needs the click
		const stub = await get("../../data/c7000-stub.json", "json");
		const image = what === "backup" ? null : new Uint8Array(await get("../firmware/" + info.file, "arrayBuffer"));
		const file = what === "backup" ? null : new Uint8Array(await pick.arrayBuffer());
		await port.open({ baudRate: 115200, bufferSize: 65536 });
		s = new SerialStream(port);
		s.baud = 115200;
		s.pumping = s.pump();
		if (what === "backup") {
			const o = await backup(s, stub, { log, status: show, progress });
			result = "Backup: complete, " + (o.what || "firmware not known");
			save(o.data, "HD2-program-memory-PRIVATE.bin", "application/octet-stream");
			show("Backup complete, checked and saved to your downloads.\n" + (o.what ? "It holds " + o.what + ". You can install MM ComTech with it."
				: "It doesn't hold the original V3.2.1 firmware, so MM ComTech can't be installed with it.") + "\nKeep the file safe and private. Turn the radio off and on.", o.what ? "ok" : "bad");
		} else {
			const o = await flash(s, stub, { file, image, info, back: what === "back", log, status: show, progress, ask });
			result = `${what}: ${o.ok ? "PASSED" : "NOT PASSED"}\r\nThe radio held: ${o.had}\r\nBlocks written: ${o.written}, again: ${o.again}, wrong after: ${o.wrong.length}\r\nTime: ${o.seconds} s, repeats: ${o.retried}`;
			if (!o.ok) show(`Written, but ${o.wrong.length} blocks don't match.\nLeave the radio on and run it again.`, "bad");
			else show((what === "back" ? "Your original firmware is back and checked." : `MM ComTech ${info.version} is installed and checked.`) + "\nUnplug the cable, then turn the radio off and on.", "ok");
		}
	} catch (e) {
		const text = e?.name === "NotFoundError" ? "No port was picked." : e?.message || String(e);
		log("stopped: " + text);
		result = what + ": not complete";
		show(e?.partial ? "The write was cut off, so the radio won't start normally yet. That can be fixed.\n" + text + "\nCheck the cable, turn the radio off, then click Install or Put original back again."
			: "Stopped.\n" + text + "\nTurn the radio off before you try again.", "bad");
	}
	try {
		if (s) s.closed = true;
		await s?.reader?.cancel().catch(() => {});
		await s?.pumping;
		await port?.close();
	} catch (e) {
		log("close: " + e.message);
	}
	hold(false);
}

$("backup").onclick = () => run("backup");
$("install").onclick = () => run("install");
$("back").onclick = () => run("back");
$("yes").onclick = () => reply(true);
$("no").onclick = () => reply(false);
$("report").onclick = () => save([`HD2 V3, MM ComTech ${info?.version || "?"}`, result, "Log:", ...lines].join("\r\n"), "HD2-install-report.txt", "text/plain");
addEventListener("beforeunload", (e) => { if (busy) e.preventDefault(); });
try {
	info = await get("../firmware/hd2v3.json", "json");
	$("version").textContent = info.version;
	show("Ready.");
} catch {
	$("version").textContent = "not on this site right now";
	show("The HD2 firmware isn't on this site right now. A backup still works.", "bad");
}
hold(false);
$("back").disabled = !info;
