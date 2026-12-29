# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Single-sector bench test for this HD2 V2 GPS only. Default is offline."""
import argparse
from hashlib import sha256
from pathlib import Path
from zlib import crc32

from compare_hd2_captures import STOCK
from knob_trace import capture
from physical_backup import BASE, Loader, list_ports, rf, root, serial
from verify_hd2_placement import layout

MEM = 'progmem'
CHIP = bytes.fromhex('c84015')
S = 4096
VERSION, APP = 0xc000, 0xd000
TRIAL_SHA = '68734ee5e0084fde9c5d047f7faa3f5eac7e190f19cf5d94e697fb1b26b3be52'
RECOVERY = BASE/'HD2-recovery-V2.1.3-GPS'
FILES = {VERSION:'version-c000.bin', APP:'application-d000.bin'}


def need(ok, why):
    if not ok:
        raise rf.Refusal(why)


def inputs(need_trial):
    stock = (BASE/'HD2-flash-20261229-093642/program.bin').read_bytes()
    need(sha256(stock).hexdigest() == STOCK['program'], 'Stock image changed')
    for off, name in FILES.items():
        need((RECOVERY/name).read_bytes() == stock[off:off+S], 'Bad recovery file '+name)
    if not need_trial:
        return stock, None
    folder = root/'verified/hd2-trial'
    binary = (folder/'trial.bin').read_bytes()
    need(sha256(binary).hexdigest() == TRIAL_SHA and 0 < len(binary) <= S, 'Wrong trial image')
    elf = (folder/'trial.elf').read_bytes()
    report = layout.inspect(elf)
    need(int(report['entry'],16) == layout.BASE+APP, 'Wrong trial entry')
    hdr = layout.ELF.unpack_from(elf)
    pos = 0
    for i in range(hdr[10]):
        typ, offset, _, addr, size, *_ = layout.PH.unpack_from(elf, hdr[5]+i*hdr[9])
        if typ == 1 and size:
            need(addr == layout.BASE+APP+pos and elf[offset:offset+size] == binary[pos:pos+size],
                 'ELF and binary disagree')
            pos += size
    need(pos == len(binary), 'Unexpected binary tail')
    return stock, binary.ljust(S,b'\xff')


class Bench(Loader):
    """Use the project's universal RAM stub and the HD2's confirmed early handshake."""
    cold = False
    quiet_cycle = False

    def rom_ack(self, sent, timeout):
        # RadioFoundry retries a missing RAM block acknowledgement at the same address.
        # Never repeat a launch command or accept an unacknowledged block.
        ok, got = rf.Radio.rom_ack(self, sent, timeout)
        if len(sent) == 8:
            need(ok and self.count == self.blocks, 'Launch ACK missing or incomplete upload')
        elif ok:
            need(len(sent) == rf.BLOCK+12, 'Unexpected frame')
            self.count += 1
        return ok, got

    def wait_for_radio(self, wait, slow=False):
        need(not self.heard and not slow and
             capture(self.port,115200,self.stop,self.note,seconds=wait,early=True,cold=self.cold,
                     quiet_cycle=self.quiet_cycle),
             'No confirmed handshake. No upload.')
        self.heard = True
        return True

    def launch(self):
        stub = rf.univ_for_board(rf.stub_univ_image(), None)
        self.blocks = (len(stub)+rf.BLOCK-1)//rf.BLOCK
        self.start(wait=180,stub=stub)
        need(self.count == self.blocks and self.v6 and self.sector_op, 'Unexpected RAM stub')
        need(self.v6['run'] == rf.univ_layout(stub)[0] and not self.v6['board'], 'Wrong target')
        self.configure()
        need(self.profile == rf.GENERIC and self.configured == rf.GENERIC, 'Unexpected board')
        self.retries = 0


