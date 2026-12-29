# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
import unittest
from pathlib import Path
from hd2_stock_profile import read_profile


class StockDefaults(unittest.TestCase):
    def test_bench_defaults(self):
        profile = read_profile()
        repo = Path(__file__).resolve().parents[2]
        flags = (repo/'boards/hd2/bringup/board.mk').read_text().split()
        for macro, key, suffix in [('BUILTIN_FM_HZ','rx_hz','u'), ('BUILTIN_FM_TOT_S','timeout_s',''),
                                   ('DEFAULT_VFO_STEP_HZ','vfo_step_hz','u'),
                                   ('DEFAULT_BACKLIGHT_S','backlight_s',''), ('DEFAULT_BEEPS','key_beep','')]:
            self.assertIn(f'-D{macro}={int(profile[key])}{suffix}', flags)
        self.assertEqual(profile['bandwidth_hz'],12500)
        self.assertIn('BUILTIN_FM_HZ, RADIO_BW_12K5', (repo/'core/codeplug/codeplug.c').read_text('utf8'))
        self.assertEqual(profile['rx_hz'],profile['tx_hz'])
        self.assertIsNone(profile['squelch_thresholds'])
        self.assertIsNone(profile['output_watts'])
        self.assertFalse(profile['calibration_candidate']['interpreted'])
