# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""HD2 V2 GPS bench application. No arguments verifies and stages locally, without serial access."""
import argparse
import hd2_codec
import hd2_progress as lcd
import json
import time
from hashlib import sha256
from zlib import crc32

from hd2_trial_tool import (APP, VERSION, MEM, CHIP, S, Bench, inputs, need, root,
                            layout, rf, serial, list_ports, STOCK)

BUILD = root/'verified/hd2-layout'
OUTPUT = root/'verified/hd2-app-test'
NAME = 'RadioFoundry-HD2-V2-GPS-test14-offset-D000.bin'
DIGEST = '2c2a8dbf7f105063ac57f7b858044971f0a4e3e4dd4971529791583097d177ee'
SIZE = 368044
END = 0x67000
BODY = range(APP+S, END, S)
ALL = range(APP, END, S)


BUILD_ID = 'test14'
BENCH = {
    'test15': (371112, 'd7988510a5d6967c0dd08a73bbcd50227e6c9b12e014596a238aa2cb738bb3ca'),
    'test16': (371436, 'f219b3ee37eb80c9b80d9e15d5db013d096c97ab79098e7fd16a08c992297b07'),
    'test17': (371152, '4a8c69f6b3117e38fc1a9335d22a0d3c4fa65765450867503eb528b3895d9b07'),
    'test18': (371348, '1cf09b0399c81123baa7af0f221f568b0f3ac7afaeee79d14b2da4558de62c49'),
    'test19': (376844, '263f9dfc2a24c0d5e6e8e8354a4f5de24226c52d9ecd8708e592bed352d126f0'),
}


def select_bench(version):
    """Use a separate pinned image and staging area. Test 14 stays intact."""
    global BUILD_ID, BUILD, OUTPUT, NAME, DIGEST, SIZE, END, BODY, ALL
    SIZE, DIGEST = BENCH[version]
    BUILD_ID = version
    BUILD = root/f'verified/hd2-{version}'
    OUTPUT = BUILD/'stage'
    NAME = f'RadioFoundry-HD2-V2-GPS-{version}-offset-D000.bin'
    END = 0x6a000 if version == 'test19' else 0x68000
    BODY = range(APP+S, END, S)
    ALL = range(APP, END, S)


def digest(data):
    return sha256(data).hexdigest()


