#!/usr/bin/env python3
"""A real Nextcloud for the tests, on this computer: the newest release (its published checksum is verified), SQLite, PHP's own web server.
The same made-up files and events as tests/mock_nextcloud.py. Needs php and ffmpeg; everything is under build/.

    .venv/bin/python tests/server.py CMD ...            runs CMD with CLOUD, CLOUD_USER, CLOUD_PASSWORD and CLOUD_APPROVE set, and stops
    .venv/bin/python tests/server.py                    stays up and prints the address
    --2fa before CMD: the user has two-factor sign-in on, with the codes of an authenticator (cloud_test.py twofactor)
    --memories before CMD: also the Memories app with its transcoder go-vod (built from source with a Go that is downloaded into build/)
    --fresh: installs anew"""
import base64
import hashlib
import hmac
import http.client
import http.server
import json
import os
import re
import shutil
import signal
import socket
import subprocess
import sys
import threading
import time
import urllib.parse
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mock_nextcloud as mock

VERSION, MEMORIES, GO = "35.0.4", "11.1.5", "1.27.5"
MEMORIES_SHA = "6017055f9dcb5e6525bb4ad2f3398de918b92ca0d285635b4f4f117028050508"      # as GitHub's release list gave it
GO_SHA = {"arm64": "fc3e42ad253316ca380b8c79650e5949a2070035240bcba14020400eef19d2b0"}      # as go.dev/dl gave it
HERE = mock.HERE
BUILD = os.path.join(HERE, "build")
ROOT = os.path.join(BUILD, "nc-real", "nextcloud")
USER, PASSWORD = mock.USER, mock.PASSWORD


