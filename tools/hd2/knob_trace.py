# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""HD2 knob-cycle capture. Receive only unless --early-reply is selected."""
import argparse
import ctypes
from datetime import datetime
from pathlib import Path
from time import perf_counter_ns as ns, sleep
import serial
from serial import win32
from serial.tools.list_ports import comports
from handshake import ROM_HELLO, rom_sign_off
from timed_handshake import timed_check, CONFIRMED


class Startup:
    """Require a shutdown burst, quiet time, then an isolated zero."""
    def __init__(self, cold_since=None):
        self.last = cold_since
        self.cold = cold_since is not None
        self.burst = b""
        self.marker = None

    def feed(self, t, data):
        dt = 0 if self.last is None else t-self.last
        shutdown = (len(self.burst)==3 and self.burst[0] in (0x50, 0x51)
                    and self.burst[1] in (0x80, 0x81) and self.burst[2]==0)
        self.marker = t if (shutdown or self.cold) and dt >= 2_000_000_000 and data==b"\0" else None
        self.cold = False
        self.burst = (self.burst if dt < 20_000_000 else b"") + data
        self.last = t

    def ready(self, t):
        return self.marker is not None and 2_000_000 <= t-self.marker < 20_000_000


def capture(port, baud, stop, log, seconds=180, early=False, cold=False, quiet_cycle=False):
    if early and baud != 115200:
        raise ValueError("Handshake requires 115200 baud")
    handle = port._port_handle
    errors, status, modem = win32.DWORD(), win32.COMSTAT(), win32.DWORD()
    err, stat, lines = map(ctypes.byref, (errors, status, modem))
    start = ns()
    if not win32.SetCommBreak(handle):
        raise ctypes.WinError()
    armed = ns()
    startup = Startup(armed if cold else None)
    held = True
    confirmed = False
    try:
        if quiet_cycle:
            log("READY B LOW. Turn the knob OFF for 15 seconds, then ON once. Leave cable and battery attached.")
            last = ns()
            while ns()-last < 2_000_000_000:
                if stop.exists() or ns()-armed > 120_000_000_000:
                    return False
                if port.in_waiting:
                    port.read(port.in_waiting)
                    last = ns()
                sleep(.001)
            startup = Startup(last)
            log("Quiet interval detected. Waiting for an isolated startup zero.")
        mode = "early greeting replies enabled" if early else "receive only"
        log(f"BREAK call {(armed-start)/1e6:.4f} ms. READY {baud} 8N1. B LOW, {mode}. Stop file {stop}")
        deadline = armed + int(seconds*1e9)
        window = b""
        hello = None
        last_modem = None
        previous = ns()
        last_stop = previous
        gaps = []
        events = []
        count = 0
        next_report = previous + 1_000_000_000
        while previous < deadline:
            if not win32.ClearCommError(handle, err, stat):
                raise ctypes.WinError()
            now = ns()
            gap = now - previous
            previous = now
            gaps.append(gap)
            if errors.value:
                early = False
                flags = [name for name in ("CE_RXOVER", "CE_OVERRUN", "CE_RXPARITY", "CE_FRAME", "CE_BREAK")
                         if errors.value & getattr(win32, name)]
                events.append((now, f"Win32 flags {errors.value:#x} {flags}, poll gap {gap/1e6:.4f} ms"))
            if status.cbInQue:
                b = port.read(min(status.cbInQue, 128))
                end = ns()
                count += len(b)
                bare_greeting = (early and quiet_cycle and b == ROM_HELLO and
                                 (now-startup.last >= 2_000_000_000 or
                                  (startup.burst == b"\0" and 50_000_000 <= now-startup.last <= 140_000_000)))
                # A stray byte after battery insertion used to disarm all later markers.
                if early and quiet_cycle and b == b"\0" and now-startup.last >= 2_000_000_000:
                    startup.cold = True
                startup.feed(now,b)
                events.append((now, f"RX queue={status.cbInQue} bytes={b.hex(' ')} gap={gap/1e6:.4f} ms read={(end-now)/1e6:.4f} ms"))
                if baud == 115200:
                    for i, x in enumerate(b):
                        window = (window + bytes([x]))[-4:]
                        if window == ROM_HELLO:
                            early = False
                            hello = now
                            events.append((now, f"ROM greeting, preceding bytes={count-len(b)+i+1-4}"))
                        elif hello is not None and rom_sign_off(window):
                            events.append((now, f"Firmware handoff +{(now-hello)/1e6:.4f} ms"))
                            deadline = min(deadline, now+500_000_000)
                if bare_greeting and not stop.exists() and not port.in_waiting:
                    if not win32.ClearCommBreak(handle):
                        raise ctypes.WinError()
                    held = False
                    sleep(.003)
                    if port.in_waiting or stop.exists() or ns()-now > 20_000_000:
                        break
                    log("Isolated greeting without zero. B released. Checking ROM response.")
                    result = timed_check(port, duration=.14, greeting_consumed=True)
                    confirmed = result == CONFIRMED
                    log(result)
                    break
            elif early and startup.ready(now):
                if stop.exists() or port.in_waiting:
                    continue
                before = ns()
                if not startup.ready(before):
                    continue
                if not win32.ClearCommBreak(handle):
                    raise ctypes.WinError()
                held = False
                released = ns()
                events.append((released, f"B release +{(released-startup.marker)/1e6:.4f} ms from marker, call {(released-before)/1e6:.4f} ms"))
                def trace(t, msg):
                    events.append((round(t*1e9), msg))
                result = timed_check(port, duration=0.19, trace=trace)
                confirmed = result == CONFIRMED
                events.append((ns(), result))
                break
            if not win32.GetCommModemStatus(handle, lines):
                raise ctypes.WinError()
            if modem.value != last_modem:
                last_modem = modem.value
                events.append((ns(), f"Modem status {last_modem:#04x}"))
            if now >= next_report or now-last_stop > 250_000_000:
                last_stop = now
                if stop.exists():
                    break
                if now >= next_report:
                    for t, s in events:
                        log(f"{(t-armed)/1e6:13.4f} ms  {s}")
                    events.clear()
                    next_report = now+1_000_000_000
            if count >= 1024 or len(events) > 200:
                events.append((now, "Capture limit reached"))
                break
            sleep(0.00025)
        for t, s in events:
            log(f"{(t-armed)/1e6:13.4f} ms  {s}")
        gaps.sort()
        if gaps:
            phase = "RX" if held else "Before trigger RX"
            log(f"{phase}={count} TX=0 polls={len(gaps)} gap ms p50={gaps[len(gaps)//2]/1e6:.4f} p99={gaps[len(gaps)*99//100]/1e6:.4f} max={gaps[-1]/1e6:.4f}")
    finally:
        if held:
            before = ns()
            if not win32.ClearCommBreak(handle):
                raise ctypes.WinError()
            log(f"BREAK clear call {(ns()-before)/1e6:.4f} ms. B returned to idle.")
    return confirmed and not stop.exists()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--early-reply", action="store_true", help="Battery installed, running stock HD2, knob OFF then ON")
    parser.add_argument("--baud", type=int, choices=(57600, 115200, 230400, 460800, 921600), default=115200)
    args = parser.parse_args()
    if not any((p.device,p.vid,p.pid)==("COM4",0x1a86,0x7523) for p in comports()):
        raise SystemExit("Expected CH340 on COM4")
    path = Path("logs") / datetime.now().strftime("trace-%Y%m%d-%H%M%S.txt")
    path.parent.mkdir(exist_ok=True)
    print(path, flush=True)
    with path.open("x", encoding="utf-8") as f:
        def log(s):
            print(s, file=f, flush=True)
            print(s, flush=True)
        port = serial.Serial(baudrate=args.baud, timeout=0)
        port.dtr = port.rts = False
        port.port = "COM4"
        with port:
            capture(port, args.baud, path.with_suffix(".stop"), log, early=args.early_reply)
        log("COM4 closed.")


if __name__ == "__main__":
    main()
