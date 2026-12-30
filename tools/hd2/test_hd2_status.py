# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
import unittest
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
from types import SimpleNamespace
from unittest.mock import MagicMock, Mock, patch

from hd2_status import main, rd, sample


class StatusTest(unittest.TestCase):
    def test_digital_counters_without_ids_or_location(self):
        link = Mock()
        link.version.return_value = {"board": "HD2-V2-GPS"}
        sections = {
            "dmr": {"dmr.hear_all": "1", "dmr.own_id": "1234"},
            "dmr_stats": {"voice.rx_frames": "42", "call.rx_voice_bursts": "14"},
            "p25": {"p25.rx_chunks": "867", "p25.run.rx_nac": "3966", "p25v.frames": "21",
                    "p25.unit_id": "1234", "p25.src": "5678"},
            "aprs": {"pos.lat": "private", "pos.lon": "private"},
        }
        link.view.side_effect = lambda names: sections.get(names[0], {})
        self.assertEqual(sample(link), {
            "board": "HD2-V2-GPS", "dmr.hear_all": "1", "voice.rx_frames": "42",
            "call.rx_voice_bursts": "14",
            "p25.rx_chunks": "867", "p25.run.rx_nac": "3966", "p25v.frames": "21",
        })

    def test_fm_audio_diagnostics(self):
        link = Mock()
        link.version.return_value = {"board": "HD2-V2-GPS"}
        board = {"board.fm_policy": "8", "board.fm_gain": "0x0600", "board.fm_step": "10",
                 "board.audio_path": "0", "board.rf_ctrl": "0x4826"}
        link.view.side_effect = lambda names: board if names == ["board"] else {}
        self.assertEqual(sample(link), {"board": "HD2-V2-GPS", **board})

    def test_mac_port_is_used_for_read_only_capture(self):
        dev = "/dev/cu.usbserial-130"
        cable = SimpleNamespace(device=dev, vid=0x1a86, pid=0x7523)
        serial = Mock()
        port = MagicMock()
        serial.Serial.return_value = port
        listing = Mock()
        listing.comports.return_value = [cable]
        with patch("sys.argv", ["hd2_status", "--read", "--port", dev]), \
             patch.object(rd, "serial", serial), patch.object(rd, "list_ports", listing), \
             patch.object(rd, "DebugLink") as debug, redirect_stdout(StringIO()):
            debug.return_value.version.return_value = {"board": "HD2-V2-GPS"}
            debug.return_value.view.return_value = {}
            main()
        self.assertEqual(port.port, dev)
        self.assertFalse(port.dtr)
        self.assertFalse(port.rts)
        debug.assert_called_once_with(dev, timeout=1.25, s=port)

    def test_wrong_cable_is_not_opened(self):
        dev = "/dev/cu.usbserial-130"
        serial = Mock()
        listing = Mock()
        listing.comports.return_value = [SimpleNamespace(device=dev, vid=0x0403, pid=0x6001)]
        with patch("sys.argv", ["hd2_status", "--read", "--port", dev]), \
             patch.object(rd, "serial", serial), patch.object(rd, "list_ports", listing), \
             redirect_stderr(StringIO()), self.assertRaises(SystemExit):
            main()
        serial.Serial.assert_not_called()

    def test_missing_p25_section(self):
        link = Mock()
        link.version.return_value = {"board": "HD2-V2-GPS"}

        def view(names):
            if names == ["p25"]:
                raise rd.DebugLinkError("unsupported")
            return {"dmr.active": "1"} if names == ["dmr"] else {}

        link.view.side_effect = view
        row = sample(link)
        self.assertEqual(row["unavailable"], ["p25"])
        self.assertEqual(row["dmr.active"], "1")

    def test_other_board(self):
        link = Mock()
        link.version.return_value = {"board": "other"}
        with self.assertRaises(ValueError):
            sample(link)
        link.view.assert_not_called()
