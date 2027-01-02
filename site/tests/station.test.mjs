// SPDX-License-Identifier: MIT
// Copyright (c) 2026 MM ComTech
// The status strip's list of released firmware (station.js)
import { test } from "node:test";
import assert from "node:assert/strict";
import { releaseDate, releaseRows } from "../static/js/station.js";

test("released firmware: the board registry's radios, then the others with an image", () => {
	const data = { radios: [{ id: "a", name: "Radio A" }], releases: [], bundled: [{ board: "a", version: "1" }, { board: "a-newer", version: "1" }],
		others: [{ id: "b", name: "Radio B", version: "2" }, { id: "c", name: "Radio C" }] };
	const row = (name, version, date = "") => ({ name, version, date });
	assert.deepEqual(releaseRows(data), [row("Radio A", "1"), row("Radio B", "2")]);
	assert.deepEqual(releaseRows(data, data.others[0]), [row("Radio B", "2")]);
	assert.deepEqual(releaseRows({ ...data, others: undefined }), [row("Radio A", "1")]);
});

test("released firmware: the release date", () => {
	const noon = Date.UTC(2026, 11, 31, 18) / 1000, day = (y, m, d) => new Date(y, m, d).toLocaleDateString(undefined, { year: "numeric", month: "short", day: "numeric" });
	assert.equal(releaseDate({ version: "radioworks-a284340", git_time: noon }), new Date(noon * 1000).toLocaleDateString(undefined, { year: "numeric", month: "short", day: "numeric" }));
	assert.equal(releaseDate({ version: "ke0tse-20261231-f064f434" }), day(2026, 11, 31));
	assert.equal(releaseDate({ version: "radioworks-a284340" }), "");
	// two power builds of one release are one line with one date
	const two = { radios: [{ id: "a", name: "A" }], releases: [], bundled: [5, 10].map(() => ({ board: "a", version: "v", git_time: noon })) };
	const rows = releaseRows(two);
	assert.ok(rows.length === 1 && rows[0].version === "v" && !rows[0].date.includes("/ ") && rows[0].date);
});
