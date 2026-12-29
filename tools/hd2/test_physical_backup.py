# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch
import physical_backup as b
from test_knob_ram import Model


class Device:
    def __init__(self, error=''):
        self.error=error
        self.response=b''

    def write(self,q):
        assert q[:2]==b'H2' and q[8:]==b.u32(b.crc32(q[:8]))
        i=int.from_bytes(q[4:8],'little')
        data=bytes([i])*b.BLOCK
        if self.error=='second' and i==1 and q[2]==ord('V'):
            data=b'Z'*b.BLOCK
        payload=b''
        if q[2]==ord('D'):
            payload=bytes([0,i])+bytes([255,1,0])*62+bytes([193,1,0])
        hdr=b'R2'+q[2:8]+b.u32(b.crc32(data))+b.u32(len(payload))
        self.response=hdr+payload+b.u32(b.crc32(hdr+payload))
        if self.error=='transport':
            self.response=self.response[:-1]+bytes([self.response[-1]^1])
        return len(q)

    def read(self,n):
        ret,self.response=self.response[:n],self.response[n:]
        return ret


class TestBackup(unittest.TestCase):
    def test_reader(self):
        for fault in ('','second'):
            with TemporaryDirectory() as d, redirect_stdout(StringIO()):
                target=Path(d)
                def go():
                    b.read_image(b.Wire(Device(fault)),target,'data',b.DATA_ID,8*b.BLOCK,b'DV')
                if fault:
                    self.assertRaisesRegex(RuntimeError,'disagrees',go)
                    self.assertFalse((target/'data.bin').exists())
                else:
                    go()
                    self.assertEqual((target/'data.bin').read_bytes(),
                                     b''.join(bytes([n])*b.BLOCK for n in range(8)))

    def test_corrupt(self):
        self.assertRaises(ValueError,b.Wire(Device('transport')).packet,b'D',0)
        self.assertRaises(ValueError,b.decode,bytes([255,0,0]))

    @patch('knob_ram.capture',return_value=True)
    def test_loader(self,capture):
        for fail in (0,3):
            dev=Model({},stub_len=3328)
            dev.out.clear()
            dev.frames,dev.bad_at,dev.bad=[],fail,b.rf.ROM_HELLO
            dev.rom_taken=True
            loader=b.Loader(dev,Path('no.stop'))
            with redirect_stdout(StringIO()):
                if fail:
                    self.assertRaises(b.rf.DumpError,loader.boot)
                    self.assertEqual(len(dev.frames),3)
                else:
                    loader.boot()
                    self.assertTrue(loader.start_ack)
                    self.assertEqual(loader.count,13)
                self.assertFalse(dev.writes or dev.pokes or dev.configs or dev.errors)