def fetch(url, folder, name, sha):
    path = os.path.join(BUILD, folder, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if not os.path.exists(path):
        print("fetching " + url, flush=True)
        subprocess.check_call(["curl", "-sfL", "-o", path + ".part", url]); os.replace(path + ".part", path)
    h = hashlib.sha256(open(path, "rb").read()).hexdigest()
    if h != sha: sys.exit("%s has the wrong checksum: %s" % (name, h))
    return path


# CI: Nextcloud refuses to be installed on a Mac without it
def occ(*args, check=True, **env):
    r = subprocess.run(["php", "-d", "memory_limit=1G", "-d", "error_reporting=E_ALL&~E_DEPRECATED", "occ", *args, "--no-interaction"], cwd=ROOT, env=dict(os.environ, CI="1", **env), capture_output=True, text=True)
    if check and r.returncode: sys.exit("occ %s: %s%s" % (args[0], r.stdout[-1500:], r.stderr[-1500:]))
    return r.stdout


def install():
    if os.path.exists(os.path.join(ROOT, "data", "senscloud-ready")): return
    if not os.path.exists(os.path.join(ROOT, "occ")):
        name = "nextcloud-%s.tar.bz2" % VERSION
        url = "https://download.nextcloud.com/server/releases/" + name
        sums = subprocess.check_output(["curl", "-sfL", url + ".sha256"], text=True)
        path = fetch(url, "nextcloud-dl", name, next(l.split()[0] for l in sums.splitlines() if l.split()[1] == name))
        os.makedirs(os.path.dirname(ROOT), exist_ok=True)
        subprocess.check_call(["tar", "xjf", path, "-C", os.path.dirname(ROOT)])
    for f in ("data", "config/config.php"):
        p = os.path.join(ROOT, f)
        if os.path.isdir(p): shutil.rmtree(p)
        elif os.path.exists(p): os.remove(p)
    print("installing Nextcloud " + VERSION, flush=True)
    occ("maintenance:install", "--database", "sqlite", "--admin-user", "admin", "--admin-pass", "Install-" + base64.b32encode(os.urandom(10)).decode())
    for k, v, t in (("auth.bruteforce.protection.enabled", "false", "boolean"), ("ratelimit.protection.enabled", "false", "boolean"), ("skeletondirectory", "", "string"), ("templatedirectory", "", "string"), ("has_internet_connection", "false", "boolean"),
                    ("allow_local_remote_servers", "true", "boolean"), ("trusted_domains 0", "127.0.0.1", "string"), ("trusted_domains 1", "localhost", "string")): occ("config:system:set", *k.split(), "--value", v, "--type", t)
    occ("config:app:set", "password_policy", "enforceNonCommonPassword", "--value", "0", check=False)
    occ("user:add", "--password-from-env", "--display-name", mock.NAME, USER, OC_PASS=PASSWORD)
    occ("user:setting", USER, "settings", "email", mock.LOGIN)
    open(os.path.join(ROOT, "data", "senscloud-ready"), "w").close()


def memories():
    apps, bin_ = os.path.join(ROOT, "apps", "memories"), os.path.join(BUILD, "go-vod")
    if not os.path.exists(apps):
        path = fetch("https://github.com/pulsejet/memories/releases/download/v%s/memories.tar.gz" % MEMORIES, "memories-dl", "memories.tar.gz", MEMORIES_SHA)
        subprocess.check_call(["tar", "xzf", path, "-C", os.path.join(ROOT, "apps")])
    if not os.path.exists(bin_):                          # the app only brings go-vod for Linux
        arch = "arm64"; name = "go%s.darwin-%s.tar.gz" % (GO, arch)
        tar = fetch("https://go.dev/dl/" + name, "go-dl", name, GO_SHA[arch])
        if not os.path.exists(os.path.join(BUILD, "go-dl", "go")): subprocess.check_call(["tar", "xzf", tar, "-C", os.path.join(BUILD, "go-dl")])
        src = os.path.join(BUILD, "memories-src", "memories-" + MEMORIES)
        if not os.path.exists(src):
            os.makedirs(os.path.dirname(src), exist_ok=True)
            subprocess.check_call(["curl", "-sfL", "-o", src + ".tgz", "https://codeload.github.com/pulsejet/memories/tar.gz/refs/tags/v" + MEMORIES]); subprocess.check_call(["tar", "xzf", src + ".tgz", "-C", os.path.dirname(src)])
        f = os.path.join(src, "go-vod", "ffmpeg", "command.go"); s = open(f).read()      # something only Linux has: that ffmpeg ends with go-vod
        open(f, "w").write(s.replace("Pdeathsig: syscall.SIGKILL", ""))
        env = dict(os.environ, GOPATH=os.path.join(BUILD, "go-dl", "path"), GOCACHE=os.path.join(BUILD, "go-dl", "cache"), GOFLAGS="-modcacherw", GOTOOLCHAIN="local")
        subprocess.check_call([os.path.join(BUILD, "go-dl", "go", "bin", "go"), "build", "-o", bin_, "."], cwd=os.path.join(src, "go-vod"), env=env)
    occ("app:enable", "memories")


TOTP = """<?php
define('OC_CONSOLE', 1); require '%s/lib/base.php'; \\OCP\\Server::get(\\OCP\\App\\IAppManager::class)->loadApp('twofactor_totp');
$s = \\OCP\\Server::get(\\OCA\\TwoFactorTOTP\\Service\\ITotp::class); $u = \\OCP\\Server::get(\\OCP\\IUserManager::class)->get('%s');
echo $s->createSecret($u), "\\n"; flush(); echo $s->enable($u, trim(fgets(STDIN))) ? "on" : "off", "\\n";
"""


class Phone:
    """an authenticator app"""
    secret, last = None, 0

    @classmethod
    def code(cls):                                         # each is taken once only: the next one, if this one was used
        cls.last = max(int(time.time()) // 30, cls.last + 1)
        d = hmac.new(base64.b32decode(cls.secret + "=" * (-len(cls.secret) % 8)), cls.last.to_bytes(8, "big"), "sha1").digest(); o = d[-1] & 15
        return "%06d" % ((int.from_bytes(d[o:o + 4], "big") & 0x7FFFFFFF) % 1000000)


def two_factor():
    occ("app:enable", "twofactor_totp")
    f = os.path.join(BUILD, "nc-real", "totp.php"); open(f, "w").write(TOTP % (ROOT, USER))
    p = subprocess.Popen(["php", "-d", "memory_limit=1G", "-d", "error_reporting=E_ALL&~E_DEPRECATED", f], cwd=ROOT, env=dict(os.environ, CI="1"), stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    Phone.secret = p.stdout.readline().strip()
    if not re.fullmatch("[A-Z2-7]{16,}", Phone.secret): sys.exit("no secret for two-factor sign-in: " + Phone.secret[:300] + p.communicate()[0][:1000])
    if p.communicate(Phone.code() + "\n")[0].strip() != "on" or "Two-factor authentication is enabled" not in occ("twofactorauth:state", USER): sys.exit("two-factor sign-in cannot be switched on")


class Front(http.server.BaseHTTPRequestHandler):
    """PHP's own server refuses methods it does not know (SEARCH, REPORT ...): they go to it as POST, and router.php puts them right again.
    Also the place that grants a Login Flow v2: /mock/approve."""
    protocol_version = "HTTP/1.1"
    back, flows = 0, []

    def log_message(self, *a): pass

    def do(self):
        n = int(self.headers.get("Content-Length") or 0); body = self.rfile.read(n) if n else None
        if self.path == "/mock/approve": return self.approve()
        head = {k: v for k, v in self.headers.items() if k.lower() not in ("connection",)}
        method = self.command
        if method not in ("GET", "HEAD", "POST", "PUT", "DELETE"): head["X-Real-Method"], method = method, "POST"; head.setdefault("Content-Length", "0")
        c = http.client.HTTPConnection("127.0.0.1", self.back, timeout=300)
        try:
            c.request(method, self.path, body, head); r = c.getresponse()
            self.send_response_only(r.status, r.reason); size = r.getheader("Content-Length"); quiet = self.command == "HEAD" or r.status in (204, 304)
            for k, v in r.getheaders():
                if k.lower() not in ("connection", "transfer-encoding", "host"): self.send_header(k, v)
            if size is None and not quiet: self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            keep = b""
            while not quiet:
                b = r.read1(65536)
                if not b: break
                if "/login/v2" in self.path: keep += b
                self.wfile.write(b if size is not None else b"%x\r\n" % len(b) + b + b"\r\n")
            if size is None and not quiet: self.wfile.write(b"0\r\n\r\n")
            if keep and self.command == "POST" and b'"login"' in keep: Front.flows.append(json.loads(keep)["login"])
        except OSError: self.close_connection = True
        finally: c.close()

    def approve(self):
        """does what a person does on the phone: opens the link, signs in, grants"""
        done = 0
        while Front.flows:
            jar = os.path.join(BUILD, "nc-real", "cookies"); link = Front.flows.pop()
            if os.path.exists(jar): os.remove(jar)
            def curl(*a): return subprocess.run(["curl", "-s", "-L", "-b", jar, "-c", jar, "-A", "Mozilla/5.0 Phone", *a], capture_output=True, text=True).stdout
            def token(t): return (re.search(r'data-requesttoken="([^"]+)"', t) or [0, ""])[1]
            root = link.split("/index.php")[0].split("/login")[0]
            t = curl(root + "/index.php/login")
            curl("--data-urlencode", "user=" + USER, "--data-urlencode", "password=" + PASSWORD, "--data-urlencode", "requesttoken=" + token(t), "-H", "Origin: " + root, root + "/index.php/login")
            if Phone.secret:                              # without the code there is no way on
                t = curl(link)
                if "stateToken" in t: sys.exit("two-factor sign-in was not asked for")
                t = curl(root + "/index.php/login/challenge/totp")
                curl("--data-urlencode", "challenge=" + Phone.code(), "--data-urlencode", "requesttoken=" + token(t), "-H", "Origin: " + root, root + "/index.php/login/challenge/totp")
            t = curl(link)
            state = re.search(r'stateToken["\'\s:=]+(?:value=)?["\']?([A-Za-z0-9]{20,})', t.replace("&quot;", '"')) or re.search(r"stateToken=([A-Za-z0-9]+)", t)
            if not state:                                 # the page hands its state to JavaScript in base64
                for b in re.findall(r'id="initial-state-core-[^"]*" value="([^"]+)"', t):
                    v = base64.b64decode(b + "==").decode("utf-8", "replace"); state = state or re.search(r'stateToken=?"?:?"?([A-Za-z0-9]{20,})', v)
            page = curl(root + "/index.php/login/v2/grant?stateToken=" + state[1]) if state else ""
            answer = curl("-w", "%{http_code}", "--data-urlencode", "requesttoken=" + token(page or t), "--data-urlencode", "stateToken=" + (state[1] if state else ""), "-X", "POST", root + "/index.php/login/v2/grant")
            done += answer[-3:] == "200"
        b = json.dumps({"granted": done}).encode()
        self.send_response(200); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)
    do_GET = do_POST = do_PUT = do_DELETE = do_HEAD = do_PROPFIND = do_PROPPATCH = do_REPORT = do_SEARCH = do_MKCOL = do_MKCALENDAR = do_MOVE = do


ROUTER = """<?php
$p = urldecode(parse_url($_SERVER['REQUEST_URI'], PHP_URL_PATH));
if (isset($_SERVER['HTTP_X_REAL_METHOD'])) $_SERVER['REQUEST_METHOD'] = $_SERVER['HTTP_X_REAL_METHOD'];
if (isset($_SERVER['PHP_AUTH_USER']) === false && preg_match('/^Basic (.*)/', $_SERVER['HTTP_AUTHORIZATION'] ?? '', $m)) list($_SERVER['PHP_AUTH_USER'], $_SERVER['PHP_AUTH_PW']) = explode(':', base64_decode($m[1]), 2);
$root = '%s';
foreach (['/index.php', '/remote.php', '/ocs/v2.php', '/ocs/v1.php', '/status.php', '/public.php', '/cron.php'] as $f) if ($p === $f || strpos($p, $f . '/') === 0) {
  $_SERVER['SCRIPT_NAME'] = $_SERVER['PHP_SELF'] = $f; $_SERVER['SCRIPT_FILENAME'] = $root . $f; $_SERVER['PATH_INFO'] = substr($p, strlen($f)); chdir(dirname($root . $f)); require $root . $f; return true;
}
if (is_file($root . $p) && !str_starts_with($p, '/data') && !str_starts_with($p, '/config')) return false;
$_SERVER['SCRIPT_NAME'] = $_SERVER['PHP_SELF'] = '/index.php'; $_SERVER['SCRIPT_FILENAME'] = $root . '/index.php'; $_SERVER['PATH_INFO'] = $p; chdir($root); require $root . '/index.php'; return true;
"""


def free():
    s = socket.socket(); s.bind(("127.0.0.1", 0)); p = s.getsockname()[1]; s.close(); return p


def ask(port, method, path, body=None, **head):
    c = http.client.HTTPConnection("127.0.0.1", port, timeout=120)
    c.request(method, urllib.parse.quote(path, safe="/?=&") , body, {"Authorization": "Basic " + base64.b64encode(("%s:%s" % (USER, PASSWORD)).encode()).decode(), "OCS-APIRequest": "true", **{k.replace("_", "-"): v for k, v in head.items()}})
    r = c.getresponse(); b = r.read(); c.close()
    return r.status, b


def fill(port):
    """the files of the mock, put there by WebDAV; the 700 small ones straight into the data folder"""
    data = os.path.join(ROOT, "data", USER, "files")
    ask(port, "PROPFIND", "/remote.php/dav/files/%s/" % USER, Depth="0")
    shutil.rmtree(data, ignore_errors=True); os.makedirs(data)
    now = int(time.time())
    for path, b, days, fav in mock.content():
        p = data + path
        if b is None: os.makedirs(p, exist_ok=True)
        else: open(p, "wb").write(b)
    for path, b, days, fav in reversed(mock.content()): os.utime(data + path, (now - days * 86400 - 60,) * 2)
    occ("files:scan", USER)
    for path, b, days, fav in mock.content():
        if fav: ask(port, "PROPPATCH", "/remote.php/dav/files/%s%s" % (USER, path), '<d:propertyupdate xmlns:d="DAV:" xmlns:oc="http://owncloud.org/ns"><d:set><d:prop><oc:favorite>1</oc:favorite></d:prop></d:set></d:propertyupdate>')
    ask(port, "PROPFIND", "/remote.php/dav/calendars/%s/" % USER, Depth="1")
    ask(port, "DELETE", "/remote.php/dav/calendars/%s/work" % USER, X_NC_CalDAV_No_Trashbin="1")
    s, b = ask(port, "MKCALENDAR", "/remote.php/dav/calendars/%s/work" % USER, '<c:mkcalendar xmlns:c="urn:ietf:params:xml:ns:caldav" xmlns:d="DAV:"><d:set><d:prop><d:displayname>Arbete &amp; möten</d:displayname></d:prop></d:set></c:mkcalendar>'.encode())
    if s != 201: print("MKCALENDAR", s, b[:300])
    for cal, uid, text in mock.events():
        s, b = ask(port, "PUT", "/remote.php/dav/calendars/%s/%s/%s.ics" % (USER, cal, uid), text.encode(), Content_Type="text/calendar; charset=utf-8")
        if s not in (201, 204): print("event", uid, s, b[:300])
    for t, l in (("Update available", "Version 35.0.5 can be installed."), ("Car service", "Starts in 2 hours, at Volvo Cluj")): occ("notification:generate", USER, t, "-l", l, check=False)


class Server:
    def __init__(self, vod=False, second=False):
        install()
        occ("twofactorauth:disable", USER, "totp", check=False)      # of a run that was stopped
        if vod: memories()
        self.vod = None
        Front.back = free()
        router = os.path.join(BUILD, "nc-real", "router.php"); open(router, "w").write(ROUTER % ROOT)
        self.srv = mock.Quiet(("127.0.0.1", 0), Front); self.srv.daemon_threads = True
        self.port = self.srv.server_address[1]; self.url = "http://127.0.0.1:%d" % self.port; self.approve = self.url + "/mock/approve"
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()
        occ("config:system:set", "overwrite.cli.url", "--value", self.url)
        occ("config:system:set", "trusted_domains", "2", "--value", "127.0.0.1:%d" % self.port)
        if vod:
            p = free(); ff = shutil.which("ffmpeg")
            for k, v, t in (("memories.vod.disable", "false", "boolean"), ("memories.vod.external", "true", "boolean"), ("memories.vod.ffmpeg", ff, "string"), ("memories.vod.ffprobe", shutil.which("ffprobe"), "string")): occ("config:system:set", k, "--value", v, "--type", t)
            occ("config:system:delete", "memories.vod.connect"); occ("config:system:set", "memories.vod.connect", "0", "--value", "127.0.0.1:%d" % p)
            tmp = os.path.join(BUILD, "nc-real", "vod")
            cfg = os.path.join(BUILD, "nc-real", "vod.json"); json.dump({"bind": "127.0.0.1:%d" % p, "ffmpeg": ff, "ffprobe": shutil.which("ffprobe"), "tempdir": tmp, "cacheDir": tmp + "-cache", "nextcloudUrl": self.url, "bridge": {"enabled": False}}, open(cfg, "w"))
            env = {k: v for k, v in os.environ.items()}; env.update(NEXTCLOUD_HOST=self.url, NEXTCLOUD_ALLOW_INSECURE="1", GO_VOD_BRIDGE_ENABLED="false")
            self.vod = subprocess.Popen([os.path.join(BUILD, "go-vod"), cfg], env=env, stdout=open(os.path.join(BUILD, "nc-real", "vod.log"), "w"), stderr=subprocess.STDOUT)
        self.php = subprocess.Popen(["php", "-d", "memory_limit=1G", "-d", "display_errors=0", "-d", "log_errors=0", "-d", "error_reporting=E_ALL&~E_DEPRECATED", "-d", "post_max_size=1G", "-d", "output_buffering=0", "-S", "127.0.0.1:%d" % Front.back, "-t", ROOT, router],
                                    env=dict(os.environ, CI="1", PHP_CLI_SERVER_WORKERS="4"), stdout=open(os.path.join(BUILD, "nc-real", "php.log"), "w"), stderr=subprocess.STDOUT, start_new_session=True)
        for _ in range(100):
            try: r = ask(self.port, "GET", "/status.php"); break
            except OSError: time.sleep(0.1)
        time.sleep(0.2)
        fill(self.port)
        if second: two_factor()

    def env(self): return {"CLOUD": self.url, "CLOUD_USER": USER, "CLOUD_PASSWORD": PASSWORD, "CLOUD_APPROVE": self.approve, "CLOUD_REAL": VERSION, **({"CLOUD_2FA": "1"} if Phone.secret else {})}

    def stop(self):
        if Phone.secret: occ("twofactorauth:disable", USER, "totp", check=False); Phone.secret = None
        os.killpg(self.php.pid, signal.SIGTERM); self.php.wait()
        if self.vod: self.vod.terminate(); self.vod.wait()
        self.srv.shutdown()


def main():
    args = sys.argv[1:]
    if "--fresh" in args[:2]: args.remove("--fresh"); shutil.rmtree(ROOT, ignore_errors=True)
    second = args[:1] == ["--2fa"]
    if second: args.pop(0)
    vod = args[:1] == ["--memories"]
    s = Server(vod, second)
    code = 0
    try:
        if args[vod:]: code = subprocess.call(args[vod:], env=dict(os.environ, **s.env()))
        else: print("\n".join("%s=%s" % kv for kv in s.env().items()), flush=True); threading.Event().wait()
    except KeyboardInterrupt: pass
    finally: s.stop()
    sys.exit(code)


if __name__ == "__main__": main()
