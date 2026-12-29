# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Read the owner's verified HD2 V2 GPS data backups. No serial port, firmware code or flash writes."""
from hashlib import sha256
import json
import os
from pathlib import Path
from hd2_backup import plan

ROOT = Path(os.environ['LOCALAPPDATA'])/'RadioFoundry'/'Backups'
EXPECTED = os.environ.get("HD2_DATA_SHA256", "")
FREQUENCY = 462637500


def need(test, message):
    if not test:
        raise ValueError(message)


def read_profile():
    data = (ROOT/'HD2-flash-20261229-093642/data.bin').read_bytes()
    second = (ROOT/'HD2-flash-20261229-101613/data.bin').read_bytes()
    need(len(data) == 64 << 20 and sha256(data).hexdigest() == EXPECTED and
         second == data, 'Stock data images differ or unexpected device')
    cps = (ROOT/'HD2-V2-GPS-20261229-092624/read-1.partial').read_bytes()
    pos = 0
    settings = {}
    for region, length, address in plan():
        if region == 'settings':
            if address > 0x2980:
                break
            for offset, value in enumerate(cps[pos:pos+length]):
                settings[address+offset] = value
        pos += length

    def field(address):
        byte = data[0x790000 + address]
        need(settings.get(address) == byte, 'CPS mismatch at ' + hex(address))
        return byte

    # Only the exact requested simplex pair. No identities or channel names exported.
    pair = bytes.fromhex(f'{FREQUENCY//10:08d}')[::-1] * 2
    need(data.count(pair) == cps.count(pair) == 1, 'Ambiguous channel')
    start = data.index(pair)-0x14
    other = cps.index(pair)-0x14
    ch = data[start:start+48]
    need(start == 0x6f3130 and ch == cps[other:other+48] and ch[:4] == b'\xff'*4,
         'Channel layout mismatch')
    need(ch[0x24:0x28] == b'\xff'*4, 'Unexpected tone fields')
    power_bits = (ch[0x21]&12, ch[0x29]&8)
    names = {(0,0):'low', (4,0):'medium', (8,0):'high', (4,8):'extra low'}
    need(field(0x297f) == 0, 'Check step enum')
    return dict(
        rx_hz=FREQUENCY, tx_hz=FREQUENCY, mode='DMR' if ch[0x21]&64 else 'FM',
        bandwidth_hz=25000 if ch[0x29]&64 else 12500, tone_rx=None, tone_tx=None,
        timeout_s=15*ch[0x23], vox=bool(ch[0x20]&32), power_bits=power_bits,
        power_label=names.get(power_bits), output_watts=None, squelch_level=field(0x2970),
        squelch_thresholds=None, vfo_step_hz=2500, backlight_s=field(0x2972),
        key_beep=bool(field(0x2977)&128), roger=bool(field(0x2971)&2),
        mic_gain_signed=int.from_bytes(bytes([field(0x299b)]),'little',signed=True),
        calibration_candidate=dict(offset='0x7af000', bytes_used=979,
            sha256=sha256(data[0x7af000:0x7b0000]).hexdigest(),
            interpreted=False))


if __name__ == '__main__':
    print(json.dumps(read_profile(), indent=2))
