# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""HD2 V2 read-only RAM reader host. No restore or flash modification commands."""
import argparse, hashlib, json, os, struct, time
from datetime import datetime
from pathlib import Path
from zlib import crc32
from knob_ram import KnobLink, rf, root, serial, list_ports

BLOCK=8192
IMAGE='a421073204f789a07ba6dc2a643198615fd9d6ce6dc6c76e21d608ac0bd41266'
BASE=Path(os.environ['LOCALAPPDATA'])/'RadioFoundry'/'Backups'
DATA_ID=bytes.fromhex('ef4020')


def image():
    binary=(root/'flash_reader/build/reader.bin').read_bytes()
    if (hashlib.sha256(binary).hexdigest()!=IMAGE or
            not binary[256:].startswith(b'HD2 V2 read-only v2\0')):
        raise ValueError('RAM reader image mismatch')
    return binary


class Loader(KnobLink):
    def boot(self):
        data=image()
        self.blocks=(len(data)+255)//256
        self.load_ram_program(data,wait=180)
        if self.count!=self.blocks:
            raise rf.DumpError('Incomplete IRAM upload')
        time.sleep(.2)
        rx=self.port.read(self.port.in_waiting)
        if rf.ROM_HELLO in rx or rf.rom_gave_up(rx):
            raise rf.DumpError('Restart at RAM launch')
        self.note(f'IRAM blocks={self.count}, start ACK={self.start_ack}, banner={b"read-only" in rx}')

    def rom_ack(self,sent,timeout):
        got=self.read_exact(4,timeout)
        if len(sent)==268 and got==rf.ROM_ACK:
            self.count+=1
        elif (len(sent)==8 and self.count==self.blocks and
              got not in (rf.ROM_HELLO,rf.ROM_NAK) and not rf.rom_sign_off(got)):
            self.start_ack=got==rf.ROM_ACK
            if not self.start_ack:
                self.note('Start ACK unconfirmed. Checking reader protocol, no repeat launch.')
        else:
            raise rf.DumpError(f'RAM upload stopped after {self.count} blocks')
        return True,b''


