#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 MM ComTech
"""Put the HD2 V3 image into the site for the web flasher (site/static/js/flasher/hd2ui.js).

    tools/bundle_hd2.py --repo DIR --version NAME --out site/static/firmware

DIR is a checkout of the HD2's branch with the image built (build/hd2v3/rfoundry_hd2v3.bin). The image goes to --out
with hd2v3.json beside it: version, git, file, size, SHA-256 and the codec map (boards/hd2v3/codec-3.2.1.json), which
says where the voice codec is in the owner's own backup. An image that holds a codec, or isn't one the page can install,
stops the script.

--option NAME (again for more) says what the image was built with, for a custom build (tools/fork_build/custom_build.py);
--release writes the form the build service serves. The extras the page offers come from boards/hd2v3/options.json.
"""
import argparse
import hashlib
import json
import os
import struct
import subprocess
import sys

APP_BASE, SLOT = 0x0300D000, 0x030D6000  # boards/hd2v3/memory.ld, as in site/static/js/flasher/hd2.js


def check(image, codec):
    """What is wrong with an image, or None."""
    if not 0x10000 < len(image) <= SLOT - APP_BASE:
        return "%d bytes isn't an image that ends before the codec slot" % len(image)
    if b"HD2-V3" not in image:
        return "it isn't an HD2 V3 image"
    # the codec's first two words (hrc7000_codec.py CODEC_SIG) are in the firmware's own check too, so the code after them
    # decides, by its SHA-256
    sig, at = struct.pack("<II", 0x152514D8, 0x74C776CD), -1
    while (at := image.find(sig, at + 1)) >= 0:
        if hashlib.sha256(image[at:at + codec["code"]["len"]]).hexdigest() == codec["code"]["sha256"]:
            return "it carries a voice codec: never publish a merged image"
    for part in ("code", "tables"):
        if not {"flash", "len", "run", "sha256"} <= set(codec[part]):
            return "the codec map has no %s window" % part
    return None


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--repo", required=True)
    ap.add_argument("--version", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--option", action="append", default=[], help="an extra the image was built with")
    ap.add_argument("--release", action="store_true", help="the build service's form")
    args = ap.parse_args(argv)
    with open(os.path.join(args.repo, "build", "hd2v3", "rfoundry_hd2v3.bin"), "rb") as f:
        image = f.read()
    with open(os.path.join(args.repo, "boards", "hd2v3", "codec-3.2.1.json"), encoding="utf-8") as f:
        codec = json.load(f)
    bad = check(image, codec)
    if bad:
        sys.exit("bundle_hd2: %s" % bad)
    git = subprocess.run(["git", "-C", args.repo, "rev-parse", "HEAD"], capture_output=True, text=True, check=True).stdout.strip()
    when = int(subprocess.run(["git", "-C", args.repo, "show", "-s", "--format=%ct", "HEAD"], capture_output=True, text=True, check=True).stdout)
    name = "rfoundry-hd2v3-%s.bin" % args.version
    extras = os.path.join(args.repo, "boards", "hd2v3", "options.json")
    options = json.load(open(extras, encoding="utf-8"))["options"] if os.path.exists(extras) else []
    info = {"format": "mmcomtech-hd2v3-release/1" if args.release else "mmcomtech-hd2v3/1", "version": args.version, "git": git, "git_time": when,
            "file": name, "size": len(image), "sha256": hashlib.sha256(image).hexdigest(), "codec": codec, "options": options,
            "built_with": sorted(args.option)}
    if args.release:
        info["image"] = {"file": name}
    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(args.out, name), "wb") as f:
        f.write(image)
    with open(os.path.join(args.out, "hd2v3.json"), "w", encoding="utf-8") as f:
        json.dump(info, f, indent=1)
        f.write("\n")
    print("bundled: hd2v3 %s (%d bytes)" % (args.version, len(image)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
