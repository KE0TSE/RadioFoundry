# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Windows HD2 V2 bench test. Listen by default or load the verified LCD/keypad RAM probe."""
import argparse
import hashlib
from pathlib import Path
import sys
import time

import serial
from serial.tools import list_ports

root = Path(__file__).resolve().parent
project = root.parents[1]
loader = project / 'stub' / 'stubtool.py'
digest = 'ea84ea30b23de55688ca248816f9ef7f8af5d673d73ac21dcaab48480cfaad87'
if hashlib.sha256(loader.read_bytes().replace(b'\r\n', b'\n')).hexdigest() != digest:
    raise SystemExit('Review the changed RadioFoundry loader before using it.')
sys.path.insert(0, str(loader.parent))
sys.path.insert(0, str(project / 'boards' / 'hd2' / 'bringup'))
import stubtool as rf
import run as hd2


class RestartDuringFirstBlock(Exception):
    """The loader received a new boot greeting instead of the first ACK."""


class Link(rf.Radio):
    """Observe the upstream loader without running its board setup or flasher."""
    def __init__(self, port):
        super().__init__(port, log=self.note, cable='CH340')
        self.count = 0
        self.start_ack = False
        self.heard = False
        self.notes = []
        self.restart = False

    def note(self, msg):
        self.notes.append((time.perf_counter(), msg))

    def wait_for_radio(self, wait, slow=False):
        # Only reply to the exact greeting, never send speculative startup bytes.
        if slow:
            raise ValueError('Passive greeting detection required')
        if self.restart:
            self.restart = False
            return False  # The new greeting was already consumed. Reply immediately.
        if self.port.timed:
            self.note('Using the project slow-cable handshake')
            try:
                return super().wait_for_radio(wait, True)
            finally:
                self.heard = self.port.greeted
        result = super().wait_for_radio(wait, False)
        self.heard = True
        self.note('Boot ROM greeting received')
        if not self.port.stabilize:
            return result
        # The HD2 on this cable can emit a second greeting ~195 ms later.
        # Do not begin a RAM block during this interval. Reply only to an
        # exact greeting, and abandon the transfer on a firmware handoff.
        for attempt in range(4):
            self.port.write(rf.ROM_REPLY)
            deadline = time.perf_counter() + 0.35
            last = b''
            while time.perf_counter() < deadline:
                data = self.port.read(1)
                if not data:
                    continue
                last = (last + data)[-4:]
                if rf.rom_sign_off(last):
                    raise rf.DumpError('Firmware handoff before block 0')
                if last == rf.ROM_HELLO:
                    self.note('New greeting, restarting quiet interval')
                    break
            else:
                return True
        raise rf.DumpError('Repeated startup, no stable window')

    def rom_ack(self, sent, timeout):
        self.port.watch_restart = self.count == 0 and rf.ROM_HELLO not in sent
        try:
            ok, got = super().rom_ack(sent, timeout)
        finally:
            self.port.watch_restart = False
        if ok:
            if len(sent) > rf.BLOCK:
                self.count += 1
                if self.count == 1:
                    self.note('First RAM block acknowledged')
            else:
                self.start_ack = True
                self.note('RAM start acknowledged')
        return ok, got

    def check(self, seconds):
        image = hd2.read_probe(root / 'verified' / 'hd2-ram-probe.bin')
        if hashlib.sha256(image).hexdigest() != '40e3c4ffe0682afca93babadfbf4a93d8106fc8a722cb6e371c63436e875a7b1':
            raise ValueError('Probe differs from the verified HD2 V2 build')
        for trial in range(3):
            try:
                self.load_ram_program(image, wait=seconds)
                break
            except RestartDuringFirstBlock:
                if trial == 2:
                    raise rf.DumpError('Three restarts at block zero. Stopping.')
                self.note('ROM greeted again during first block, restarting the RAM transfer')
                self.restart = True
        if not self.start_ack or self.count != 14:
            raise rf.DumpError('Incomplete RAM transfer')

    def observe(self):
        deadline = time.perf_counter() + 25
        received = bytearray()
        self.port.timeout = 0.1
        while time.perf_counter() < deadline:
            part = self.port.read(max(1, min(256, self.port.in_waiting)))
            if part:
                received.extend(part)
                print(part.decode('ascii', 'backslashreplace'), end='', flush=True)
        if hd2.IMAGE_ID[:-1] not in received or hd2.DISPLAY_READY not in received:
            raise rf.DumpError('Missing HD2 identification or LCD confirmation')


