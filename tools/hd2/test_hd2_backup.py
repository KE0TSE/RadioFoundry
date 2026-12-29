# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Stock codeplug reader tests. No COM port required."""
from contextlib import redirect_stdout
from io import StringIO
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch
import hd2_backup as b


class Model:
    def __init__(self, corrupt=False):
        self.sent = 0
        self.corrupt = corrupt

    def reset_input_buffer(self):
        pass

    def write(self,cmd):
        assert cmd[0] == 104 and cmd[1] in (15,49) and cmd[2:4]==b'\0\1'
        assert len(cmd)==11 and cmd[-1]==16
        self.sent += 1
        self.echo = cmd[:2]+b'\2'+cmd[3:10]
        return len(cmd)

    def read(self,n):
        data = self.echo[8:10]*((n-11)//2)
        if self.corrupt and self.sent == 1022:
            data = b'X'+data[1:]
        return self.echo+data+b'\x10'


class ReadTests(unittest.TestCase):
    def test_packets(self):
        self.assertEqual(len(list(b.plan())),1021)
        self.assertEqual(sum(s for _,s,_ in b.plan()),0xe5000)
        for _,size,addr in b.plan():
            cmd = b.request(size,addr,0)
            value = 21+((addr-136)//256) if size==1024 else 16+(addr//256)+((addr%256+127)//128)
            self.assertEqual(cmd[5],255-value)

    @patch('hd2_backup.hd2.stock_version',return_value=b.MODEL)
    def test_file(self,version):
        with TemporaryDirectory() as d,redirect_stdout(StringIO()):
            dest = b.backup(Model(),Path(d))
            meta = json.loads((dest/'manifest.json').read_text())
            self.assertEqual(meta['bytes'],0xe5000)
            self.assertEqual(len(meta['regions']),9)
            self.assertEqual((dest/'codeplug-1.bin').read_bytes(),(dest/'codeplug-2.bin').read_bytes())
        with TemporaryDirectory() as d,redirect_stdout(StringIO()):
            with self.assertRaisesRegex(IOError,'differ'):
                b.backup(Model(True),Path(d))
            self.assertFalse(list(Path(d).rglob('*.bin')))
