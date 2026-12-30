#!/usr/bin/env python3
"""core/cloud.c, http.c, xml.c, ics.c, json.c and util.c on this computer, with the address and undefined behaviour sanitizers.

    .venv/bin/python tests/cloud_test.py [part ...]                               against tests/mock_nextcloud.py, about a minute
    .venv/bin/python tests/server.py .venv/bin/python tests/cloud_test.py         against a real Nextcloud on this computer
    .venv/bin/python tests/server.py --memories .venv/bin/python tests/cloud_test.py vod        films through the transcoder of the Memories app there
    .venv/bin/python tests/cloud_test.py --live FILE     against somebody's own server: FILE has the lines CLOUD=, CLOUD_USER=, CLOUD_PASSWORD=.
                                                         All it writes is in a folder of its own, and is taken away again, also from the trash bin"""
import base64
import concurrent.futures
import json
import os
import re
import shutil
import ssl
import socket
import subprocess
import sys
import tempfile
import threading
import urllib.error
import urllib.parse
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bearssl
import mock_nextcloud as mock

HERE = mock.HERE
OUT = os.path.join(HERE, "build", "host-cloud")
PROGRAM = os.path.join(OUT, "cloud_test")
CORE = ("http", "xml", "ics", "json", "util", "text")
PARTS = ("units", "fuzz", "files", "events", "acts", "drive", "login", "twofactor", "faults", "tls")
ON_REAL = ("files", "events", "acts", "drive", "login")
# nothing of this may be in a log: any app on the unit can read it
PRIVATE = ("anna", "Öberg", "Vinter", "127.0.0.1", "Honey", "IMG_", "Readme", "Documents", "Photos", "Service", "Stand-up", "senscloud-test", "tok-", "Basic ", "Lunch", "/s/")


def build():
    lib = bearssl.build(OUT) or os.path.join(OUT, "libbearssl.a")
    subprocess.check_call(["cc", "-g", "-O1", "-std=gnu11", "-Wall", "-Wextra", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", "-I" + os.path.join(HERE, "third_party", "bearssl", "inc"), "-o", PROGRAM,
                           os.path.join(HERE, "tests", "cloud_test.c"), os.path.join(HERE, "tools", "host_os.c"), *(os.path.join(HERE, "core", f + ".c") for f in CORE), lib])


def tls_front(port):
    """a proxy with TLS and a certificate that nobody has signed, in front of the mock"""
    cert, key = os.path.join(OUT, "test.crt"), os.path.join(OUT, "test.key")
    if not os.path.exists(cert):
        subprocess.check_call(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", key, "-out", cert + ".part", "-days", "3650", "-subj", "/CN=127.0.0.1"], stderr=subprocess.DEVNULL); os.replace(cert + ".part", cert)
    c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); c.load_cert_chain(cert, key)
    s = socket.socket(); s.bind(("127.0.0.1", 0)); s.listen(20)

    def pump(a, b):
        try:
            while True:
                d = a.recv(65536)
                if not d: break
                b.sendall(d)
        except OSError: pass
        for x in (a, b):
            try: x.shutdown(socket.SHUT_RDWR)
            except OSError: pass

    def one(raw):
        try: a = c.wrap_socket(raw, server_side=True)
        except OSError: raw.close(); return
        b = socket.create_connection(("127.0.0.1", port))
        threading.Thread(target=pump, args=(a, b), daemon=True).start(); pump(b, a)

    def loop():
        while True: threading.Thread(target=one, args=(s.accept()[0],), daemon=True).start()
    threading.Thread(target=loop, daemon=True).start()
    return s.getsockname()[1]


def run(part, env, private=PRIVATE):
    data = tempfile.mkdtemp(prefix=part + "-", dir=OUT)
    m, zone = None, "Europe/Bucharest"
    if not env and part not in ("units", "fuzz"):
        m = mock.start(base="/nextcloud" if part in ("files", "login") else "", pretty=part == "login"); env = m.env()
        if part == "tls": env.update(CLOUD="https://127.0.0.1:%d" % tls_front(m.port), CLOUD_SIDE=m.url)
    try:
        r = subprocess.run([PROGRAM, part, data], env=dict(os.environ, PROJECT=HERE, TZ=zone, MallocNanoZone="0", **env), capture_output=True, text=True, errors="replace", timeout=600)
        said = r.stdout
        settings = os.path.join(data, "settings.txt")
        words = list(private) + re.findall(r"^token=(\S+)", open(settings, errors="replace").read() if os.path.exists(settings) else "", re.M)
        log = [l for l in r.stderr.splitlines() if l.startswith("[")]
        for w in words:
            bad = [l for l in log if w in l]
            if bad: said += "FAIL  the log of %s has something private, %d lines\n" % (part, len(bad)); r.returncode = 1
        if r.returncode not in (0, 1): said += "FAIL  %s: it ended with %d\n" % (part, r.returncode)
        if r.returncode and part != "live": said += "\n".join(r.stderr.splitlines()[-40:]) + "\n"
        elif "ERROR:" in r.stderr or "runtime error" in r.stderr: said += "FAIL  a sanitizer spoke\n"; r.returncode = 1
        return r.returncode, said, data
    finally:
        if m: m.stop()


