# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""HD2 V2 battery fitted. Send only the project's ROM greeting reply."""
import argparse
from time import perf_counter, sleep
import serial
from serial.tools.list_ports import comports
from handshake import ROM_HELLO, ROM_REPLY, ROM_NAK, ROM_ACK, rom_sign_off
from stubtool import ROM_REPEAT

CONFIRMED = 'ROM responded to delayed confirmation.'

def timed_check(port, clock=perf_counter, duration=30, after_greeting=False, pair=False, settle_ms=0, trace=None,
                greeting_consumed=False):
    start = clock()
    deadline = start + duration
    due = start
    window = b''
    seen = greeting_consumed
    sent = 0
    other = 0
    state = 'startup'
    if after_greeting:
        first = ROM_REPLY * (2 if pair else 1)
        while clock() < start + 180:
            b = port.read(1)
            if not b:
                continue
            window = (window+b)[-4:]
            if rom_sign_off(window):
                return 'Handoff without greeting. No reply sent.'
            if window == ROM_HELLO:
                received = clock()
                port.break_condition = False
                if settle_ms:
                    sleep(settle_ms / 1000)
                    if port.in_waiting or clock()-received > 0.045:
                        return 'Input pending or late after release. No reply sent.'
                if port.write(first) != len(first):
                    raise IOError('Incomplete greeting reply')
                queued = clock()
                sent = 2 if pair else 1
                seen = True
                window = b''
                due = queued + ROM_REPEAT
                deadline = received + 0.16
                print(f'Greeting at {received-start:.6f}s. First write ({sent} replies) queued in {(queued-received)*1000:.3f} ms.', flush=True)
                break
        else:
            return 'No greeting. No reply sent.'
    while clock() < deadline:
        if clock() >= due and not port.in_waiting:
            writing = clock()
            if port.write(ROM_REPLY) != len(ROM_REPLY):
                raise IOError('Incomplete greeting reply')
            sent += 1
            if trace is not None:
                trace(writing, f"TX #{sent} reply. Write returned after {(clock()-writing)*1000:.4f} ms")
            if state == 'startup':
                due = clock() + ROM_REPEAT
            else:
                state = 'checking'
                deadline = clock() + 0.4
                due = deadline
                print('Sent one delayed confirmation reply.', flush=True)
        b = port.read(1)
        if not b:
            continue
        window = (window + b)[-4:]
        now = clock()
        if trace is not None:
            trace(now, f"RX {b.hex()}")
        if rom_sign_off(window):
            return f'{now-start:.6f}s firmware handoff. Stopped.'
        if window == ROM_HELLO:
            if seen or state != 'startup':
                return 'Another greeting. Stopping on restart.'
            seen = True
            print(f'{now-start:.3f}s ROM greeting received.', flush=True)
            deadline = min(deadline, now + 0.16)
        elif window in (ROM_NAK, ROM_ACK):
            label = 'NAK' if window == ROM_NAK else 'ACK'
            print(f'{now-start:.3f}s {label} after {sent} replies.', flush=True)
            if not seen or window != ROM_NAK:
                return 'Unexpected acknowledgement or missing greeting. Stopped.'
            if state == 'checking':
                return CONFIRMED
            if state == 'startup':
                state = 'quiet'
                due = now + 1.5
                deadline = due + 0.5
        elif window != ROM_REPLY:
            other += 1
            if other >= 32:
                return 'Unrecognized traffic. Stopped.'
            continue
        window = b''
        other = 0
    return f'No confirmed handshake. Greeting seen: {seen}. Replies sent: {sent}.'


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--low-start', action='store_true', help='Hold B low until a complete ROM greeting')
    parser.add_argument('--pair', action='store_true', help='Queue two greeting replies in the first write')
    parser.add_argument('--settle-ms', type=int, choices=range(0,31), default=0)
    args = parser.parse_args()
    if (args.pair or args.settle_ms) and not args.low_start:
        parser.error('--pair and --settle-ms require --low-start')
    if not any((p.device,p.vid,p.pid) == ('COM4',0x1a86,0x7523) for p in comports()):
        raise SystemExit('Expected CH340 on COM4')
    port = serial.Serial(baudrate=115200, timeout=0.001, write_timeout=0.2)
    port.dtr = port.rts = False
    port.port = 'COM4'
    with port:
        try:
            if args.low_start:
                port.break_condition = True
            port.reset_input_buffer()
            print('READY COM4. B low until greeting.' if args.low_start else 'READY COM4. Timed replies only for up to 30 seconds.', flush=True)
            result = timed_check(port, after_greeting=args.low_start, pair=args.pair, settle_ms=args.settle_ms)
        finally:
            if port.break_condition:
                port.break_condition = False
    print(result, 'COM4 closed.')
