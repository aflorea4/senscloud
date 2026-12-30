#!/usr/bin/env python3
"""The icons in assets/ and docs/: each leaves room around its art, like the car's own icons do, and is what tools/make-icons.py draws.
Reads the PNGs with no library; make-icons.py needs pillow. And tools/make-store.py, with a small VBF made here,
the pictures in README.md, and the log lines in docs/CAR-TEST.md.

    .venv/bin/python tests/assets_test.py"""
import glob
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
fails = 0


def check(what, ok, detail=""):
    global fails
    print(("ok    " if ok else "FAIL  ") + what + ("" if ok else "  -> %s" % (detail,)))
    fails += not ok


def pixels(path):                                        # the rows of an 8-bit RGBA PNG
    b, at, idat = open(path, "rb").read(), 8, b""
    while at < len(b):
        n, kind = struct.unpack(">I4s", b[at:at + 8])
        if kind == b"IHDR": w, h, depth, colour, _, _, laced = struct.unpack(">IIBBBBB", b[at + 8:at + 21])
        if kind == b"IDAT": idat += b[at + 8:at + 8 + n]
        at += 12 + n
    assert (depth, colour, laced) == (8, 6, 0), "only 8-bit RGBA, not interlaced"
    raw, rows, prev = zlib.decompress(idat), [], bytearray(w * 4)
    for y in range(h):
        f, line = raw[y * (w * 4 + 1)], bytearray(raw[y * (w * 4 + 1) + 1:(y + 1) * (w * 4 + 1)])
        for i in range(len(line)):
            a, up = line[i - 4] if i >= 4 else 0, prev[i]
            c = prev[i - 4] if i >= 4 else 0
            p = a + up - c
            pr = a if abs(p - a) <= abs(p - up) and abs(p - a) <= abs(p - c) else up if abs(p - up) <= abs(p - c) else c
            line[i] = (line[i] + (0, a, up, (a + up) // 2, pr)[f]) & 255
        rows.append(line); prev = line
    return w, h, rows


FILES = (("assets/tile_icon", 176), ("assets/icon", 84), ("assets/app_pane", 84), ("assets/mini", 80), ("docs/icon", 512))
for name, size in FILES:
    w, h, rows = pixels(os.path.join(HERE, name + ".png"))
    check("%s is %d by %d" % (name, size, size), (w, h) == (size, size), (w, h))
    a = [r[3::4] for r in rows]
    check("%s: clear corners" % name, not (a[0][0] or a[0][-1] or a[-1][0] or a[-1][-1]))
    if name.startswith("docs"): continue                 # not for the unit: fills its place
    seen = [(x, y) for y in range(h) for x in range(w) if a[y][x] > 8]
    x0, x1, y0, y1 = min(x for x, _ in seen), max(x for x, _ in seen), min(y for _, y in seen), max(y for _, y in seen)
    k, m = (x1 - x0 + 1) / w, (y1 - y0 + 1) / h
    check("%s: the art takes 72 to 76 percent of the icon" % name, 0.72 <= k <= 0.76 and 0.72 <= m <= 0.76, (k, m))
    check("%s: the art is in the middle" % name, x0 == w - 1 - x1 and y0 == h - 1 - y1, (x0, x1, y0, y1))

with tempfile.TemporaryDirectory() as t:
    subprocess.run([sys.executable, os.path.join(HERE, "tools", "make-icons.py"), t], check=True)
    for name, _ in FILES:                                # pixels, as another zlib packs them differently; 2: another processor may round differently
        old, new = (pixels(os.path.join(d, name + ".png")) for d in (HERE, t))
        off = max(abs(p - q) for r, s in zip(old[2], new[2]) for p, q in zip(r, s)) if old[:2] == new[:2] else "another size"
        check("%s is what make-icons.py draws" % name, off in (0, 1, 2), off)

sys.path.insert(0, os.path.join(HERE, "ihu"))
import manifest  # noqa: E402
with tempfile.TemporaryDirectory() as t:
    def tool(name, *a): return subprocess.run([sys.executable, os.path.join(HERE, "tools", name), *a], capture_output=True, text=True)
    conf, pkg, out, url = manifest.read_conf(os.path.join(HERE, "app.conf")), os.path.join(t, "pkg"), os.path.join(t, "list.json"), "https://example.org/a.vbf"
    shutil.copytree(os.path.join(HERE, "assets"), pkg)

    def vbf(c):                                          # an app folder with only its manifest and icons
        manifest.write_manifest(c, os.path.join(pkg, "ManifestFile.ini"))
        r = tool("deploy-vbf.py", "pack", pkg, t, "--app-version", c["Version"])
        assert not r.returncode, r.stderr
        return os.path.join(t, "%s_v%s.vbf" % (c["ApplicationName"][:8], c["Version"]))
    good = vbf(conf)
    r = tool("make-store.py", good, url, "--out", out)
    check("make-store.py writes a list", not r.returncode, r.stderr)
    if not r.returncode:
        d = json.load(open(out, encoding="utf-8"))
        a, b = d["apps"][0], open(good, "rb").read()
        check("with the file's own size, checksum, ID and version", (a["size"], a["sha256"], int(a["id"], 0), a["versionCode"], a["version"], a["url"]) ==
              (len(b), hashlib.sha256(b).hexdigest(), int(conf["PackageID"], 0), int(conf["Version"]), conf["VersionName"], url), a)
        check("the summary is not cut", len(a["summary"].encode()) <= 199)
        check("Discover leaves it out unless asked", d["discoverable"] is False)
    os.path.exists(out) and os.remove(out)
    old = vbf(dict(conf, Version=str(int(conf["Version"]) + 1)))
    check("a file of another version is refused", tool("make-store.py", old, url, "--out", out).returncode and not os.path.exists(out))
    check("so is an address without https", tool("make-store.py", good, "http://example.org/a.vbf", "--out", out).returncode and not os.path.exists(out))

named = set(re.findall(r'(?:src="|\]\()(docs/[^")]+\.png)', open(os.path.join(HERE, "README.md"), encoding="utf-8").read()))
shots = os.path.join(HERE, "docs", "screenshots")
there = {"docs/screenshots/" + f for f in (os.listdir(shots) if os.path.isdir(shots) else []) if not f.startswith(".")}
missing = sorted(f for f in named if not os.path.isfile(os.path.join(HERE, f)))
check("every picture the README names is there", named and not missing, missing)
check("every screenshot is in the README", there and there <= named, sorted(there - named) or "there are none")
for f in sorted(there & named):
    b = open(os.path.join(HERE, f), "rb").read()
    check("%s is a 768 by 1024 PNG below 300 kB" % f, b[:8] == b"\x89PNG\r\n\x1a\n" and struct.unpack(">II", b[16:24]) == (768, 1024) and len(b) < 300 * 1024, len(b))

code = "".join(open(f, encoding="utf-8").read() for d, e in (("src", "*.c*"), ("core", "*.c")) for f in glob.glob(os.path.join(HERE, d, e)))
formats = re.findall(r'(?:LOG[ED]?|os_log)\("((?:[^"\\]|\\.)*)"', code)
words = set(re.findall(r'"((?:[^"\\\n]|\\.)*)"', code))
quoted = re.findall(r"`(\[[a-z]+\] [^`]+)`", open(os.path.join(HERE, "docs", "CAR-TEST.md"), encoding="utf-8").read())


def is_said(q):                                          # it may stop early, and has ... for what differs. A word put in for a %s is a text of the code, too
    word = "(?:%s)" % "|".join(sorted(re.escape(w) for w in words | {"..."} if w in q))
    for f in formats:
        if f[:f.find("]")] != q[:q.find("]")]: continue
        for end in [m.start() for m in re.finditer(r"[ ,:]|$", f)]:
            if re.fullmatch("".join(word if t == "%s" else r"(?:[0-9a-f]+|\.\.\.)" if t[0] == "%" and t != "%%" else re.escape(t[-1:]) for t in re.findall(r"%%|%0?\d*[a-zA-Z]|.", f[:end])), q): return True
    return False
lost = [q for q in quoted if not is_said(q)]
check("the log lines in CAR-TEST.md are in the code", len(quoted) > 30 and not lost, lost)

print("%d failed" % fails)
sys.exit(1 if fails else 0)
