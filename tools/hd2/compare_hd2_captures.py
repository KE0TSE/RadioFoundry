# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Compare two independent HD2 physical reads offline. Never output captured data."""
import argparse
import hashlib
import json
import os
from pathlib import Path

from flash_reader.verify_backup import verify_capture

UNIT = 4096
PROGRAM = (("boot_area", 0, 0xc000), ("version_sector", 0xc000, 0xd000),
           ("stock_application", 0xd000, 0xa3000), ("program_tail", 0xa3000, 2 << 20))
DATA = (("data_array", 0, 64 << 20),)
STOCK = {
    "program": "ef3bb4e6aec4d3c531ad22cb87dd6984aabd0c0faa39be30be98d06b418d3b91",
    "data": os.environ.get("HD2_DATA_SHA256", ""),
}


def runs(offsets):
    """Half-open offsets of contiguous affected 4 KiB windows."""
    ranges = []
    for offset in offsets:
        if ranges and ranges[-1][1] == offset:
            ranges[-1][1] += UNIT
        else:
            ranges.append([offset, offset+UNIT])
    return [[hex(a), hex(b)] for a, b in ranges]


def changes(before, after, start, end):
    if not (0 <= start < end <= len(before) == len(after) and start % UNIT == end % UNIT == 0):
        raise ValueError("Invalid comparison bounds")
    changed, rising, falling = [], [], []
    count = 0
    for offset in range(start, end, UNIT):
        old, new = before[offset:offset+UNIT], after[offset:offset+UNIT]
        if old == new:
            continue
        changed.append(offset)
        count += sum(a != b for a, b in zip(old, new))
        a, b = int.from_bytes(old, "little"), int.from_bytes(new, "little")
        if b & ~a:
            rising.append(offset)
        if a & ~b:
            falling.append(offset)
    return dict(bounds=[hex(start),hex(end)], changed_bytes=count,
                changed_windows=len(changed), changed_ranges=runs(changed),
                zero_to_one_ranges=runs(rising), one_to_zero_ranges=runs(falling))


def compare(before, after, program_only=False):
    names = ("program",) if program_only else ("program","data")
    for name in names:
        if (before/(name+".bin")).samefile(after/(name+".bin")):
            raise ValueError("Select separate captures for "+name)
    expected = [verify_capture(folder, program_only=program_only) for folder in (before,after)]
    report = dict(before=before.name, after=after.name, window_bytes=UNIT, arrays={},
                  scope="Content differences only. Equal bytes can be erased and rewritten. "
                        "Ranges exclude the end. Changes cannot be attributed to a specific command.",
                  stock_recovery_proven=False, data_compared=not program_only)
    for name in names:
        old, new = [(folder/(name+".bin")).read_bytes() for folder in (before,after)]
        hashes = [hashlib.sha256(raw).hexdigest() for raw in (old,new)]
        for digest, manifest in zip(hashes,expected):
            if f"{digest}  {name}.bin" not in manifest:
                raise ValueError("Capture changed during verification")
        if STOCK[name] not in hashes:
            raise ValueError("One capture must match this radio's stock "+name+" baseline")
        zones = PROGRAM if name == "program" else DATA
        regions = {label:changes(old,new,a,b) for label,a,b in zones}
        report["arrays"][name] = dict(before_sha256=hashes[0], after_sha256=hashes[1],
                                      identical=old == new, regions=regions)
    if not any(all(item[side+"_sha256"] == STOCK[key] for key,item in report["arrays"].items())
               for side in ("before","after")):
        raise ValueError("No complete stock baseline in the selected captures")
    return report


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    default = Path(os.environ.get("LOCALAPPDATA","."))/"RadioFoundry/Backups/HD2-flash-20261229-093642"
    p.add_argument("after",type=Path)
    p.add_argument("--before", type=Path, default=default)
    p.add_argument("--program-only",action="store_true",help="Explicitly omit the data array")
    args = p.parse_args()
    try:
        print(json.dumps(compare(args.before, args.after, args.program_only), indent=2))
    except (OSError, KeyError, ValueError, TypeError) as exc:
        p.error(str(exc))
