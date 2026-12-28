# SPDX-License-Identifier: MIT
# Copyright (c) 2026 MM ComTech
"""Check a temporary CK803S link against the HD2 test budgets. Never run the ELF."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from reset_trace import verify


def check(ok, message):
    if not ok:
        raise ValueError(message)


def inspect(elf, prefix, checker):
    data = elf.read_bytes()
    check(data[:6] == b"\x7fELF\x01\x01", "expected little-endian ELF32")
    kind, machine, _, entry, start = struct.unpack_from("<HHIII", data, 16)
    stride, count = struct.unpack_from("<HH", data, 42)
    check((kind, machine, entry, stride, count) == (2, 252, 0x0300D000, 32, 3),
          "unexpected ELF target, entry or segments")
    lines = subprocess.check_output([prefix + "nm", "-n", elf], text=True).splitlines()
    symbols = {name: int(addr, 16) for addr, _, name in (line.split() for line in lines)}
    end = entry
    flash = bytearray()
    ram = bytearray([0xa5]) * 16384
    for i, flags in enumerate((5, 5, 6)):
        tag, offset, run, load, size, used, perms, _ = struct.unpack_from(
            "<8I", data, start + i * stride)
        check(tag == 1 and perms == flags and load == end, "unexpected load segment")
        check(0 < size <= used and offset + size <= len(data), "invalid segment size")
        end += size
        flash.extend(data[offset:offset + size])
        if not i:
            check(run == entry and size == used, "invalid XIP segment")
            continue
        section = "__ramfunc" if i == 1 else "__data"
        check((run, load, run + size) == tuple(symbols[section + suffix]
              for suffix in ("_start", "_load", "_end")), "copy range mismatch")
        top = run + used
        check(0x10000 <= run < top <= symbols["__stack_floor"], "RAM overflow")
        if i == 1:
            check(top == symbols["__data_start"], "RAM code overlap or gap")
        else:
            check(run + size == symbols["__bss_start"] and top == symbols["__bss_end"],
                  "zero range mismatch")
        pos = run - 0x10000
        ram[pos:pos + size] = data[offset:offset + size]
        ram[pos + size:pos + used] = bytes(used - size)
    check(end == symbols["__payload_end"] and end <= entry + 32768, "flash budget")
    check(struct.unpack_from("<I", ram, symbols["sentinel"] - 0x10000)[0] == 0x12345678,
          "initialized data missing")
    check(not any(ram[symbols["hd2_test_workspace"] - 0x10000:top - 0x10000]),
          "workspace not cleared")
    check(ram[-4096:] == bytes([0xa5]) * 4096, "startup touched stack")
    traced, psr, sp = verify(symbols, flash, ram)
    code = symbols["__ramfunc_end"] - symbols["__ramfunc_start"]
    initialized = symbols["__data_end"] - symbols["__data_start"]
    used = top - 0x10000
    load = symbols["__ramfunc_load"] - entry
    floor, stack = symbols["__stack_floor"], symbols["__stack_top"]
    header = f"{code} {initialized} {used} {psr} {sp} {floor} {stack}\n".encode()
    subprocess.run([checker], input=header + flash[load:] + traced[:used], check=True)
    print(f"Test link: {end-entry} load bytes, {top-0x10000} RAM bytes, "
          f"{symbols['__stack_floor']-top} bytes before reserved stack")


def main(prefix, out):
    script = Path("tests/layout.ld").read_text()
    with tempfile.TemporaryDirectory() as tmp:
        elf = Path(tmp) / "fixture.elf"
        layout = Path(tmp) / "fixture.ld"
        cmd = [prefix + "ld", "--fatal-warnings", "-T", layout, "-o", elf,
               out / "crt0.o", out / "panel-check.o", out / "link_fixture.o"]
        layout.write_text(script)
        subprocess.run(cmd, check=True)
        inspect(elf, prefix, out / "test_boot_check")
        for old, new, error in (("0x0300D000,", "0x0300C000,", "unexpected entry"),
                                ("- 4096", "- 8192", "stack overlap"),
                                ("__data_start = .;", ". += 4; __data_start = .;", "RAM gap"),
                                ("__data_load = LOADADDR(.data);", "__data_load = LOADADDR(.data) + 4;", "load gap"),
                                ("32K", "8K", "payload overflow")):
            layout.write_text(script.replace(old, new, 1))
            result = subprocess.run(cmd, capture_output=True, text=True)
            check(result.returncode and error in result.stderr, "missing rejection: " + error)
            print("Rejected fixture:", error)


if __name__ == "__main__":
    main(sys.argv[1], Path(sys.argv[2]))
