// SPDX-License-Identifier: MIT
import test from "node:test";
import assert from "node:assert/strict";
import { Stub, STUB_MAGIC, DL_STUB } from "../static/js/flasher/stub.js";
import { CMD, LinkError } from "../static/js/flasher/link.js";

for (const board of ["dm32", "dm36", "dm1801pro"]) {
	for (const mode of ["dstar", "fm", "dmr", "unknown"]) {
		test(board + " loader selection on " + mode, async () => {
			const calls = [];
			const link = { async request(cmd, arg) {
				calls.push(cmd);
				if (cmd === CMD.GET_VIEW) {
					assert.deepEqual([...arg], [1]);
					return new TextEncoder().encode("12345section=channel\nch.mode=" + mode + "\n");
				}
				const reply = new Uint8Array(19);
				new DataView(reply.buffer).setUint32(0, STUB_MAGIC, true);
				reply[12] = 59;
				return reply;
			} };
			const offer = await Stub.rfoundryOffer(link, { board });
			const legacy = board === "dm1801pro";
			const rom = !legacy && ["dstar", "unknown"].includes(mode);
			assert.equal(offer === null, rom);
			assert.deepEqual(calls, legacy ? [DL_STUB] : rom ? [CMD.GET_VIEW] : [CMD.GET_VIEW, DL_STUB]);
		});
	}
}
test("a cable error does not authorize a reboot", async () => {
	const link = { request() { throw new LinkError("timeout"); } };
	await assert.rejects(Stub.rfoundryOffer(link, { board: "dm32" }), /timeout/);
});
