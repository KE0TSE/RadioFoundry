#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Joseph Bay (KE0TSE)
# Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
"""Turn a picture into the start screen's image (core/ui/ui_screens.c draw_boot_image): a C header for one board.

    tools/boot_image.py PICTURE --size 160x84 [--crop X0,Y0,X1,Y1] [--circle] [--colors 12] \\
        [--saturation 1.25] [--flat] [--title TEXT] [--subtitle TEXT] [--tag TEXT] [--accent RRGGBB] \\
        [--preview out.png] > boards/<board>/boot_image_data.h

The picture is cropped (pixels of the original), scaled to --size, its fine texture flattened (OpenCV's mean shift,
when OpenCV is there) so the color runs are long, and cut to --colors colors (at most 15: a 4 bpp panel shows 16 at
once, and the screen's own text needs some). --circle leaves out what is outside the circle the size fits, so the
screen's background shows there. Each row is run-length coded: a byte is index << 4 | (run - 1), runs of 1-16 that
never cross a row, index 15 transparent. Needs Pillow (and opencv-python-headless for the flattening).

--flat is for art already drawn in a few solid colors (tools/boot_art/): no flattening or color boost, and a pixel
whose alpha is under half is transparent. --title, --subtitle and --tag are words the radio draws under the image in
its own fonts (the title as large as fits, the subtitle in --accent, the tag small and dim): a name in letters costs a
few bytes, where the same name in the picture costs kilobytes.
"""
import argparse
import sys

from PIL import Image, ImageEnhance

CLEAR_INDEX = 15


def flatten(img, size):
    """The picture at size, its texture flattened where OpenCV is available"""
    try:
        import cv2
        import numpy as np
    except ImportError:
        return img.resize(size, Image.LANCZOS)
    a = cv2.cvtColor(np.array(img.resize((size[0] * 2, size[1] * 2), Image.LANCZOS)), cv2.COLOR_RGB2BGR)
    a = cv2.pyrMeanShiftFiltering(a, 10, 45)
    a = cv2.resize(a, size, interpolation=cv2.INTER_AREA)
    return Image.fromarray(cv2.cvtColor(a, cv2.COLOR_BGR2RGB))


def convert_flat(path, size, colors):
    """(indexes, palette) of art drawn in solid colors: scaled with nearest neighbour, alpha under half transparent"""
    img = Image.open(path).convert("RGBA")
    if img.size != size:
        img = img.resize(size, Image.NEAREST)
    load = img.load()
    px = [load[x, y] for y in range(size[1]) for x in range(size[0])]
    pal = []
    idx = []
    for r, g, b, a in px:
        if a < 128:
            idx.append(CLEAR_INDEX)
            continue
        if (r, g, b) not in pal:
            if len(pal) == colors:
                sys.exit("boot_image: --flat art has more than %d colors" % colors)
            pal.append((r, g, b))
        idx.append(pal.index((r, g, b)))
    return idx, pal


