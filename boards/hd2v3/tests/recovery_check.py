# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 MM ComTech
"""Check HD2 reference material offline. No device access or restore operations."""
import argparse
import base64
import hashlib
import json
from pathlib import Path
import struct
import zipfile

import image_info

BASE = 0x0300D000
# Exact payload lengths for the observed v4 core profile, in acquisition order.
LENGTHS = {4: 10, 6: 148, 7: 3202, 8: 198002, 9: 200, 11: 3618,
           12: 68, 34: 16, 30: 770, 32: 350002, 33: 69502}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def decode(doc):
    snapshot = doc["snapshot"]
    packed = json.dumps(snapshot, separators=(",", ":"), ensure_ascii=False).encode()
    require(hashlib.sha256(packed).hexdigest() == doc["sha256"], "Snapshot checksum mismatch")
    require(snapshot["format"] == "MM-HD2-v4" and snapshot["mode"] == "config",
            "Expected a v4 core snapshot")
    blocks = snapshot["blocks"]
    require([b["type"] for b in blocks] == list(LENGTHS), "Unexpected block sequence")
    result = {}
    for b in blocks:
        t = b["type"]
        size = LENGTHS[t]
        pages = b["pages"]
        require(b["reported"] == len(pages) == (size + 1023) // 1024,
                "Page count mismatch")
        payload = bytearray()
        for page in pages:
            part = base64.b64decode(page, validate=True)
            require(len(part) == min(1024, size - len(payload)), "Invalid page length")
            payload.extend(part)
        result[t] = payload
    require(result[4][:5] == bytes([1, 1, 3, 2, 1]), "Unexpected version fields")
    return result


def u16(data, offset=0):
    return struct.unpack_from("<H", data, offset)[0]


def zone_layout(blocks):
    channels = blocks[8]
    total = u16(channels)
    require(total <= 3000, "Channel count exceeds table")
    slots = {u16(channels, 2 + i * 2) for i in range(total)}
    require(len(slots) == total and all(i < 3000 for i in slots), "Invalid channel index")
    zones = blocks[7]
    count = u16(zones)
    require(count <= 64, "Zone count exceeds table")

    def plausible(width):
        stride = 16 + 2 * width
        if 130 + count * stride > len(zones):
            return False
        for i in range(count):
            start = 130 + i * stride
            members = u16(zones, start + 14)
            if members > width:
                return False
            for j in range(members):
                if u16(zones, start + 16 + 2 * j) not in slots:
                    return False
            if members < width and u16(zones, start + 16 + 2 * members) != 0xffff:
                return False
        return True

    choices = [width for width in (16, 32) if plausible(width)]
    require(choices, "No consistent zone layout for this profile")
    return choices[0] if len(choices) == 1 else None


def inventory(blocks):
    """Count references only when the observed record width is unambiguous."""
    width = zone_layout(blocks)
    zones = blocks[7]
    result = dict(channels=u16(blocks[8]), zones=u16(zones), width=width)
    if width is None:
        return result
    starts = [130 + i * (16 + 2 * width) for i in range(result["zones"])]
    sizes = [u16(zones, start + 14) for start in starts]
    referenced = {u16(zones, start + 16 + j * 2)
                  for start, size in zip(starts, sizes) for j in range(size)}
    result.update(memberships=sum(sizes), distinct=len(referenced),
                  wide_zones=sum(size > 16 for size in sizes),
                  beyond_16=sum(max(0, size - 16) for size in sizes))
    return result


def reference_end(data):
    require(len(data) == image_info.SIZE and
            hashlib.sha256(data).hexdigest() == image_info.DIGEST,
            "Unknown application file")
    return BASE + len(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("application", type=Path)
    parser.add_argument("snapshot", type=Path)
    args = parser.parse_args()
    try:
        end = reference_end(image_info.read_app(args.application))
        print(f"Reference matched. Inferred file span [0x{BASE:08X}, 0x{end:08X})")
        with args.snapshot.open("rb") as stream:
            raw = stream.read(2_000_001)
        require(len(raw) <= 2_000_000, "Oversized snapshot")
        stats = inventory(decode(json.loads(raw)))
        width = stats["width"]
        print("Core snapshot checksum, geometry and version fields matched.")
        print(f"Channels {stats['channels']}, zones {stats['zones']}.")
        print("Core only. Separate type 31 address book absent.")
        if width is None:
            print("Ambiguous zone layout. Preserve the existing application.")
        else:
            print(f"Consistent with {width} channels per zone.")
            print(f"Memberships {stats['memberships']}, distinct slots {stats['distinct']}.")
        if width == 32:
            print(f"Zones over 16 slots {stats['wide_zones']}, entries beyond 16 {stats['beyond_16']}.")
            print("Extended zone layout. A 16-channel reader can misinterpret records.")
    except (ValueError, KeyError, TypeError, OSError, RuntimeError, zipfile.BadZipFile):
        print("Check failed. Verify both local files and their profile.")
        return 2
    print("Recovery unverified. No bootloader, calibration or flash backup established.")
    return 0 if width is not None else 1


if __name__ == "__main__":
    raise SystemExit(main())
