# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Offline ROM simulation and probe evidence checks. No physical ports."""
import unittest
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
from unittest.mock import patch
from knob_ram import KnobLink, StartUnconfirmed, probe_evidence, rf


class Model(rf.FakeRadio):
    @property
    def in_waiting(self):
        return len(self.out)

    def write(self, frame):
        result = super().write(frame)
        self.frames.append(frame)
        if self.bad_at == len(self.frames):
            self.out = bytearray(self.bad)
        return result


class ProbeTest(unittest.TestCase):
    def run_case(self, confirmed=True, bad_at=None, bad=b'', error=None):
        p = Model({},stub_len=3584)
        p.out.clear()
        p.rom_taken = confirmed
        p.frames, p.bad_at, p.bad = [], bad_at, bad
        link = KnobLink(p,Path('unused.stop'))
        with patch('knob_ram.capture',return_value=confirmed), redirect_stdout(StringIO()):
            if error:
                with self.assertRaises(error):
                    link.check(1)
            else:
                link.check(1)
        self.assertFalse(p.configs or p.pokes or p.writes or p.errors)
        self.assertEqual([frame[1] for frame in p.frames], [0x18]*link.count +
                         ([0x1b] if link.count==14 else [0x18] if bad_at else []))
        return link

    def test_normal(self):
        link = self.run_case()
        self.assertTrue(link.start_ack)
        self.assertEqual(link.count,14)

    def test_no_handshake(self):
        link = self.run_case(False,error=rf.DumpError)
        self.assertEqual(link.port.frames,[])

    def test_interrupted(self):
        for reply in (rf.ROM_HELLO,rf.ROM_GAVE_UP,rf.ROM_NAK):
            link = self.run_case(True,4,reply,rf.DumpError)
            self.assertEqual(link.count,3)

    def test_missing_start_ack(self):
        link = self.run_case(True,15,bytes.fromhex('82 aa 91 a5'),StartUnconfirmed)
        self.assertFalse(link.start_ack)
        self.assertEqual(link.count,14)
        self.assertFalse(probe_evidence(link.prefix))
        self.assertTrue(probe_evidence(link.prefix+b'down 1\r\nup 1\r\n'))
        self.assertFalse(probe_evidence(b'down 3\r\nup 1\r\n'))
