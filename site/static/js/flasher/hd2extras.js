// SPDX-License-Identifier: MIT
// Copyright (c) 2026 MM ComTech
// The HD2 V3's extra features (hd2ui.js featuresView), without the page: the remembered picks, and the image the build
// service (tools/fork_build/worker) makes with them. Runs in browsers and in Node (site/tests/hd2extras.test.mjs).

import { sleep } from "./bytes.js";
import { tooBig } from "./buildfit.js";

const BUILD_POLL = 5000;
// The picks kept in the browser that this version still offers
export const picksFrom = (options, text) => {
	const names = options.map((o) => o.name);
	try {
		return JSON.parse(text || "[]").filter((n) => names.includes(n));
	} catch { return []; }
};

// The image with these extras: { info, image }. say(text): how far it is; gone(): the user left
export async function customImage(ref, picks, say, gone, call, pause = sleep) {
	let b = await (await call("builds", { method: "POST", headers: { "Content-Type": "application/json" },
		body: JSON.stringify({ board: "hd2v3", ref, features: [], options: Object.fromEntries(picks.map((n) => [n, "on"])) }) })).json();
	while (b.status === "queued" || b.status === "running") {
		say(b.status);
		await pause(BUILD_POLL);
		if (gone()) return null;
		b = await (await call(`builds/${b.id}`)).json();
	}
	if (b.status !== "done") {
		throw new Error(tooBig(b.error || "") ? "These extras don't all fit in the radio together. Clear one or two and try again." : `The build failed: ${b.error || "no reason given"}`);
	}
	const info = await (await call(b.manifest)).json(), image = new Uint8Array(await (await call(b.image)).arrayBuffer());
	if (info.git !== ref || image.length !== info.size || picks.some((n) => !info.built_with?.includes(n))) throw new Error("The build service sent another build. Try again.");
	return { info, image };
}
