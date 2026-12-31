// SPDX-License-Identifier: MIT
// Copyright (c) 2026 MM ComTech
// The status strip's list of released firmware (station.js)
import { test } from "node:test";
import assert from "node:assert/strict";
import { releaseRows } from "../static/js/station.js";

test("released firmware: the board registry's radios, then the others with an image", () => {
	const data = { radios: [{ id: "a", name: "Radio A" }], releases: [], bundled: [{ board: "a", version: "1" }],
		others: [{ id: "b", name: "Radio B", version: "2" }, { id: "c", name: "Radio C" }] };
	assert.deepEqual(releaseRows(data), [["Radio A", "1"], ["Radio B", "2"]]);
	assert.deepEqual(releaseRows(data, data.others[0]), [["Radio B", "2"]]);
	assert.deepEqual(releaseRows({ ...data, others: undefined }), [["Radio A", "1"]]);
});
