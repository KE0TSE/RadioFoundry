# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Read-only HD2 V2 placement audit. No serial access, packaging or firmware output."""
import argparse
import hashlib
import json
import os
import re
import struct
import sys
import zipfile
from pathlib import Path

from flash_reader.verify_backup import verify

ROOT = Path(__file__).resolve().parent
BOARD = ROOT.parents[1] / "boards/hd2/bringup"
sys.path.insert(0, str(BOARD))
import check_layout as layout

VERSION = b"HD-GPS-HD2PA-C7000-V2.1.3-GPS.bin"
PACKAGE = "AilunceHD2-FW-V2.1.3-GPS.zip"
VENDOR_SHA = "238d48794eeb96e49d35c0a9c1d8f5b06211170093ea2b6fc14e9379fa9590ab"
SECTOR = 4096


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def record(raw):
    """Calculate start two ways, without using the application's linker address."""
    require(len(raw) == 2 << 20, "Unexpected program capacity")
    require(raw[:8] == bytes.fromhex("7468640c00100003"), "Unexpected ROM header")
    records = [i+8 for i in range(0, len(raw), SECTOR) if raw.startswith(VERSION+b"\0", i+8)]
    require(len(records) == 1, "Missing or ambiguous sector-aligned GPS version record")
    where = records[0]
    meta = where - 8
    size, width = struct.unpack_from("<II", raw, meta)
    require(width == len(VERSION) + 1, "Wrong version field length")
    after = meta + SECTOR
    require(raw[where+width:after] == b"\xff" * (SECTOR-8-width), "Additional metadata fields")
    require(size > 0 and size % SECTOR == 0 and after + size <= len(raw), "Bad recorded size")
    # The radio snapshot ends on a sector boundary, including the all-zero final sector.
    # Treat only FF as erased. A zero-filled sector is still occupied.
    end = len(raw.rstrip(b"\xff"))
    require(end % SECTOR == 0 and end < len(raw), "Unexpected occupied tail")
    require(end - size == after, "Recorded size and observed tail disagree")
    require(all(raw[i:i+SECTOR] != b"\xff"*SECTOR for i in range(after,end,SECTOR)),
            "Erased sector within the observed stock span")
    return dict(rom_handoff=hex(struct.unpack_from("<I",raw,4)[0]),
                record_offset=hex(meta), name_bytes_including_nul=width,
                version=VERSION.decode(), recorded_bytes=size,
                after_record_sector=hex(after), tail_minus_size=hex(end-size),
                end_exclusive=hex(end), inferred_start=hex(after))


def check_trace(stock, trace):
    """Check the recorded ROM message, distinct from an application jump."""
    packets = re.findall(r"RX queue=\d+ bytes=([0-9a-fA-F ]+) gap=", trace)
    require(len(packets) >= 3 and bytes.fromhex(packets[1]) == bytes.fromhex("02240003")
            and " TX=0 " in trace, "Expected a passive ROM greeting trace")
    word = bytes.fromhex(packets[2])
    require(len(word) == 4 and int.from_bytes(word, "little") == int(stock["rom_handoff"],16),
            "Observed ROM handoff differs from program header")
    return word.hex(" ")


def compare(stock, report, map_text):
    """Compare the ELF, its map and the measured range. No output image is constructed."""
    entry = int(report["entry"],16)
    base = int(stock["inferred_start"],16)
    limit = int(stock["end_exclusive"],16)
    require(entry-layout.BASE == base, "Entry differs from measured start")
    symbols = re.findall(r"^\s*(0x[\da-fA-F]+)\s+Reset_Handler\s*$",map_text,re.M)
    require(len(symbols) == 1 and int(symbols[0],16) == entry, "Reset_Handler mismatch")
    ranges = []
    cursor = base
    for a,b in report["load_ranges"]:
        lo,hi = int(a,16)-layout.BASE,int(b,16)-layout.BASE
        require(cursor == lo < hi <= limit, "Discontinuous or out-of-bounds load range")
        ranges.append([hex(lo),hex(hi)])
        cursor = hi
    require(ranges and cursor == int(report["end_exclusive"],16)-layout.BASE, "Bad end")
    rounded = (cursor+SECTOR-1)//SECTOR*SECTOR
    require(base % SECTOR == 0 and rounded <= limit, "4 KiB erase exceeds stock span")
    return dict(reset_handler=hex(entry),load_offsets=ranges,linked_bytes=cursor-base,
                hypothetical_4k_sector_count=(rounded-base)//SECTOR,
                linker_limit_exclusive=hex(layout.LIMIT),
                difference_from_stock_span=limit-cursor,
                hypothetical_erases=report["hypothetical_erases"])


