# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
from unittest.mock import patch
import unittest
import hd2_trial_tool as h
from knob_trace import Startup
from test_knob_ram import Model


class Trial(unittest.TestCase):
    def setUp(self):
        self.stock = bytes(i%251 for i in range(2 << 20))
        self.trial = b'T'*h.S
        stub = h.rf.stub_univ_image()
        dev = self.dev = Model({h.MEM:self.stock},stub_len=(len(stub)+255)//256*256)
        dev.frames, dev.bad_at, dev.bad = [],None,b''
        dev.out.clear()
        dev.rom_taken = True
        run,end = h.rf.univ_layout(stub)
        dev.univ = dict(run=run,end=end,board=0,flags=0,honor=True)
        dev.write_op = True
        self.link = h.Bench(dev,Path("unused.stop"))
        with patch('hd2_trial_tool.capture',return_value=True), redirect_stdout(StringIO()):
            self.link.launch()

    def operate(self,mode,chip=h.CHIP):
        with patch.object(self.link,'jedec',return_value=chip),redirect_stdout(StringIO()):
            h.operate(self.link,self.stock,self.trial,mode)
        self.assertFalse(self.dev.errors)

    def damage(self,off):
        old = self.dev.images[h.MEM]
        self.dev.images[h.MEM] = old[:off]+bytes(h.S)+old[off+h.S:]

    def test_trial_and_return(self):
        self.operate('trial')
        a=h.APP
        self.assertEqual(self.dev.images[h.MEM],self.stock[:a]+self.trial+self.stock[a+h.S:])
        self.operate('restore-stock')
        self.assertEqual(self.dev.images[h.MEM],self.stock)
        self.assertEqual([w[2] for w in self.dev.writes],[a,a])

    def test_label_recovery(self):
        self.damage(h.VERSION)
        self.damage(h.APP)
        self.operate('restore-version')
        self.assertEqual(self.dev.images[h.MEM][:h.APP],self.stock[:h.APP])
        self.assertEqual(self.dev.images[h.MEM][h.APP:h.APP+h.S],bytes(h.S))
        self.operate('restore-version')
        self.assertEqual([w[2] for w in self.dev.writes],[h.VERSION])

    def test_fail_closed(self):
        with self.assertRaises(h.rf.Refusal):
            self.operate('trial',b'\xc8\x40\x14')
        self.damage(h.VERSION)
        with self.assertRaises(h.rf.Refusal):
            self.operate('trial')
        self.damage(0x1000)
        with self.assertRaises(h.rf.Refusal):
            self.operate('restore-stock')
        self.assertEqual(self.dev.writes,[])

    def test_cold_marker(self):
        for b,dt,expected in [(b'\0',3,True),(b'\0',1,False),(b'\0\xf0',4,False)]:
            x = Startup(0)
            x.feed(dt*10**9,b)
            self.assertEqual(x.ready(dt*10**9+3_000_000),expected)
