# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""Check the actual indexed Home image across all eight tactical palettes."""
from pathlib import Path
import subprocess
import tempfile
import zlib


def pixel_reader(png):
    # sim/ui_png.c emits one unfiltered RGB scanline per row at scale 1.
    width = int.from_bytes(png[16:20], "big")
    offset = 8
    data = bytearray()
    while offset < len(png):
        size = int.from_bytes(png[offset:offset + 4], "big")
        if png[offset + 4:offset + 8] == b"IDAT":
            data.extend(png[offset + 8:offset + 8 + size])
        offset += size + 12
    rows = zlib.decompress(data)
    pitch = width * 3 + 1
    assert not any(rows[::pitch])

    def pixel(x, y):
        start = y * pitch + 1 + 3 * x
        return rows[start:start + 3]

    return pixel


def check(geometry, theme, output):
    script = f"theme:dark field:{theme} quick 7 ctx 6 ctx 6 wait:3000"
    subprocess.run(["./uiSim", "--geom", geometry, "--scale", "1", "--script", script,
                    "--out", str(output)], check=True, stdout=subprocess.DEVNULL)
    pixel = pixel_reader(output.read_bytes())
    tall = "x320" in geometry
    x, y = (6, 23) if tall else (2, 13)
    edge = pixel(x, y + 6)
    assert edge == pixel(x + 12, y), (geometry, theme, "corner")
    assert edge != pixel(x + 1, y + 6), (geometry, theme, "border width")
    # The entire header rule stays one color even on camouflage themes.
    rule = y + (24 if tall else 21 if geometry in ("220x176", "310x240") else 14 if geometry == "160x120i5" else 15)
    assert all(pixel(i, rule) == pixel(16, rule) for i in range(16, 138)), (geometry, theme, "rule")
    assert pixel(18, rule) != pixel(18, rule + 1), (geometry, theme, "rule contrast")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        for geometry in ('160x120i5', '158x127', '160x128', '220x176', '230x320', '310x240'):
            for theme in range(1, 9):
                check(geometry, theme, Path(tmp) / "screen.png")
            print(geometry, "8 tactical themes passed")