class Trace:
    def __init__(self, port):
        self.port = port
        self.rx = self.tx = 0
        self.first = bytearray()
        self.tail = b''
        self.events = []
        self.stabilize = False
        self.live = False
        self.watch_restart = False
        self.timed = False
        self.greeted = False
        self.paced = False
        self.started = time.perf_counter()

    def __getattr__(self, key):
        return getattr(self.port, key)

    @property
    def timeout(self):
        return self.port.timeout

    @timeout.setter
    def timeout(self, val):
        self.port.timeout = val

    def read(self, size):
        data = self.port.read(size)
        if data:
            self.tail = (self.tail + data)[-4:]
            if self.timed and self.tail == rf.ROM_HELLO:
                self.greeted = True
                self.events.append((time.perf_counter(), 'ROM greeting during timed replies'))
            if self.live and not self.rx:
                print(f'{(time.perf_counter()-self.started)*1000:.2f} ms first RX {data[0]:02x}', flush=True)
            if len(self.first) < 24:
                self.events.append((time.perf_counter(), f'RX {data[:8].hex(" ")}'))
                self.first.extend(data[:24-len(self.first)])
            self.rx += len(data)
            if self.watch_restart and self.tail == rf.ROM_HELLO:
                raise RestartDuringFirstBlock()
        return data

    def write(self, data):
        if self.timed and data == rf.ROM_REPLY:
            if not self.tx:
                self.events.append((time.perf_counter(), 'Started timed greeting replies'))
        elif not self.tx or data == rf.ROM_REPLY:
            if self.tail != rf.ROM_HELLO or data != rf.ROM_REPLY:
                raise ValueError('No clean startup greeting')
            self.events.append((time.perf_counter(), 'TX greeting reply'))
        if self.paced and len(data) == rf.BLOCK + 12:
            self.events.append((time.perf_counter(), 'Sending RAM block in 16-byte bursts'))
            for offset in range(0, len(data), 16):
                if offset:
                    time.sleep(0.003)
                chunk = data[offset:offset+16]
                written = self.port.write(chunk)
                if written is not None and written != len(chunk):
                    raise OSError('Short serial write')
            n = len(data)
        else:
            n = self.port.write(data)
        self.tail = b''
        self.tx += len(data) if n is None else n
        if self.live and data == rf.ROM_REPLY and not self.timed:
            print(f'{(time.perf_counter()-self.started)*1000:.2f} ms greeting received, reply queued', flush=True)
        return n


