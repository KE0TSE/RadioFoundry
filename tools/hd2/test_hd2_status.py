# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
import unittest
from unittest.mock import Mock

from hd2_status import rd, sample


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
