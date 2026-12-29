# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""HD2 receive-only test. Hold cable TX low, then restore idle after disconnection."""
import argparse
from pathlib import Path
import time
import serial
from serial.tools.list_ports import comports
from handshake import rom_sign_off


def listen():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--hold', action='store_true', help='Keep BREAK asserted until the stop file exists')
    parser.add_argument('--release-on-hello', action='store_true', help='Release BREAK on the greeting without sending a reply')
    args = parser.parse_args()
    if not any((p.device, p.vid, p.pid) == ('COM4', 0x1a86, 0x7523) for p in comports()):
        raise SystemExit('CH340 missing on COM4')
    stop = Path('logs') / ('release-' + str(time.time_ns()))
    dev = serial.Serial(baudrate=115200, timeout=0.05)
    dev.dtr = dev.rts = False
    dev.port = 'COM4'
    with dev:
        try:
            dev.break_condition = True
            dev.reset_input_buffer()
            start = time.perf_counter()
            duration = 'until release' if args.hold else 'for 120s'
            print(f'READY COM4 TX break asserted, listening {duration}. Release on greeting: {args.release_on_hello}. Stop file {stop}', flush=True)
            window = b''
            greetings = 0
            last_greeting = None
            while (args.hold or time.perf_counter() - start < 120) and not stop.exists():
                data = dev.read(1)
                if data:
                    window = (window + data)[-4:]
                    if window == b'\x02\x24\x00\x03':
                        greetings += 1
                        last_greeting = time.perf_counter()
                        if args.release_on_hello:
                            dev.break_condition = False
                        print(f'ROM greeting #{greetings} at {last_greeting-start:.6f}s. TX low: {dev.break_condition}.', flush=True)
                    elif last_greeting is not None and rom_sign_off(window):
                        print(f'Handoff {(time.perf_counter()-last_greeting)*1000:.3f} ms after greeting. TX low: {dev.break_condition}.', flush=True)
                        last_greeting = None
                        if args.release_on_hello:
                            break
            if not greetings:
                print('No ROM greeting detected.')
        finally:
            dev.break_condition = False
    print('Idle restored. COM4 closed.')


if __name__ == '__main__':
    listen()
