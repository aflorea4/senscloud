#!/usr/bin/env python3
"""core/qr.c: codes of every length class are read again by a decoder that is not ours: macOS' Vision (tests/qr_read.swift).

    .venv/bin/python tests/qr_test.py            on another system it only checks the sizes"""
import ctypes as C
import os
import random
import shutil
import subprocess
import sys
import tempfile

from PIL import Image

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
T = tempfile.mkdtemp()
fails = 0


def check(what, ok):
    global fails
    print("%s %s" % ("ok   " if ok else "FAIL ", what)); fails += not ok


subprocess.check_call(["cc", "-O2", "-Wall", "-Wextra", "-fsanitize=undefined", "-fno-sanitize-recover=undefined", "-dynamiclib" if sys.platform == "darwin" else "-shared", "-fPIC", "-o", T + "/qr.so", HERE + "/core/qr.c"])
lib, out = C.CDLL(T + "/qr.so"), C.create_string_buffer(97 * 97)
rnd = random.Random(5)
# the most a version holds, with M and at last with L: these are the borders where a mistake in a table shows
MOST = [14, 26, 42, 62, 84, 106, 122, 152, 180, 213, 251, 287, 331, 362, 412, 450, 504, 560, 624, 666]
lengths = sorted({1, 2, 200, 399, 700, 718, 719, 792, 793, 857, 858, *MOST, *[m + 1 for m in MOST]})
texts = []
for n in lengths:
    s = "https://cloud.example.com/index.php/login/v2/flow/"[:n]
    texts.append(s + "".join(rnd.choice("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._~/?=%") for _ in range(n - len(s))))
texts.append("https://cloud.example.com/s/Fotografii-în-Brașov")
made = []
for i, s in enumerate(texts):
    b = s.encode(); k = lib.qr_make(b, out)
    if len(b) <= 666: want = next(v for v, m in enumerate(MOST) if len(b) <= m) * 4 + 21
    else: want = 89 if len(b) <= 718 else 93 if len(b) <= 792 else 97      # with L
    if k != want: check("%d bytes have the size %d, not %d" % (len(b), want, k), False); continue
    im = Image.new("L", (k + 8, k + 8), 255); im.paste(Image.frombytes("L", (k, k), bytes(0 if c else 255 for c in out.raw[:k * k])), (4, 4))
    path = "%s/%d.png" % (T, i); im.resize(((k + 8) * 6,) * 2, Image.Resampling.NEAREST).save(path); made.append((path, s))
check("%d texts of 1 to 858 bytes have the size the standard gives them" % len(texts), len(made) == len(texts))
check("a text that is too long, and none at all, give no code", lib.qr_make(b"x" * 859, out) == 0 and lib.qr_make(b"", out) == 0)
if sys.platform == "darwin":
    r = subprocess.run(["swift", HERE + "/tests/qr_read.swift", *[p for p, _ in made]], capture_output=True, text=True)
    got = r.stdout.split("\0")
    wrong = [len(s.encode()) for (p, s), g in zip(made, got) if g != s]
    check("all are read again by Vision%s" % (": not those of %s bytes %s" % (wrong, r.stderr[-300:]) if wrong else ""), len(got) == len(made) + 1 and not wrong)
shutil.rmtree(T)
sys.exit(fails != 0)
