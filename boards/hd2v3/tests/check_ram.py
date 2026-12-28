# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 MM ComTech
"""Check only our temporary CK803S link, including physical load addresses."""
from pathlib import Path
from struct import unpack_from, pack_into
import sys

BASE, LIMIT = 0x10000, 0x58000


def require(condition, message):
    if not condition:
        raise ValueError(message)


def verify(data):
    require(data[:6] == b'\x7fELF\x01\x01', 'expected ELF32 little endian')
    entry, ph, sh = unpack_from('<3I', data, 24)
    ps, np, ss, ns, names = unpack_from('<5H', data, 42)
    require(entry == BASE and ps == 32 and np == 2 and ss == 40, 'entry or layout')
    sections = [unpack_from('<10I', data, sh + i * ss) for i in range(ns)]
    strings = sections[names][4]
    cursor = BASE
    allocated = []
    for name, kind, flags, addr, offset, size, *_ in sections:
        require(addr < 0x03000000 and addr + size <= 0x03000000, 'flash section')
        if not flags & 2:
            continue
        label = data[strings + name:].split(b'\0', 1)[0]
        require(addr == cursor and addr + size <= LIMIT, 'section outside contiguous RAM')
        allocated.append((label, kind, size))
        cursor += size
    require([(n, t) for n, t, _ in allocated] ==
            [(b'.text', 1), (b'.data', 1), (b'.bss', 8), (b'.stack', 8)], 'unexpected sections')
    text, initialized, bss, stack = [size for _, _, size in allocated]
    require(stack == 8192 and cursor < LIMIT and cursor % 8 == 0, 'stack bounds')
    for i, expected in enumerate(((BASE, text, text, 5),
                                  (BASE + text, initialized, initialized + bss + stack, 6))):
        typ, offset, vma, lma, filesz, memsz, flags, _ = unpack_from('<8I', data, ph + i * ps)
        require(typ == 1 and vma == lma and offset + filesz <= len(data), 'bad load')
        require((vma, filesz, memsz, flags) == expected, 'unexpected segment')
    return text + initialized, bss, stack, cursor - BASE


data = Path(sys.argv[1]).read_bytes()
load, zero, stack, total = verify(data)
print(f'RAM diagnostic: {load} load bytes, {zero} BSS, {stack} stack, {total} total')
ph, sh = unpack_from('<2I', data, 28)
for offset, bad in [(24, BASE + 4), (ph + 12, 0x03000000), (sh + 40 + 12, 0x03000000),
                    (sh + 160 + 20, LIMIT - BASE), (ph + 32 + 8, 0)]:
    damaged = bytearray(data)
    pack_into('<I', damaged, offset, bad)
    try:
        verify(damaged)
    except ValueError:
        continue
    raise RuntimeError(f'accepted corrupted layout at {offset}')
print('Rejected five malformed RAM layouts')
