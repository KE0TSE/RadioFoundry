#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Joseph Bay (KE0TSE)
# Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
"""The feature picker's data for the fork's own radios, read from the firmware checkout that builds them.

    tools/fork_build/board_data.py --repo fw --boards mduv380,md9600,d578uv --git <commit> --out part.json
    tools/fork_build/board_data.py --merge part1.json part2.json --api https://... --out fork-builds.json

The web site is built from main, but the MM ComTech images come from other branches and another repository
(p25-rx-release2, KE0TSE/radioworks p25-tx-audio), whose feature switches differ from main's. The flasher's picker has
to offer exactly the switches the image's own code has, so this script reads them from that checkout, with the same
code the site uses (its site/rfoundrysite/repo.py: features(), variants(), boards()).

The first form writes one checkout's part: its features, variants and the boards asked for (with their variant boards
and second chips). The second merges the parts into static/firmware/fork-builds.json, which the flasher reads
(site/static/js/flasher/forkbuilds.js) together with the build service's address (tools/fork_build/README.md).
"""
import argparse
import json
import os
import re
import subprocess
import sys

KEEP_FEATURE = ("name", "title", "group", "help", "needs", "warning")
# switches the fork added without a feature-matrix row: their title and group in the picker (others: the name)
EXTRA = {
    "DSTAR": ("D-STAR voice", "Radio and voice"),
    "DSTAR_TX_EQ": ("D-STAR microphone shaping", "Radio and voice"),
    "DSTAR_TX_GMSK": ("D-STAR GMSK transmit", "Radio and voice"),
    "PAGER": ("Two-tone and QCII paging", "Radio and voice"),
    "MDC": ("MDC-1200", "Radio and voice"),
    "NOAA_ALERT": ("NOAA weather alerts", "Radio and voice"),
    "VOICE_PROMPTS": ("Voice prompts", "User interface"),
    "W2_AUDIO": ("Speaker EQ styles", "Radio and voice"),
    "W2_STYLES": ("Tactical and Future display styles", "User interface"),
    "W2_STYLE_STANDARD": ("Standard display style", "User interface"),
    "FREQ_SEARCH": ("Frequency search", "User interface"),
    "RSSI_GRAPH": ("RSSI graph", "User interface"),
    "SPECTRUM_SCOPE": ("Spectrum scope", "User interface"),
    "APRS_MAP": ("APRS map", "User interface"),
    "MIC_METER": ("Mic level while transmitting", "User interface"),
    "DMR_RX_LOG": ("DMR receive log (debug link)", "Bench"),
}
FALLBACK_GROUP = "MM ComTech extras"

# What the picker says about a switch, where the firmware's own comment is for programmers
HELP = {
    "MDC": "Sends your MDC-1200 unit ID at the start or end of an FM transmission, and shows the IDs of others. Off until the "
           "codeplug has an ID.",
    "NOAA_ALERT": "On the seven weather channels, sounds the alert on the 1050 Hz alarm tone and shows what the SAME message says.",
    "FREQ_SEARCH": "Tools > Frequency search: finds the frequency and CTCSS tone of a radio transmitting close by. The receiver "
                   "sweeps for it, which takes from a few seconds to about a minute.",
    "MIC_METER": "A bar with your microphone's level on the transmit screen in DMR, P25 and the other digital voice modes.",
}

# A warning the picker shows beside the switch (forkbuilds.js, app.js): what turning it on means on the air
WARNINGS = {
    "DMR_EMERGENCY": "Warning: holding the emergency key sends an emergency alarm to your talkgroup and then transmits "
                     "your microphone by itself for 10 seconds (hot mic), without PTT. On a ham network that alarm "
                     "reaches everyone on the talkgroup. Set Hot mic to 0 and the target in Settings > Talk & listen "
                     "after flashing.",
}

KEEP_BOARD =("required", "config", "unsupported", "not_written", "unconfirmed", "default_off")


def board_record(r):
    return {k: r.get(k) if r.get(k) is not None else ([] if k != "config" and k != "default_off" else {}) for k in KEEP_BOARD}


