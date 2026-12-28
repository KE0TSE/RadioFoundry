#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Joseph Bay (KE0TSE)
# Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
"""The Mountain Man ComTech start screen mark: peaks with snowcaps, a lattice tower in a rising sun, in four solid
colors on transparent, for tools/boot_image.py --flat. Needs cairocffi and Pillow.

    tools/boot_art/mountain_mark.py 120 44 tools/boot_art/mountain_mark_120x44.png    (MD-UV380 family)
    tools/boot_art/mountain_mark.py 200 74 tools/boot_art/mountain_mark_200x74.png    (DM-32UV)
"""
import sys, math
import cairocffi as cairo
from PIL import Image

PAL = {
    "sun": (242, 134, 46),
    "lit": (84, 104, 128),
    "shade": (44, 56, 72),
    "snow": (236, 241, 245),
}

def draw(W, H, path, sun=True, tower=True):
    s = cairo.ImageSurface(cairo.FORMAT_ARGB32, W, H)
    c = cairo.Context(s)
    c.set_antialias(cairo.ANTIALIAS_NONE)
    u = W / 100.0          # design units: 100 wide
    vh = H / u             # height in units
    base = vh
    def col(n):
        r, g, b = PAL[n]; c.set_source_rgb(r / 255, g / 255, b / 255)
    def poly(pts, n):
        col(n); c.move_to(pts[0][0] * u, pts[0][1] * u)
        for x, y in pts[1:]: c.line_to(x * u, y * u)
        c.close_path(); c.fill()
    # peaks: (x of top, y of top, half width at base)
    top = vh * 0.36 if tower else vh * 0.08
    # back to front: the far ends, the shoulders, the main peak
    peaks = [(13, base * 0.70, 15), (87, base * 0.66, 16), (30, base * 0.48, 21), (71, base * 0.44, 22), (50, top, 31)]
    if sun:
        col("sun"); c.arc(50 * u, vh * 0.31 * u, vh * 0.30 * u, 0, 2 * math.pi); c.fill()
    for i, (px, py, hw) in enumerate(peaks):
        # lit left face, shaded right face, a ridge line a little right of center
        poly([(px - hw, base), (px, py), (px + hw * 0.12, base)], "lit")
        poly([(px, py), (px + hw, base), (px + hw * 0.12, base)], "shade")
        # snowcap: down a fifth of the height, a zigzag lower edge
        sh = (base - py) * 0.30
        sw = hw * sh / (base - py)
        y2 = py + sh
        poly([(px, py), (px + sw, y2), (px + sw * 0.45, y2 - sh * 0.22), (px + sw * 0.05, y2 + sh * 0.05),
              (px - sw * 0.40, y2 - sh * 0.25), (px - sw, y2)], "snow")
    if tower:
        # lattice tower on the main peak: legs, three cross braces, a mast
        col("shade"); c.set_line_width(max(1.0, u * 0.8))
        tx, ty = 50, top
        h = top - 0.3
        c.move_to((tx - 2.6) * u, (ty + 0.5) * u); c.line_to(tx * u, (ty - h * 0.8) * u); c.line_to((tx + 2.6) * u, (ty + 0.5) * u); c.stroke()
        c.move_to(tx * u, (ty - h * 0.8) * u); c.line_to(tx * u, (ty - h) * u); c.stroke()
        for k in (0.25, 0.5):
            y = ty - h * k; w = 2.6 * (1 - k / 0.8)
            c.move_to((tx - w) * u, y * u); c.line_to((tx + w) * u, y * u); c.stroke()
    s.write_to_png(path)
    # snap every pixel to the palette or transparent
    im = Image.open(path).convert("RGBA")
    px = im.load()
    pal = list(PAL.values())
    for y in range(H):
        for x in range(W):
            r, g, b, a = px[x, y]
            if a < 128:
                px[x, y] = (0, 0, 0, 0); continue
            r, g, b = (r * 255 // a, g * 255 // a, b * 255 // a) if a else (0, 0, 0)
            best = min(pal, key=lambda p: (p[0]-r)**2 + (p[1]-g)**2 + (p[2]-b)**2)
            px[x, y] = best + (255,)
    im.save(path)

if __name__ == "__main__":
    W, H = int(sys.argv[1]), int(sys.argv[2])
    draw(W, H, sys.argv[3])
