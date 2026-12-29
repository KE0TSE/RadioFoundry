# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
import unittest
from unittest.mock import Mock, call
from hd2_tx_bench import select


class TxWindow(unittest.TestCase):
    def setUp(self):
        self.d = Mock(spec=["version", "view", "tx_drive"])
        self.d.version.return_value = {"board":"HD2-V2-GPS"}
        self.ready = {"board.tx_build":"15", "board.tx_enabled":"0", "board.tx_armed":"0",
                      "board.tx_fault":"0", "board.rf_valid":"1", "board.rx_hz":"462637500",
                      "ch.bw":"12k5", "rx_hz":"462637500", "mode":"fm", "state":"idle"}
        self.d.view.return_value = self.ready

    def test_default_read_only(self):
        self.assertEqual(select(self.d)["board.tx_enabled"],"0")
        with self.assertRaises(ValueError):
            select(self.d, allow_rf=True)
        self.d.tx_drive.assert_not_called()

    def test_require_all_checks(self):
        for k in self.ready:
            self.d.view.return_value = {**self.ready,k:"unexpected"}
            with self.assertRaises(ValueError):
                select(self.d,True,True)
        self.d.tx_drive.assert_not_called()

    def test_confirm_window(self):
        self.d.view.side_effect = [self.ready, {"board.tx_enabled":"1","board.tx_window_ms":"29900"}]
        select(self.d,True,True)
        self.d.tx_drive.assert_called_once_with(96)

    def test_cancel_unconfirmed_window(self):
        with self.assertRaises(ValueError):
            select(self.d,True,True)
        self.assertEqual(self.d.tx_drive.call_args_list,[call(96),call(0)])
