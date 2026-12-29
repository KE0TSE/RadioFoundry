# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Local integration tests using the saved baseline and RadioFoundry's fake device."""
import unittest
import re
import struct
from unittest.mock import patch
from contextlib import redirect_stdout
from io import StringIO
import hd2_app as app
import test_hd2_trial as model


class Application(unittest.TestCase):
    def setUp(self):
        self.bench = model.Trial()
        self.bench.setUp()
        self.device = self.bench.dev
        self.link = self.bench.link
        self.stock,self.diag = app.inputs(True)
        self.device.images[app.MEM] = self.stock
        self.data = app.payload()

    def run_mode(self,mode):
        with patch.object(self.link,'jedec',return_value=app.CHIP),redirect_stdout(StringIO()):
            app.transfer(self.link,self.stock,self.diag,self.data,mode)

    def test_status_led_is_callable(self):
        mapping = (app.BUILD/'rfoundry_hd2.map').read_text(encoding='utf8')
        def address(name):
            matches = re.findall(r'(?m)^\s*\.'+name+r'\s+(0x[0-9a-f]+)\s+0x[0-9a-f]+\s+build/hd2/boards/hd2/board\.o$',mapping)
            self.assertEqual(len(matches),1)
            return int(matches[0],16)
        # hal_power_t field 7 is the mandatory led(which,on) function.
        power = address(r'rodata\.power')-app.layout.BASE-app.APP
        led = struct.unpack_from('<I',self.data,power+7*4)[0]
        self.assertEqual(led,address(r'text\.idle_led'))
        self.assertGreaterEqual(led,app.layout.BASE+app.APP)

    def test_install_returns_to_exact_stock(self):
        sectors, sums = self.link.sectors, self.link.sums
        def guard(fn):
            def checked(mem,start,count,*args,**kwargs):
                if not self.device.writes:
                    self.assertTrue(start+count*app.S<=app.APP or start>=app.END)
                return fn(mem,start,count,*args,**kwargs)
            return checked
        with patch.object(self.link,'sectors',guard(sectors)),patch.object(self.link,'sums',guard(sums)):
            self.run_mode('install')
        self.assertEqual([w[2] for w in self.device.writes],[app.APP,*app.BODY,app.APP])
        self.assertEqual(self.device.images[app.MEM],
                         self.stock[:app.APP]+self.data.ljust(app.END-app.APP,b'\xff')+self.stock[app.END:])
        self.run_mode('restore')
        self.assertEqual(self.device.images[app.MEM],self.stock)

    def test_refuse_recovery_changes(self):
        for off in [0x1000,app.VERSION]:
            self.device.images[app.MEM]=self.stock
            self.bench.damage(off)
            with self.assertRaises(app.rf.Refusal):
                self.run_mode('install')
        self.assertFalse(self.device.writes)

    def test_preserve_voice_windows(self):
        for offset,length in app.hd2_codec.WINDOWS:
            self.device.images[app.MEM]=self.stock
            self.bench.damage(offset//app.S*app.S)
            with self.assertRaises(app.rf.Refusal):
                self.run_mode('install')
            self.assertFalse(self.device.writes)

    def test_codec_descriptor_rejects_changes(self):
        app.hd2_codec.audit(self.stock,self.data)
        for i in [-1,-140,-56]:
            bad=bytearray(self.data)
            bad[i]^=1
            with self.assertRaises(ValueError):
                app.hd2_codec.audit(self.stock,bad)

    def test_interruption(self):
        write = self.link.write_sector
        def interrupt(mem,addr,data):
            if addr == app.APP+3*app.S:
                raise IOError('Simulated link loss')
            return write(mem,addr,data)
        with patch.object(self.link,'write_sector',interrupt),self.assertRaises(IOError):
            self.run_mode('install')
        self.assertEqual(self.device.images[app.MEM][app.APP:app.APP+app.S],self.diag)
        self.run_mode('restore')
        self.assertEqual(self.device.images[app.MEM],self.stock)