def live(path):
    env = dict(l.strip().split("=", 1) for l in open(path) if "=" in l and not l.startswith("#"))
    env = {k.replace("export ", ""): v.strip("'\"") for k, v in env.items()}
    root, user = env["CLOUD"].rstrip("/"), env["CLOUD_USER"]
    if not root.startswith("https://"): sys.exit("only over https")

    def ask(method, path, body=None, word=env["CLOUD_PASSWORD"], **head):
        q = urllib.request.Request(root + path, body.encode() if body else None, {"Authorization": "Basic " + base64.b64encode(("%s:%s" % (user, word)).encode()).decode(), "OCS-APIRequest": "true", **{k.replace("_", "-"): v for k, v in head.items()}}, method=method)
        try:
            with urllib.request.urlopen(q, timeout=60) as r: return r.status, r.read().decode("utf-8", "replace")
        except urllib.error.HTTPError as e: return e.code, ""
    status = "/ocs/v2.php/apps/user_status/api/v1/user_status"
    was = ask("GET", status + "?format=json")
    if was[0] not in (200, 404): sys.exit("the server does not answer as it should: %d" % was[0])
    if ask("PROPFIND", "/remote.php/dav/files/%s/senscloud-test-cloud" % user, Depth="0")[0] != 404: sys.exit("there is a folder of the test already")
    code, said, data = 1, "", None
    try: code, said, data = run("live", env, (user, urllib.parse.urlparse(root).hostname, "senscloud-test", "Basic "))
    finally:
        left = []
        ask("DELETE", "/remote.php/dav/files/%s/senscloud-test-cloud" % user)
        s, t = ask("PROPFIND", "/remote.php/dav/trashbin/%s/trash" % user, '<d:propfind xmlns:d="DAV:" xmlns:nc="http://nextcloud.org/ns"><d:prop><nc:trashbin-original-location/></d:prop></d:propfind>', Depth="1")
        for one in re.findall(r"<d:response>.*?</d:response>", t, re.S):
            w = re.search(r"original-location>([^<]*)<", one); h = re.search(r"<d:href>([^<]*)</d:href>", one)
            if w and h and (w[1] == "senscloud-test-cloud" or w[1].startswith("senscloud-test-cloud/")): left.append(ask("DELETE", h[1][h[1].index("/remote.php"):])[0])
        if was[0] == 200:
            o = json.loads(was[1])["ocs"]["data"]
            left.append(ask("PUT", status + "/status?format=json", json.dumps({"statusType": o["status"]}), Content_Type="application/json")[0])
        else: left.append(ask("PUT", status + "/status?format=json", '{"statusType": "online"}', Content_Type="application/json")[0])
        for f in os.listdir(OUT):                          # an app password that a crash has left
            p = os.path.join(OUT, f, "settings.txt")
            if f.startswith("live-") and os.path.exists(p):
                for w in re.findall(r"^token=(\S+)", open(p).read(), re.M): left.append(ask("DELETE", "/ocs/v2.php/core/apppassword?format=json", word=w)[0])
        gone = ask("PROPFIND", "/remote.php/dav/files/%s/senscloud-test-cloud" % user, Depth="0")[0]
        print("cleaned up: the folder answers %d, the rest %s; the status was %s before" % (gone, left, "set" if was[0] == 200 else "not set"))
        for f in os.listdir(OUT):
            if f.startswith("live-"): shutil.rmtree(os.path.join(OUT, f))
    for w in (user, urllib.parse.urlparse(root).hostname, env["CLOUD_PASSWORD"]): said = said.replace(w, "***")
    print(said, end="")
    sys.exit(code)


def main():
    args = sys.argv[1:]
    os.makedirs(OUT, exist_ok=True)
    build()
    if args[:1] == ["--live"]: live(args[1])
    real = {k: os.environ[k] for k in ("CLOUD", "CLOUD_USER", "CLOUD_PASSWORD", "CLOUD_APPROVE", "CLOUD_REAL", "CLOUD_2FA") if k in os.environ} if "CLOUD_REAL" in os.environ else {}
    parts = args or (("twofactor",) if "CLOUD_2FA" in real else ON_REAL if real else PARTS)
    mock.content()                                         # its files are made before the clock runs
    worst = 0
    with concurrent.futures.ThreadPoolExecutor(1 if real else 4) as pool:
        for code, said, data in pool.map(lambda p: run(p, real), parts):
            print(said, end="", flush=True); worst |= code != 0
            shutil.rmtree(data, ignore_errors=True)
    sys.exit(worst)


if __name__ == "__main__": main()
