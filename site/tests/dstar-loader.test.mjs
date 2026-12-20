// SPDX-License-Identifier: MIT
import test from "node:test";
import assert from "node:assert/strict";
import { Stub, STUB_MAGIC, DL_STUB } from "../static/js/flasher/stub.js";

for (const board of ["dm32", "dm36"]) {
	test(board + " uses ROM without probing the channel or touching live codec RAM", async () => {
		const requests = [];
		const link = { async request(...args) { requests.push(args); } };
		assert.equal(await Stub.rfoundryOffer(link, { board }), null);
		assert.deepEqual(requests, []);
	});
}

test("other C7000 radios still negotiate loader RAM", async () => {
	const link = { async request(cmd, arg) {
		assert.equal(cmd, DL_STUB);
		assert.deepEqual([...arg], [0]);
		const reply = new Uint8Array(19);
		new DataView(reply.buffer).setUint32(0, STUB_MAGIC, true);
		reply[12] = 59;
		return reply;
	} };
	const offer = await Stub.rfoundryOffer(link, { board: "dm1801pro" });
	assert.equal(offer.chunk, 59);
});
