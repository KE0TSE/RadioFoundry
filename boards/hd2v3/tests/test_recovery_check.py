# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 MM ComTech
"""Exercise the offline HD2 checks with generated data only."""
import base64
import hashlib
import json
import struct
import unittest

import recovery_check as check


def wrap(blocks):
    snapshot = dict(format="MM-HD2-v4", mode="config", blocks=blocks)
    packed = json.dumps(snapshot, separators=(",", ":")).encode()
    return dict(snapshot=snapshot, sha256=hashlib.sha256(packed).hexdigest())


def fixture(width):
    raw = {k: bytearray(n) for k, n in check.LENGTHS.items()}
    raw[4][:5] = bytes([1, 1, 3, 2, 1])
    struct.pack_into("<3H", raw[8], 0, 2, 0, 7)
    zones = raw[7]
    zones[0] = 2
    for offset in (130, 130 + 16 + 2 * width):
        struct.pack_into("<4H", zones, offset + 14, 2, 0, 7, 65535)
    blocks = []
    for t, data in raw.items():
        pages = [base64.b64encode(data[i:i+1024]).decode()
                 for i in range(0, len(data), 1024)]
        blocks.append(dict(type=t, reported=len(pages), pages=pages))
    return wrap(blocks)


class RecoveryTests(unittest.TestCase):
    def test_formats(self):
        for width in (16, 32):
            blocks = check.decode(fixture(width))
            self.assertEqual(check.zone_layout(blocks), width)
            blocks[7][0] = 1
            self.assertIsNone(check.zone_layout(blocks))

    def test_inventory(self):
        for width in (16, 32):
            blocks = check.decode(fixture(width))
            self.assertEqual(check.inventory(blocks), dict(
                channels=2, zones=2, width=width, memberships=4,
                distinct=2, wide_zones=0, beyond_16=0))
            blocks[7][0] = 1
            self.assertEqual(check.inventory(blocks), dict(channels=2, zones=1, width=None))

    def test_extended_memberships(self):
        blocks = check.decode(fixture(32))
        struct.pack_into("<33H", blocks[8], 0, 32, *range(32))
        for size in (16, 17, 32):
            struct.pack_into("<33H", blocks[7], 144, size,
                             *range(size), *([65535] * (32 - size)))
            stats = check.inventory(blocks)
            self.assertEqual(stats["wide_zones"], int(size > 16))
            self.assertEqual(stats["beyond_16"], size - 16)
            self.assertEqual(stats["memberships"], size + 2)
            self.assertEqual(stats["distinct"], size)

    def test_invalid_membership(self):
        blocks = check.decode(fixture(32))
        blocks[7][146] = 5
        with self.assertRaises(ValueError):
            check.zone_layout(blocks)

    def test_checksum_and_geometry(self):
        doc = fixture(32)
        blocks = doc["snapshot"]["blocks"]
        blocks[-1]["pages"].pop()
        with self.assertRaisesRegex(ValueError, "checksum"):
            check.decode(doc)
        with self.assertRaisesRegex(ValueError, "count"):
            check.decode(wrap(blocks))
        with self.assertRaisesRegex(ValueError, "sequence"):
            check.decode(wrap(blocks[:-1]))

    def test_unknown_image(self):
        with self.assertRaises(ValueError):
            check.reference_end(bytes(check.image_info.SIZE))
        self.assertEqual(check.BASE + check.image_info.SIZE, 0x030EB18C)


if __name__ == "__main__":
    unittest.main()
