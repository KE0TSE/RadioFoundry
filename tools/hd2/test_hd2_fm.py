# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
from unittest import TestCase
from unittest.mock import Mock, patch
from hd2_fm import DEFAULT, tune


@patch("hd2_fm.time.sleep")
class TuneTest(TestCase):
    def setUp(self):
        self.link = Mock()
        self.link.version.return_value = {"board": "HD2-V2-GPS"}
        self.row = {"board.tx_enabled":"0", "mode":"fm", "vfo":"1", "rx_hz":str(DEFAULT),
                    "board.rx_hz":str(DEFAULT), "board.rf_valid":"1"}
        self.link.view.return_value = self.row

    def test_tune(self, sleep):
        self.assertEqual(tune(self.link), self.row)
        self.link.vfo.assert_called_once_with(True)
        self.link.vfo_set.assert_called_once_with(462637500)
        self.link.dmr_fields.assert_called_once_with(mode="fm")
        self.link.bandwidth.assert_called_once_with(False)
        self.link.tone.assert_called_once_with(2, "none", 0)

    def test_no_false_readback(self, sleep):
        for field in ("board.rx_hz", "board.rf_valid", "rx_hz", "mode", "vfo"):
            with patch.dict(self.row, {field:"0"}), self.assertRaises(RuntimeError):
                tune(self.link)

    def test_guard(self, sleep):
        with self.assertRaises(ValueError):
            tune(self.link, 300000000)
        with patch.dict(self.row, {"board.tx_enabled":"1"}), self.assertRaises(ValueError):
            tune(self.link)
        self.link.version.return_value = {"board":"other"}
        with self.assertRaises(ValueError):
            tune(self.link)
        self.link.vfo.assert_not_called()