def startup(elf, map_text):
    """Cross-check the operations in RadioFoundry's hrc7000/crt0.S against ELF segments."""
    header = layout.ELF.unpack_from(elf)
    copies = set()
    for i in range(header[10]):
        kind, _, virt, addr, count, _, _, _ = layout.PH.unpack_from(elf,header[5]+i*header[9])
        if kind == 1 and count and virt != addr:
            copies.add((addr, virt, virt+count))

    def symbol(name):
        matches = re.findall(r"^\s*(0x[\da-fA-F]+)\s+__"+name+r"\s+=",map_text,re.M)
        require(len(matches) == 1, "Missing or ambiguous startup symbol "+name)
        return int(matches[0],16)

    used = {}
    last = layout.RAM[0]
    for name in ("ramfunc", "ram_lo_bss", "data", "bss", "modem_bss", "rtos_heap"):
        lo, hi = symbol(name+"_start"), symbol(name+"_end")
        require(last <= lo <= hi <= layout.RAM[1] and (lo|hi)%4 == 0,
                "Invalid startup RAM range "+name)
        if name in ("ramfunc","data"):
            src = symbol(name+"_load")
            require(src%4 == 0 and (src,lo,hi) in copies, "ELF copy mismatch "+name)
            copies.remove((src,lo,hi))
        used[name] = [hex(lo),hex(hi)]
        last = hi
    require(not copies, "Unexpected additional RAM copy")
    bottom, top = symbol("startup_stack_bottom"), symbol("stack_top")
    require(symbol("rtos_heap_start") <= bottom < top <= last and top%8 == 0,
            "Invalid startup stack")
    used["startup_stack_within_heap"] = [hex(bottom),hex(top)]
    return used


def run(root, folder, earlier, *, bench=None):
    build = root / (f"verified/hd2-{bench}" if bench else "verified/hd2-layout")
    verified = verify(folder)
    raw = (folder/"program.bin").read_bytes()
    require(raw == (earlier/"program.bin").read_bytes(), "Independent program captures differ")
    stock = record(raw)
    trace = root/"logs/trace-20261229-092609.txt"
    stock["observed_rom_word"] = check_trace(stock, trace.read_text(encoding="utf-8"))
    stock["trace"] = trace.name
    package = folder/PACKAGE
    require(hashlib.sha256(package.read_bytes()).hexdigest() == VENDOR_SHA, "Updater ZIP changed")
    with zipfile.ZipFile(package) as archive:
        require(archive.testzip() is None, "Updater ZIP failed integrity check")
    elf = (build/"rfoundry_hd2.elf").read_bytes()
    report = layout.inspect(elf)
    require(report == json.loads((build/"layout.json").read_text()), "Stale ELF layout report")
    map_text = (build/"rfoundry_hd2.map").read_text(encoding="utf-8")
    application = compare(stock,report,map_text)
    application["startup_ram_ranges"] = startup(elf,map_text)
    return dict(offline_placement_match=True, install_verified=False, stock=stock,
                application=application, backup_hashes=verified,
                matching_program_captures=2, vendor_zip_sha256=VENDOR_SHA,
                elf_sha256=report["elf_sha256"],
                untested=["Stock loader acceptance and jump to Reset_Handler",
                          "Clock and flash-mode initialization on the HD2",
                          "Physical erase and write ranges",
                          "Recovery boot and stock restore after installation"])


if __name__ == "__main__":
    backups = Path(os.environ.get("LOCALAPPDATA","."))/"RadioFoundry/Backups"
    p = argparse.ArgumentParser(description=__doc__)
    builds = p.add_mutually_exclusive_group()
    for version in ("test15", "test16", "test17", "test18", "test19"):
        builds.add_argument("--"+version, dest="bench", action="store_const", const=version)
    p.add_argument("--backup",type=Path,default=backups/"HD2-flash-20261229-093642")
    p.add_argument("--earlier",type=Path,default=backups/"HD2-flash-20261229-093343")
    args=p.parse_args()
    try:
        print(json.dumps(run(ROOT,args.backup,args.earlier,bench=args.bench),indent=2))
    except (OSError, ValueError, KeyError, zipfile.BadZipFile) as exc:
        p.error(str(exc))
