#!/usr/bin/env python3
"""All tests, several at a time: core/ on this computer, and the program for the unit in the emulator on both processors. They need no server.

    .venv/bin/python build.py car && .venv/bin/python tests/run.py               all
    .venv/bin/python tests/run.py music lock audio A9 ...                        only these; A9 or A15: only that processor

With CLOUD, CLOUD_USER and CLOUD_PASSWORD in the environment "live" runs the program once against that server, but only when it is named."""
import os
import re
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
SUITES = ("audio", "film", "divide", "cloud", "ui", "qr", "assets", "libc", "pdf")
STORIES = [s for s in re.findall(r"(?m)^def story_(\w+)", open(os.path.join(HERE, "emulate.py"), encoding="utf-8").read()) if s not in ("restart", "resumed", "live")]      # restart, resumed: from another one
asked = sys.argv[1:]
cpus = [a for a in asked if a in ("A9", "A15")] or ["A15", "A9"]
asked = [a for a in asked if a not in ("A9", "A15")]
wrong = [a for a in asked if a not in SUITES and a not in STORIES + ["live"]]
if wrong: sys.exit("no such test: %s\nthere are: %s\nin the emulator: %s" % (" ".join(wrong), " ".join(SUITES), " ".join(STORIES + ["live"])))
jobs = [(s, None) for s in SUITES if not asked or s in asked] + [(s, c) for s in STORIES + ["live"] for c in cpus if (s in asked if asked else s != "live") and (s != "live" or c == cpus[0])]


def one(j):
    cmd = [os.path.join(HERE, j[0] + "_test.py")] if j[1] is None else [os.path.join(HERE, "emulate.py"), j[0]]
    t = time.time()
    try: r = subprocess.run([sys.executable, *cmd], env=dict(os.environ, CPU=j[1] or "A15"), capture_output=True, encoding="utf-8", errors="replace", timeout=900); code, out, err = r.returncode, r.stdout, r.stderr
    except subprocess.TimeoutExpired as e: code, out, err = 1, (e.stdout or b"").decode("utf-8", "replace"), "it takes more than 15 minutes"
    print("%-10s %-4s %s, %d checks passed, %d s" % (j[0], j[1] or "", "FAILED" if code else "skipped" if out.startswith("skipped") else "ok", len(re.findall(r"(?m)^ok ", out)), time.time() - t), flush=True)
    if code: print("\n".join(l for l in out.splitlines() if not l.startswith("ok")) + "\n" + err[-2500:], flush=True)
    return code


if any(c for _, c in jobs) and not os.path.exists(os.path.join(HERE, "..", "build", "pkg", "Senscloud.exe")): sys.exit("first: build.py car")
with ThreadPoolExecutor(min(4, os.cpu_count() or 4)) as pool: bad = sum(map(bool, pool.map(one, jobs)))
sys.exit("%d of %d FAILED" % (bad, len(jobs)) if bad else 0)
