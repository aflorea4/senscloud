#!/usr/bin/env python3
"""core/pdf.c, with checks for memory errors: pages and parts of them, from the server and from the stick; a file of which only pieces are read; connections that break; files that
are damaged, locked, too large or no PDF at all; and leaving at any moment.

    .venv/bin/python tests/pdf_test.py"""
import io
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor

from PIL import Image

sys.path[:0] = [os.path.dirname(os.path.abspath(__file__)), os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "tools")]
import bearssl
import mock_nextcloud as mock
import mupdf
import pdfs

HERE = mock.HERE
OUT = os.path.join(HERE, "build", "host-ui")
T = tempfile.mkdtemp(prefix="pdf-test")
CORE = ("util", "json", "xml", "ics", "http", "cloud", "text", "photo", "audio", "mp3", "flac", "art", "pdf")
fails = 0


def check(what, ok, detail=""):
    global fails
    print("%s %s%s" % ("ok   " if ok else "FAIL ", what, "" if ok else "  " + repr(detail)[:600]), flush=True); fails += not ok


def build():
    bearssl.build(OUT); mu, lib = mupdf.host()
    subprocess.check_call(["cc", "-std=gnu11", "-O1", "-g", "-w", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", '-DAPP_VERSION="1.2.3"', "-I" + HERE + "/third_party/bearssl/inc", "-I" + HERE + "/core", *mu, "-o", T + "/p",
                           HERE + "/tests/pdf_test.c", HERE + "/tools/host_os.c", *(HERE + "/core/%s.c" % c for c in CORE), OUT + "/libbearssl.a", *lib])


def run(m, jobs, stick=None, name="d"):
    """[(path, size, what)] -> the answers, the log"""
    d = os.path.join(T, name); os.makedirs(d, exist_ok=True)
    m.tokens.add("tok-pdf"); open(d + "/settings.txt", "w", newline="").write("address=%s\r\ntoken=tok-pdf\r\nuser=%s\r\nlogin=%s\r\nname=x\r\nend=1\r\n" % (m.url, mock.USER, mock.USER))
    r = subprocess.run([T + "/p"], input="".join("%s\t%d\t%s\n" % j for j in jobs), env=dict(os.environ, PROJECT=HERE, DATA=d, STICK=stick or d, **m.env()), capture_output=True, text=True, errors="replace", timeout=240)
    if r.returncode: print(r.stderr[-3500:])
    out = r.stdout.splitlines()
    return out + ["it ended with %d" % r.returncode] * (len(jobs) - len(out) + bool(r.returncode)), r.stderr


