# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Separate connector-only observation from one immediate greeting reply at battery startup."""
from pathlib import Path
from time import time_ns, perf_counter
import serial
from serial.tools.list_ports import comports
from handshake import ROM_HELLO, check


def watch(dev, arm, release):
    window = b''
    start = perf_counter()
    heard = False
    while not release.exists():
        data = dev.read(1)
        if data:
            window = (window + data)[-4:]
            if window == ROM_HELLO:
                heard = True
                print(f'Cable stage +{perf_counter()-start:.3f}s: greeting. Reply inhibited. Holding B low.', flush=True)
                window = b''
        elif not heard and arm.exists():
            print('Battery stage armed. B still low. One reply on next greeting.', flush=True)
            return check(dev, wait=180, low_start=True, once=True)
    return 'Released. No reply sent.'


def main():
    if not any((p.device,p.vid,p.pid)==('COM4',0x1a86,0x7523) for p in comports()):
        raise SystemExit('CH340 missing on COM4')
    gate = Path('logs') / f'stage-{time_ns()}'
    dev = serial.Serial(baudrate=115200, timeout=0.01, write_timeout=0.2)
    dev.dtr = dev.rts = False
    dev.port = 'COM4'
    with dev:
        try:
            dev.break_condition = True
            dev.reset_input_buffer()
            print(f'READY cable stage. B low, receiving only. Gate {gate}', flush=True)
            outcome = watch(dev, gate.with_suffix('.arm'), gate.with_suffix('.release'))
        finally:
            if dev.break_condition:
                dev.break_condition = False
    print(outcome, 'COM4 closed.')


if __name__ == '__main__':
    main()
