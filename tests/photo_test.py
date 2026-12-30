#!/usr/bin/env python3
"""core/photo.c (pictures from the USB stick, made smaller while they are read) against Pillow, with damaged files, and the player's colour from core/art.c.

    .venv/bin/python tests/photo_test.py"""
import os
import random
import shutil
import subprocess
import sys
import tempfile

from PIL import Image, ImageChops, ImageDraw, ImageStat

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bearssl

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(HERE, "build", "host-ui")
T = tempfile.mkdtemp(prefix="photo-test")
fails = 0


def check(what, ok):
    global fails
    print("%s %s" % ("ok   " if ok else "FAIL ", what)); fails += not ok


def small(name, most):
    r = subprocess.run([T + "/p", "small", name, str(most), T + "/o.ppm"], capture_output=True, text=True, timeout=30)
    if r.returncode: print(r.stderr[-2000:])
    return r.returncode, r.stdout.strip()


def like(what, name, ref, sizes=(1024,)):
    worst, ok = 0, True
    for most in sizes:
        code, _ = small(name, most)
        if code or _ == "none": ok = False; continue
        a = Image.open(T + "/o.ppm").convert("RGB"); ok &= max(a.size) <= most and abs(a.width / a.height - ref.width / ref.height) < .02
        worst = max(worst, *ImageStat.Stat(ImageChops.difference(a, ref.resize(a.size, Image.BOX))).mean)
    check("%s: at most %.1f of 255 beside Pillow's" % (what, worst), ok and worst < 4)


def main():
    bearssl.build(OUT)
    subprocess.check_call(["cc", "-O1", "-g", "-Wall", "-Wno-unused-function", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", '-DAPP_VERSION="1.2.3"', "-I" + HERE + "/third_party/bearssl/inc", "-o", T + "/p", HERE + "/tests/photo_test.c",
                           *(HERE + "/core/%s.c" % c for c in ("photo", "util", "json", "xml", "ics", "http", "cloud", "text")), HERE + "/tools/host_os.c", "-Wl,-undefined,dynamic_lookup", OUT + "/libbearssl.a"])
    rnd = random.Random(1)
    im = Image.effect_mandelbrot((1500, 1100), (-2, -1.2, .6, 1.2), 60).convert("L")
    im = Image.merge("RGB", (im, im.rotate(180), im.transpose(Image.Transpose.FLIP_LEFT_RIGHT))); d = ImageDraw.Draw(im); d.rectangle((0, 0, 300, 200), fill=(250, 20, 30)); d.ellipse((900, 600, 1400, 1000), fill=(20, 60, 220))
    for sub, name in enumerate(("4:4:4", "4:2:2", "4:2:0")): im.save(T + "/a%d.jpg" % sub, quality=92, subsampling=sub); like(name, T + "/a%d.jpg" % sub, im, (2000, 1024, 640, 200))
    grey = im.convert("L"); grey.save(T + "/g.jpg"); like("grey", T + "/g.jpg", grey.convert("RGB"))
    im.save(T + "/r.jpg", restart_marker_blocks=7); like("with restart markers", T + "/r.jpg", im)
    for o, t in ((3, Image.Transpose.ROTATE_180), (6, Image.Transpose.ROTATE_270), (8, Image.Transpose.ROTATE_90)): e = Image.Exif(); e[0x112] = o; im.save(T + "/x%d.jpg" % o, exif=e); like("turned as the camera was held, %d" % o, T + "/x%d.jpg" % o, im.transpose(t))
    big = im.resize((4032, 3024)); big.save(T + "/big.jpg", quality=90); like("12 megapixels", T + "/big.jpg", big)
    im.save(T + "/p.jpg", progressive=True); check("a progressive one is refused, not guessed", small(T + "/p.jpg", 1024) == (0, "none"))
    broke = 0
    for src in ("r.jpg", "a2.jpg", "x6.jpg"):
        b = open(T + "/" + src, "rb").read()
        for k in range(60):
            c = bytearray(b)
            for _ in range(rnd.choice((1, 3, 30))): c[rnd.randrange(min(len(c), rnd.choice((700, len(c)))))] = rnd.randrange(256)
            if k % 5 == 0: c = c[:rnd.randrange(len(c))]
            open(T + "/f.jpg", "wb").write(c); broke += small(T + "/f.jpg", 400)[0] != 0
    check("180 damaged files do no harm", not broke)
    # the text on the player's page: contrast as WCAG counts it
    lum = lambda c: sum(k * (v / 12.92 if v <= .04045 else ((v + .055) / 1.055) ** 2.4) for k, v in zip((.2126, .7152, .0722), (x / 255 for x in c)))
    least, colours = 99, [(255, 255, 255), (255, 255, 0), (0, 255, 0), (255, 0, 0), (0, 0, 255), (0, 255, 255), (255, 0, 255), (128, 128, 128), (0, 0, 0), (90, 40, 60)] + [tuple(rnd.randrange(256) for _ in range(3)) for _ in range(30)]
    for c in colours:
        p = Image.new("RGB", (300, 300), c); ImageDraw.Draw(p).rectangle((0, 0, 150, 90), fill=tuple(rnd.randrange(256) for _ in range(3))); p.save(T + "/t.png")
        r = subprocess.run([T + "/p", "tint", T + "/t.png"], capture_output=True, text=True); v = int(r.stdout, 16); back = lum((v >> 16 & 255, v >> 8 & 255, v & 255))
        least = min(least, *((lum(ink) + .05) / (back + .05) for ink in ((0xF2, 0xF4, 0xF8), (0xA7, 0xB1, 0xC2), (0x5A, 0xA9, 0xFF)))) if v >> 24 == 255 else 0
    check("every ink on the colour of %d covers: at least %.2f to 1" % (len(colours), least), least >= 4.5)


try: main()
finally: shutil.rmtree(T, ignore_errors=True)
sys.exit(fails != 0)
