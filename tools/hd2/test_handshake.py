# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Offline handshake checks. No physical serial port is opened."""
from contextlib import redirect_stdout
from io import StringIO
from unittest import TestCase
from handshake import check, ROM_HELLO, ROM_NAK, ROM_REPLY


class FakePort:
    def __init__(self, initial, replies):
        self.now = 0
        self.queue = bytearray(initial)
        self.replies = iter(replies)
        self.writes = []

    def read(self, size):
        self.now += 0.001
        return bytes([self.queue.pop(0)]) if self.queue else b''

    def write(self, frame):
        self.writes.append(frame)
        self.queue.extend(next(self.replies))
        return len(frame)


class GreetingTest(TestCase):
    def test_already_observed_greeting(self):
        from timed_handshake import timed_check, CONFIRMED
        class TimedPort(FakePort):
            @property
            def in_waiting(self):
                return len(self.queue)
        for replies, success in (([ROM_NAK, ROM_NAK], True), ([ROM_NAK, b''], False),
                                 ([ROM_HELLO], False), ([bytes.fromhex('00 10 00 03')], False)):
            with self.subTest(replies=replies), redirect_stdout(StringIO()):
                port = TimedPort(b'', replies)
                report = timed_check(port, clock=lambda: port.now, duration=.14, greeting_consumed=True)
                self.assertEqual(report == CONFIRMED, success)
                self.assertEqual(port.writes, [ROM_REPLY]*len(replies))

    def test_single_reply_and_quiet_wait(self):
        for response in (b'', ROM_HELLO + ROM_NAK, bytes.fromhex('00 10 00 03')):
            with self.subTest(response=response), redirect_stdout(StringIO()):
                dev = FakePort(ROM_HELLO, [response])
                dev.break_condition = True
                check(dev, 1, lambda: dev.now, low_start=True, once=True)
                self.assertFalse(dev.break_condition)
                self.assertEqual(dev.writes, [ROM_REPLY])
                self.assertGreaterEqual(dev.now, 10)
        dev = FakePort(ROM_HELLO[:-1], [])
        check(dev, 1, lambda: dev.now, low_start=True, once=True)
        self.assertFalse(dev.writes)

    def test_release_only_after_greeting(self):
        class LowPort(FakePort):
            break_condition = True
            def write(self, frame):
                if self.break_condition or self.now < 0.004:
                    raise AssertionError('Reply sent too early')
                return super().write(frame)
        with redirect_stdout(StringIO()):
            dev = LowPort(ROM_HELLO, [b'', ROM_NAK, ROM_NAK])
            check(dev, 1, lambda: dev.now, low_start=True)
            self.assertEqual(dev.writes, [ROM_REPLY]*3)
            silent = LowPort(ROM_HELLO[:-1], [])
            check(silent, 1, lambda: silent.now, low_start=True)
            self.assertTrue(silent.break_condition)
            self.assertFalse(silent.writes)

    def test_sequences(self):
        for initial, replies, result in [
            (b'', [], 'Nothing sent'),
            (ROM_HELLO[:-1], [], 'Nothing sent'),
            (ROM_HELLO, [b'', ROM_NAK, ROM_NAK], 'Both repeated'),
            (ROM_HELLO, [ROM_HELLO], 'New greeting'),
            (ROM_HELLO, [bytes.fromhex('00 10 00 03')], 'handed off'),
            (ROM_HELLO, [ROM_REPLY, ROM_REPLY], 'unconfirmed'),
            (ROM_HELLO, [b'', ROM_NAK, b''], 'unconfirmed'),
        ]:
            with self.subTest(result=result), redirect_stdout(StringIO()):
                port = FakePort(initial, replies)
                self.assertIn(result, check(port, 1, lambda: port.now))
                self.assertEqual(port.writes, [ROM_REPLY] * len(replies))
