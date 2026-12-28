# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 MM ComTech
"""Replay only the source instructions used by our shared CK803S reset routine."""
import re
from pathlib import Path


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def parse(source):
    labels, code = {}, []
    for line in re.sub(r"/\*.*?\*/", "", source, flags=re.S).splitlines():
        line = line.split("//")[0].strip()
        if not line or line.startswith("."):
            continue
        if ":" in line:
            name, line = line.split(":", 1)
            require(name not in labels, "duplicate label")
            labels[name] = len(code)
        if line.strip():
            code.append(re.split(r"[\s,()]+", line.strip().rstrip(")")))
    return labels, code


def run(labels, code, symbols, flash, expected):
    ram = bytearray([0xa5]) * len(expected)
    base = symbols["__ramfunc_start"]
    entry = symbols["Reset_Handler"]
    require(base == 0x10000 and symbols["__stack_top"] == base + len(ram), "RAM bounds")
    pc = labels["Reset_Handler"]
    regs = {}
    link = None
    flag = None
    next_write = base
    for _ in range(100000):
        require(0 <= pc < len(code), "reset escaped source")
        op, *args = code[pc]
        pc += 1
        if op == "psrclr" and args == ["ie"]:
            require(pc == labels["Reset_Handler"] + 1, "late IRQ mask")
            regs["masked"] = True
        elif op in ("lrw", "movi"):
            dest, value = args
            regs[dest] = symbols[value] if value in symbols else int(value, 0)
        elif op in ("mov", "mtcr"):
            dest, src = args if op == "mov" else args[::-1]
            regs[dest] = regs[src]
        elif op == "bsr":
            require(link is None, "nested reset call")
            link, pc = pc, labels[args[0]]
        elif op == "rts":
            require(link is not None, "return without call")
            pc, link = link, None
        elif op == "cmphs":
            flag = regs[args[0]] >= regs[args[1]]
        elif op in ("br", "bt"):
            require(op == "br" or flag is not None, "undefined branch condition")
            if op == "br" or flag:
                target = args[0]
                if re.fullmatch(r"\d+[fb]", target):
                    address = labels[target[:-1]]
                    require((address >= pc) == target.endswith("f"), "wrong label direction")
                    pc = address
                else:
                    pc = labels[target]
        elif op == "addi":
            regs[args[0]] = (regs[args[0]] + int(args[1], 0)) & 0xffffffff
        elif op in ("ldw", "stw"):
            reg, ptr, offset = args
            addr = regs[ptr] + int(offset, 0)
            require(addr % 4 == 0, "unaligned access")
            if op == "ldw":
                pos = addr - entry
                require(0 <= pos <= len(flash) - 4, "read outside payload")
                regs[reg] = int.from_bytes(flash[pos:pos+4], "little")
            else:
                require(addr < symbols["__stack_floor"], "write into stack")
                require(addr == next_write, "missing or repeated RAM word")
                pos = addr - base
                ram[pos:pos+4] = regs[reg].to_bytes(4, "little")
                next_write += 4
        elif op == "jbsr" and args == ["main"]:
            require(regs.get("masked") and regs.get("psr") == 0x80000100, "bad PSR")
            require(regs.get("sp") == symbols["__stack_top"], "bad SP")
            require(next_write == symbols["__bss_end"] and ram == expected, "RAM mismatch")
            require(link is None and code[pc] == ["br", "1b"] and labels["1"] == pc,
                    "missing return trap")
            return (next_write - base) // 4, ram, regs["psr"], regs["sp"]
        else:
            raise ValueError("unsupported reset instruction " + op)
    raise ValueError("reset exceeded instruction budget")


def verify(symbols, flash, expected):
    labels, code = parse(Path("../../platform/hrc7000/crt0.S").read_text())
    words, initialized_ram, psr, sp = run(labels, code, symbols, flash, expected)
    print(f"Reset source reached main with {words} consecutive RAM word writes")
    # Change one instruction at a time without touching the actual source.
    cases = [
        (["lrw", "r0", "__stack_top"], ["lrw", "r0", "__stack_floor"], "bad SP"),
        (["bsr", "copy_words"], ["movi", "r0", "0"], "missing or repeated RAM word"),
        (["lrw", "r1", "__data_load"], ["lrw", "r1", "__ramfunc_load"], "RAM mismatch"),
        (["movi", "r0", "0"], ["movi", "r0", "1"], "RAM mismatch"),
        (["lrw", "r3", "__bss_end"], ["lrw", "r3", "__stack_top"], "write into stack"),
        (["psrclr", "ie"], ["movi", "r0", "0"], "bad PSR"),
    ]
    for old, new, reason in cases:
        mutated = code.copy()
        mutated[code.index(old)] = new
        try:
            run(labels, mutated, symbols, flash, expected)
        except ValueError as exc:
            require(str(exc) == reason, f"unexpected failure {exc}")
        else:
            raise ValueError("missed reset fault " + reason)
    print(f"Rejected {len(cases)} faulty reset sequences")
    return initialized_ram, psr, sp
