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

    def test_physical_ptt_status_only(self):
        for version in ("17", "18", "19"):
            with self.subTest(version=version):
                self.d.view.return_value = {**self.ready, "board.tx_build":version, "board.tx_enabled":"1", "tot_s":"0"}
                self.assertEqual(select(self.d)["tot_s"], "0")
                with self.assertRaisesRegex(ValueError, "physical PTT only"):
                    select(self.d, True, True)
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

    def test_legacy_build_cannot_select_higher_levels(self):
        for level in ("low", "med", "high", "invalid"):
            with self.assertRaises(ValueError):
                select(self.d, True, True, level)
        self.d.tx_drive.assert_not_called()

    def test_matching_power_only(self):
        for index, (level, drive) in enumerate(zip(("xlow","low","med","high"),(96,256,512,1024))):
            radio = {**self.ready, "board.tx_build":"16", "board.tx_pending_apc":"0",
                     "power":str(index), "power_count":"4", "power_names":"XLow/Low/Med/High",
                     "tx_hz":"462637500"}
            confirmed = {**radio, "board.tx_enabled":"1", "board.tx_window_ms":"29995",
                         "board.tx_pending_apc":str(drive)}
            self.d.view.side_effect = [radio,radio,confirmed]
            self.d.tx_drive.reset_mock()
            with self.assertRaises(ValueError):
                select(self.d, True, True, "high" if index == 0 else "xlow")
            self.d.tx_drive.assert_not_called()
            select(self.d, True, True, level)
            self.d.tx_drive.assert_called_once_with(drive)
            for change in ({"board.tx_pending_apc":"999"}, {"power":"255"}):
                self.d.view.side_effect = [radio,{**confirmed,**change}]
                self.d.tx_drive.reset_mock()
                with self.assertRaises(ValueError):
                    select(self.d, True, True, level)
                self.assertEqual(self.d.tx_drive.call_args_list,[call(drive),call(0)])