def put(m, path, data): m.files[path] = mock.Node(data, time.time() - 5000, 0); return path, len(data)
def colour(k): return "%02x%02x" % (round((k % 16) / 15 * 255), round(k // 16 / 15 * 255))
def ppm(name): return Image.open(T + "/" + name).convert("RGB")


def near(a, b, most=2): return all(abs(int(a[i:i + 2], 16) - int(b[i:i + 2], 16)) <= most for i in (0, 2))


def pages():
    m = mock.start()
    try:
        data = pdfs.colours(40); p, n = put(m, "/Documents/Colours & more #1.pdf", data)
        (a,), log = run(m, [(p, n, "all")], name="pages"); got = re.findall(r"(\d+)x(\d+):(\w{6})", a)
        check("every page, each the one it should be", a.startswith("40 pages") and len(got) == 40 and all(near(c, colour(k)) for k, (_, _, c) in enumerate(got)), a); check("1024 points at the longer side", all((w, h) == ("1024", "768") for w, h, _ in got), got[:3])
        check("the log tells neither its name nor what is in it", "Colours" not in log and "x.pdf" not in log and "Documents" not in log.replace("/remote.php/dav/files", ""), log[-800:])
        q, k = put(m, "/a.pdf", pdfs.insurance())
        (a, b), _ = run(m, [(q, k, T + "/whole.ppm 0"), (q, k, T + "/part.ppm 0 768 .1 .05 .4 .3")], name="part"); check("a page and a part of it", a == b == "2 pages, drawn", (a, b)); w, z = ppm("whole.ppm"), ppm("part.ppm")
        x, y = w.size; cut = w.crop((round(x * .1), round(y * .05), round(x * .5), round(y * .35))).resize(z.size, Image.BICUBIC); d = sum(abs(i - j) for i, j in zip(cut.convert("L").tobytes(), z.convert("L").tobytes())) / (z.width * z.height)
        check("the part is what stands there on the page: %.1f off" % d, d < 9 and z.width == 768); dark = lambda i: sum(v < 90 or v > 235 for v in i.convert("L").tobytes()) / (i.width * i.height); check("and sharper than the page made larger: %.3f, %.3f" % (dark(z), dark(cut)), dark(z) > dark(cut))
    finally: m.stop()


def pieces():
    m = mock.start(); asked = []; get = mock.One.do_GET
    def do_GET(self):
        if self.path.endswith("big.pdf"): asked.append(self.headers.get("Range"))
        get(self)
    mock.One.do_GET = do_GET
    try:
        p, n = put(m, "/big.pdf", pdfs.colours(6, junk=30 << 20)); (a,), _ = run(m, [(p, n, T + "/big.ppm 3")], name="big")
        came = sum(int(y) - int(x) + 1 for x, y in (re.match(r"bytes=(\d+)-(\d+)", r or "bytes=0-%d" % n).groups() for r in asked)); check("a page out of 30 MB: %d kB were read, in %d pieces" % (came >> 10, len(asked)), a == "6 pages, drawn" and came < 1 << 20, (a, asked))
    finally: mock.One.do_GET = get; m.stop()


def road():
    m = mock.start()
    try:
        p, n = put(m, "/r.pdf", pdfs.colours(3)); m.faults.update(cut=3000, only="r.pdf", times=2); (a,), log = run(m, [(p, n, "all")], name="r1"); check("a connection that breaks twice", a.startswith("3 pages") and "failed" not in a, (a, log[-600:]))
        m.faults.clear(); m.faults.update(fail=503, only="r.pdf", times=2); (a,), _ = run(m, [(p, n, "all")], name="r2"); check("a server that is busy", a.startswith("3 pages"), a)
        m.faults.clear(); m.faults.update(fail=404, only="r.pdf", times=9); (a,), _ = run(m, [(p, n, "all")], name="r3"); check("one that is gone says so", "no longer on the server" in a, a)
        m.faults.clear(); (a, b), _ = run(m, [(p, n + 5, "all"), ("/none.pdf", 5000, "all")], name="r4"); check("another file by now, or none", "no longer" in a and "no longer" in b, (a, b))
    finally: m.stop()


def scan(**more):
    b = io.BytesIO(); im = Image.effect_noise((620, 877), 60).resize((2480, 3508)).convert("RGB"); im.paste((200, 100, 60), (900, 1300, 1600, 2200)); im.save(b, "JPEG", quality=80, **more)
    return pdfs.make(["q 595 0 0 842 0 0 cm /I0 Do Q\n"], [(2480, 3508, b.getvalue())])


def odd():
    m = mock.start()
    try:
        deep = b"[" * 60000 + b"]" * 60000; nest = pdfs.raw(["<</Type/Catalog/Pages 2 0 R/X 4 0 R>>", "<</Type/Pages/Kids[3 0 R]/Count 1>>", "<</Type/Page/Parent 2 0 R/MediaBox[0 0 400 300]/Contents 4 0 R/Resources 5 0 R>>", pdfs.stream(b"/F Do " + deep + b" 0 0 1 rg 0 0 400 300 re f"), b"<</XObject<</F 6 0 R>>/Y " + deep + b">>", pdfs.stream("q /F Do Q", "/Type/XObject/Subtype/Form/BBox[0 0 400 300]/Resources<</XObject<</F 6 0 R>>>>")])
        loop = pdfs.raw(["<</Type/Catalog/Pages 2 0 R>>", "<</Type/Pages/Kids[2 0 R 2 0 R]/Count 90000000/Parent 2 0 R>>"]); size = lambda b: pdfs.raw(["<</Type/Catalog/Pages 2 0 R>>", "<</Type/Pages/Kids[3 0 R]/Count 1>>", "<</Type/Page/Parent 2 0 R/MediaBox[%s]/Contents 4 0 R>>" % b, pdfs.stream("1 0 0 rg 0 0 9 9 re f")])
        huge = pdfs.raw(["<</Type/Catalog/Pages 2 0 R>>", "<</Type/Pages/Kids[3 0 R]/Count 1>>", "<</Type/Page/Parent 2 0 R/MediaBox[0 0 400 300]/Contents 5 0 R/Resources<</XObject<</I 4 0 R>>>>>>", pdfs.stream(bytes(1000), "/Type/XObject/Subtype/Image/Width 30000/Height 30000/ColorSpace/DeviceRGB/BitsPerComponent 8"), pdfs.stream("q 400 0 0 300 0 0 cm /I Do Q")])
        files = {"locked": pdfs.locked(), "text": b"This is no PDF.\n" * 400, "empty": b"%PDF-1.4\n", "deep": nest, "loop": loop, "long": size("0 0 10 14000"), "flat": size("0 0 0 0"), "vast": size("0 0 1e30 1e30"), "huge": huge, "scan": scan(), "slow": scan(progressive=True), "xref": mock.PDF, "good": pdfs.colours(1)}
        jobs = [(*put(m, "/%s.pdf" % k, v), "all") for k, v in files.items()] + [("/good.pdf", 0, "all")]; got, log = run(m, jobs, name="odd"); a = dict(zip([*files, "none"], got)); show = lambda k: (a[k][:200], log[-500:])
        check("a password: it says so", "protected with a password" in a["locked"], show("locked")); check("no PDF at all: it says so", all("damaged" in a[k] for k in ("text", "empty", "none")), (a["text"], a["empty"], a["none"]))
        check("brackets in brackets, and a form within itself", "ended" not in a["deep"], show("deep")); check("pages that go round in a circle", "ended" not in a["loop"], show("loop"))
        check("a long strip, and pages of no size or a vast one", re.search(r"1x1024|2x1024", a["long"] ) is not None or "x1024" in a["long"], show("long")); check("and the latter two end well", all("ended" not in a[k] for k in ("flat", "vast")), (a["flat"], a["vast"]))
        check("a scanned page of 300 dpi is shown", re.search(r"724x1024:(\w{6})", a["scan"]) and near(re.search(r"724x1024:(\w{6})", a["scan"])[1], "c8643c", 6), show("scan")); check("one that needs too much memory is not shown empty", "failed1" in a["slow"], show("slow"))
        check("a picture of 2.7 GB does not take the memory", "ended" not in a["huge"], show("huge")); check("one without its list of contents is mended", a["xref"].startswith("1 pages") and "failed" not in a["xref"], show("xref")); check("and after all those a good one opens", a["good"].startswith("1 pages 1024x768"), show("good"))
    finally: m.stop()


def stick():
    m = mock.start(); s = os.path.join(T, "stick"); os.makedirs(s + "/Senscloud"); data = pdfs.colours(5)
    open(s + "/Senscloud/Pe drum.pdf", "wb").write(data)
    try: (a, b), log = run(m, [("usb:Pe drum.pdf", len(data), "all"), ("usb:gone.pdf", 5000, "all")], s, "st"); check("from the USB stick", a.startswith("5 pages") and len(re.findall(":", a)) == 5 and "[http]" not in log, a); check("one that is no longer there", "USB stick" in b, b)
    finally: m.stop()


def leaving():
    m = mock.start()
    try: p, n = put(m, "/l.pdf", pdfs.book(9)); m.faults.update(delay=12); (a, b), _ = run(m, [(p, n, "leave"), (p, n, "all")], name="leave"); check("opened and left 40 times, at any moment; then it still opens", a == "left" and b.startswith("9 pages"), (a, b))
    finally: m.stop()


def damaged(seed):
    """files with some bytes changed, cut or doubled: whatever comes of it, it goes on"""
    m = mock.start(); r = random.Random(seed); photo = mock.picture("p1.jpg", 1600, 1200, 1); good = [pdfs.insurance(), pdfs.book(3), pdfs.make([pdfs.box(0, 0, 595, 842, "1 1 0") + "q 495 0 0 330 50 190 cm /I0 Do Q\n"], [(1600, 1200, photo)]), pdfs.colours(3)]
    try:
        jobs = []
        for k in range(120):
            b = bytearray(r.choice(good))
            for _ in range(r.choice((1, 3, 20))):
                at = r.randrange(len(b)); how = r.randrange(4)
                if how == 0: b[at] = r.randrange(256)
                elif how == 1: b[at:at + r.randrange(1, 60)] = b""
                elif how == 2: b[at:at] = b[at:at + r.randrange(1, 300)]
                else: b[at:at + 1] = str(r.choice((0, -1, 99999999, 2147483648, 4294967296))).encode()
                if len(b) < 50: break
            jobs.append((*put(m, "/f%d.pdf" % k, bytes(b)), "all"))
        out, _ = run(m, jobs, name="f%d" % seed); check("%d damaged files, %d of them shown all the same" % (len(jobs), sum("pages" in o for o in out)), len(out) == len(jobs) and not any("ended" in o or "failed2" in o for o in out), [o for o in out if "ended" in o or "failed2" in o][:2])
    finally: m.stop()


try:
    build(); pieces()                                  # first and alone: it listens in on the server
    with ThreadPoolExecutor(4) as pool: [f.result() for f in [pool.submit(x) for x in (pages, road, odd, stick, leaving)] + [pool.submit(damaged, s) for s in (1, 2, 3)]]
finally: shutil.rmtree(T, ignore_errors=True)
sys.stdout.flush()
os._exit(fails != 0)