def read_checkout(root, board_ids, git, repo_name):
    sys.path.insert(0, os.path.join(os.path.abspath(root), "site"))
    from rfoundrysite import repo  # the checkout's own copy
    # switches added with "FEATURES += X" (the release branch's RSSI_GRAPH and SPECTRUM_SCOPE) besides the FEATURES list
    base_names = repo.feature_names

    def all_names(text=None):
        text = text if text is not None else repo.read("config/features.mk")
        names = base_names(text)
        for m in re.finditer(r"^FEATURES\s*\+=\s*(.+)$", text, re.M):
            names += [n for n in m.group(1).split() if n not in names]
        return names
    repo.feature_names = all_names
    feats = repo.features()
    for f in feats:
        title, group = EXTRA.get(f["name"], (None, None))
        f["title"] = f.get("title") or title or f["name"].replace("_", " ").capitalize()
        f["group"] = f.get("group") or group or FALLBACK_GROUP
        f["help"] = HELP.get(f["name"], f.get("help"))
        if f["name"] in WARNINGS:
            f["warning"] = WARNINGS[f["name"]]
        for key in ("help", "title"):
            if f.get(key):
                f[key] = f[key].replace("RadioFoundry", "MM ComTech")
    variants = repo.variants()
    # only the boards asked for (and their variant boards and second chips): another board of the branch may list a
    # switch its FEATURES doesn't have (the release branch's dm32 does), which only matters to that board's site page
    reg = repo.registry("site")
    want = dict(reg, boards=[r for r in reg["boards"] if r["id"] in board_ids
                             or any(vb["id"] in board_ids for vb in r.get("variant_boards", []))])
    repo.registry = lambda view="site": want
    # a variant that doesn't configure on one of these boards (the release branch's commercial on the D578UV-A) isn't
    # offered for this firmware: the picker's variant cards are the ones every board here can build
    ids = set()
    for r in want["boards"]:
        ids.add(r["id"])
        ids.update(vb["id"] for vb in r.get("variant_boards", []))
        if r["flash"].get("second"):
            ids.add(r["flash"]["second"]["board"])

    def configures(v):
        for bid in sorted(ids):
            cmd = ["make", "-s", "--no-print-directory", "BOARD=" + bid, "VARIANT=" + v, "print-config"]
            p = subprocess.run(cmd, cwd=os.path.abspath(root), capture_output=True, text=True)
            if p.returncode:
                print("board_data: variant %s left out: %s" % (v, p.stderr.strip()[-200:]), file=sys.stderr)
                return False
        return True
    variants = [v for v in variants if v["id"] == "full" or configures(v["id"])]
    boards, _ = repo.boards([f["name"] for f in feats], [v["id"] for v in variants])
    out = {}
    for r in boards:
        if r["id"] in board_ids:
            out[r["id"]] = board_record(r)
            second = r["flash"].get("second")
            if second:
                out[r["id"]]["second"] = {"board": second["board"], "required": second.get("required", []),
                                          "config": second.get("config", {})}
        for vb in r.get("variant_boards", []):
            if vb["id"] in board_ids or r["id"] in board_ids:
                out[vb["id"]] = board_record(vb)
    missing = sorted(set(board_ids) - set(out))
    if missing:
        sys.exit("board_data: %s has no board %s" % (root, ", ".join(missing)))
    return {"repo": repo_name, "git": git,
            "features": [{k: f.get(k) for k in KEEP_FEATURE} for f in feats],
            "variants": [{"id": v["id"], "title": v["title"], "summary": v["summary"], "off": v["off"]} for v in variants],
            "boards": out}


def merge(parts, api):
    """One file for the flasher: each firmware's features and variants once, and each board pointing at its firmware."""
    firmwares, boards = [], {}
    for p in parts:
        idx = len(firmwares)
        firmwares.append({"repo": p["repo"], "git": p["git"], "features": p["features"], "variants": p["variants"]})
        for bid, b in p["boards"].items():
            if bid in boards:
                sys.exit("board_data: %s is in two parts" % bid)
            boards[bid] = dict(b, firmware=idx)
    return {"format": "mmcomtech-fork-builds/1", "api": api or "", "firmwares": firmwares, "boards": boards}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--repo", help="the firmware checkout")
    ap.add_argument("--repo-name", default="", help="its GitHub owner/name")
    ap.add_argument("--boards", help="comma list of board ids")
    ap.add_argument("--git", default="", help="the checkout's commit")
    ap.add_argument("--merge", nargs="*", help="parts to merge")
    ap.add_argument("--api", default="", help="the build service's address, ending in /v1/ (empty: no picker)")
    ap.add_argument("--out", required=True)
    a = ap.parse_args(argv)
    if a.merge is not None:
        parts = []
        for p in a.merge:
            with open(p, encoding="utf-8") as f:
                parts.append(json.load(f))
        data = merge(parts, a.api)
    else:
        if not a.repo or not a.boards:
            ap.error("--repo and --boards, or --merge")
        data = read_checkout(a.repo, [b for b in a.boards.split(",") if b], a.git, a.repo_name)
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    with open(a.out, "w", encoding="utf-8") as f:
        json.dump(data, f, separators=(",", ":"))
    print("board_data: %s (%s)" % (a.out, ", ".join(sorted(data["boards"]))))
    return 0


if __name__ == "__main__":
    sys.exit(main())
