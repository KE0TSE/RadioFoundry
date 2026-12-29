# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
import unittest
from unittest.mock import Mock,patch
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
from test_hd2_runtime import AppPort
import hd2_app as app
import hd2_progress as lcd


class DisplayTests(unittest.TestCase):
    def test_monitor(self):
        memory=bytearray(lcd.MAIL+16-lcd.BASE)
        def write(addr,b):
            self.assertTrue(lcd.BASE<=addr<addr+len(b)<=lcd.MAIL+8)
            memory[addr-lcd.BASE:addr-lcd.BASE+len(b)] = b
        def read(addr,n):
            return memory[addr-lcd.BASE:addr-lcd.BASE+n]
        def call(op,msg,retries,timeout):
            self.assertEqual((op,msg,retries),(4,lcd.BASE.to_bytes(4,'big')+bytes(16),0))
            self.assertEqual(memory[-13],0x49)
            memory[-13]=0xb6
        link=Mock(v6=dict(load=0x44000,run=0x30000,image=8104,bss_end=0x36dd0,
                          stack_lo=0x36dd0,stack_top=0x37dd0,stack_used=148),max_payload=1032)
        link.timer_hz.return_value=24000000
        link.poke.side_effect=write
        link.peek.side_effect=read
        link.request.side_effect=call
        panel=lcd.Panel(link,90)
        panel.begin()
        panel.draw(lcd.UPDATE,1)
        panel.draw(lcd.UPDATE,1)
        self.assertEqual(link.request.call_count,2)
        with self.assertRaises(ValueError):
            panel.draw(lcd.UPDATE,91)
        link.v6['load']=lcd.BASE
        with self.assertRaises(ValueError):
            panel.begin()

    def test_app_progress(self):
        stock,trial=app.inputs(True)
        payload=app.payload()
        port=AppPort('HD2-V2-GPS')
        port.stub.images[app.MEM]=bytearray(stock)
        radio=app.rf.Radio(port,log=lambda _:None,cable='CH340')
        radio.stop=Path('unused.stop')
        app.enter_running(radio)
        frames=[]
        radio.hd2_panel=Mock(active=True)
        radio.hd2_panel.draw.side_effect=lambda phase,n:frames.append((phase,n))
        with patch.object(radio,'jedec',return_value=app.CHIP),redirect_stdout(StringIO()):
            app.transfer(radio,stock,trial,payload,'install')
        total = (len(payload) + app.S - 1) // app.S
        self.assertEqual([n for phase,n in frames if phase==lcd.UPDATE],list(range(total+1)))
        self.assertEqual([n for phase,n in frames if phase==lcd.VERIFY],[0,*range(7,total,8),total])
        self.assertEqual(frames[-1],(lcd.DONE,total))
        self.assertEqual(port.stub.images[app.MEM][:app.APP],stock[:app.APP])
        self.assertEqual(port.stub.images[app.MEM][app.END:],stock[app.END:])
