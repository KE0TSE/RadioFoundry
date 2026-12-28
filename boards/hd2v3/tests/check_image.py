# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 MM ComTech
"""Check the finished full image (make -C boards/hd2v3 image-check): where it lies, what it may not contain, who may
write the RF chip, and its sizes against the radio's limits. Usage: check_image.py CSKY_PREFIX ELF BIN"""
import re
import subprocess
import sys
from pathlib import Path

ENTRY, CHIP_END = 0x0300D000, 0x03200000
RAM, RAM_END = 0x00010000, 0x00058000
STOCK_BYTES = 909708  # the stock application, the largest image the bootloader is known to have taken


def require(condition, message):
    if not condition:
        raise SystemExit(f'image check: {message}')


prefix, elf, image = sys.argv[1], sys.argv[2], Path(sys.argv[3]).read_bytes()


def tool(name, *args):
    return subprocess.run([prefix + name, *args, elf], check=True, capture_output=True, text=True).stdout


symbols = {}
for line in tool('nm').splitlines():
    fields = line.split()
    if len(fields) == 3:
        symbols.setdefault(fields[2], []).append(int(fields[0], 16))


def at(name):
    require(len(symbols.get(name, ())) == 1, f'{name}: expected once, found {len(symbols.get(name, ()))}')
    return symbols[name][0]


# Place: every loaded byte in our part of the flash, every run address there or in main RAM
require(at('Reset_Handler') == ENTRY, 'the entry is not the first byte of the application')
loaded = 0
for m in re.finditer(r'^\s*LOAD\s+(\S+) (\S+) (\S+) (\S+) (\S+)', tool('readelf', '-lW'), re.M):
    _, run, load, stored, size = (int(x, 16) for x in m.groups())
    if stored:
        require(ENTRY <= load and load + stored <= CHIP_END, f'load address {load:#x}')
        loaded = max(loaded, load + stored - ENTRY)
    if size:
        require(ENTRY <= run and run + size <= CHIP_END or RAM <= run and run + size <= RAM_END, f'run address {run:#x}')
require(len(image) == at('__image_end') - ENTRY == loaded, 'the .bin is not the loaded image')
require(len(image) <= STOCK_BYTES, f'{len(image)} bytes: larger than the stock application')
require(image[:4] != b'\xff' * 4, 'no code at the entry')
require(RAM <= at('board_rf_safe') < RAM_END and RAM <= at('hrc_clock_init') < RAM_END, 'code that must run from RAM')
require(at('__stack_top') < RAM_END, 'stack')

# Nothing that transmits, drives DAC channel B, opens the program flash or takes register commands from the cable
banned = re.compile(r'^(hrc7000_fm_tx|hrc7000_dmr_|hrc7000_codec_dac_to_tx|hrc_dac_b_power|hrc_modem_analog_init|'
                    r'apc_|at1846s_set_tx_tone|at1846s_tx_tail|enter_stub|stub_|debuglink_|dl_mem|hrc_vocoder|vocoder|'
                    r'ambe|dmr_glue|hrc_rfburst|hrc_afsk|i2c_gpio_recover|hd2_weather|hd2_v3_)')
found = sorted(n for n in symbols if banned.match(n))
require(not found, 'must not be in the image: ' + ', '.join(found))

# One way to the RF chip: only locked_write sends to it, and only read_reg reads it
callers = {'i2c_gpio_write': set(), 'i2c_gpio_write_read': set()}
literals = {}
function = None
for line in tool('objdump', '-d', '--no-show-raw-insn').splitlines():
    head = re.match(r'^[0-9a-f]+ <([^>]+)>:$', line)
    if head:
        function = head.group(1)
        continue
    for name in callers:
        if re.search(r'<%s>' % name, line) and function != name:
            callers[name].add(function)
# A call through a literal shows as its address: count those too
for name, users in callers.items():
    word = at(name).to_bytes(4, 'little')
    literals[name] = [i for i in range(0, len(image) - 3, 4) if image[i:i + 4] == word]
require(callers['i2c_gpio_write'] <= {'locked_write'}, f"RF writes from {callers['i2c_gpio_write']}")
require(callers['i2c_gpio_write_read'] <= {'read_reg'}, f"RF reads from {callers['i2c_gpio_write_read']}")
for name, only in (('i2c_gpio_write', 'locked_write'), ('i2c_gpio_write_read', 'read_reg')):
    require(callers[name] or literals[name], f'{name}: no caller found')
    for i in literals[name]:
        address = ENTRY + i
        owner = max((a[0], n) for n, a in symbols.items() if a[0] <= address and not n.startswith('$'))[1]
        require(owner == only, f'{name} is reachable from {owner}')

ram = at('__rtos_heap_end') - RAM
print(f'Full image: {len(image)} bytes at {ENTRY:#010x} ({len(image) * 100 // STOCK_BYTES} % of the stock '
      f'application, {CHIP_END - ENTRY - len(image)} free in the chip), {ram} of {RAM_END - RAM} bytes of RAM. '
      'One RF write path, no transmitter, DMR, codec, stub or debug link')
