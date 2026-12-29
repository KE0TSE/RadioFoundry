# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Offline checks. No serial port is opened."""
import unittest
from contextlib import redirect_stdout
from io import StringIO
from knob_trace import Startup
from timed_handshake import timed_check, ROM_REPLY, ROM_HELLO, ROM_NAK
from test_handshake import FakePort


class SerialModel(FakePort):
    @property
    def in_waiting(self):
        return len(self.queue)


class StartupTests(unittest.TestCase):
    def test_marker(self):
        for burst in (b'\x51\x81\0', b'\x50\x80\0'):
            s = Startup()
            s.feed(0,burst)
            s.feed(3_000_000_000,b'\0')
            self.assertFalse(s.ready(3_001_000_000))
            self.assertTrue(s.ready(3_003_000_000))
            self.assertFalse(s.ready(3_030_000_000))
            s.feed(3_001_000_000,b'\1')
            self.assertFalse(s.ready(3_003_000_000))

    def test_wrong_sequence(self):
        for burst, dt, data in [(b'',3,b'\0'), (b'\x51\x81\0',1,b'\0'),
                                (b'\x51\x81\0',3,ROM_HELLO), (b'\x51\x81\0',3,b'\0\0')]:
            s = Startup()
            s.feed(0,burst)
            s.feed(dt*10**9,data)
            self.assertFalse(s.ready(dt*10**9+3_000_000))

    def test_stop(self):
        for frames, expected in [([b'',b'',ROM_HELLO,ROM_NAK,ROM_NAK], "delayed confirmation"),
                                 ([ROM_HELLO,b'\0\x10\0\3'], "handoff"),
                                 ([ROM_HELLO,ROM_HELLO], "restart"), ([b'']*7,"No confirmed")]:
            p = SerialModel(b'', frames)
            with redirect_stdout(StringIO()):
                result = timed_check(p,lambda:p.now, duration=.19, trace=lambda t,msg:None)
            self.assertIn(expected, result)
            self.assertEqual(p.writes,[ROM_REPLY]*len(frames))
