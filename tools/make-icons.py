#!/usr/bin/env python3
"""Draws the app's own icon, a cloud with a road through it, in the four sizes a package needs (assets/*.png) and for the
README (docs/icon.png). Needs pillow.

    .venv/bin/python tools/make-icons.py [another folder to write to]"""
import os
import sys
from PIL import Image, ImageChops, ImageDraw

OUT = sys.argv[1] if sys.argv[1:] else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# file, its side, the side of the art. The unit draws the whole file without a margin of its own, and the car's own icons leave room around
# them: art up to the edges looked too big in a car (Senstream's issue 25). So about 74 percent, as Senstream has it since then, the rest clear.
# 8-bit RGBA, not interlaced. The differences are even, so the art sits on whole pixels and in the very middle.
FILES = (("assets/tile_icon", 176, 130), ("assets/icon", 84, 62), ("assets/app_pane", 84, 62), ("assets/mini", 80, 60), ("docs/icon", 512, 512))
BLUE, TEAL = (30, 98, 224), (16, 176, 168)
CIRCLES = ((.258, .540, .168), (.468, .383, .222), (.711, .513, .195))      # of the cloud: middle x, y and radius
FAR = (.605, .335)                                       # the road's far end is a point; from there its two edges, each of two Bezier curves
LEFT = ((FAR, (.66, .45), (.58, .50), (.47, .55)), ((.47, .55), (.36, .60), (.29, .66), (.27, .80)))
RIGHT = ((FAR, (.76, .46), (.68, .54), (.57, .59)), ((.57, .59), (.49, .63), (.48, .69), (.50, .80)))


def curve(parts):
    for a, b, c, d in parts:
        for i in range(65):
            t = i / 64
            k = 1 - t
            yield tuple(k * k * k * a[j] + 3 * k * k * t * b[j] + 3 * k * t * t * c[j] + t * t * t * d[j] for j in (0, 1))


def draw(side):                                          # one size, drawn 8 times as large
    n = side * 8

    def at(*v):
        return [x * n for x in v]
    base = round(.735 * side) / side                     # the cloud's flat bottom, on a whole pixel: crisp also at 60
    cloud = Image.new("L", (n, n))
    d = ImageDraw.Draw(cloud)
    for x, y, r in CIRCLES: d.ellipse(at(x - r, y - r + .027, x + r, y + r + .027), fill=255)
    d.rectangle(at(CIRCLES[0][0], .5, CIRCLES[2][0], .9), fill=255)
    d.rectangle(at(0, base, 1, 1), fill=0)
    d.polygon([(x * n, y * n) for x, y in [*curve(LEFT), *reversed(list(curve(RIGHT)))]], fill=0)
    down = Image.linear_gradient("L").resize((n, n))     # from blue at the top left to teal at the bottom right
    slope = ImageChops.add(down, down.transpose(Image.TRANSPOSE), 2)
    art = Image.composite(Image.new("RGB", (n, n), TEAL), Image.new("RGB", (n, n), BLUE), slope)
    art.paste((255, 255, 255), (0, 0), cloud)
    plate = Image.new("L", (n, n))
    ImageDraw.Draw(plate).rounded_rectangle((0, 0, n - 1, n - 1), .225 * n, fill=255)
    # colour and shape made small apart: together, the clear corners would darken the edge
    art, plate = (p.resize((side, side), Image.BOX) for p in (art, plate))
    art.putalpha(plate)
    return art


for name, size, side in FILES:
    out, path = Image.new("RGBA", (size, size)), os.path.join(OUT, name + ".png")
    out.paste(draw(side), ((size - side) // 2,) * 2)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    out.save(path, optimize=True)
