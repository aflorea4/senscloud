#!/usr/bin/env python3
"""The screens, without a screen (ui_test.c), with checks for memory errors: a story, the lock over several starts, no server, the texts, and four monkeys.
Everything runs against tests/mock_nextcloud.py, each with a server of its own. What it logs is searched for names, addresses and digits.

    .venv/bin/python tests/ui_test.py [story | pin | offline | texts | monkey]"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bearssl
import mock_nextcloud as mock
sys.path.insert(0, os.path.join(mock.HERE, "tools"))
import mupdf
import pdfs

HERE = mock.HERE
OUT = os.path.join(HERE, "build", "host-ui")
CORE = ("util", "json", "xml", "ics", "http", "cloud", "text", "draw", "photo", "qr", "update", "audio", "mp3", "flac", "pdf", "places")
PRIVATE = ("anna", "Öberg", "Vinter", "127.0.0.1", "Honey", "IMG_", "Readme", "Documents", "Receipt", "receipt", "Uphill", "Moov", "Service", "Tyre", "Budget", "made-up", "stick.mp3", "Basic ", "/s/", "730462", "159048", "111111", "000000")
T = tempfile.mkdtemp(prefix="ui-test")


def build():
    bearssl.build(OUT); mu, lib = mupdf.host()
    flags = ["-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Wno-unused-function", "-Wno-missing-field-initializers", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", '-DAPP_VERSION="1.2.3"', "-DPART=300", "-I" + HERE + "/third_party/bearssl/inc", "-I" + HERE + "/core", *mu, "-Wno-sign-compare"]
    for c in ("pin", "art"): subprocess.check_call(["cc", *flags, "-Dos_ticks=test_ticks", "-c", "-o", T + "/%s.o" % c, HERE + "/core/%s.c" % c])      # by the test's clock, as the screens
    subprocess.check_call(["cc", *flags, "-Wl,-undefined,dynamic_lookup", "-o", T + "/ui", HERE + "/tests/ui_test.c", T + "/pin.o", T + "/art.o", HERE + "/tools/host_os.c", *(HERE + "/core/%s.c" % c for c in CORE), OUT + "/libbearssl.a", *lib])


def leaks(log):
    """what any app on the unit could read"""
    out = ["the log has " + repr(w) for w in PRIVATE if w in log]
    out += ["the log tells a key: " + l for l in log.splitlines() if re.search(r"\[ui\].*\b(key|digit)\b", l)]
    return out


def signed_in(m, d, more=""):
    m.tokens.add("tok-ui")
    open(d + "/settings.txt", "w", newline="").write("%saddress=%s\r\ntoken=tok-ui\r\nuser=%s\r\nlogin=%s\r\nname=%s\r\nend=1\r\n" % (more, m.url, mock.USER, mock.USER, mock.NAME))


def run(m, d, stick, *what):
    env = dict(os.environ, PROJECT=HERE, DATA=d, **m.env())
    env.pop("STICK", None)
    if stick: env["STICK"] = stick
    try: r = subprocess.run([T + "/ui", *what], env=env, capture_output=True, text=True, errors="replace", timeout=240)
    except subprocess.TimeoutExpired as e: return 1, "FAIL  it hangs\n" + (e.stdout or b"").decode(errors="replace")
    bad = leaks(r.stderr)
    return r.returncode or bool(bad), "-- %s\n" % " ".join(what) + r.stdout + "".join("FAIL  %s\n" % b for b in bad) + ("" if not r.returncode or r.stdout.rstrip().endswith("FAILED") else r.stderr[-4000:])


def one(job):
    name = "-".join(job); d = os.path.join(T, name); stick = os.path.join(T, name + "-stick")
    os.makedirs(d); os.makedirs(stick + "/Senscloud")
    m = mock.start(); m.files["/Documents/Budget.xlsx"] = mock.Node(bytes(9000), 1.75e9, 0); m.files["/Documents/Tyre book.pdf"] = mock.Node(pdfs.book(12), 1.76e9, 0); m.files["/Documents/Shut.pdf"] = mock.Node(pdfs.locked(), 1.76e9, 0)
    open(stick + "/Senscloud/Notes.txt", "w").write("On the stick\n")
    song = next(n.data for p, n in m.files.items() if p.endswith("Uphill.mp3")); open(stick + "/Senscloud/From the stick.mp3", "wb").write(song)
    try:
        if job[0] in ("story", "texts", "offline"): return [run(m, d, stick, *job)]
        if job[0] != "pin": signed_in(m, d); return [run(m, d, stick, *job)]
        signed_in(m, d); out = [run(m, d, stick, "pin", "new"), run(m, d, stick, "pin", "again")]
        good = open(d + "/settings.txt", newline="").read(); pin = re.search("pin=(.*)\r\n", good)[1]
        for k, bad in enumerate((pin[:40], pin[:-1] + "x", "?", pin.replace("1 ", "2 ", 1), re.sub(r"^1 \d+", "1 999999999", pin))):      # cut off, changed, of another kind, for ever
            open(d + "/settings.txt", "w", newline="").write(good.replace("pin=" + pin, "pin=" + bad)); out.append(run(m, d, stick, "pin", "damaged"))
        open(d + "/settings.txt", "w", newline="").write(good); out.append(run(m, d, stick, "pin", "forgot"))
        return out
    finally: m.stop()


jobs = [("story",), ("pin",), ("offline",), ("texts",), ("monkey", "1"), ("monkey", "2"), ("monkey", "3"), ("locked", "4")]
if sys.argv[1:]: jobs = [j for j in jobs if j[0] in sys.argv[1:] or ("monkey" in sys.argv[1:] and j[0] == "locked")]
try:
    build()
    with ThreadPoolExecutor(4) as pool: results = [r for rs in pool.map(one, jobs) for r in rs]
finally: shutil.rmtree(T, ignore_errors=True)
for code, text in results: print(text)
print("%d checks, %d failed" % (sum(t.count("ok    ") + t.count("FAIL  ") for _, t in results), sum(t.count("FAIL  ") for _, t in results)))
sys.stdout.flush()
os._exit(any(c for c, _ in results))
