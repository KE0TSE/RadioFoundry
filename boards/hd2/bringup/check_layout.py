# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Inspect the application ELF only. No serial access or firmware packaging."""
import argparse
import hashlib
import json
from pathlib import Path
import struct


BASE = 0x03000000
ENTRY = BASE + 0xD000
LIMIT = BASE + 0x6F000  # first sector containing this model's stock codec tables
RAM = (0x10000, 0x40000)
ELF = struct.Struct("<16sHHIIIIIHHHHHH")
PH = struct.Struct("<8I")


def erase_envelope(first, end, unit):
    """Model the sectors touched by an erase rounded out to full units."""
    low = first // unit * unit
    high = (end + unit - 1) // unit * unit
    return dict(start=hex(low), end_exclusive=hex(high),
                reaches_below_entry=low < ENTRY, exceeds_limit=high > LIMIT)


def inspect(image):
    if len(image) < ELF.size:
        raise ValueError("Short ELF header")
    ident, kind, arch, version, entry, start, _, _, hsize, stride, count, *_ = ELF.unpack_from(image)
    if ident[:7] != b"\x7fELF\x01\x01\x01" or (kind, arch, version) != (2, 252, 1):
        raise ValueError("Expected a little-endian C-SKY ELF32 executable")
    if entry != ENTRY:
        raise ValueError("Unexpected application entry")
    if hsize != ELF.size or stride != PH.size or start < hsize or start + stride * count > len(image):
        raise ValueError("Invalid program header table")
    spans = []
    executable = False
    for i in range(count):
        typ, off, virt, addr, size, mem, flags, _ = PH.unpack_from(image, start + i*stride)
        if typ != 1:
            continue
        if mem < size or off + size > len(image):
            raise ValueError("Invalid load segment")
        ram = RAM[0] <= virt and virt+mem <= RAM[1]
        if not ram and not (virt == addr and ENTRY <= virt and virt+mem <= LIMIT):
            raise ValueError("Unexpected runtime destination")
        if not size:
            if not ram:
                raise ValueError("Expected zero-fill in RAM")
            continue
        if addr < ENTRY or addr+size > LIMIT:
            raise ValueError("Load segment outside the application window")
        spans.append((addr, addr+size))
        executable |= virt == addr == entry and bool(flags & 1)
    if not executable:
        raise ValueError("No executable entry")
    end = ENTRY
    for lo, hi in sorted(spans):
        if lo < end:
            raise ValueError("Overlapping physical segments")
        end = hi
    return dict(elf_sha256=hashlib.sha256(image).hexdigest(), entry=hex(entry),
                bytes_before_entry=ENTRY-BASE, end_exclusive=hex(end),
                load_ranges=[[hex(a),hex(b)] for a,b in sorted(spans)],
                hypothetical_erases={str(n):erase_envelope(ENTRY,end,n) for n in (4096,32768,65536)},
                scope="Offline ELF layout only. No install or recovery test.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    try:
        print(json.dumps(inspect(parser.parse_args().elf.read_bytes()), indent=2))
    except ValueError as exc:
        parser.error(str(exc))