def simulate():
    for scenario in ({}, {'rom_echo': True}, {'rom_late': True}):
        fake = rf.FakeRadio({}, stub_len=3584, **scenario)
        link = Link(Trace(fake))
        try:
            link.check(1)
            assert not scenario.get('rom_late') and link.count == 14
        except rf.DumpError:
            assert scenario.get('rom_late') and not fake.loaded
        assert not (fake.configs or fake.pokes or fake.writes or fake.errors)
    fake = rf.FakeRadio({})
    fake.out = bytearray(rf.ROM_GAVE_UP)
    port = Trace(fake)
    try:
        Link(port).check(1)
    except rf.DumpError:
        assert port.tx == 0 and not fake.loaded
    else:
        raise AssertionError('A firmware handoff alone cannot authorize a RAM transfer')
    fake = rf.FakeRadio({}, stub_len=3584)
    fake.out.extend(rf.ROM_HELLO)
    port = Trace(fake)
    port.stabilize = True
    link = Link(port)
    link.check(1)
    assert link.count == 14 and port.tx == 2*4 + 14*268 + 8
    assert not (fake.configs or fake.pokes or fake.writes or fake.errors)
    class ResetOnce(rf.FakeRadio):
        reset = False
        def write(self, frame):
            if len(frame) > rf.BLOCK and not self.reset:
                self.reset = True
                self.rom_taken = False
                self.out.extend(b'\xfc\xb1\x01\x34' + rf.ROM_HELLO)
                return len(frame)
            return super().write(frame)

    fake = ResetOnce({}, stub_len=3584)
    port = Trace(fake)
    link = Link(port)
    link.check(1)
    assert fake.reset and link.count == 14 and port.tx == 2*4 + 15*268 + 8
    assert not (fake.configs or fake.pokes or fake.writes or fake.errors)
    fake = rf.FakeRadio({}, stub_len=3584)
    port = Trace(fake)
    port.timed = port.paced = True
    link = Link(port)
    link.check(2)
    assert link.heard and link.count == 14 and link.start_ack
    assert not (fake.configs or fake.pokes or fake.writes or fake.errors)
    print('Simulation passed: normal, echo, late reply, handoff only, double greeting, block-zero reset, timed and paced.')


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('mode', choices=['listen', 'ram', 'reboot', 'simulate'], nargs='?', default='listen')
    ap.add_argument('--seconds', type=int, default=90, choices=range(1,301), metavar='1..300')
    ap.add_argument('--stabilize', action='store_true', help='Watch for another greeting before block zero')
    ap.add_argument('--slow-cable', action='store_true', help='Timed replies. Use only with an interface verified against backfeeding and the battery installed.')
    ap.add_argument('--paced', action='store_true', help='Split each RAM packet into 16-byte writes')
    ap.add_argument('--lines', choices=['default', 'off', 'dtr', 'rts'], default='default',
                    help='Serial control signals. This does not disconnect TX.')
    args = ap.parse_args()
    if args.slow_cable and (args.mode != 'ram' or args.stabilize or args.seconds > 60):
        ap.error('Timed mode is only for RAM at cold power-on, max 60 seconds')
    if args.mode == 'simulate':
        simulate()
        return 0
    print('Bench warning: this cable produced ROM traffic with the battery out. '
          'Keep the battery installed and verify isolation before testing at power-on.', flush=True)
    if not any((p.device, p.vid, p.pid) == ('COM4', 0x1a86, 0x7523) for p in list_ports.comports()):
        raise SystemExit('Expected CH340 on COM4')
    dev = serial.Serial(baudrate=115200, timeout=0.1, write_timeout=1)
    dev.dtr = args.lines in ('default', 'dtr')
    dev.rts = args.lines in ('default', 'rts')
    dev.port = 'COM4'
    with dev:
        if args.mode == 'reboot':
            version = hd2.stock_version(dev)
            if version != 'HD-GPS-HD2PA-C7000-V2.1.3-GPS.bin':
                raise SystemExit('Unexpected device, stopping')
            print('Stock version:', version, flush=True)
        port = Trace(dev)
        port.live = True
        port.timed = args.slow_cable
        port.paced = args.paced
        port.stabilize = args.stabilize and args.mode != 'listen'
        link = Link(port)
        print(f'READY {args.mode} COM4 115200 8N1 DTR={dev.dtr} RTS={dev.rts} for {args.seconds}s', flush=True)
        try:
            if args.mode == 'listen':
                link.wait_for_radio(args.seconds)
                link.note('Next bytes: ' + link.read_exact(16, 0.25).hex(' '))
            else:
                if args.mode == 'reboot':
                    hd2.reboot_stock(dev, listen_for_rom=True)
                    link.note('Switched from stock to ROM speed')
                link.check(args.seconds)
                link.observe()
        except (OSError, rf.DumpError, ValueError) as e:
            link.note(f'STOP: {e}')
            return 1
        finally:
            for when, msg in sorted(link.notes + port.events, key=lambda e: e[0]):
                print(f'{(when-port.started)*1000:.2f} ms  {msg}')
            print(f'RX={port.rx} loader_TX={port.tx} greeting={link.heard} RAM blocks={link.count} start_ack={link.start_ack}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
