# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Test B on a battery-powered, already booted HD2. Only answer an exact ROM greeting."""
from pathlib import Path
from time import perf_counter, time_ns
import serial
from serial.tools.list_ports import comports
from handshake import check


class Done(Exception):
    pass


class Sequence:
    def __init__(self, port, trigger, clock=perf_counter):
        self.port, self.trigger, self.clock = port, trigger, clock
        self.next = None
        self.steps = iter([(True, 0.5), (False, 1.5), (True, 1.5),
                           (False, 1.5), (True, 3), (False, 3)])
        self.last_check = -1

    def __call__(self):
        now = self.clock()
        if self.next is None:
            if now - self.last_check < .05:
                return
            self.last_check = now
            if not self.trigger.exists():
                return
            self.start = now
            self.next = now + 1
            print('Baseline: B idle for 1 second.', flush=True)
        if now >= self.next and not self.port.in_waiting:
            step = next(self.steps, None)
            if not step:
                raise Done
            low, duration = step
            self.port.break_condition = low
            self.next = self.clock() + duration
            print(f'+{now-self.start:.3f}s B {"low" if low else "idle"}', flush=True)


def main():
    if not any((p.device,p.vid,p.pid) == ('COM4',0x1a86,0x7523) for p in comports()):
        raise SystemExit('CH340 missing on COM4')
    port = serial.Serial(baudrate=115200, timeout=.002, write_timeout=.2)
    port.dtr = port.rts = False
    port.port = 'COM4'
    gate = Path('logs') / f'cycle-{time_ns()}.start'
    with port:
        try:
            port.reset_input_buffer()
            print(f'READY COM4 idle. Trigger {gate}', flush=True)
            outcome = check(port, low_start=True, on_wait=Sequence(port, gate))
        except Done:
            outcome = 'Three cycles complete, no ROM greeting. Nothing sent.'
        finally:
            if port.break_condition:
                port.break_condition = False
    print(outcome, 'COM4 closed.')


if __name__ == '__main__':
    main()
