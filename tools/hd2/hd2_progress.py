# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""HD2-only RAM monitor display. No writes to either flash device."""
from hashlib import sha256
from pathlib import Path
import struct

BASE, MAIL = 0x20000, 0x25ff0
PIN = 'df26ba3ac173b4f5bb942a4fc01ec29d7b03383d667257a68ef9409b19a224ec'
IMAGE = Path(__file__).resolve().parent/'verified/hd2-progress/screen.bin'
PREPARE, UPDATE, VERIFY, DONE, CHECK = range(5)


class Panel:
    def __init__(self, link, total):
        self.link, self.total = link, total
        self.last = None
        self.active = False

    def begin(self):
        link = self.link
        code = IMAGE.read_bytes()
        if sha256(code).hexdigest()!=PIN or BASE+len(code)>MAIL or len(code)%4:
            raise ValueError('Unexpected panel image')
        v = link.v6
        if not (v and v['load'] in (0x10000,0x44000) and v['run']==0x30000 and
                v['image']<0x10000 and v['run'] < v['bss_end'] <= v['stack_lo'] < v['stack_top'] <= 0x44000
                and v['stack_top']-v['stack_lo']-v['stack_used']>=2048 and link.max_payload>=516):
            raise ValueError('Incompatible monitor RAM layout')
        rate=link.timer_hz()
        if not 19000000 <= rate <= 96000000:
            raise ValueError('Unexpected timer frequency')
        ticks=int(rate*1.06/1000)
        for i in range(0,len(code),512):
            chunk=code[i:i+512]
            link.poke(BASE+i,chunk)
            if link.peek(BASE+i,len(chunk))!=chunk:
                raise ValueError('Panel RAM readback failed')
        clock=struct.pack('<I',ticks)
        link.poke(MAIL+4,clock)
        if link.peek(MAIL+4,4)!=clock:
            raise ValueError('Panel timer readback failed')
        self.active=True
        self.draw(PREPARE,0)
        print('HD2 panel initialized in RAM',flush=True)

    def draw(self,phase,n):
        if not 0<=phase<=CHECK or not 0<=n<=self.total<=255 or not self.total:
            raise ValueError('Invalid progress')
        if not self.active or self.last==(phase,n):
            return
        cmd=bytes([self.total,n,phase,0x49])
        self.link.poke(MAIL,cmd)
        self.link.request(4,BASE.to_bytes(4,'big')+bytes(16),retries=0,timeout=2.5)
        if self.link.peek(MAIL,4)!=cmd[:3]+b'\xb6':
            raise ValueError('Display did not acknowledge the frame')
        self.last=phase,n
        if phase==DONE:
            self.active=False
