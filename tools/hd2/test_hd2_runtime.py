# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Exercise the running-app route against the project's simulated debug link and RAM stub."""
from pathlib import Path
import unittest
from unittest.mock import Mock, patch
from contextlib import redirect_stdout
from io import StringIO
import hd2_app as app
from hd2_link import rf


class AppPort(rf.FakeRFoundry):
    baudrate = 115200

    def __init__(self,name='HD2-V2-GPS',span=(0x44000,0x14000)):
        super().__init__(span)
        self.name=name
        self.stub=rf.FakeRadio({})
        self.stub.out.clear()
        self.stub.running=True
        self.stub.write_op=True
        start,end=rf.univ_layout(rf.stub_univ_image())
        self.stub.univ=dict(run=start,end=end,board=0,flags=0,honor=True)

    def write(self,b):
        if self.entered:
            return self.stub.write(b)
        super().write(b)
        if b[2]==2:
            data=b'\0board='+self.name.encode()+b'\n'
            body=self.out[2:4]+len(data).to_bytes(2,'little')+data
            self.out=self.out[:2]+body+rf.crc16_ccitt(body).to_bytes(2,'little')

    def read(self,n):
        if self.out:
            return super().read(n)
        return self.stub.read(n) if self.entered else b''


class RunningTests(unittest.TestCase):
    def link(self,port):
        r=rf.Radio(port,log=lambda _:None,cable='CH340')
        r.stop=Path('unused.stop')
        return r

    def test_live_hd2_baud(self):
        port=AppPort()
        radio=app.RunningHD2(port,log=lambda _:None,cable='CH340')
        stub=rf.univ_for_board(rf.stub_univ_image(),None)
        radio.v6=dict(load=0x44000,run=0x30000,board=0,image=len(stub))
        with patch.object(radio,'hello',return_value=(8,1032)), patch.object(radio,'peek',return_value=stub[:128]):
            self.assertEqual(radio.find_rate(),(8,1032))
            self.assertEqual(port.baudrate,262500)
            radio.v6['load']=0x10000
            with self.assertRaises(rf.Refusal):
                radio.find_rate()
        port.baudrate=115200
        with patch.object(radio,'hello',side_effect=rf.NoReply('no HD2 handoff')), patch.object(rf.Radio,'find_rate',return_value=None):
            self.assertIsNone(radio.find_rate())
            self.assertEqual(port.baudrate,115200)

    def test_enter_from_running_app(self):
        port=AppPort()
        radio=self.link(port)
        with patch.object(radio,'wait_for_radio',side_effect=AssertionError('ROM path')):
            app.enter_running(radio)
        self.assertTrue(port.entered)
        self.assertEqual(port.mem[:port.total],rf.univ_for_board(rf.stub_univ_image(),None))
        self.assertEqual(radio.configured,rf.GENERIC)
        self.assertFalse(port.stub.writes)

    def test_wrong_radio(self):
        port=AppPort('DB25-D')
        with self.assertRaises(rf.Refusal):
            app.enter_running(self.link(port))
        self.assertIsNone(port.total)
        self.assertFalse(port.entered)

    def test_upgrade_from_test03_and_restore(self):
        self.upgrade_restore('test03', 63, '77d6790ed3f3a10060ea3f79a54056a361900cfbb03d2c906fc9e166c987e0f8')

    def test_upgrade_from_test04_and_restore(self):
        self.upgrade_restore('test04', 90, 'fb57c6b4f6ea3f770920310c2049a5268d75b8d5c83bf32dab3d2c0886bb9a1a')

    def test_upgrade_from_test05_and_restore(self):
        self.upgrade_restore('test05', 90, 'c6fb83a5094c7b8b045cc17812b3dc8426595257650e53d140ae9c51937a4b1f')

    def test_upgrade_from_test10_and_restore(self):
        self.upgrade_restore('test10', 90, 'e7df479b5955d72c0b2e0ae5db329f15e5703487b63f746c66266e9aa283d3e3')

    def test_upgrade_from_test09_and_restore(self):
        self.upgrade_restore('test09', 90, '2f3eec5a21c33b174d8008cb1d582c69b665154a4083dbed8e00107c6e024b28')

    def test_upgrade_from_test08_and_restore(self):
        self.upgrade_restore('test08', 90, 'e4f2ef04084f1420de7292404455dda86b81457dd1d88c8fbda707035b817525')

    def test_upgrade_from_test07_and_restore(self):
        self.upgrade_restore('test07', 90, '45de23d4f539bfc6b9bf07ed451c1b1a1ad9f2d1107ee5ba7754bf628ba62f40')

    def test_upgrade_from_test06_and_restore(self):
        self.upgrade_restore('test06', 90, '8c767ce314422b4c5fe9444073ac930923a25934441bb80debb001a981b09001')

    def upgrade_restore(self, version, sectors, digest):
        stock,diag = app.inputs(True)
        old = (app.OUTPUT/(version+'-build/application-only.bin')).read_bytes()
        self.assertEqual(app.digest(old), digest)
        port=AppPort()
        radio=self.link(port)
        port.stub.images[app.MEM]=stock[:app.APP]+old.ljust(sectors*app.S,b'\xff')+stock[app.APP+sectors*app.S:]
        app.enter_running(radio)
        payload=app.payload()
        with patch.object(radio,'jedec',return_value=app.CHIP),redirect_stdout(StringIO()):
            app.transfer(radio,stock,diag,payload,'install')
            self.assertEqual(port.stub.images[app.MEM],stock[:app.APP]+payload.ljust(app.END-app.APP,b'\xff')+stock[app.END:])
            app.transfer(radio,stock,diag,payload,'restore')
        self.assertEqual(port.stub.images[app.MEM],stock)

    def test_post_update_reset(self):
        radio = Mock(stop=Path('unused.stop'))
        dev = Mock()
        with patch.object(app.time,'sleep',side_effect=lambda _: self.assertTrue(dev.break_condition)),redirect_stdout(StringIO()):
            app.restart_after_verify(radio,dev)
        radio.reset_chip.assert_called_once()
        self.assertFalse(dev.break_condition)

    def test_gate_cancel(self):
        from tempfile import TemporaryDirectory
        with TemporaryDirectory() as folder:
            stop = Path(folder)/'cancel'
            stop.touch()
            dev = Mock()
            with self.assertRaises(rf.Refusal),redirect_stdout(StringIO()):
                app.hold_until_ready(dev,stop,Path(folder)/'arm')
            self.assertFalse(dev.break_condition)
            dev.write.assert_not_called()

    def test_status_excludes_position_and_calls(self):
        import hd2_status
        debug = Mock()
        debug.version.return_value={'board':'HD2-V2-GPS'}
        debug.view.return_value={'pos.lat':'private','pos.lon':'private','pos.gps_fix':'1',
                                 'dmr.codec':'1','call.src':'private','board.rf_ready':'1'}
        self.assertEqual(hd2_status.sample(debug),{'board':'HD2-V2-GPS','pos.gps_fix':'1',
                         'dmr.codec':'1','board.rf_ready':'1'})
        debug.version.return_value={'board':'other'}
        with self.assertRaises(ValueError):
            hd2_status.sample(debug)

    def test_too_small(self):
        port=AppPort(span=(0x44000,512))
        with self.assertRaises(rf.DumpError):
            app.enter_running(self.link(port))
        self.assertIsNone(port.total)
        self.assertFalse(port.entered)
