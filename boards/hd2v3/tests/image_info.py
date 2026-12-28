# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 MM ComTech
"""Compare a local HD2 application with the V3.2.1 reference. No radio access."""
import argparse
import hashlib
from pathlib import Path
import re
import struct
import zipfile

SIZE = 909708
DIGEST = "a51f883690cd4cf2df863234393da55e36e156bcca86a5f596e417be12f7384b"
LIMIT = 1024 * 1024


def read_app(path):
    if path.suffix.lower() == ".zip":
        with zipfile.ZipFile(path) as package:
            images = [x for x in package.infolist()
                      if not x.is_dir() and x.filename.lower().endswith(".bin")]
            if len(images) != 1:
                raise ValueError("Expected one .bin file in the archive")
            with package.open(images[0]) as stream:
                data = stream.read(LIMIT + 1)
    elif path.suffix.lower() == ".bin":
        with path.open("rb") as stream:
            data = stream.read(LIMIT + 1)
    else:
        raise ValueError("Supply a .bin or .zip file")
    if not 0 < len(data) <= LIMIT:
        raise ValueError("Empty image or over the 1 MiB analysis limit")
    return data


def candidates(data):
    # Count distinct aligned little-endian pointers to NUL-bounded printable runs.
    # Repeated references to a single address count once. Never print string contents.
    starts = {m.start() + 1 for m in re.finditer(rb"\x00[ -~]{12,}(?=\x00)", data)}
    words = {v for v, in struct.iter_unpack("<I", data[:len(data) // 4 * 4])
             if 0x03000000 <= v < 0x03100000}
    return sorted(((sum(base + offset in words for offset in starts), base)
                   for base in range(0x03000000, 0x03100000, 4096)),
                  key=lambda pair: -pair[0])


def report(data):
    digest = hashlib.sha256(data).hexdigest()
    match = len(data) == SIZE and digest == DIGEST
    print(f"{len(data)} bytes, SHA-256 {digest}")
    print("Matches V3.2.1 reference" if match else "Unknown image")
    for hits, base in candidates(data)[:3]:
        if hits:
            print(f"Candidate 0x{base:08X}  {hits} distinct references")
    print("Offline comparison only. No compatibility or authenticity guarantee.")
    return 0 if match else 1


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("file", type=Path)
    try:
        raise SystemExit(report(read_app(parser.parse_args().file)))
    except (ValueError, OSError, RuntimeError, zipfile.BadZipFile) as exc:
        parser.error(str(exc))
