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


def flash_symbols():
    """LTO renames local symbols and moves them out of the board.o map entry."""
    elf = (app.BUILD/'rfoundry_hd2.elf').read_bytes()
    hdr = app.layout.ELF.unpack_from(elf)
    sections = [struct.unpack_from('<10I',elf,hdr[6]+i*hdr[11]) for i in range(hdr[12])]
    sym = struct.Struct('<IIIBBH')
    for section in sections:
        if section[1] != 2 or section[9] != sym.size:  # SHT_SYMTAB
            continue
        strings = sections[section[6]][4]
        for off in range(section[4],section[4]+section[5],sym.size):
            name,addr,size,info,_,index = sym.unpack_from(elf,off)
            if index and size and app.layout.ENTRY <= addr < app.layout.ENTRY + app.SIZE:
                start = strings+name
                label = elf[start:elf.index(b'\0',start)].decode('ascii').split('.lto_priv.')[0]
                yield label,addr,size,info & 15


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
        if app.BUILD_ID == 'test19':
            symbols = list(flash_symbols())
            power, = [a for n,a,s,t in symbols if n=='power' and t==1 and s>=32]
            led, = [a for n,a,s,t in symbols if n=='idle_led' and t==2]
            self.assertEqual(struct.unpack_from('<I', self.data, power-app.layout.ENTRY+7*4)[0], led)
            return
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

    def test_digital_receive_bindings(self):
        if app.BUILD_ID != 'test19':
            self.skipTest('Test 19 digital receive image only')
        symbols = list(flash_symbols())
        start,size = [(a-app.layout.ENTRY,s) for n,a,s,t in symbols if n=='board' and t==1][0]
        descriptor = self.data[start:start+size]
        for provider in ('hrc_air','hrc_baseband','hrc_dmr','hrc_audio_pcm','hrc_vocoder'):
            addr, = [a for n,a,s,t in symbols if n==provider and t==1]
            self.assertIn(struct.pack('<I',addr),descriptor,provider)
        self.assertTrue(any(n=='imbeVoiceRxStart' and t==2 for n,a,s,t in symbols))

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