def convert(path, size, crop=None, circle=False, colors=12, saturation=1.25):
    """(indexes, palette): one index a pixel, row by row, CLEAR_INDEX outside the circle; palette (r, g, b) a color"""
    img = Image.open(path).convert("RGB")
    if crop:
        img = img.crop(crop)
    img = ImageEnhance.Color(flatten(img, size)).enhance(saturation)
    w, h = size
    inside = [True] * (w * h)
    if circle:
        r = min(w, h) / 2.0
        inside = [((x + 0.5 - w / 2.0) ** 2 + (y + 0.5 - h / 2.0) ** 2) <= r * r for y in range(h) for x in range(w)]
        # the colors from the circle alone: what is outside doesn't take a palette entry
        sample = Image.new("RGB", size)
        px = img.load()
        sample.putdata([px[i % w, i // w] if inside[i] else px[w // 2, h // 2] for i in range(w * h)])
        img = sample
    q = img.quantize(colors=colors, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    pal = q.getpalette()[:3 * colors]
    idx = [i if inside[n] else CLEAR_INDEX for n, i in enumerate(q.tobytes())]
    return idx, [tuple(pal[i:i + 3]) for i in range(0, len(pal), 3)]


def rle(idx, w, h):
    out = []
    for y in range(h):
        row = idx[y * w:(y + 1) * w]
        x = 0
        while x < w:
            c, n = row[x], 1
            while x + n < w and row[x + n] == c and n < 16:
                n += 1
            out.append(c << 4 | (n - 1))
            x += n
    return out


def rgb565(c):
    r, g, b = c
    return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3


def preview(idx, pal, w, h, path, scale=3):
    img = Image.new("RGB", (w, h))
    img.putdata([(0, 0, 0) if i == CLEAR_INDEX else pal[i] for i in idx])
    img.resize((w * scale, h * scale), Image.NEAREST).save(path)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("picture")
    ap.add_argument("--size", required=True, help="WxH in pixels")
    ap.add_argument("--crop", help="X0,Y0,X1,Y1 of the picture to use")
    ap.add_argument("--circle", action="store_true", help="only the circle the size fits")
    ap.add_argument("--colors", type=int, default=12)
    ap.add_argument("--saturation", type=float, default=1.25)
    ap.add_argument("--flat", action="store_true", help="art in solid colors with transparency (no flattening)")
    ap.add_argument("--title", help="drawn under the image in the largest font that fits")
    ap.add_argument("--subtitle", help="drawn under the title in the accent color")
    ap.add_argument("--tag", help="drawn under the subtitle, small and dim")
    ap.add_argument("--accent", default="F2862E", help="the subtitle's color, RRGGBB")
    ap.add_argument("--preview", help="also write the result, three times its size, to this PNG")
    a = ap.parse_args(argv)
    w, h = (int(v) for v in a.size.lower().split("x"))
    if not 2 <= a.colors <= 15:
        sys.exit("boot_image: --colors is 2-15")
    crop = tuple(int(v) for v in a.crop.split(",")) if a.crop else None
    if a.flat:
        idx, pal = convert_flat(a.picture, (w, h), a.colors)
    else:
        idx, pal = convert(a.picture, (w, h), crop, a.circle, a.colors, a.saturation)
    data = rle(idx, w, h)
    if a.preview:
        preview(idx, pal, w, h, a.preview)
    p = print
    p("// SPDX-License-Identifier: MIT")
    p("// Generated by tools/boot_image.py: do not edit. The start screen's image (ui_screens.c draw_boot_image)")
    p("#ifndef BOOT_IMAGE_DATA_H\n#define BOOT_IMAGE_DATA_H\n\n#include <stdint.h>\n")
    p("#define BOOT_IMAGE_W\t%d\n#define BOOT_IMAGE_H\t%d" % (w, h))
    p("static const uint16_t boot_image_palette[%d] = {" % len(pal))
    p("\t" + ", ".join("0x%04X" % rgb565(c) for c in pal) + ",\n};")
    p("// index << 4 | (run - 1), runs within a row; index 15 transparent")
    p("static const uint8_t boot_image_rle[%d] = {" % len(data))
    for i in range(0, len(data), 20):
        p("\t" + ", ".join("0x%02X" % v for v in data[i:i + 20]) + ",")
    p("};")
    def cstr(t):
        return '"' + t.replace("\\", "\\\\").replace('"', '\\"') + '"'
    if a.title:
        p("#define BOOT_IMAGE_TITLE\t%s" % cstr(a.title))
    if a.subtitle:
        acc = tuple(int(a.accent[i:i + 2], 16) for i in (0, 2, 4))
        p("#define BOOT_IMAGE_SUBTITLE\t%s\n#define BOOT_IMAGE_ACCENT\t0x%04X" % (cstr(a.subtitle), rgb565(acc)))
    if a.tag:
        p("#define BOOT_IMAGE_TAG\t%s" % cstr(a.tag))
    p("\n#endif")
    print("boot_image: %dx%d, %d colors, %d bytes" % (w, h, len(pal), len(data)), file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
