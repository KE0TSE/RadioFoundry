// SPDX-License-Identifier: MIT
// The editor's "Use this computer's time zone" (site/static/js/codeplug/clock.js): the hours from UTC in standard time
// and the daylight saving rule the DM-32UV and DM-36 clock takes. Each zone in a node of its own (TZ is read at start).
// Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { fileURLToPath } from "node:url";
import { DST_US, DST_EU, DST_MASK } from "../static/js/codeplug/clock.js";

const CLOCK = fileURLToPath(new URL("../static/js/codeplug/clock.js", import.meta.url));

function zone(tz) {
	const js = `import(${JSON.stringify(CLOCK)}).then((m) => console.log(JSON.stringify(m.computerZone(2026, process.env.TZ))))`;
	return JSON.parse(execFileSync(process.execPath, ["-e", js], { env: { ...process.env, TZ: tz } }).toString());
}

test("a computer's zone: standard time's hours and the rule", () => {
	assert.deepEqual(zone("America/New_York"), { offset: -5, dst: DST_US });
	assert.deepEqual(zone("America/Denver"), { offset: -7, dst: DST_US });
	assert.deepEqual(zone("America/Phoenix"), { offset: -7, dst: 0 });
	assert.deepEqual(zone("Europe/Berlin"), { offset: 1, dst: DST_EU });
	assert.deepEqual(zone("UTC"), { offset: 0, dst: 0 });
	assert.equal(DST_MASK, DST_US | DST_EU);
});
