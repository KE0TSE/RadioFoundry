# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Load the fixed input-only selector probe into RAM and log changes."""
from datetime import datetime
from hashlib import sha256
import re
import time
from hd2_trial_tool import Bench, root, list_ports, need, serial, rf


def run():
    image = (root/'selector_probe/build/probe.bin').read_bytes()
    need(sha256(image).hexdigest()=='ec93c05c0ce29f6720910760be9e77735e9f95efc7d1e9e03ab674d7187a2bd6',
         'Changed probe')
    need(any((p.device,p.vid,p.pid)==('COM4',0x1a86,0x7523) for p in list_ports.comports()),'Expected COM4')
    path = root/'logs'/datetime.now().strftime('selector-%Y%m%d-%H%M%S.txt')
    print(path,flush=True)
    dev = serial.Serial(baudrate=115200,timeout=0,write_timeout=1)
    dev.dtr=dev.rts=False
    dev.port='COM4'
    stop=path.with_suffix('.stop')
    with dev, path.open('x') as f:
        gate=path.with_suffix('.arm')
        dev.break_condition=True
        print('B LOW, no handshake until armed',gate,flush=True)
        start=time.monotonic()
        while not gate.exists():
            if stop.exists() or time.monotonic()-start>200:
                dev.break_condition=False
                return
            dev.reset_input_buffer()
            time.sleep(.05)
        dev.reset_input_buffer()
        link=Bench(dev,stop)
        link.quiet_cycle=True
        link.blocks=(len(image)+rf.BLOCK-1)//rf.BLOCK
        link.load_ram_program(image,wait=180)
        dev.timeout=.35
        end=time.monotonic()+300
        last=None
        count=0
        while time.monotonic()<end and not stop.exists():
            line=dev.readline(90).strip()
            if re.fullmatch(rb'P(?: [0-9a-f]{8}){4}',line):
                text=line.decode('ascii')
                print(f'{time.monotonic():.3f} {text}',file=f,flush=True)
                if text[11:]!=last and count<80:
                    print(text,flush=True)
                    last=text[11:]
                    count+=1
    print('COM4 closed')


if __name__=='__main__':
    run()
