#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Joseph Bay (KE0TSE)
# Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
"""One custom image for the MM ComTech web flasher's feature picker, built in a firmware checkout.

    tools/fork_build/custom_build.py --fw fw --board dm32 --features "DMR FM ..." [--options "BAND=vhf"] \
        --build-id 0123abcd... --version-prefix radioworks-v1.2-5-gabc --out dist [--make-prefix tools/docker/csky-toolchain/run.sh]

The flasher sends the switches the user left on (the names make print-config prints); every other switch the board has
is set off, all of them on the make command line, as RadioFoundry's build service does. The preset the radio reports
(VERSION preset=) is the variant the selection equals, else custom. The image and its release manifest go to --out
(tools/release.py), with result.json, which the build service reads: {"status": "done"} or {"status": "failed",
"error": ...}. The error of an image that doesn't fit is "too big: <region> overflowed by <N> bytes", the text the
flasher turns into its notice (site/static/js/flasher/buildfit.js); a switch the firmware doesn't have is "unknown
feature <NAME>".
"""
import argparse
import glob
import json
import os
import re
import shlex
import subprocess
import sys

NAME = re.compile(r"^[A-Z][A-Z0-9_]{0,47}$")
OPTION = re.compile(r"^([A-Z][A-Z0-9_]{0,31})=([A-Za-z0-9_.-]{1,32})$")
BUILD_ID = re.compile(r"^[0-9a-f]{16,64}$")
OVERFLOW = re.compile(r"region [`'\"]?([A-Za-z0-9_.]+)[`'\"]? overflowed by (\d+) bytes")


class Refused(Exception):
    pass


def parse_features(text):
    names = [n for n in re.split(r"[\s,]+", text or "") if n]
    bad = [n for n in names if not NAME.match(n)]
    if bad:
        raise Refused("unknown feature %s" % bad[0][:48])
    if len(names) > 400:
        raise Refused("too many features")
    return sorted(set(names))


def parse_options(text):
    out = {}
    for item in [x for x in re.split(r"[\s,]+", text or "") if x]:
        m = OPTION.match(item)
        if not m:
            raise Refused("unknown option %s" % item[:48])
        out[m.group(1)] = m.group(2)
    return out


def make_query(fw, board, goal, options, variant=None, env=None):
    cmd = ["make", "-s", "--no-print-directory", "BOARD=" + board, goal] + ["%s=%s" % kv for kv in sorted(options.items())]
    if variant:
        cmd.append("VARIANT=" + variant)
    p = subprocess.run(cmd, cwd=fw, capture_output=True, text=True, env=env)
    if p.returncode:
        raise Refused("make %s: %s" % (goal, (p.stderr.strip().splitlines() or ["failed"])[-1][:300]))
    return p.stdout.split()


def switches(fw, board, options, variant=None):
    """{name: "y"|"n"} for every switch the build has"""
    return dict(kv.split("=", 1) for kv in make_query(fw, board, "print-config", options, variant))


def plan(fw, board, features, options):
    """The make arguments: every switch set, and the preset the selection is"""
    every = switches(fw, board, options)
    unknown = [n for n in features if n not in every]
    if unknown:
        raise Refused("unknown feature %s" % unknown[0])
    want = set(features)
    preset = "custom"
    variants = ["full"] + sorted(os.path.basename(p)[:-3] for p in glob.glob(os.path.join(fw, "config", "variants", "*.mk")))
    for v in variants:
        try:
            cfg = switches(fw, board, options, None if v == "full" else v)
        except Refused:
            continue
        if {n for n, val in cfg.items() if val == "y"} == want:
            preset = v
            break
    config = {"CONFIG_" + n: ("y" if n in want else "n") for n in every}
    return config, preset


def too_big(log):
    m = OVERFLOW.search(log)
    return "too big: %s overflowed by %s bytes" % (m.group(1), m.group(2)) if m else None


