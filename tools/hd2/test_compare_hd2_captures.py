# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import compare_hd2_captures as c


class CompareTests(unittest.TestCase):
    def test_mixed_transitions_and_coalescing(self):
        before = bytes([0x80]) * (4*c.UNIT)
        after = bytearray(before)
        after[1], after[c.UNIT], after[-1] = 1, 255, 0
        result = c.changes(before,after,0,len(before))
        self.assertEqual(result["changed_bytes"],3)
        self.assertEqual(result["changed_ranges"],[["0x0","0x2000"],["0x3000","0x4000"]])
        self.assertEqual(result["zero_to_one_ranges"],[["0x0","0x2000"]])
        self.assertEqual(result["one_to_zero_ranges"],[["0x0","0x1000"],["0x3000","0x4000"]])

    def test_bounds(self):
        with self.assertRaises(ValueError):
            c.changes(bytes(4096),bytes(4095),0,4096)
        with self.assertRaises(ValueError):
            c.changes(bytes(4096),bytes(4096),1,4096)

    def test_verified_captures(self):
        def digest(buf):
            return hashlib.sha256(buf).hexdigest()
        def save(path,buf):
            path.mkdir()
            (path/"program.bin").write_bytes(buf)
            step = len(buf)//4
            hashes = [digest(buf[i:i+step]) for i in range(0,len(buf),step)]
            meta = dict(size=len(buf),chip="c84015",sha256=digest(buf),quarter_hashes=hashes,
                        distinct_block_crcs=4)
            (path/"program.json").write_text(json.dumps(meta))

        with tempfile.TemporaryDirectory() as temp:
            a,b = Path(temp)/"a", Path(temp)/"b"
            old = b"".join(bytes([v])*(512*1024) for v in range(4))
            new = bytearray(old)
            for off in (0xbfff,0xc000,0xcfff,0xd000,0xa2fff,0xa3000):
                new[off] ^= 1
            save(a,old)
            save(b,new)
            with self.assertRaisesRegex(ValueError,"stock"):
                c.compare(a,b,True)
            with patch.dict(c.STOCK,program=digest(old)):
                report = c.compare(a,b,True)
                self.assertFalse(report["data_compared"])
                zones = report["arrays"]["program"]["regions"]
                self.assertEqual([r["changed_bytes"] for r in zones.values()],[1,2,2,1])
                with self.assertRaises(FileNotFoundError):
                    c.compare(a,b)
                with self.assertRaisesRegex(ValueError,"separate"):
                    c.compare(a,a,True)
                (b/"program.bin").write_bytes(old)
                with self.assertRaisesRegex(ValueError,"checks failed"):
                    c.compare(a,b,True)
