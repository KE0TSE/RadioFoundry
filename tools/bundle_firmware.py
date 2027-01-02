#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Put release images into the site for the web flasher to install without the build service.

    tools/bundle_firmware.py --name "KE0TSE Firmware" --out site/static/firmware DIR [DIR ...]

Each DIR holds release images and their manifests (tools/release.py --out). Every image whose manifest checks out is
copied to --out with its manifest, and --out/bundled.json lists them: board, build options, version, git and its time, the image,
the manifest and the image's SHA-256. The flasher (site/static/js/flasher/app.js loadBundledList) installs the one for
the radio and its build options. Two images for one board and the same build options stop the script.
"""
import argparse
import glob
import hashlib
import json
import os
import shutil
import sys


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--name", required=True, help="the name the flasher shows for these images")
    ap.add_argument("--out", required=True)
    ap.add_argument("dirs", nargs="+")
    args = ap.parse_args(argv)
    os.makedirs(args.out, exist_ok=True)
    images, seen = [], {}
    for d in args.dirs:
        for mpath in sorted(glob.glob(os.path.join(d, "*.json"))):
            with open(mpath, encoding="utf-8") as f:
                m = json.load(f)
            if not str(m.get("format", "")).endswith("-release/1"):
                continue
            img = os.path.join(d, m["image"]["file"])
            with open(img, "rb") as f:
                data = f.read()
            sha = hashlib.sha256(data).hexdigest()
            if sha != m["image"]["sha256"] or len(data) != m["image"]["size"]:
                sys.exit("bundle_firmware: %s doesn't match its manifest %s" % (img, mpath))
            opts = m.get("build_options") or {}
            key = (m["board"], tuple(sorted(opts.items())))
            if key in seen:
                sys.exit("bundle_firmware: %s and %s are both for %s %s" % (seen[key], mpath, m["board"], opts or ""))
            seen[key] = mpath
            shutil.copy2(img, args.out)
            shutil.copy2(mpath, args.out)
            images.append({"name": args.name, "board": m["board"], "options": opts, "version": m["version"],
                           "git": m.get("git", ""), "git_time": m.get("git_time"), "image": os.path.basename(img),
                           "manifest": os.path.basename(mpath), "size": len(data), "sha256": sha})
    if not images:
        sys.exit("bundle_firmware: no release images in %s" % ", ".join(args.dirs))
    with open(os.path.join(args.out, "bundled.json"), "w", encoding="utf-8") as f:
        json.dump({"format": "rfoundry-bundled/1", "images": images}, f, indent=1)
        f.write("\n")
    for i in images:
        print("bundled: %s %s %s (%s)" % (i["board"], i["options"] or "", i["version"], i["image"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
