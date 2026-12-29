# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""HD2 FM status and one-shot bench drive selection. Never send a PTT command."""
import argparse
from hd2_status import rd, serial, list_ports


LEVELS = {"xlow": (0, 96), "low": (1, 256), "med": (2, 512), "high": (3, 1024)}


def select(debug, allow_rf=False, loaded=False, level="xlow"):
    if debug.version().get("board") != "HD2-V2-GPS":
        raise ValueError("Expected HD2-V2-GPS")
    info = debug.view(["board", "core", "channel"])
    build = info.get("board.tx_build")
    if build not in ("15", "16", "17", "18", "19"):
        raise ValueError("Expected Test 15 through 19")
    if allow_rf:
        if build in ("17", "18", "19"):
            raise ValueError("This build uses physical PTT only")
        if not loaded:
            raise ValueError("Confirm a rated 50 ohm load before allowing RF")
        if level not in LEVELS or (build == "15" and level != "xlow"):
            raise ValueError("Unsupported bench level")
        index, drive = LEVELS[level]
        checks = {"board.tx_enabled":"0", "board.tx_fault":"0", "board.tx_armed":"0",
                  "board.rf_valid":"1", "board.rx_hz":"462637500", "ch.bw":"12k5",
                  "rx_hz":"462637500", "mode":"fm", "state":"idle"}
        if build == "16":
            checks.update(power=str(index), power_count="4", tx_hz="462637500",
                          power_names="XLow/Low/Med/High", **{"board.tx_pending_apc":"0"})
        for key, value in checks.items():
            if info.get(key) != value:
                raise ValueError("Check " + key)
        try:
            debug.tx_drive(drive)
            info = debug.view(["board", "core"])
            if build == "16" and (info.get("board.tx_pending_apc") != str(drive)
                                  or info.get("power") != str(index)):
                raise ValueError("Bench level changed or drive mismatch")
            if info.get("board.tx_enabled") != "1" or not 0 < int(info["board.tx_window_ms"]) <= 30000:
                raise ValueError("No confirmed test window")
        except Exception:
            debug.tx_drive(0)
            raise
    return {k:v for k,v in info.items() if k.startswith("board.tx_") or k in ("power", "power_name", "tot_s")}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--allow-rf", action="store_true", help="Allow one physical PTT attempt for 30 seconds")
    parser.add_argument("--loaded", action="store_true", help="Confirm rated 50 ohm UHF dummy load attached")
    parser.add_argument("--level", choices=LEVELS, default="xlow", help="Must match the radio power selection")
    args = parser.parse_args()
    if not any((p.device,p.vid,p.pid) == ("COM4",0x1a86,0x7523) for p in list_ports.comports()):
        raise SystemExit("Expected CH340 on COM4")
    dev = serial.Serial(baudrate=115200, timeout=.05, write_timeout=.5)
    dev.dtr = dev.rts = False
    dev.port = "COM4"
    with dev:
        print(select(rd.DebugLink("COM4",timeout=1.5,s=dev),args.allow_rf,args.loaded,args.level))