def decode(buf):
    if len(buf)==BLOCK:
        return buf
    data=bytearray()
    i=0
    while i<len(buf):
        code=buf[i]; i+=1
        if code<128:
            n=code+1
            if i+n>len(buf):
                raise ValueError('Short literal')
            data.extend(buf[i:i+n]); i+=n
        else:
            if i+2>len(buf):
                raise ValueError('Short match')
            n=code-124
            d=buf[i]+(buf[i+1]<<8); i+=2
            if d<1 or d>len(data):
                raise ValueError('Invalid match')
            if d>=n:
                data.extend(data[len(data)-d:len(data)-d+n])
            else:
                data.extend((data[-d:]*((n+d-1)//d))[:n])
        if len(data)>BLOCK:
            raise ValueError('Overflow')
    if len(data)!=BLOCK:
        raise ValueError('Short block')
    return bytes(data)


def u32(value):
    return struct.pack('<I',value)


class Wire:
    def __init__(self,dev):
        self.dev=dev
        self.errors=0
        self.rate=115200

    def packet(self,op,arg):
        q=b'H2'+op+b'\0'+u32(arg)
        if self.dev.write(q+u32(crc32(q)))!=12:
            raise IOError('Short request')
        h=self.dev.read(16)
        if len(h)!=16 or h[:3]!=b'R2'+op or h[4:8]!=q[4:8]:
            raise ValueError('Missing or invalid header')
        check,n=struct.unpack('<II',h[8:])
        if n>BLOCK:
            raise ValueError('Invalid length')
        response=self.dev.read(n+4)
        payload=response[:-4]
        if len(response)!=n+4 or u32(crc32(h+payload))!=response[-4:]:
            raise ValueError('Bad link CRC')
        if h[3]:
            raise RuntimeError(f'Reader declined {op!r} block {arg}')
        if op in (b'D',b'P'):
            payload=decode(payload)
            if crc32(payload)!=check:
                raise ValueError('Data CRC mismatch')
        elif op in (b'H',b'J'):
            if len(payload)!=3 or check!=self.rate:
                raise ValueError('Identity mismatch')
        elif payload:
            raise ValueError('Unexpected payload')
        return payload,check

    def request(self,op,arg=0,tries=4):
        for attempt in range(tries):
            try:
                return self.packet(op,arg)
            except ValueError:
                self.errors+=1
                if attempt+1==tries:
                    raise
                time.sleep(.12)
                self.dev.reset_input_buffer()

    def accelerate(self,identity):
        for rate in (750000,375000,250000,150000):
            try:
                self.packet(b'T',rate)
                time.sleep(.05)
                self.dev.baudrate=rate
                self.rate=rate
                for i in range(5):
                    if self.packet(b'H',i)[0]!=identity:
                        raise ValueError('Changed device ID')
                print('Checked serial speed',rate)
                return
            except (ValueError,serial.SerialException):
                print('Rate unavailable',rate)
                time.sleep(4.6)
                self.dev.baudrate=self.rate=115200
                self.dev.reset_input_buffer()
                if self.request(b'H')[0]!=identity:
                    raise RuntimeError('Lost reader')


def read_image(wire,folder,label,ident,size,ops):
    dest=folder/(label+'.partial')
    total=size//BLOCK
    if size%BLOCK:
        raise ValueError('Unaligned device')
    start=time.monotonic()
    print('Reading',label,ident.hex(),size,'bytes')
    with dest.open('xb') as f:
        for i in range(total):
            if (folder/'stop').exists():
                raise InterruptedError()
            block,_=wire.request(ops[:1],i)
            if label=='program' and i==0 and not block.startswith(b'thd\x0c'):
                raise RuntimeError('Program header unexpected')
            f.write(block)
            if i%128==0 or i==total-1:
                f.flush()
                print(f'{label} {i+1}/{total} read, {time.monotonic()-start:.1f}s, retries={wire.errors}')
        os.fsync(f.fileno())
    digest=hashlib.sha256()
    quarters=[]
    values=set()
    with dest.open('rb') as f:
        for i in range(total):
            if (folder/'stop').exists():
                raise InterruptedError()
            block=f.read(BLOCK)
            check=wire.request(ops[1:],i)[1]
            if check!=crc32(block) or len(block)!=BLOCK:
                raise RuntimeError(f'{label} second read disagrees at block {i}')
            values.add(check)
            digest.update(block)
            if i%(total//4)==0:
                quarters.append(hashlib.sha256())
            quarters[-1].update(block)
            if i%512==0 or i==total-1:
                print(f'{label} {i+1}/{total} rechecked, {time.monotonic()-start:.1f}s')
    if len(values)<4 or dest.stat().st_size!=size:
        raise RuntimeError('Insufficient variation or truncated file')
    quarter_hashes=[q.hexdigest() for q in quarters]
    if quarter_hashes[:2]==quarter_hashes[2:]:
        raise RuntimeError('Repeated halves, check address width')
    result=dict(chip=ident.hex(),size=size,sha256=digest.hexdigest(),quarter_hashes=quarter_hashes,
                distinct_block_crcs=len(values),check='CRC32 per 8192 bytes from independent second flash read')
    dest.rename(dest.with_suffix('.bin'))
    dest.with_suffix('.json').write_text(json.dumps(result,indent=2))
    print('Verified',label,digest.hexdigest())


def run():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--attached',action='store_true',help='Reader already running in RAM')
    parser.add_argument('--slow',action='store_true')
    parser.add_argument('--only',choices=['program','data','id'])
    args=parser.parse_args()
    if not any((p.device,p.vid,p.pid)==('COM4',0x1a86,0x7523) for p in list_ports.comports()):
        raise SystemExit('Expected CH340 on COM4')
    folder=BASE/datetime.now().strftime('HD2-flash-%Y%m%d-%H%M%S')
    folder.mkdir(parents=True)
    print(folder)
    dev=serial.Serial(baudrate=115200,timeout=0,write_timeout=.5)
    dev.dtr=dev.rts=False
    dev.port='COM4'
    with dev:
        if not args.attached:
            Loader(dev,folder/'stop').boot()
        else:
            time.sleep(.15)
            dev.reset_input_buffer()
        dev.timeout=1.1
        w=Wire(dev)
        did=w.request(b'H')[0]
        print('Data JEDEC',did.hex())
        if did!=w.request(b'H')[0]:
            raise RuntimeError('Unstable data flash ID')
        if not args.slow and args.only!='id':
            w.accelerate(did)
        if args.only!='data':
            pid=w.request(b'J')[0]
            print('Program JEDEC',pid.hex())
            if pid!=w.request(b'J')[0]:
                raise RuntimeError('Unstable program flash ID')
            if args.only=='id':
                return
            if pid[0] not in (0,255) and 0x14<=pid[2]<=0x18:
                read_image(w,folder,'program',pid,1<<pid[2],b'PQ')
            else:
                print('Unrecognized program flash. Skipped.')
        if args.only!='program':
            if did!=DATA_ID or w.request(b'H')[0]!=did:
                raise RuntimeError('Unexpected data NOR')
            read_image(w,folder,'data',did,64*1024**2,b'DV')
        if w.rate!=115200:
            w.request(b'T',115200,tries=1)
    print('COM4 closed')


if __name__=='__main__':
    run()
