# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Receive-only HD2 boot greeting indicator. Discard all other data."""
import time
import serial
from serial.tools import list_ports

def listen():
    if not any((p.device,p.vid,p.pid) == ('COM4',0x1a86,0x7523) for p in list_ports.comports()):
        raise SystemExit('CH340 missing on COM4')
    dev = serial.Serial(baudrate=115200, timeout=0.1)
    dev.dtr = dev.rts = False
    dev.port = 'COM4'
    with dev:
        dev.reset_input_buffer()
        print('READY. Listening only for HD2 ROM greeting.', flush=True)
        end = time.perf_counter() + 240
        window = b''
        while time.perf_counter() < end:
            window = (window + dev.read(1))[-4:]
            if window == b'\x02\x24\x00\x03':
                print('ROM greeting detected.', flush=True)
                return 0
    print('No greeting detected.')
    return 1

if __name__ == '__main__':
    raise SystemExit(listen())
