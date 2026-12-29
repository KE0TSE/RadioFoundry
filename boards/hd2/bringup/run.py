#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Load the HD2 V2 diagnostic into RAM and show its UART output."""

import argparse
from pathlib import Path
import re
import sys
import time

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "stub"))
from stubtool import DumpError, Radio, open_port  # noqa: E402

PROBE = ROOT / "build/hd2-bringup/hd2-ram-probe.bin"
ID_OFFSET = 0x100  # probe.ld
IMAGE_ID = b"RadioFoundry HD2 V2 RAM\0"
DISPLAY_READY = b"LCD initialized."
STOCK_BAUD = 120000  # CH340-compatible rate for the stock HD2 CPS connection
ROM_BAUD = 115200
STOCK_ID = re.compile(rb"HD-(?:GPS-)?HD2PA-C7000-V2\.\d+(?:\.\d+)*(?:-[A-Z0-9]+)*\.bin")
RAM_LIMIT = 0x7000  # leave the probe's 4 KB stack in its 32 KB RAM region


def read_probe(path):
    image = path.read_bytes()
    if len(image) > RAM_LIMIT or image[ID_OFFSET:ID_OFFSET + len(IMAGE_ID)] != IMAGE_ID:
        raise DumpError("expected the RAM-only HD2 V2 probe built by the bring-up Makefile")
    return image


def stock_version(port):
    # The stock firmware can still be emitting its startup log after the screen comes up.
    port.baudrate = STOCK_BAUD
    port.timeout = 0.1
    quiet_since = time.monotonic()
    deadline = quiet_since + 10
    while time.monotonic() < deadline:
        if port.read(max(1, min(port.in_waiting, 1024))):
            quiet_since = time.monotonic()
        elif time.monotonic() - quiet_since >= 1:
            break
    else:
        raise DumpError("the stock UART did not become quiet")

    port.write(b"GetVer")
    port.flush()
    response = bytearray()
    deadline = time.monotonic() + 2
    while time.monotonic() < deadline:
        response.extend(port.read(max(1, min(port.in_waiting, 256))))
        version = STOCK_ID.search(response)
        if version:
            return version.group().decode("ascii")
    raise DumpError("no stock HD2 V2 firmware ID received")


def reboot_stock(port, *, listen_for_rom):
    # The stock CPS END command restarts the radio (fenfir/hd2_infodump,
    # docs/protocol.md, Session teardown). Keep the port open and preserve any
    # early receive bytes when switching the UART to the boot ROM's speed.
    port.write(b"END")
    port.flush()
    if listen_for_rom:
        port.baudrate = ROM_BAUD


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", help="HD2 V2 programming cable's serial port")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--attach", action="store_true", help="query the version of a running stock HD2 V2")
    mode.add_argument("--restart-stock", action="store_true", help="restart a running stock HD2 V2 and check its version again")
    mode.add_argument("--reboot", action="store_true", help="ask a running stock HD2 V2 to reboot, then try the RAM loader")
    parser.add_argument("--slow-cable", action="store_true", help="answer the power-on loader ahead of its greeting")
    parser.add_argument("--wait", type=int, help="seconds to wait for the ROM (default: 90 at power-on, 15 at reboot)")
    parser.add_argument("--observe", type=int, default=30, help="seconds to collect the probe's UART output")
    args = parser.parse_args()
    wait = args.wait if args.wait is not None else (15 if args.reboot else 90)
    if wait <= 0 or args.observe <= 0:
        parser.error("wait and observe times must be positive")
    if args.slow_cable and (args.attach or args.restart_stock or args.reboot):
        parser.error("--slow-cable requires the radio to start powered off")

    try:
        import serial
    except ImportError:
        parser.exit(1, "Install pyserial to open the programming cable.\n")

    def log(message):
        print(message, flush=True)

    try:
        image = None if args.attach or args.restart_stock else read_probe(PROBE)
        with open_port(serial, args.port) as port:
            if args.attach or args.restart_stock or args.reboot:
                log(f"Stock firmware answered: {stock_version(port)}")
                if args.attach:
                    return
                log("Requesting a stock reboot." if args.restart_stock else
                    "Requesting a stock reboot. Waiting for the boot ROM.")
                reboot_stock(port, listen_for_rom=args.reboot)
                if args.restart_stock:
                    time.sleep(2)
                    log(f"Stock firmware answered after restart: {stock_version(port)}")
                    return
            radio = Radio(port, log=log)
            if not args.reboot:
                radio.flush_input()
                log("The RAM loader is ready. Switch the HD2 V2 on normally.")
            try:
                radio.load_ram_program(image, wait=wait, slow=args.slow_cable)
            except DumpError as error:
                if args.reboot:
                    detail = str(error).split(": radio off and cable in before the script starts", 1)[0]
                    raise DumpError(f"RAM upload after stock reboot: {detail}") from error
                raise
            deadline = time.monotonic() + args.observe
            port.timeout = 0.25
            received = bytearray()
            while time.monotonic() < deadline:
                chunk = port.read(max(1, min(port.in_waiting, 1024)))
                if chunk:
                    received.extend(chunk)
                    sys.stdout.write(chunk.decode("ascii", errors="replace"))
                    sys.stdout.flush()
            if IMAGE_ID[:-1] not in received:
                raise DumpError("the loader started the probe but its UART banner did not arrive")
            if DISPLAY_READY not in received:
                raise DumpError("the probe's UART started but the display did not finish initializing")
    except (DumpError, OSError) as error:
        parser.exit(1, f"HD2 probe: {error}\n")
    except KeyboardInterrupt:
        parser.exit(130, "\nHD2 probe stopped.\n")


if __name__ == "__main__":
    main()
