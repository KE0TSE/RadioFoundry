# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Read the mapped HD2 V2 codeplug through the stock CPS interface.

Layout and packet references:
https://github.com/fenfir/hd2_infodump/blob/main/docs/address-space.md
https://github.com/fenfir/hd2_infodump/blob/main/docs/protocol.md#read-protocol
"""
from datetime import datetime
from hashlib import sha256
import json
import os
from pathlib import Path
import struct
import time
import serial
from serial.tools.list_ports import comports
from hd2_link import hd2

MODEL = 'HD-GPS-HD2PA-C7000-V2.1.3-GPS.bin'
REGIONS = (
    ('header', 128, 0, 0x180),
    ('vfo_config', 128, 0x2000, 0x2300),
    ('settings', 128, 0x2900, 0x5f00),
    ('addr_book', 1024, 0, 0),
    ('channels', 1024, 0x1b84, 0x1dcf),
    ('table_1dfx', 1024, 0x1df8, 0x1e03),
    ('table_21dx', 1024, 0x21d8, 0x22ff),
    ('table_4000', 1024, 0x4000, 0x4000),
    ('table_428x', 1024, 0x4280, 0x4282),
)


def plan():
    for name, size, first, last in REGIONS:
        step = 128 if size == 128 else 1
        for addr in range(first, last+1, step):
            yield name, size, addr


def request(size, addr, percent):
    if size == 128:
        family = 15
        check = 0xef - (addr >> 8) - ((addr & 255) >> 7)
    elif size == 1024:
        family = 49
        check = 0xea - ((addr - 136) >> 8)
    else:
        raise ValueError('Unknown read size')
    return struct.pack('<6BHHB', 104, family, 0, 1, percent, check & 255, size, addr, 16)


def read_chunk(port, size, addr, percent):
    cmd = request(size, addr, percent)
    for attempt in range(3):
        if attempt:
            time.sleep(.25)
            port.reset_input_buffer()
        if port.write(cmd) != len(cmd):
            raise IOError('Incomplete read request')
        data = port.read(size+11)
        if (len(data) == size+11 and data[:2]==cmd[:2] and data[2] in (0,2)
                and data[3:10]==cmd[3:10] and data[-1]==16):
            return data[10:-1]
        print(f'Read frame rejected at {size}/{addr:#06x}, length {len(data)}', flush=True)
    raise IOError(f'No valid reply at {size}/{addr:#06x}')


def backup(port, base):
    identity = hd2.stock_version(port)
    if identity != MODEL:
        raise RuntimeError('Stock version mismatch. Stopped before codeplug reads.')
    print('Matched', identity, flush=True)
    time.sleep(.2)
    port.reset_input_buffer()
    parts = list(plan())
    dest = base / datetime.now().strftime('HD2-V2-GPS-%Y%m%d-%H%M%S')
    dest.mkdir(parents=True,exist_ok=False)
    print('Local backup folder', dest, flush=True)
    regions = {}
    reference = []
    for run in (1,2):
        at = 0
        with (dest / f'read-{run}.partial').open('xb') as out:
            for i,(name,size,addr) in enumerate(parts):
                if (dest/'stop').exists():
                    raise InterruptedError('Cancelled')
                data = read_chunk(port,size,addr,round(100*i/(len(parts)-1)))
                if run == 1:
                    regions.setdefault(name,dict(offset=at,length=0))['length'] += size
                    reference.append(data)
                elif data != reference[i]:
                    raise IOError(f'Reads differ in {name} at {addr:#06x}. Copies unverified.')
                out.write(data)
                at += size
                if i%100 == 0 or i+1 == len(parts):
                    print(f'Pass {run}, {i+1}/{len(parts)} reads, {name}',flush=True)
    first = (dest/'read-1.partial').read_bytes()
    second = (dest/'read-2.partial').read_bytes()
    if first != second or len(first)!=sum(p[1] for p in parts) or len(set(first))<2:
        raise IOError('File verification failed.')
    digest = sha256(first).hexdigest()
    for run in (1,2):
        (dest/f'read-{run}.partial').rename(dest/f'codeplug-{run}.bin')
    meta = dict(model=identity,sha256=digest,bytes=len(first),regions=regions,
                layout='fenfir/hd2_infodump hd1_dump.py region order, raw settings only',
                verified='two matching reads, restore untested')
    with (dest/'manifest.json').open('x',encoding='utf-8') as file:
        json.dump(meta,file,indent=2)
    print(f'Two matching reads, {len(first)} bytes each, SHA256 {digest}',flush=True)
    return dest


if __name__ == '__main__':
    if not any((p.device,p.vid,p.pid)==('COM4',0x1a86,0x7523) for p in comports()):
        raise SystemExit('Expected CH340 on COM4')
    dev = serial.Serial(baudrate=120000,timeout=.6,write_timeout=.5)
    dev.dtr = dev.rts = False
    dev.port = 'COM4'
    with dev:
        backup(dev,Path(os.environ['LOCALAPPDATA'])/'RadioFoundry'/'Backups')
