# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""One HD2 knob cycle. Load the verified RAM diagnostic only on a confirmed link."""
from contextlib import redirect_stdout
from datetime import datetime
import re
import sys
import time
from hd2_link import Link, rf, hd2, root, serial, list_ports
from knob_trace import capture


class StartUnconfirmed(Exception):
    """After sending start only listen, even when the ACK is unreadable."""


def probe_evidence(data):
    if hd2.IMAGE_ID[:-1] in data and hd2.DISPLAY_READY in data:
        return 'HD2 identification and LCD initialization'
    match = re.search(rb'down ([0-9*#]|MENU|UP|DOWN|EXIT|PTT|SK1|SK2|EMERGENCY)\r\nup \1\r\n', data)
    if match:
        return 'paired key reports for ' + match[1].decode('ascii')
    return None


class Tee:
    def __init__(self, file):
        self.file = file
    def write(self, text):
        self.file.write(text)
        return sys.__stdout__.write(text)
    def flush(self):
        self.file.flush()
        sys.__stdout__.flush()


class KnobLink(Link):
    def __init__(self, port, stop):
        super().__init__(port)
        self.stop = stop
        self.prefix = b''

    def note(self, msg):
        print(msg, flush=True)

    def wait_for_radio(self, wait, slow=False):
        if self.heard or slow or not capture(self.port, 115200, self.stop, self.note,
                                             seconds=wait, early=True):
            raise rf.DumpError('No confirmed early handshake. RAM transfer skipped.')
        self.heard = True
        return True

    def flush_input(self):
        if self.stop.exists() or self.port.in_waiting:
            raise rf.DumpError('Stop requested or unexpected serial input before next frame.')

    def read_exact(self, n, timeout):
        data = super().read_exact(n, timeout)
        if n == 256 and data:
            raise rf.DumpError('Unexpected bytes before block zero: ' + data[:16].hex(' '))
        return data

    def rom_ack(self, sent, timeout):
        # On this non-echoing cable, accept only the expected four bytes.
        # Abort instead of retrying a block after a reset or late handoff.
        got = self.read_exact(4, timeout)
        if got != rf.ROM_ACK:
            if len(sent) == 8 and self.count == 14 and got not in (rf.ROM_HELLO,rf.ROM_NAK) and not rf.rom_sign_off(got):
                self.prefix = got
                raise StartUnconfirmed(got.hex(' ') or 'silence')
            raise rf.DumpError(f'After {self.count} blocks expected ACK, received {got.hex(" ") or "silence"}')
        if len(sent) == rf.BLOCK + 12:
            self.count += 1
            self.note(f'RAM block {self.count}/14 acknowledged')
        elif len(sent) == 8 and self.count == 14:
            self.start_ack = True
            self.note('RAM start acknowledged. Watching for LCD and key reports.')
        else:
            raise rf.DumpError('Unexpected RAM frame')
        return True, b''

    def observe(self, seconds=60):
        data = bytearray(self.prefix)
        self.port.timeout = 0.1
        deadline = time.monotonic()+seconds
        print('Receive only. If the color bars appear, tap 1, 2 and 3.', flush=True)
        while time.monotonic() < deadline and not self.stop.exists():
            part = self.port.read(128)
            if not part:
                continue
            data.extend(part)
            print(part.decode('ascii', 'backslashreplace'), end='', flush=True)
            if rf.ROM_HELLO in data or rf.rom_gave_up(data):
                raise rf.DumpError('Restart or firmware handoff after start.')
            if len(data) > 8192:
                break
        evidence = probe_evidence(data)
        if not evidence:
            raise rf.DumpError('Probe output unconfirmed. No repeat start sent.')
        self.note('Probe running, verified by ' + evidence)


def main():
    if not any((p.device,p.vid,p.pid)==('COM4',0x1a86,0x7523) for p in list_ports.comports()):
        raise SystemExit('Expected CH340 on COM4')
    path = root / 'logs' / datetime.now().strftime('knob-ram-%Y%m%d-%H%M%S.txt')
    print(path, flush=True)
    dev = serial.Serial(baudrate=115200,timeout=0,write_timeout=1)
    dev.dtr = dev.rts = False
    dev.port = 'COM4'
    with path.open('x', encoding='utf-8') as log, redirect_stdout(Tee(log)):
        link = KnobLink(dev,path.with_suffix('.stop'))
        try:
            with dev:
                try:
                    link.check(180)
                except StartUnconfirmed as e:
                    print('Unconfirmed start ACK:', e)
                link.observe()
        except (rf.DumpError, OSError, ValueError) as e:
            print('STOP:', e)
            return 1
        finally:
            print(f'COM4 closed. Confirmed handshake={link.heard} blocks={link.count} start ACK={link.start_ack}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
