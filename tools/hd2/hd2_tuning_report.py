# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Read-only inventory of candidate HD2 tuning records. No TX profile export."""
import json
import os
import struct
from hashlib import sha256
from pathlib import Path
import hd2_stock_profile as stock
from hd2_trial_tool import STOCK

BASE = 0x7af000
HASH = os.environ.get("HD2_TUNING_SHA256", "")
FIELDS = (0x120, 0x139, 0x152, 0x16b, 0x184, 0x1ad, 0x225, 0x23e, 0x258, 0x280)
# Public device documentation, not measured FM drive data. See
# https://github.com/fenfir/hd2_infodump/blob/main/docs/handbook/09-aprs.md
APRS_COUNTS = (0x060, 0x100, 0x200, 0x400)


def find_reference_tables(blob):
    """Search for a complete four-level pattern, in any order, without decoding executable code."""
    hits = []
    for width in (2, 4):
        anchor = APRS_COUNTS[0].to_bytes(width, 'little')
        pos = blob.find(anchor)
        while pos != -1:
            for stride in range(width, 33, width):
                for index in range(4):
                    start = pos - index * stride
                    if start < 0 or start + 3 * stride + width > len(blob):
                        continue
                    row = [int.from_bytes(blob[p:p+width], 'little')
                           for p in range(start, start + 4 * stride, stride)]
                    if sorted(row) == list(APRS_COUNTS):
                        hits.append(dict(offset=hex(start), width=width, stride=stride, values=row))
            pos = blob.find(anchor, pos+1)
    return hits


def parse_sector(raw):
    if len(raw) != 4096 or sha256(raw).hexdigest() != HASH:
        raise ValueError('Unexpected tuning sector. Do not apply these offsets to another unit.')
    def decode(pair):
        return int(pair[::-1].hex()) / 10
    limits = [decode(raw[i:i+2]) for i in range(0, 16, 2)]
    rows = {}
    for off in FIELDS:
        values = struct.unpack_from('<25H' if off == 0x1ad else '<25B', raw, off)
        rows[hex(off)] = dict(raw_values=list(values), minimum=min(values), maximum=max(values),
                              width_bytes=2 if off == 0x1ad else 1)
    ranks = sum(a > b > c for a,b,c in zip(*(rows[k]['raw_values'] for k in ('0x139','0x258','0x152'))))
    return dict(data_offset=hex(BASE), sha256=HASH, header_candidate_bcd_MHz=limits,
                header_units_assumed='100 kHz', populated_extent=max(i for i,x in enumerate(raw) if x != 255)+1,
                bytes_not_ff=sum(x!=255 for x in raw), candidate_rows=rows,
                ordered_positions_139_258_152=ranks,
                warning='Raw values only. No validated function, frequency index, DAC scaling or output power.',
                tx_calibration=None)


def inventory():
    channel = stock.read_profile()  # validates entire 64 MiB data images and CPS channel
    paths = [stock.ROOT / ('HD2-flash-20261229-' + n) for n in ('093642', '101613')]
    data = (paths[0]/'data.bin').read_bytes()
    raw = data[BASE:BASE+4096]
    if raw != (paths[1]/'data.bin').read_bytes()[BASE:BASE+4096]:
        raise ValueError('Data backups disagree')
    result = parse_sector(raw)
    program = (paths[0]/'program.bin').read_bytes()
    if sha256(program).hexdigest() != STOCK['program']:
        raise ValueError('Unexpected stock program')
    # Fixed UI labels and equality checks only. No executable instructions.
    labels = ('0.5W Power', 'Low', 'Middle', 'High', 'Extra low')
    result['stock_ui_labels'] = [k for k in labels if k.encode()+b'\0' in program]
    result['stock_diagnostic_names'] = [k for k in ('VolumeDMR','VolumeFMW','VolumeFMN','u8QTSampleNormal')
                                        if ('g_tune_data_struct.'+k+':').encode() in program]
    for key, row in result['candidate_rows'].items():
        off = int(key, 16)
        seq = raw[off:off+25*row['width_bytes']]
        row.update(data_occurrences=data.count(seq), program_occurrences=program.count(seq))
    result['channel'] = {k: channel[k] for k in ('rx_hz','tx_hz','mode','bandwidth_hz','power_bits','power_label','output_watts')}
    result['extra_low'] = dict(
        nominal_watts=0.5, measured_watts=None, factory_fm_dac_b=None, factory_fm_padrv=None,
        documented_channel_masks=[0x0c, 0x08], documented_channel_values=[0x04, 0x08],
        selected_channel_matches=tuple(channel['power_bits']) == (0x04, 0x08),
        aprs_reference_dac_b=dict(zip(('extra_low', 'low', 'medium', 'high'), APRS_COUNTS)),
        aprs_driver_codes_without_unique_level_assignment=[8, 15],
        matches={name:find_reference_tables(image) for name,image in
                 [('stock_program',program), ('stock_data',data)]},
        scan='Four distinct APRS values, any order, LE16 and LE32, strides of 1 word through 32 bytes.',
        limitation='Not a test for scaled, split, computed or frequency-specific tables. No power profile inferred.')
    return result


if __name__ == '__main__':
    print(json.dumps(inventory(),indent=2))
