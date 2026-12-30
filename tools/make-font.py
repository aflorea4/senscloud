#!/usr/bin/env python3
"""Draws the letters and icons the app uses into one picture, content/font.bin, so that the unit needs no font renderer.

    .venv/bin/python tools/make-font.py

The letters are Inter's (OFL), the icons of core/icons.def are Lucide's (ISC); both are fetched into build/ the first time. Needs pillow and PySide6.

The file: "SCF1", then as 16-bit numbers the picture's width and height, the count of glyphs and that of the pairs; for each glyph, sorted by size
and code: code, size, x, y, w, h, left, top, advance in 1/16 (code 0: the box for a letter that is not here; size 3: the icons, 0, 1, 2...); for each
pair a letter, a mark that may follow it, and the letter that has both; then the picture, half a byte a point, the left one in the lower half."""
import io
import os
import re
import struct
import tarfile
import unicodedata
import urllib.request
import zipfile

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(HERE, "content", "font.bin")
SIZES = ((20, "Medium"), (26, "Medium"), (40, "Bold"))
ICON = 56
CODES = [*range(0x20, 0x7F), *range(0xA0, 0x180), 0x192, *range(0x218, 0x21C), *range(0x384, 0x3CF), *range(0x400, 0x460), 0x490, 0x491, 0x1E9E, *range(0x2010, 0x2016),
         *range(0x2018, 0x2023), 0x2026, 0x2030, 0x2032, 0x2033, 0x2039, 0x203A, *range(0x2080, 0x208A), 0x20AC, 0x2116, 0x2122, *range(0x2190, 0x2194), 0x2212, 0x221E, 0x2248, 0x2260, 0x2264, 0x2265,
         0x25CB, 0x25CF, 0x2713]
FONT = "https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip"
ICONS = "https://registry.npmjs.org/lucide-static/-/lucide-static-1.96.0.tgz"
W = 1024


def fetched(folder, url):
    path = os.path.join(HERE, "build", folder, os.path.basename(url))
    if not os.path.exists(path):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with urllib.request.urlopen(url, timeout=120) as r: data = r.read()
        with open(path, "wb") as f: f.write(data)
    return path


def letters():
    z = zipfile.ZipFile(fetched("font", FONT))
    for k, (size, weight) in enumerate(SIZES):
        font = ImageFont.truetype(io.BytesIO(z.read("extras/ttf/Inter-%s.ttf" % weight)), size)
        nothing = bytes(font.getmask("\uFFFF")), font.getlength("\uFFFF")
        w, h, line = round(size * .5), round(size * .72), max(1, size // 13)
        box = Image.new("L", (w, h), 0)
        ImageDraw.Draw(box).rectangle((0, 0, w - 1, h - 1), outline=150, width=line)
        yield 0, k, box, line, size - h, w + 2 * line
        for c in CODES:
            ch = chr(c)
            if c > 0x7F and (bytes(font.getmask(ch)), font.getlength(ch)) == nothing: print("not in Inter: U+%04X" % c); continue
            l, t, r, b = font.getbbox(ch, anchor="ls")
            im = Image.new("L", (max(r - l, 0), max(b - t, 0)))
            if im.width and im.height: ImageDraw.Draw(im).text((-l, -t), ch, font=font, fill=255, anchor="ls")
            yield c, k, im, l, t + size, font.getlength(ch)


def icons():
    os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
    from PySide6.QtCore import QByteArray, QRectF
    from PySide6.QtGui import QImage, QPainter
    from PySide6.QtSvg import QSvgRenderer
    t = tarfile.open(fetched("lucide", ICONS))
    with open(os.path.join(HERE, "core", "icons.def"), encoding="utf-8") as f: names = re.findall(r'^I\(\w+, "([\w-]+)", (\d)\)', f.read(), re.M)
    for i, (name, full) in enumerate(names):
        svg = t.extractfile("package/icons/%s.svg" % name).read().decode().replace("currentColor", "#fff")
        if full == "1": svg = svg.replace('fill="none"', 'fill="#fff"')
        im = QImage(ICON * 4, ICON * 4, QImage.Format.Format_ARGB32_Premultiplied); im.fill(0)
        p = QPainter(im); p.setRenderHint(QPainter.RenderHint.Antialiasing); QSvgRenderer(QByteArray(svg.encode())).render(p, QRectF(0, 0, ICON * 4, ICON * 4)); p.end()
        im = Image.frombytes("RGBA", (ICON * 4, ICON * 4), bytes(im.constBits())).getchannel("A").resize((ICON, ICON), Image.Resampling.BOX)
        yield i, 3, im, 0, 0, ICON


cells = [*letters(), *icons()]
sheet, x, y, tall, place = Image.new("L", (W, 4096)), 1, 1, 0, {}
for i in sorted(range(len(cells)), key=lambda i: (-cells[i][2].height, cells[i][1], cells[i][0])):      # the high ones first: less is lost
    im = cells[i][2]
    if x + im.width + 1 > W: x, y, tall = 1, y + tall + 1, 0
    if im.width and im.height: sheet.paste(im, (x, y))
    place[i] = (x, y); x += im.width + 1; tall = max(tall, im.height)
H = y + tall + 1
have = {c[0] for c in cells if c[1] == 0}
pairs = sorted((ord(d[0]), ord(d[1]), c) for c in have if c for d in [unicodedata.normalize("NFD", chr(c))] if len(d) == 2 and ord(d[0]) in have)
points = bytes((v + 8) // 17 for v in sheet.crop((0, 0, W, H)).tobytes())
with open(OUT, "wb") as f:
    f.write(b"SCF1" + struct.pack("<4H", W, H, len(cells), len(pairs)))
    f.write(b"".join(struct.pack("<6H2hH", c, k, *place[i], im.width, im.height, l, t, round(wide * 16)) for i, (c, k, im, l, t, wide) in enumerate(cells)))
    f.write(b"".join(struct.pack("<3H", *p) for p in pairs) + bytes(a | b << 4 for a, b in zip(points[::2], points[1::2])))
print("%s: %d glyphs, %d pairs, %dx%d, %d kB" % (OUT, len(cells), len(pairs), W, H, os.path.getsize(OUT) // 1024))