def audit(radio, stock):
    """Compare every program sector by CRC, then retrieve the two test sectors verbatim."""
    need(radio.jedec(MEM) == CHIP, 'Unexpected program chip')
    changed = set()
    for base in range(0,len(stock),rf.WINDOW*S):
        count = min(rf.WINDOW, (len(stock)-base)//S)
        sums = radio.sums(MEM,base,count)
        need(len(sums) == count,'Incomplete CRC scan')
        for i,(observed,_) in enumerate(sums):
            off = base+i*S
            if crc32(stock[off:off+S]) != observed:
                changed.add(off)
    print('Changed program sectors vs saved stock:',[hex(x) for x in sorted(changed)],flush=True)
    need(changed <= set(FILES), 'Unexpected changes beyond the two backed-up sectors')
    result = {}
    for off in FILES:
        frames = list(radio.sectors(MEM,off,1,compress=False))
        need(len(frames) == 1,'Missing readback')
        data = radio.unpack(*frames[0])
        need(data is not None and len(data)==S,'Invalid sector CRC')
        need((data != stock[off:off+S]) == (off in changed), 'Inconsistent readback')
        result[off] = bytes(data)
    return result


def operate(radio, stock, trial, mode):
    need(len(stock)==2<<20 and rf.SECTOR == S, 'Bad capacity or sector geometry')
    original = {off:stock[off:off+S] for off in FILES}
    current = audit(radio,stock)
    if mode == 'inspect':
        return
    need(mode in ('trial','restore-version','restore-stock'), 'Unknown request')
    if mode == 'trial':
        need(current == original, 'Trial requires exact stock')
        need(trial and len(trial)==S and trial != b'\xff'*S, 'Bad trial length or blank content')
        targets = {APP:trial}
    elif mode == 'restore-version':
        targets = {VERSION:original[VERSION]}
    else:
        targets = {APP:original[APP],VERSION:original[VERSION]}
    pending = [off for off in targets if current[off]!=targets[off]]
    if not pending:
        print('Already exact. No write required.')
        return
    need(radio.sector_op and radio.v6 and radio.configured == rf.GENERIC, 'Wrong stub')
    radio.check_writable()
    for off in pending:
        radio.check_write_range(MEM,off,off+S,app=True)
    radio.check_link()
    need(radio.retried == 0, 'Link retries detected. No write.')
    need(audit(radio,stock) == current,'Preflight reads differ')
    for off in pending:
        need(not radio.stop.exists(), 'Stopped before sector operation')
        need(radio.jedec(MEM)==CHIP, 'Chip ID changed')
        data = targets[off]
        need(off in FILES and len(data)==S and (mode!='trial' or off==APP), 'Invalid sector')
        radio.check_write_range(MEM,off,off+S,app=True)
        print(f'Writing and verifying one sector at {off:#x}',flush=True)
        actual = radio.write_sector(MEM,off,data)
        need(actual == crc32(data), 'Write verification failed. Keep power connected.')
        current[off] = data
        need(audit(radio,stock)==current, 'Readback mismatch. Keep power connected.')
        print(f'Byte-exact readback {off:#x} SHA-256 {sha256(data).hexdigest()}',flush=True)
    print('Verified. All other program sectors match their preflight CRCs.',flush=True)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('mode',nargs='?',default='offline',
                   choices=['offline','inspect','trial','restore-version','restore-stock'])
    p.add_argument('--cold',action='store_true',help='First isolated zero from a fully powered-off radio')
    args = p.parse_args()
    baseline, test = inputs(args.mode in ('offline','trial'))
    print('Verified original version and application sectors.',flush=True)
    if args.mode == 'offline':
        print('Trial sector',sha256(test).hexdigest())
        raise SystemExit()
    need(any((p.device,p.vid,p.pid)==('COM4',0x1a86,0x7523) for p in list_ports.comports()),
         'Expected CH340 on COM4')
    dev = serial.Serial(baudrate=115200,timeout=0,write_timeout=1)
    dev.dtr = dev.rts = False
    dev.port = 'COM4'
    stop = root/'logs/hd2-trial.stop'
    need(not stop.exists(), 'Stopped')
    with dev:
        link = Bench(dev,stop)
        link.cold = args.cold
        link.launch()
        operate(link,baseline,test,args.mode)
    print('COM4 closed. RAM stub may still be running.')