def payload():
    """Only accept the reproducible test ELF and independently extracted load bytes."""
    elf = (BUILD/'rfoundry_hd2.elf').read_bytes()
    audit = json.loads((BUILD/'placement.json').read_text(encoding='utf-8-sig'))
    info = layout.inspect(elf)
    need(audit['offline_placement_match'] and audit['elf_sha256']==info['elf_sha256'],
         'Layout audit stale')
    need(int(info['entry'],16)==layout.BASE+APP and int(info['end_exclusive'],16)==layout.BASE+APP+SIZE,
         'Wrong application bounds')
    data = (BUILD/'application-only.bin').read_bytes()
    need(digest(data)==DIGEST and len(data)==SIZE, 'Unrecognized application')
    header = layout.ELF.unpack_from(elf)
    cursor = 0
    for i in range(header[10]):
        typ, offset, _, addr, size, *_ = layout.PH.unpack_from(elf,header[5]+i*header[9])
        if typ==1 and size:
            need(addr==layout.BASE+APP+cursor and data[cursor:cursor+size]==elf[offset:offset+size],
                 'ELF segment mismatch')
            cursor += size
    need(cursor==SIZE and APP+(SIZE+S-1)//S*S==END and END<=0x6f000, 'Wrong sector layout')
    need(b'HD2-V2-GPS\0' in data, 'Unexpected board name')
    return data


def stage():
    stock, trial = inputs(True)
    data = payload()
    padded = data.ljust(END-APP,b'\xff')
    doc = dict(board='Ailunce HD2 V2 GPS', build=BUILD_ID, application=NAME,
               format='Unpadded application only. Use the HD2 bench tool. Never load at offset zero.',
               entry=hex(layout.BASE+APP), offset=hex(APP), bytes=len(data), sha256=digest(data),
               first_untouched_offset=hex(END), sector_bytes=S, sectors=len(ALL),
               padding_ff=len(padded)-len(data), padded_sha256=digest(padded),
               initial_diagnostic_sector_sha256=digest(trial),
               original_version_sector_sha256=digest(stock[VERSION:APP]),
               codec=hd2_codec.audit(stock,data),
               enabled=['FM gain 10/16 in Settings > Sound, PCM key tones, diagnostics audio modes 1-9 (9 default) and debounced switch','FM gain and squelch adjustment','462.6375 MHz analog FM narrow RX bench channel','PLL lock diagnostics','Display','Keypad','RadioFoundry menus','UART0 debug link','UART2 GPS',
                        'PTB6/PTB5 channel selector','RadioFoundry running-app stub entry'],
               requires_hardware_test=['Knob power handling','FM receive and speaker','CTCSS/DCS receive','DMR calls, SMS and voice receive',
                                       'GPS fix and satellite view','Channel selector','Runtime update entry'],
               unavailable=['RF transmission','Persistent settings','Calibrated battery meter'])
    if BUILD_ID in BENCH:
        if BUILD_ID in ('test17', 'test18', 'test19'):
            doc['enabled'].append('Physical PTT, four unmeasured FM levels, TX timeout off by default')
            if BUILD_ID in ('test18', 'test19'):
                doc['enabled'].append('Retune after PTT, session-only power saving and four-level Quick Power')
            if BUILD_ID == 'test19':
                doc['enabled'].append('Clear conventional P25 Phase 1 and DMR voice receive, digital TX disabled')
                doc['requires_hardware_test'].append('P25 Phase 1 and DMR voice on live signals')
                doc['unavailable'].append('P25 TX, trunking and Phase 2')
        else:
            doc['enabled'].append('Single-attempt narrow FM TX bench mode, locked at startup')
        if BUILD_ID == 'test16':
            doc['enabled'].append('Four unmeasured FM drive levels, radio and host selection must match')
        doc['requires_hardware_test'].append('RF power, frequency, deviation and return to receive')
        doc['unavailable'][0] = 'Calibrated TX power and DMR TX'
    OUTPUT.mkdir(parents=True,exist_ok=True)
    (OUTPUT/NAME).write_bytes(data)
    (OUTPUT/'manifest.json').write_text(json.dumps(doc,indent=2)+'\n',encoding='ascii')
    need((OUTPUT/NAME).read_bytes()==data, 'Output mismatch')
    return doc


def readback(link, start, count):
    out = bytearray()
    for frame in link.sectors(MEM,start,count,compress=False):
        data = link.unpack(*frame)
        need(data is not None and len(data)==S, 'Invalid readback')
        out.extend(data)
    need(len(out)==count*S,'Short readback')
    return bytes(out)


def check_recovery(link, stock):
    """Confirm the chip, the boot area and the stock label without reading the app."""
    need(link.jedec(MEM)==CHIP, 'Wrong chip')
    sums = link.sums(MEM,0,VERSION//S)
    need(len(sums)==VERSION//S and all(c==crc32(stock[i*S:(i+1)*S])
         for i,(c,_) in enumerate(sums)), 'Unexpected boot area')
    need(readback(link,VERSION,1)==stock[VERSION:APP], 'Version record changed')


def check_voice(link, stock):
    """Only read stock dependencies outside the application area, never the bytes being replaced."""
    for offset,length in hd2_codec.WINDOWS:
        start = offset//S*S
        need(start>=END,'Voice data would be overwritten')
        for a in range(start,offset+length,8*S):
            n = min(8,(offset+length-a+S-1)//S)
            need(readback(link,a,n)==stock[a:a+n*S], 'Stock codec or table sectors differ')
    print('Original voice code and table sectors matched.',flush=True)


def show(link,phase,n):
    panel = getattr(link,'hd2_panel',None)
    if panel is not None and panel.active:
        try:
            panel.draw(phase,n)
        except (OSError,rf.DumpError,ValueError) as exc:
            # Screen traffic is optional. Never retry a CALL or a write because of it.
            panel.active = False
            print('Progress screen stopped:',exc,flush=True)
            link.hello(retries=0)
            need(link.v6 and link.v6['run']==0x30000 and link.sector_op,'RAM monitor lost')


def check_all(link, stock, expected=None):
    """Full verification for inspection, rollback and final readback."""
    need(link.jedec(MEM)==CHIP, 'Wrong chip')
    actual = {}
    for addr in range(0,len(stock),rf.WINDOW*S):
        n = min(rf.WINDOW,(len(stock)-addr)//S)
        sums = link.sums(MEM,addr,n)
        need(len(sums)==n,'Short flash scan')
        for i,(checksum,_) in enumerate(sums):
            a = addr+i*S
            if a not in ALL:
                need(checksum==crc32(stock[a:a+S]), f'Unexpected difference outside application at {a:#x}')
            actual[a] = checksum
    sectors = {}
    if expected is not None:
        show(link,lcd.VERIFY,0)
    for start in range(VERSION,END,8*S):
        n = min(8,(END-start)//S)
        raw = readback(link,start,n)
        for i in range(n):
            a = start+i*S
            sectors[a] = raw[i*S:(i+1)*S]
            need(crc32(sectors[a])==actual[a],f'Unstable read at {a:#x}')
            if expected is not None:
                want = stock[VERSION:APP] if a==VERSION else expected[a]
                need(sectors[a]==want, f'Final readback mismatch at {a:#x}')
        if expected is not None:
            show(link,lcd.VERIFY,len(sectors)-1)
    need(sectors.pop(VERSION)==stock[VERSION:APP], 'Version record changed')
    return sectors


def write_one(link, addr, data):
    need(addr in ALL and len(data)==S, 'Refusing write outside the application')
    need(not link.stop.exists(), 'Stopped between sector operations')
    need(link.jedec(MEM)==CHIP, 'Program chip ID changed')
    link.check_writable()
    link.check_write_range(MEM,addr,addr+S,app=True)
    check = link.write_sector(MEM,addr,data)
    need(check==crc32(data),f'Sector CRC mismatch at {addr:#x}')
    need(readback(link,addr,1)==data,f'Byte mismatch at {addr:#x}')


def transfer(link, stock, trial, data, mode):
    need(mode in ('install','restore','inspect'), 'Unsupported mode')
    need(len(stock)==2<<20 and digest(stock)==STOCK['program'] and rf.SECTOR==S,'Incorrect baseline')
    need(digest(data)==DIGEST and len(data)==SIZE and len(trial)==S and
         digest(trial)=='08247cacff83f49db8a983b824226682871312fd5715a994cc757f21b7448749',
         'Incorrect test payload')
    need(link.v6 and link.sector_op and link.configured==rf.GENERIC, 'Wrong stub')
    padded = data.ljust(END-APP,b'\xff')
    original = {a:stock[a:a+S] for a in ALL}
    app = {a:padded[a-APP:a-APP+S] for a in ALL}
    if mode=='install':
        hd2_codec.audit(stock,data)
        check_recovery(link,stock)
        check_voice(link,stock)
        print('Chip, boot area and version record matched. No application pre-read.',flush=True)
        current = {}
    else:
        current = check_all(link,stock)
        print('Stock sectors',sum(current[a]==original[a] for a in ALL),
              'test sectors',sum(current[a]==app[a] for a in ALL),flush=True)
        if mode=='inspect':
            return
    target = app if mode=='install' else original
    if current==target:
        print('Already verified. No write.')
        return
    link.check_writable()
    link.check_write_range(MEM,APP,END,app=True)
    link.check_link()
    need(link.retried==0 and link.jedec(MEM)==CHIP, 'Unstable link')
    # Keep the standalone display test at the entry until all other sectors are verified.
    show(link,lcd.UPDATE,0)
    if current.get(APP)!=trial:
        write_one(link,APP,trial)
        current[APP] = trial
    print('Standalone entry verified. Writing application body.',flush=True)
    for index,a in enumerate(BODY,1):
        if current.get(a)!=target[a]:
            write_one(link,a,target[a])
            current[a] = target[a]
        show(link,lcd.UPDATE,index)
        if index%8==0 or index==len(BODY):
            print(f'Body {index}/{len(BODY)} verified',flush=True)
    check_recovery(link,stock)
    for start in range(APP,END,rf.WINDOW*S):
        n = min(rf.WINDOW,(END-start)//S)
        checks = link.sums(MEM,start,n)
        need(len(checks)==n and all(c==crc32(current[start+i*S]) for i,(c,_) in enumerate(checks)),
             'Body verification failed. Diagnostic entry retained.')
    print('Body and stock boundaries verified. Writing final entry.',flush=True)
    write_one(link,APP,target[APP])
    show(link,lcd.UPDATE,len(ALL))
    need(check_all(link,stock,target)==target,'Final readback failed')
    show(link,lcd.DONE,len(ALL))
    print(f'Verified all {len(ALL)} application sectors and stock label byte for byte. '
          'All remaining program CRCs match stock.',flush=True)


class RunningHD2(rf.Radio):
    """Test 09 handed the UART to the monitor at 84 MHz / (16 * 20).

    Change baud only after the running application has accepted ENTER.
    ROM startup continues to use the separate Bench path.
    """
    def find_rate(self):
        previous = self.port.baudrate
        self.port.baudrate = 262500
        time.sleep(.06)
        try:
            info = self.hello(retries=0)
        except rf.NoReply:
            self.port.baudrate = previous
            return super().find_rate()
        need(info == (8,1032) and self.v6 and self.v6['load']==0x44000 and
             self.v6['run']==0x30000 and not self.v6['board'], 'Unexpected HD2 application handoff')
        stub = rf.univ_for_board(rf.stub_univ_image(),None)
        need(self.v6['image']==len(stub) and self.peek(0x30000,128)==stub[:128],
             'Unexpected HD2 RAM monitor')
        self.log('HD2 application handed off to the verified monitor at 262500 baud')
        return info


def enter_running(radio):
    """Require a live HD2 response. Never fall through to another board or a stale monitor."""
    version = rf.debuglink_version(radio)
    need(version==(True,'HD2-V2-GPS') and rf.c7_board(version[1]) is None,
         'Expected the HD2-V2-GPS application and reviewed generic profile')
    stub = rf.univ_for_board(rf.stub_univ_image(),None)
    need(not radio.stop.exists(),'Cancelled before updater entry')
    radio.rfoundry_enter(image=stub,version=version)
    need(radio.v6 and radio.sector_op and not radio.v6['board'] and
         radio.v6['run']==rf.univ_layout(stub)[0] and radio.profile==rf.GENERIC and
         radio.configured==rf.GENERIC,'Unexpected running monitor')
    radio.retries = 0


def hold_until_ready(dev,stop,gate):
    need(not gate.exists(), 'Stale gate')
    dev.break_condition = True
    print('B LOW. Handshake inhibited until this file exists:',gate,flush=True)
    deadline = time.monotonic()+360
    try:
        while not gate.exists():
            need(not stop.exists() and time.monotonic()<deadline, 'Gate cancelled or expired')
            dev.reset_input_buffer()
            time.sleep(.05)
        need(not stop.exists(), 'Stopped before arming')
        dev.reset_input_buffer()
    except BaseException:
        dev.break_condition = False
        raise


def restart_after_verify(radio,dev):
    """Optional monitor reset. Suppress PC TX during the ROM startup window."""
    need(not radio.stop.exists(),'Stopped before reset')
    radio.reset_chip()
    try:
        dev.break_condition = True
        time.sleep(5)
    finally:
        dev.break_condition = False
    print('Reset sent. Verify application startup separately.',flush=True)


if __name__=='__main__':
    p = argparse.ArgumentParser(description=__doc__)
    builds = p.add_mutually_exclusive_group()
    for version in BENCH:
        builds.add_argument('--'+version, dest='bench', action='store_const', const=version,
                            help='Use the pinned '+version+' image and matching sector range')
    p.add_argument('--restart',action='store_true',help='Request a software reset only after a verified install or restore')
    p.add_argument('mode',nargs='?',default='stage',choices=['stage','inspect','install','restore'])
    p.add_argument('--screen',action='store_true',help='Show verified block progress on the HD2 display')
    p.add_argument('--panel-test',action='store_true',help='Read-only display rehearsal, requires inspect --running')
    startup = p.add_mutually_exclusive_group()
    startup.add_argument('--running',action='store_true',help='Enter RAM monitor from an already running HD2 Test 03 or later')
    startup.add_argument('--gate',action='store_true',help='Hold B low until the printed arm file is created')
    startup.add_argument('--cold',action='store_true',help='Cold start for recovery without a running stock app')
    startup.add_argument('--quiet-cycle',dest='cold',action='store_false',help='Default: knob cycle with B held low')
    p.set_defaults(cold=False)
    args = p.parse_args()
    if args.bench:
        select_bench(args.bench)
    if args.panel_test and (args.mode!='inspect' or not args.running or args.screen or args.restart):
        p.error('Use inspect --running --panel-test by itself')
    if args.screen and args.mode not in ('install','restore'):
        p.error('--screen requires install or restore')
    if args.restart and args.mode not in ('install','restore'):
        p.error('--restart requires an install or restore')
    if args.mode=='stage':
        print(json.dumps(stage(),indent=2))
        raise SystemExit()
    saved, diagnostic = inputs(True)
    binary = (OUTPUT/NAME).read_bytes()
    need(binary==payload(),'Staged file mismatch')
    need(any((port.device,port.vid,port.pid)==('COM4',0x1a86,0x7523)
             for port in list_ports.comports()),'Expected CH340 on COM4')
    stop = root/'logs/hd2-app.stop'
    need(not stop.exists(),'Stop requested')
    dev = serial.Serial(baudrate=115200,timeout=0,write_timeout=1)
    dev.dtr = dev.rts = False
    dev.port = 'COM4'
    if not args.cold and not args.gate and not args.running:
        print('HD2: start powered ON with battery fitted, then connect USB. Wait for B LOW.',flush=True)
    with dev:
        if args.running:
            radio = RunningHD2(dev,cable='CH340')
            radio.stop = stop
        else:
            radio = Bench(dev,stop)
        radio.cold = args.cold
        radio.quiet_cycle = not args.cold
        if args.gate:
            hold_until_ready(dev,stop,stop.with_suffix(f'.{time.time_ns()}.arm'))
        try:
            if args.running:
                enter_running(radio)
            else:
                radio.launch()
        finally:
            if args.gate:
                dev.break_condition = False
        if args.screen or args.panel_test:
            check_recovery(radio,saved)
            radio.hd2_panel = lcd.Panel(radio,len(ALL))
            radio.hd2_panel.begin()
        if args.panel_test:
            # Each count is a physically read and CRC-checked application block.
            # No erase or program command in this branch.
            for n,a in enumerate(ALL,1):
                result = radio.sums(MEM,a,1)
                need(len(result)==1 and result[0][0]==crc32(readback(radio,a,1)), 'Unstable block')
                radio.hd2_panel.draw(lcd.CHECK,n)
            radio.hd2_panel.draw(lcd.DONE,len(ALL))
            print('Panel check complete, no flash writes.',flush=True)
            time.sleep(2)
            restart_after_verify(radio,dev)
        else:
            transfer(radio,saved,diagnostic,binary,args.mode)
        if args.restart:
            restart_after_verify(radio,dev)
    print('COM4 closed.' if args.restart or args.panel_test else 'COM4 closed. RAM stub may still be running.')
