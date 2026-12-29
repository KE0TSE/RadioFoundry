# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
import unittest
from unittest.mock import patch

from run import DumpError, ROM_BAUD, STOCK_BAUD, reboot_stock, stock_version


class StockPort:
    def __init__(self, version=b"HD-GPS-HD2PA-C7000-V2.1.3-GPS.bin\0\0"):
        self.version = version
        self.input = bytearray(b"startup log\r\n")
        self.events = []
        self.baudrate = 115200
        self.timeout = 0.1
        self.time = 0.0

    @property
    def in_waiting(self):
        return len(self.input)

    def read(self, count):
        self.time += 0.1
        count = min(count, 7)  # Split the firmware identity across reads.
        data = self.input[:count]
        del self.input[:count]
        return data

    def write(self, data):
        self.events.append((data, self.baudrate))
        if data == b"GetVer":
            self.input.extend(self.version)
        elif data == b"END":
            self.input.extend(b"\x02\x24\x00\x03")

    def flush(self):
        self.events.append(("drain", self.baudrate))


class StockSessionTest(unittest.TestCase):
    def test_attach_reads_only_the_stock_version(self):
        port = StockPort()
        with patch("run.time.monotonic", lambda: port.time):
            self.assertEqual(stock_version(port), "HD-GPS-HD2PA-C7000-V2.1.3-GPS.bin")
        self.assertEqual(port.events, [(b"GetVer", STOCK_BAUD), ("drain", STOCK_BAUD)])

    def test_reboot_drains_at_stock_rate_and_keeps_the_first_rom_bytes(self):
        port = StockPort()
        with patch("run.time.monotonic", lambda: port.time):
            stock_version(port)
        reboot_stock(port, listen_for_rom=True)
        self.assertEqual(port.events[-2:], [(b"END", STOCK_BAUD), ("drain", STOCK_BAUD)])
        self.assertEqual(port.baudrate, ROM_BAUD)
        self.assertEqual(port.read(4), b"\x02\x24\x00\x03")

    def test_restart_only_keeps_the_stock_rate(self):
        port = StockPort()
        port.baudrate = STOCK_BAUD
        reboot_stock(port, listen_for_rom=False)
        self.assertEqual(port.events, [(b"END", STOCK_BAUD), ("drain", STOCK_BAUD)])
        self.assertEqual(port.baudrate, STOCK_BAUD)

    def test_unrecognized_firmware_aborts_before_reboot(self):
        port = StockPort(b"unrecognized firmware")
        with patch("run.time.monotonic", lambda: port.time), self.assertRaises(DumpError):
            stock_version(port)
            reboot_stock(port, listen_for_rom=True)
        self.assertEqual(port.events, [(b"GetVer", STOCK_BAUD), ("drain", STOCK_BAUD)])
