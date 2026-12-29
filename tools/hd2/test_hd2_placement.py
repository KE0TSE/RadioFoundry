# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Synthetic placement fixtures. No hardware or private backups are needed."""
import struct
import unittest

from verify_hd2_placement import VERSION, check_trace, compare, record, startup, layout


class PlacementTests(unittest.TestCase):
    def setUp(self):
        raw = bytearray(b"\xff" * (2 << 20))
        raw[:8] = bytes.fromhex("7468640c00100003")
        struct.pack_into("<II", raw, 0xc000, 0x96000, len(VERSION)+1)
        raw[0xc008:0xc009+len(VERSION)] = VERSION+b"\0"
        raw[0xd000:0xa3000] = bytes(0x96000)
        self.raw = raw
        self.stock = record(bytes(raw))
        self.report = dict(entry="0x300d000", end_exclusive="0x304b370",
                           load_ranges=[["0x300d000","0x304ada0"],["0x304ada0","0x304b370"]],
                           hypothetical_erases={})
        self.symbol = "    0x0300d000   Reset_Handler\n"

    def test_zero_sector_counts_as_occupied(self):
        self.assertEqual(self.stock["inferred_start"], "0xd000")
        self.assertEqual(self.stock["end_exclusive"], "0xa3000")
        result = compare(self.stock, self.report, self.symbol)
        self.assertEqual(result["linked_bytes"], 254832)
        self.assertEqual(result["hypothetical_4k_sector_count"], 63)

    def test_wrong_header_size_version_terminator_and_padding(self):
        for offset in (4, 0xc001, 0xc004, 0xc008, 0xc008+len(VERSION), 0xcfff, 0xa3000):
            with self.subTest(offset=offset):
                damaged = self.raw.copy()
                damaged[offset] ^= 1
                with self.assertRaises(ValueError):
                    record(bytes(damaged))

    def test_ambiguous_version(self):
        self.raw[0x9000:0xa000] = self.raw[0xc000:0xd000]
        with self.assertRaisesRegex(ValueError,"ambiguous"):
            record(bytes(self.raw))

    def test_truncated_span_or_hole(self):
        for offset in (0x22000, 0xa2000):
            damaged = self.raw.copy()
            damaged[offset:offset+4096] = b"\xff"*4096
            with self.assertRaises(ValueError):
                record(bytes(damaged))

    def test_rom_word_is_not_application_entry(self):
        trace = ("RX queue=1 bytes=00 gap=1\nRX queue=4 bytes=02 24 00 03 gap=1\n"
                 "RX queue=4 bytes=00 10 00 03 gap=1\nRX=9 TX=0 polls=10")
        self.assertEqual(check_trace(self.stock,trace), "00 10 00 03")
        with self.assertRaises(ValueError):
            check_trace(self.stock,trace.replace("00 10","00 d0"))

    def test_wrong_entry_and_reset_symbol(self):
        with self.assertRaisesRegex(ValueError,"Entry"):
            compare(self.stock,dict(self.report,entry="0x3001000"),self.symbol)
        for symbol in ("", self.symbol*2, self.symbol.replace("d000","1000")):
            with self.assertRaisesRegex(ValueError,"Reset_Handler"):
                compare(self.stock,self.report,symbol)

    def test_overlaps_gaps_and_overflow(self):
        for lo, hi in (("0x304ad9f","0x304b370"),("0x304ada1","0x304b370"),
                       ("0x304ada0","0x30a3001"),("0x304ada0","0x304ada0")):
            self.report["load_ranges"][1] = [lo,hi]
            self.report["end_exclusive"] = hi
            with self.assertRaisesRegex(ValueError,"load range"):
                compare(self.stock,self.report,self.symbol)

    def test_startup_copy_targets_and_stack(self):
        header = layout.ELF.pack(b"\x7fELF\x01\x01\x01",2,252,1,layout.ENTRY,52,0,0,52,32,2,0,0,0)
        elf = (header + layout.PH.pack(1,116,0x10200,0x0300e000,16,16,7,4)
               + layout.PH.pack(1,132,0x10220,0x0300e010,16,16,6,4) + bytes(32))
        names = ("ramfunc","ram_lo_bss","data","bss","modem_bss","rtos_heap")
        symbols = {"ramfunc_load":0x0300e000, "data_load":0x0300e010,
                   "startup_stack_bottom":0x10250, "stack_top":0x10258}
        for i, name in enumerate(names):
            symbols[name+"_start"] = 0x10200+16*i
            symbols[name+"_end"] = 0x10210+16*i
        def render(table):
            return "\n".join(f"{v:#x} __{k} = ." for k,v in table.items())
        self.assertEqual(startup(elf,render(symbols))["data"], ["0x10220","0x10230"])
        for change in (dict(data_load=0x0300e000),dict(bss_start=0x1022c),
                       dict(stack_top=0x10268),dict(modem_bss_end=0x1024f)):
            with self.assertRaises(ValueError):
                startup(elf,render({**symbols,**change}))
