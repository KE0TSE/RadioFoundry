# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Tune the receive-only HD2 test app without writing a channel or touching the loader."""
import argparse
import time
from hd2_status import rd, serial, list_ports

DEFAULT = 462637500


def tune(debug, hz=DEFAULT):
    if not (136000000 <= hz <= 174000000 or 400000000 <= hz <= 480000000):
        raise ValueError("Outside the HD2 test receiver bands")
    if debug.version().get("board") != "HD2-V2-GPS" or debug.view(["board"]).get("board.tx_enabled") != "0":
        raise ValueError("Expected the receive-only HD2 build")
    debug.vfo(True)
    time.sleep(.3)
    debug.dmr_fields(mode="fm")
    time.sleep(.3)
    debug.vfo_set(hz)
    time.sleep(.35)
    debug.bandwidth(False)
    time.sleep(.3)
    debug.tone(2, "none", 0)
    for _ in range(10):
        time.sleep(.25)
        row = debug.view(["core", "board"])
        if (row.get("vfo"), row.get("mode"), row.get("rx_hz")) != ("1", "fm", str(hz)):
            continue
        if row.get("board.rx_hz") == str(hz) and row.get("board.rf_valid") == "1":
            return row
    raise RuntimeError(f"Could not verify tuning. VFO {row.get('rx_hz')}, chip {row.get('board.rx_hz')}, "
                       f"valid {row.get('board.rf_valid')}, step {row.get('board.rf_step')}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tune", action="store_true", required=True)
    parser.add_argument("--hz", type=int, default=DEFAULT)
    args = parser.parse_args()
    if not any((p.device, p.vid, p.pid) == ("COM4", 0x1a86, 0x7523) for p in list_ports.comports()):
        raise SystemExit("Expected CH340 on COM4")
    port = serial.Serial(baudrate=115200, timeout=.05, write_timeout=.5)
    port.dtr = port.rts = False
    port.port = "COM4"
    with port:
        result = tune(rd.DebugLink("COM4", timeout=1.5, s=port), args.hz)
        print({k:v for k,v in result.items() if k in ("vfo","mode","rx_hz","bw","squelch","monitor")
               or k.startswith(("board.rf_", "board.audio_", "board.rx_", "board.tx_"))})
