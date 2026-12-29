# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Generated ELF fixtures. No device or stock data required."""
import unittest
import check_layout as layout


def fixture(entry=layout.ENTRY, second=None, flags=5):
    segments = [(layout.ENTRY,layout.ENTRY,flags)]
    if second is not None:
        segments.append((0x10200,second,6))
    start = layout.ELF.size
    stride = layout.PH.size
    buf = layout.ELF.pack(b"\x7fELF\1\1\1",2,252,1,entry,start,0,0,start,stride,len(segments),0,0,0)
    for i,(v,p,f) in enumerate(segments):
        buf += layout.PH.pack(1,start+stride*len(segments)+i*4,v,p,4,4,f,4)
    return buf + b"test"*len(segments)


class LayoutTest(unittest.TestCase):
    def test_normal(self):
        report = layout.inspect(fixture(second=layout.ENTRY+4))
        self.assertEqual(report["bytes_before_entry"],53248)
        self.assertEqual(report["end_exclusive"],"0x300d008")

    def test_wrong_entry(self):
        for entry in (0x03001000,0x0300C000,0x03201000):
            with self.assertRaises(ValueError):
                layout.inspect(fixture(entry))

    def test_erase_rounding(self):
        sizes = layout.inspect(fixture())["hypothetical_erases"]
        self.assertFalse(sizes["4096"]["reaches_below_entry"])
        self.assertEqual(sizes["4096"]["end_exclusive"],"0x300e000")
        self.assertTrue(sizes["32768"]["reaches_below_entry"])
        self.assertTrue(sizes["65536"]["reaches_below_entry"])
        self.assertEqual(sizes["65536"]["start"],"0x3000000")

    def test_copy_to_ram_still_needs_safe_storage(self):
        for addr in (0x03000000,0x03004360,0x0300C008,layout.ENTRY,layout.LIMIT-1,0x03201000):
            with self.assertRaises(ValueError):
                layout.inspect(fixture(second=addr))

    def test_malformed(self):
        for buf in (fixture()[:-1],fixture(flags=4),b"short",b"\0"*256):
            with self.assertRaises(ValueError):
                layout.inspect(buf)