def build(a):
    features = parse_features(a.features)
    options = parse_options(a.options)
    if not BUILD_ID.match(a.build_id):
        raise Refused("bad build id")
    config, preset = plan(a.fw, a.board, features, options)
    args = ["make", "-s", "-j%d" % (os.cpu_count() or 2), "BOARD=" + a.board, "RFOUNDRY_PRESET=" + preset]
    args += ["%s=%s" % kv for kv in sorted(options.items())] + ["%s=%s" % kv for kv in sorted(config.items())]
    cmd = shlex.split(a.make_prefix) + args if a.make_prefix else args
    print("custom_build: %s %s, preset %s, %d switches on" % (a.board, options or "", preset, len(features)), flush=True)
    p = subprocess.run(cmd, cwd=a.fw, capture_output=True, text=True)
    log = p.stdout + p.stderr
    sys.stdout.write(log[-20000:])
    if p.returncode:
        errors = [ln.strip() for ln in log.splitlines() if "error:" in ln or "***" in ln]
        raise Refused(too_big(log) or "the build failed: %s" % ((errors or log.strip().splitlines()[-1:] or ["?"])[0])[:400])
    # the release manifest lists the switches from make print-config, which takes them from the environment too
    env = dict(os.environ, **config)
    rel = [sys.executable, "tools/release.py", "--board", a.board, "--version", "%s-custom-%s" % (a.version_prefix, a.build_id[:8]),
           "--out", os.path.abspath(a.out)] + ["--build-option=%s=%s" % kv for kv in sorted(options.items())]
    if a.toolchain:
        rel += ["--toolchain", a.toolchain]
    if preset not in ("full", "custom"):
        rel += ["--variant", preset]
    r = subprocess.run(rel, cwd=a.fw, capture_output=True, text=True, env=env)
    sys.stdout.write(r.stdout + r.stderr)
    if r.returncode:
        raise Refused("packaging failed: %s" % (r.stdout + r.stderr).strip().splitlines()[-1][:300])
    return preset


# The HD2 V3: outside the board registry, so its picks are the extras of boards/hd2v3/options.json on top of the profile
# fork-pages.yml builds. The board's own image check runs on every build
HD2_PROFILE = ["TP_ERROR=", "CONFIG_GPS=y", "CONFIG_APRS=y", "HD2_TX=on", "HD2_APRS_TX=on"]


def build_hd2(a):
    if parse_features(a.features):
        raise Refused("unknown feature %s" % parse_features(a.features)[0])
    options = parse_options(a.options)
    try:
        with open(os.path.join(a.fw, "boards", "hd2v3", "options.json"), encoding="utf-8") as f:
            known = {o["name"] for o in json.load(f)["options"]}
    except (OSError, ValueError, KeyError):
        known = set()
    for name, value in options.items():
        if name not in known or value != "on":
            raise Refused("unknown option %s" % name)
    if not BUILD_ID.match(a.build_id):
        raise Refused("bad build id")
    args = ["make", "-C", "boards/hd2v3", "image-check"] + HD2_PROFILE + ["%s=on" % n for n in sorted(options)]
    p = subprocess.run(shlex.split(a.make_prefix) + args, cwd=a.fw, capture_output=True, text=True)
    log = p.stdout + p.stderr
    sys.stdout.write(log[-20000:])
    if p.returncode:
        errors = [ln.strip() for ln in log.splitlines() if "error:" in ln or "***" in ln]
        raise Refused(too_big(log) or "the build failed: %s" % ((errors or log.strip().splitlines()[-1:] or ["?"])[0])[:400])
    bundle = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "bundle_hd2.py")
    r = subprocess.run([sys.executable, bundle, "--repo", a.fw, "--version", "%s-custom-%s" % (a.version_prefix, a.build_id[:8]),
                        "--out", a.out, "--release"] + ["--option=%s" % n for n in sorted(options)], capture_output=True, text=True)
    sys.stdout.write(r.stdout + r.stderr)
    if r.returncode:
        raise Refused("packaging failed: %s" % (r.stdout + r.stderr).strip().splitlines()[-1][:300])
    return "custom"


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--fw", required=True)
    ap.add_argument("--board", required=True)
    ap.add_argument("--features", default="")
    ap.add_argument("--options", default="")
    ap.add_argument("--build-id", required=True)
    ap.add_argument("--version-prefix", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--make-prefix", default="", help="a wrapper that runs make, such as the C-SKY toolchain's docker script")
    ap.add_argument("--toolchain", default="", help="the compiler line for the manifest (default: release.py asks the compiler)")
    a = ap.parse_args(argv)
    os.makedirs(a.out, exist_ok=True)
    result = {"build": a.build_id, "board": a.board}
    try:
        result.update(status="done", preset=(build_hd2 if a.board == "hd2v3" else build)(a))
        code = 0
    except Refused as e:
        result.update(status="failed", error=str(e))
        print("custom_build: %s" % e, file=sys.stderr)
        code = 1
    with open(os.path.join(a.out, "result.json"), "w", encoding="utf-8") as f:
        json.dump(result, f)
    return code


if __name__ == "__main__":
    sys.exit(main())
