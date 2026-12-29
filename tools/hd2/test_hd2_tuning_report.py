# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
import unittest
import hd2_tuning_report as report


class ExtraLow(unittest.TestCase):
    def test_strided_matches(self):
        values = [512, 96, 1024, 256]
        for width in (2, 4):
            for stride in (width, 12, 32):
                record = bytearray(b'\xff' * (3 * stride + width))
                for i, value in enumerate(values):
                    record[i*stride:i*stride+width] = value.to_bytes(width, 'little')
                rows = report.find_reference_tables(b'\xff' + record)
                self.assertIn(dict(offset='0x1', width=width, stride=stride, values=values), rows)

    def test_not_a_complete_match(self):
        for values in ([96, 256, 512], [96, 256, 256, 1024], [96, 262, 512, 1024]):
            self.assertEqual(report.find_reference_tables(b''.join(
                n.to_bytes(2,'little') for n in values)), [])

    def test_owner_backups(self):
        record = report.inventory()
        self.assertEqual(record['ordered_positions_139_258_152'], 25)
        self.assertIsNone(record['tx_calibration'])
        power = record['extra_low']
        self.assertFalse(power['selected_channel_matches'])
        self.assertEqual(power['matches'], {'stock_program':[], 'stock_data':[]})
        self.assertIsNone(power['factory_fm_dac_b'])
        self.assertIsNone(power['factory_fm_padrv'])
        self.assertIsNone(power['measured_watts'])
