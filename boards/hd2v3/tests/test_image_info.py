# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 MM ComTech
"""Synthetic fixtures only."""
import struct
import tempfile
import unittest
import zipfile
from pathlib import Path

import image_info as info


class ImageTests(unittest.TestCase):
    def test_rank(self):
        base = 0x03012000
        data = struct.pack("<III", base + 13, base + 13, base + 26)
        data += b"\0abcdefghijkl\0mnopqrstuvwx\0"
        scores = info.candidates(data)
        self.assertEqual(scores[0], (2, base))
        self.assertEqual(scores[1][0], 0)

    def test_inputs(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "test.bin"
            p.write_bytes(bytes(info.SIZE))
            self.assertEqual(info.report(info.read_app(p)), 1)
            p.write_bytes(bytes(info.LIMIT + 1))
            with self.assertRaises(ValueError):
                info.read_app(p)
            z = p.with_suffix(".zip")
            with zipfile.ZipFile(z, "w") as f:
                f.writestr("a.pdf", b"ignore")
                f.writestr("dir/image.BIN", b"example")
            self.assertEqual(info.read_app(z), b"example")
            with zipfile.ZipFile(z, "a") as f:
                f.writestr("another.bin", b"other")
            with self.assertRaises(ValueError):
                info.read_app(z)


if __name__ == "__main__":
    unittest.main()
