# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Passive check for the HD2 V2 factory update menu. No menu selections."""
from datetime import datetime
import argparse
from pathlib import Path
from time import monotonic
import serial
from serial.tools.list_ports import comports


def menu_seen(buf):
    return all(token in buf for token in (b'Main Menu', b'UART Download Image',
                                           b'USB Download Image', b'Execute The New Program'))


def listen():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--already-on', action='store_true')
    args=parser.parse_args()
    if not any((p.device,p.vid,p.pid)==('COM4',0x1a86,0x7523) for p in comports()):
        raise SystemExit('Expected CH340 on COM4')
    dev = serial.Serial(baudrate=57600,timeout=.15)
    dev.dtr = dev.rts = False
    dev.port = 'COM4'
    path = Path('logs') / datetime.now().strftime('factory-menu-%Y%m%d-%H%M%S.txt')
    path.parent.mkdir(exist_ok=True)
    print(path,flush=True)
    with path.open('x',encoding='utf8') as f:
        def note(msg):
            print(msg,file=f,flush=True)
            print(msg,flush=True)
        data = bytearray()
        with dev:
            try:
                if not args.already_on:
                    dev.break_condition = True
                dev.reset_input_buffer()
                note('READY COM4 57600 8N1, receive only, B low='+str(dev.break_condition))
                start=monotonic()
                while monotonic()-start < 180 and not path.with_suffix('.stop').exists():
                    chunk = dev.read(512)
                    if not chunk:
                        continue
                    if not data:
                        note(f'First input at +{monotonic()-start:.3f}s.')
                        if dev.break_condition:
                            dev.break_condition = False
                    data.extend(chunk)
                    if menu_seen(data) or len(data)>=8192:
                        break
            finally:
                if dev.break_condition:
                    dev.break_condition=False
        note(f'COM4 closed. RX={len(data)} TX=0 factory menu confirmed={menu_seen(data)}')
        if menu_seen(data):
            note('Detected the UART, USB and execute menu labels.')
        else:
            note(f'First bytes for timing diagnosis: {data[:16].hex(" ")}')


if __name__=='__main__':
    listen()
