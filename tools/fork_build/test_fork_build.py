# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Joseph Bay (KE0TSE)
# Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
"""The feature picker's scripts: python3 -m pytest tools/fork_build"""
import json
import os
import sys

import pytest

sys.path.insert(0, os.path.dirname(__file__))
import board_data  # noqa: E402
import custom_build as cb  # noqa: E402


def test_features_are_checked():
    assert cb.parse_features("FM DMR,FM") == ["DMR", "FM"]
    for bad in ("fm", "DMR;rm", "$(X)", "A" * 49):
        with pytest.raises(cb.Refused, match="^unknown feature"):
            cb.parse_features(bad)


def test_options_are_checked():
    assert cb.parse_options("POWER=10w BAND=vhf") == {"POWER": "10w", "BAND": "vhf"}
    with pytest.raises(cb.Refused, match="^unknown option"):
        cb.parse_options("POWER=$(x)")


def test_too_big_is_the_text_the_flasher_reads():
    log = "ld: region `FLASH' overflowed by 4100 bytes\ncollect2: error: ld returned 1 exit status"
    assert cb.too_big(log) == "too big: FLASH overflowed by 4100 bytes"
    assert cb.too_big("error: something else") is None


def test_a_refused_build_leaves_result_json(tmp_path):
    out = tmp_path / "out"
    code = cb.main(["--fw", str(tmp_path), "--board", "dm32", "--features", "bad name", "--build-id", "0" * 24,
                    "--version-prefix", "x", "--out", str(out)])
    assert code == 1
    r = json.loads((out / "result.json").read_text())
    assert r["status"] == "failed" and r["error"].startswith("unknown feature")


def test_hd2_takes_only_its_own_extras(tmp_path):
    (tmp_path / "boards" / "hd2v3").mkdir(parents=True)
    (tmp_path / "boards" / "hd2v3" / "options.json").write_text('{"options": [{"name": "HD2_OPT_ARS"}]}')
    for text in ("HD2_TX=off", "HD2_OPT_ARS=y", "HD2_OPT_X=on"):
        out = tmp_path / "out"
        assert cb.main(["--fw", str(tmp_path), "--board", "hd2v3", "--options", text, "--build-id", "0" * 24,
                        "--version-prefix", "x", "--out", str(out)]) == 1
        assert json.loads((out / "result.json").read_text())["error"].startswith("unknown option")


def test_merge_points_each_board_at_its_firmware():
    a = {"repo": "KE0TSE/RadioFoundry", "git": "a" * 40, "features": [], "variants": [], "boards": {"mduv380": {"config": {}}}}
    b = {"repo": "KE0TSE/radioworks", "git": "b" * 40, "features": [], "variants": [], "boards": {"dm32": {"config": {}}}}
    m = board_data.merge([a, b], "https://x.example/v1/")
    assert m["format"] == "mmcomtech-fork-builds/1" and m["api"] == "https://x.example/v1/"
    assert m["boards"]["dm32"]["firmware"] == 1 and m["firmwares"][1]["git"] == "b" * 40
    with pytest.raises(SystemExit):
        board_data.merge([a, a], "")
