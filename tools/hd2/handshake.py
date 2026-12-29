# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""HD2 V2 startup check. Only the greeting reply can be sent, up to three times."""
import argparse
import sys
from pathlib import Path
from time import perf_counter

import serial
from serial.tools import list_ports

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'stub'))
from stubtool import ROM_HELLO, ROM_REPLY, ROM_NAK, ROM_ACK, rom_sign_off


def check(dev, wait=180, clock=perf_counter, low_start=False, once=False, on_wait=None):
    def receive(end):
        nonlocal window
        while clock() < end:
            if on_wait is not None:
                on_wait()
            data = dev.read(1)
            if not data:
                continue
            window = (window + data)[-4:]
            if window == ROM_HELLO:
                return 'greeting'
            if rom_sign_off(window):
                return 'firmware handoff'
            if window == ROM_NAK:
                return 'NAK'
            if window == ROM_ACK:
                return 'ACK'
        return None

    window = b''
    armed = clock()
    first = receive(armed + wait)
    if first != 'greeting':
        return 'No greeting. Nothing sent. ' + (first or 'Timed out.')
    on_wait = None
    start = clock()
    if low_start:
        dev.break_condition = False
    if once:
        if dev.write(ROM_REPLY) != len(ROM_REPLY):
            raise IOError('Incomplete greeting reply')
        sent = clock()
        print(f'Greeting at +{start-armed:.3f}s. One reply queued in {(sent-start)*1000:.3f} ms.', flush=True)
        window = b''
        events = 0
        end = sent + 10
        while clock() < end:
            event = receive(end)
            if event is None:
                break
            events += 1
            print(f'+{clock()-start:.6f}s  {event}', flush=True)
        return f'10 seconds of listening complete. Recognized follow-up events: {events}. No further writes.'
    for attempt, interval in enumerate((0.12, 1.5, 1.95)):
        if dev.write(ROM_REPLY) != len(ROM_REPLY):
            raise IOError('Incomplete greeting reply')
        print(f'{clock()-start:.6f}s  Greeting reply {attempt+1} sent', flush=True)
        result = None
        for_end = start + interval
        while clock() < for_end:
            event = receive(for_end)
            if event is None:
                break
            print(f'{clock()-start:.6f}s  {event}', flush=True)
            if event == 'greeting':
                return 'New greeting during handshake. Stopped.'
            if event == 'firmware handoff':
                return 'ROM handed off to firmware. Stopped.'
            result = event
        # The first reply can be silent. The ROM normally rejects a duplicate.
        if attempt and result is None:
            return f'No response to repeat {attempt}. Continued responsiveness unconfirmed.'
    return 'Both repeated replies received responses, including at 1.5 seconds.'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--low-start', action='store_true',
                        help='Hold TX low until the exact greeting. Requires the battery installed.')
    parser.add_argument('--once', action='store_true', help='Reply once, then listen silently for 10 seconds.')
    args = parser.parse_args()
    if not any((p.device, p.vid, p.pid) == ('COM4', 0x1a86, 0x7523) for p in list_ports.comports()):
        raise SystemExit('CH340 missing on COM4')
    dev = serial.Serial(baudrate=115200, timeout=0.01, write_timeout=0.2)
    dev.dtr = dev.rts = False
    dev.port = 'COM4'
    with dev:
        try:
            if args.low_start:
                dev.break_condition = True
            dev.reset_input_buffer()
            print('READY COM4. Handshake only. Battery installed. No added delay. TX low:', dev.break_condition, flush=True)
            outcome = check(dev, low_start=args.low_start, once=args.once)
        finally:
            if dev.break_condition:
                dev.break_condition = False
    print(outcome, 'COM4 closed.')


if __name__ == '__main__':
    main()
