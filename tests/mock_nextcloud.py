#!/usr/bin/env python3
"""A made-up Nextcloud for the tests: WebDAV, SEARCH, OCS, CalDAV, previews, Login Flow v2 and the transcoder of the Memories app, as Nextcloud
answers them (compared with a real one: tests/server.py). Every file and event in it is invented, and nothing is kept.

    .venv/bin/python tests/mock_nextcloud.py CMD ...     runs CMD with CLOUD, CLOUD_USER, CLOUD_PASSWORD and CLOUD_APPROVE set
    .venv/bin/python tests/mock_nextcloud.py             stays up and prints the address
    options before CMD: --base /nextcloud, --pretty (no /index.php), --port N

CLOUD_APPROVE: opening it grants the Login Flow v2 that waits. Switches, all GET:
/mock/set?delay=ms&cut=bytes&fail=status&only=text&times=n   fail and cut count for paths with that text in them, n times; fail=0 hangs up
/mock/set?vod=0|1|2|3      Memories: not installed, segments in fMP4 (as 11.1), in MPEG-TS (as old ones), installed with transcoding off
/mock/clear /mock/reset /mock/revoke (app passwords are void) /mock/2fa (two-factor sign-in is on) /mock/no_apps /mock/status?message=.. /mock/state (JSON)
From Python: start(base="") gives a Mock with .port, .url, .approve, .stop()."""
import base64
import calendar
import datetime
import email.utils
import http.server
import io
import json
import os
import re
import secrets
import shutil
import subprocess
import sys
import threading
import time
import urllib.parse
import xml.etree.ElementTree as ET

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MEDIA = os.path.join(HERE, "build", "mock-media")
USER, LOGIN, PASSWORD, NAME = "anna", "anna@example.test", "Vinter-2026", "Anna Öberg"
VERSION = "35.0.4"

MIME = {"jpg": "image/jpeg", "png": "image/png", "mp3": "audio/mpeg", "flac": "audio/flac", "wav": "audio/wav", "ogg": "audio/ogg", "m4a": "audio/mp4", "m3u": "audio/mpegurl", "md": "text/markdown", "txt": "text/plain", "pdf": "application/pdf",
        "mp4": "video/mp4", "mov": "video/quicktime", "mkv": "video/x-matroska", "json": "application/json"}


# ---- what is in it ----
def picture(name, w, h, n):
    path = os.path.join(MEDIA, name)
    if not os.path.exists(path):
        from PIL import Image, ImageDraw
        top, low, hill = [((38, 84, 140), (246, 180, 120), (30, 60, 50)), ((90, 160, 220), (230, 240, 250), (70, 120, 60)), ((20, 20, 60), (200, 80, 90), (15, 15, 30)), ((120, 190, 230), (250, 250, 240), (200, 200, 210))][n % 4]
        im = Image.new("RGB", (w, h))
        d = ImageDraw.Draw(im)
        for y in range(h): d.line([(0, y), (w, y)], tuple(a + (b - a) * y // h for a, b in zip(top, low)))
        r = h // 10
        d.ellipse([w * (2 + n % 5) // 8 - r, h // 3 - r, w * (2 + n % 5) // 8 + r, h // 3 + r], (255, 240, 200))
        for k in range(3):
            shade = tuple(c * (3 - k) // 3 + 12 * k for c in hill)
            d.polygon([(0, h)] + [(x, h * (6 + k) // 9 - (abs((x * (k + 2) * 3 // w * 97 + n * 53) % 100 - 50) * h // 500)) for x in range(0, w + 1, w // 12)] + [(w, h)], shade)
        part = os.path.join(MEDIA, "part%d-" % os.getpid() + name)
        im.save(part, "PNG" if name.endswith("png") else "JPEG", quality=85)
        os.replace(part, path)
    return open(path, "rb").read()


def ffmpeg(name, *args):
    path = os.path.join(MEDIA, name)
    if not os.path.exists(path):
        part = os.path.join(MEDIA, "part%d-" % os.getpid() + name)
        subprocess.check_call(["ffmpeg", "-v", "error", "-y", *args, part])
        os.replace(part, path)
    return open(path, "rb").read()


def song(name, secs, freq, title, artist, album, track, cover=None):
    tags = [x for k, v in (("title", title), ("artist", artist), ("album", album), ("track", track)) for x in ("-metadata", "%s=%s" % (k, v))]
    src = ["-f", "lavfi", "-i", "sine=frequency=%d:sample_rate=44100:duration=%d,tremolo=f=2:d=0.6" % (freq, secs)]
    art = ["-i", cover, "-map", "0:a", "-map", "1:v", "-c:v", "copy", "-disposition:v", "attached_pic"] if cover else []
    rate = ["-b:a", "128k", "-id3v2_version", "3"] if name.endswith("mp3") else []
    return ffmpeg(name, *src, *art, "-ac", "2", *rate, *tags)


def films():
    """[(name, bytes)]: what phones and cameras make, each for one thing the player must cope with. The clock in the picture shows the time"""
    src = lambda size, secs, rate=25: ["-f", "lavfi", "-i", "testsrc2=size=%s:rate=%d:duration=%d" % (size, rate, secs), "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000:duration=%d,tremolo=f=1:d=0.8" % secs]
    x264 = ["-c:v", "libx264", "-preset", "veryfast", "-pix_fmt", "yuv420p", "-g", "50", "-threads", "4"]
    aac = ["-c:a", "aac", "-b:a", "96k", "-ac", "2", "-shortest"]
    out = [("Moov last.mp4", ffmpeg("f-last.mp4", *src("640x360", 12), *x264, "-bf", "0", *aac)),
           ("Moov first.mp4", ffmpeg("f-first.mp4", *src("640x360", 12), *x264, "-bf", "0", *aac, "-movflags", "+faststart"))]
    ffmpeg("f-land.mp4", *src("640x360", 8, 30), *x264, *aac)
    out += [("Phone, upright.mov", ffmpeg("f-turned.mov", "-display_rotation:v:0", "-90", "-i", os.path.join(MEDIA, "f-land.mp4"), "-c", "copy")),
            ("B-frames.mp4", ffmpeg("f-b.mp4", *src("848x480", 10), *x264, "-bf", "3", "-profile:v", "high", *aac, "-movflags", "+faststart")),
            ("HEVC.mp4", ffmpeg("f-hevc.mp4", *src("1280x720", 8), "-c:v", "libx265", "-preset", "ultrafast", "-pix_fmt", "yuv420p", "-tag:v", "hvc1", "-x265-params", "log-level=error:pools=4", *aac)),
            ("Film.mkv", ffmpeg("f.mkv", *src("1280x720", 8), *x264, *aac)),
            ("No sound.mp4", ffmpeg("f-silent.mp4", *src("640x360", 6)[:4], *x264)),
            ("Broken.mp4", b"\0\0\0\x20ftypisom" + bytes(range(256)) * 20)]
    return out


PDF = (b"%PDF-1.4\n1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj\n2 0 obj<</Type/Pages/Kids[3 0 R]/Count 1>>endobj\n"
       b"3 0 obj<</Type/Page/Parent 2 0 R/MediaBox[0 0 300 200]/Contents 4 0 R/Resources<</Font<</F1 5 0 R>>>>>>endobj\n"
       b"4 0 obj<</Length 44>>stream\nBT /F1 18 Tf 40 100 Td (Service receipt) Tj ET\nendstream endobj\n5 0 obj<</Type/Font/Subtype/Type1/BaseFont/Helvetica>>endobj\ntrailer<</Root 1 0 R>>\n%%EOF\n")
README = "# Welcome\n\nThis is a **made-up** cloud for the tests.\n\n- Åre, Malmö and Öland\n- București, Timișoara, Iași\n- 1 < 2 & 3 > 2\n\nA long line follows, to see how it is broken: " + "all work and no play makes a dull test " * 12 + "\n"


def content():
    """[(path, bytes or None for a folder, days old, favourite)], for this server and for a real one"""
    os.makedirs(MEDIA, exist_ok=True)
    out = [("/Documents", None, 3, 1), ("/Photos", None, 1, 0), ("/Photos/Österlen 2026", None, 2, 0), ("/Films", None, 4, 0), ("/Music", None, 5, 0), ("/Music/Zoë & the Bees", None, 5, 1),
           ("/Music/Zoë & the Bees/100% Honey", None, 5, 0), ("/Many files", None, 9, 0), ("/Bilar och däck", None, 6, 0), ("/Mașini și drumuri", None, 6, 0), ("/Empty", None, 8, 0), ("/a", None, 20, 0), ("/a/b", None, 20, 0),
           ("/a/b/c #3", None, 20, 0), ("/.hidden folder", None, 20, 0)]
    out += [("/Readme.md", README.encode(), 4, 1), ("/Notes 50% & more #1.txt", "Hash, percent and ampersand.\r\nSecond line.\r\n".encode(), 7, 0),
            ("/Documents/Service receipt.pdf", PDF, 30, 0), ("/Documents/Packing list.txt", "Tent\nStove\nKaffe\nȘosete\n".encode(), 2, 0), ("/Documents/latin1.txt", "Smörgåsbord på Öland".encode("latin-1"), 11, 0),
            ("/Documents/long.txt", b"".join(b"line %06d of a long file\n" % i for i in range(16000)), 12, 0), ("/Documents/data.json", b'{"a": [1, 2, 3]}', 14, 0), ("/Documents/locked.txt", b"in use\n", 15, 0),
            ("/Documents/gone.txt", b"gone\n", 15, 0), ("/.hidden.txt", b"dot\n", 3, 0), ("/Bilar och däck/däcktryck.txt", "Fram 2,4 bar\nBak 2,2 bar\n".encode(), 6, 0), ("/Mașini și drumuri/Traseu în munți.txt", "Transfăgărășan\n".encode(), 6, 0),
            ("/a/b/c #3/deep & far.txt", b"deep\n", 20, 0), ("/a/b/c #3/what?.txt", b"question\n", 20, 0)]
    for i in range(8): out.append(("/Photos/IMG_%04d.jpg" % (i + 1), picture("p%d.jpg" % i, *((1600, 1200) if i % 3 else (1200, 1600)), i), 1 + i * 3, i == 2))
    for i, n in enumerate(("Stranden på kvällen.jpg", "Åskmoln.jpg", "karta.png")): out.append(("/Photos/Österlen 2026/" + n, picture("o%d.%s" % (i, n[-3:]), 1280, 853, i + 3), 40 + i, 0))
    small = os.path.join(MEDIA, "cover.jpg")
    if not os.path.exists(small):
        from PIL import Image
        Image.open(os.path.join(MEDIA, "p1.jpg")).resize((400, 400)).save(small + ".part", "JPEG"); os.replace(small + ".part", small)
    z = "/Music/Zoë & the Bees/100% Honey/"
    out += [(z + "01 Första turen.mp3", song("s1.mp3", 12, 330, "Första turen", "Zoë & the Bees", "100% Honey", 1, small), 50, 0), (z + "02 Uphill.mp3", song("s2.mp3", 9, 392, "Uphill", "Zoë & the Bees", "100% Honey", 2, small), 50, 1),
            (z + "10 Șosea.flac", song("s3.flac", 8, 440, "Șosea", "Zoë & the Bees", "100% Honey", 10), 50, 0), ("/Music/Rain on the roof.wav", song("s4.wav", 6, 220, "Rain on the roof", "", "", 1), 60, 0),
            ("/Music/Night drive.m4a", song("s6.m4a", 8, 294, "Night drive", "Zoë & the Bees", "", 3), 60, 0),
            ("/Music/Interview.ogg", ffmpeg("s5.ogg", "-f", "lavfi", "-i", "sine=frequency=500:duration=4", "-ac", "2", "-strict", "-2", "-c:a", "vorbis"), 61, 0), ("/Music/All.m3u", b"#EXTM3U\n", 61, 0)]
    f = films()
    out += [("/Films/" + n, b, 9 + i, 0) for i, (n, b) in enumerate(f)] + [("/Photos/Drive home.mp4", f[1][1], 10, 0)]
    for i in range(700): out.append(("/Many files/file %d.txt" % (i + 1), b"%d\n" % (i + 1), 100 + i % 50, 0))
    return out


ZONE = """BEGIN:VTIMEZONE
TZID:Europe/Bucharest
BEGIN:DAYLIGHT
TZOFFSETFROM:+0200
TZOFFSETTO:+0300
TZNAME:EEST
DTSTART:19700329T030000
RRULE:FREQ=YEARLY;BYMONTH=3;BYDAY=-1SU
END:DAYLIGHT
BEGIN:STANDARD
TZOFFSETFROM:+0300
TZOFFSETTO:+0200
TZNAME:EET
DTSTART:19701025T040000
RRULE:FREQ=YEARLY;BYMONTH=10;BYDAY=-1SU
END:STANDARD
END:VTIMEZONE
"""


def ics(uid, lines, zone=False):
    t = "BEGIN:VCALENDAR\nVERSION:2.0\nPRODID:-//Senscloud//tests//EN\n" + (ZONE if zone else "") + "BEGIN:VEVENT\nUID:%s\nDTSTAMP:20260101T000000Z\n" % uid + "\n".join(lines) + "\nEND:VEVENT\nEND:VCALENDAR\n"
    return t.replace("\n", "\r\n")


def events(now=None):
    """[(calendar, uid, ics)]: in the hours and days after now"""
    now = datetime.datetime.fromtimestamp(now or time.time(), datetime.timezone.utc)
    day = now.date()
    d = lambda n: (day + datetime.timedelta(n)).strftime("%Y%m%d")
    soon = lambda h, m=0: (now + datetime.timedelta(hours=h)).replace(minute=m, second=0).strftime("%Y%m%dT%H%M%SZ")
    week = ("MO", "TU", "WE", "TH", "FR", "SA", "SU")[(day + datetime.timedelta(2)).weekday()]
    return [("personal", "soon", ics("soon", ["DTSTART:" + soon(2), "DTEND:" + soon(3, 30), "SUMMARY:Car service", "LOCATION:Volvo Cluj\\, Calea Turzii 1"])),
            ("personal", "allday", ics("allday", ["DTSTART;VALUE=DATE:" + d(1), "DTEND;VALUE=DATE:" + d(2), "SUMMARY:Ziua Ioanei"])),
            ("personal", "zoned", ics("zoned", ["DTSTART;TZID=Europe/Bucharest:%sT090000" % d(3), "DTEND;TZID=Europe/Bucharest:%sT101500" % d(3), "SUMMARY:Möte med Åsa\\; plan & budget", "LOCATION:Room 4"], True)),
            ("personal", "folded", ics("folded", ["DTSTART:%sT120000Z" % d(4), "DURATION:PT45M", "SUMMARY:A long title that is folded over more than one line as the rules\n  for calendar files want it"])),
            ("work", "daily", ics("daily", ["DTSTART;TZID=Europe/Bucharest:%sT083000" % d(-10), "DTEND;TZID=Europe/Bucharest:%sT084500" % d(-10), "RRULE:FREQ=DAILY;COUNT=16", "EXDATE;TZID=Europe/Bucharest:%sT083000" % d(2), "SUMMARY:Stand-up"], True)),
            ("work", "weekly", ics("weekly", ["DTSTART:%sT150000Z" % d(-12), "DTEND:%sT160000Z" % d(-12), "RRULE:FREQ=WEEKLY;INTERVAL=1;BYDAY=" + week, "SUMMARY:Review"])),
            ("work", "old", ics("old", ["DTSTART:20200101T100000Z", "DTEND:20200101T110000Z", "SUMMARY:Long ago"])),
            ("work", "cancelled", ics("cancelled", ["DTSTART:" + soon(5), "DTEND:" + soon(6), "STATUS:CANCELLED", "SUMMARY:Called off"]))]


# ---- the server ----
class Node:
    count = 100

    def __init__(self, data, when, fav=0):
        Node.count += 1
        self.id, self.data, self.when, self.fav, self.etag = Node.count, data, int(when), int(fav), secrets.token_hex(16)


NS = {"d": "DAV:", "oc": "http://owncloud.org/ns", "nc": "http://nextcloud.org/ns", "s": "http://sabredav.org/ns", "cal": "urn:ietf:params:xml:ns:caldav", "cs": "http://calendarserver.org/ns/", "x1": "http://apple.com/ns/ical/"}
SHORT = {v: k for k, v in NS.items()}
FIRST = "{https://github.com/icewind1991/SearchDAV/ns}firstresult"


def esc(s): return str(s).replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
def quote(p): return re.sub("%..", lambda m: m[0].lower(), urllib.parse.quote(p, safe="/()~"))      # as sabre does it in 35.0.4


def tag(q):
    m = re.match(r"\{(.*)\}(.*)", q)
    return (SHORT.get(m[1], "x9") + ":" + m[2], m[1]) if m else (q, "")


def mime(path): return MIME.get(path.rpartition(".")[2].lower(), "application/octet-stream")


class Quiet(http.server.ThreadingHTTPServer):
    def handle_error(self, request, client):               # who asked has gone: no news
        if not isinstance(sys.exc_info()[1], ConnectionError): super().handle_error(request, client)


class Mock:
    def __init__(self, base="", port=0, pretty=False):
        self.base, self.pretty, self.lock = base, pretty, threading.Lock()
        self.reset()
        self.srv = Quiet(("127.0.0.1", port), type("Handler", (One,), {"mock": self}))
        self.srv.daemon_threads = True
        self.port = self.srv.server_address[1]
        self.url = "http://127.0.0.1:%d%s" % (self.port, base)
        self.approve = "http://127.0.0.1:%d/mock/approve" % self.port
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()

    def stop(self): self.srv.shutdown(); self.srv.server_close()

    def env(self): return {"CLOUD": self.url, "CLOUD_USER": USER, "CLOUD_PASSWORD": PASSWORD, "CLOUD_APPROVE": self.approve}

    def reset(self):
        now = time.time()
        self.files = {"/": Node(None, now)}
        for path, data, days, fav in content(): self.files[path] = Node(data, now - days * 86400 - 60, fav)
        self.events = events(now)
        self.tokens, self.flows, self.shares, self.previews = set(), {}, [], {}; self.second = False
        self.status = {"userId": USER, "message": None, "messageId": None, "messageIsPredefined": False, "icon": None, "clearAt": None, "status": "online", "statusIsUserDefined": False}
        self.told = False                                  # nobody has set a status yet: 404 then
        def stamp(s): return datetime.datetime.fromtimestamp(now - s, datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%S+00:00")
        self.notices = [{"notification_id": 9000 + i, "app": a, "user": USER, "datetime": stamp(600 * (i + 1)), "object_type": "x", "object_id": "1", "subject": s, "message": m, "link": "", "actions": []}
                        for i, (a, s, m) in enumerate((("files_sharing", "Björn shared “Semester” with you", ""), ("updatenotification", "Update available", "Version 35.0.5 can be installed."), ("calendar", "Car service", "Starts in 2 hours, at Volvo Cluj")))]
        self.faults, self.seen, self.no_apps = {}, [], False

    def children(self, path):
        top = "" if path == "/" else path
        return [p for p in list(self.files) if p != "/" and p.startswith(top + "/") and "/" not in p[len(top) + 1:]]

    def under(self, path): return [p for p in list(self.files) if p != "/" and (path == "/" or p.startswith(path + "/"))]

    def size(self, path):
        n = self.files[path]
        return len(n.data) if n.data is not None else sum(len(self.files[p].data or b"") for p in self.under(path))

    def ladder(self, path):                                # the qualities go-vod would offer: [(name, w, h, bits a second)]
        with self.lock:
            key = ("size", path)
            if key not in self.previews:
                tmp = os.path.join(MEDIA, "probe%d" % os.getpid()); open(tmp, "wb").write(self.files[path].data)
                r = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height,codec_name:format=duration", "-of", "json", tmp], capture_output=True, text=True); os.remove(tmp)
                s = json.loads(r.stdout or "{}")
                self.previews[key] = (s["streams"][0], float(s["format"]["duration"])) if s.get("streams") else None
        if not self.previews[key]: return None
        v, secs = self.previews[key]
        out = [("480p", (v["width"] * 480 // v["height"] + 1) // 2 * 2, 480, 700000)] if v["height"] > 480 else []
        return out + [("direct" if v["codec_name"] == "h264" else "max", v["width"], v["height"], 2000000)], secs

    def segments(self, path, quality, ts):                 # a folder with the whole film in 3 s pieces, made as go-vod does
        data = self.files[path].data
        out = os.path.join(MEDIA, "hls-%08x-%d-%s-%s" % (sum(data[::97]) * 65599 + len(data) & 0xFFFFFFFF, len(data), quality, "ts" if ts else "mp4"))
        with self.lock:
            if not os.path.isdir(out):
                part = out + ".part%d" % os.getpid(); shutil.rmtree(part, ignore_errors=True); os.makedirs(part)
                src = os.path.join(part, "in"); open(src, "wb").write(data)
                size = ["-vf", "scale=-2:480"] if quality == "480p" else []
                kind = ["-hls_segment_type", "mpegts", "-hls_segment_filename", part + "/" + quality + "-%06d.ts"] if ts else ["-hls_segment_type", "fmp4", "-hls_fmp4_init_filename", part + "/" + quality + "-init.m4s", "-hls_segment_options",
                        "movflags=+frag_discont+negative_cts_offsets:use_editlist=0:write_tmcd=off", "-hls_segment_filename", part + "/" + quality + "-%06d.m4s"]
                subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", src, "-copyts", *size, "-map", "0:v:0", "-c:v", "libx264", "-preset", "faster", "-crf", "24", "-pix_fmt", "yuv420p", "-bf", "0", "-threads", "4", "-map", "0:a:0?", "-c:a", "aac", "-ac", "2", "-ar", "48000",
                                "-b:a", "128k", "-avoid_negative_ts", "disabled", "-f", "hls", "-hls_time", "3", *kind, "-force_key_frames", "expr:gte(t,n_forced*3)", "-"], stdout=subprocess.DEVNULL, check=True)
                os.remove(src)
                try: os.rename(part, out)
                except OSError: shutil.rmtree(part)      # another process was quicker
        return out


class One(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    mock = None

    def log_message(self, *a): pass

    # -- answering --
    def say(self, status, body=b"", kind="application/json; charset=utf-8", **head):
        if isinstance(body, str): body = body.encode()
        f = self.mock.faults
        cut = f["cut"] if "cut" in f and self.hit() and len(body) > f["cut"] else None
        self.send_response(status)
        if status not in (204, 304): self.send_header("Content-Type", kind); self.send_header("Content-Length", str(len(body)))
        for k, v in head.items(): self.send_header(k.replace("_", "-"), v)
        self.end_headers()
        if self.command == "HEAD": return
        try:
            if cut is not None: self.used(); self.wfile.write(body[:cut]); self.wfile.flush(); self.close_connection = True; return
            self.wfile.write(body)
        except OSError: self.close_connection = True

    def hit(self):
        f = self.mock.faults
        return not self.path.startswith("/mock/") and f.get("only", "") in urllib.parse.unquote(self.path) and f.get("times", 1) != 0

    def used(self):
        if "times" in self.mock.faults: self.mock.faults["times"] -= 1

    def dav_error(self, status, what, text):
        self.say(status, '<?xml version="1.0" encoding="utf-8"?>\n<d:error xmlns:d="DAV:" xmlns:s="http://sabredav.org/ns">\n  <s:exception>Sabre\\DAV\\Exception\\%s</s:exception>\n  <s:message>%s</s:message>\n</d:error>\n' % (what, esc(text)), "application/xml; charset=utf-8")

    def ocs(self, data, status=200, message="OK"):
        self.say(status, json.dumps({"ocs": {"meta": {"status": "ok" if status == 200 else "failure", "statuscode": status, "message": message}, "data": data}}))

    def multi(self, parts, cal=False):
        xmlns = " ".join('xmlns:%s="%s"' % (k, v) for k, v in NS.items() if k in ("d", "s", "oc", "nc") or cal)
        self.say(207, '<?xml version="1.0"?>\n<d:multistatus %s>%s</d:multistatus>' % (xmlns, "".join(parts)), "application/xml; charset=utf-8", DAV="1, 3, extended-mkcol")

    # -- who --
    def who(self):
        a = self.headers.get("Authorization", "")
        if not a.startswith("Basic "): return None
        try: name, _, word = base64.b64decode(a[6:]).decode().partition(":")
        except ValueError: return None
        if name.lower() not in (USER, LOGIN): return None
        return "token" if word in self.mock.tokens else "password" if word == PASSWORD and not self.mock.second else None      # with two-factor sign-in a password alone is refused

    # -- one request --
    def do(self):
        m, f = self.mock, self.mock.faults
        n = int(self.headers.get("Content-Length") or 0)
        self.body = self.rfile.read(n) if n else b""
        raw, _, query = self.path.partition("?")
        self.q = dict(urllib.parse.parse_qsl(query, keep_blank_values=True))
        path = urllib.parse.unquote(raw)
        if path.startswith("/mock/"): return self.switch(path)
        m.seen.append((self.command, path, self.headers.get("User-Agent", ""), self.headers.get("Authorization") is not None))
        if f.get("delay"): time.sleep(f["delay"] / 1000)
        if "fail" in f and self.hit():
            self.used(); code = f["fail"]
            if code == 0: self.close_connection = True; return
            if code == 301: return self.say(301, b"", "text/html", Location="https://127.0.0.1:%d%s" % (m.port, self.path))
            return self.dav_error(code, "Exception", "made to fail")
        if not path.startswith(m.base + "/"): return self.say(404, "<html>no such page</html>", "text/html")
        path = path[len(m.base):]
        if path.startswith("/index.php/"):
            if m.pretty: return self.say(404, "<html>no such page</html>", "text/html")
            path = path[10:]
        if path == "/status.php":
            return self.say(200, json.dumps({"installed": True, "maintenance": bool(f.get("maintenance")), "needsDbUpgrade": False, "version": "10.0.0.1" if f.get("old") else VERSION + ".1", "versionstring": VERSION, "edition": "", "productname": "Nextcloud", "extendedSupport": False}))
        if path.startswith("/login/v2"): return self.flow(path)
        self.kind = self.who()
        if not self.kind:
            if path.startswith("/ocs/"): return self.ocs([], 401, "Current user is not logged in")
            return self.say(401, b"", WWW_Authenticate='Basic realm="Nextcloud", charset="UTF-8"')
        files, cals = "/remote.php/dav/files/" + USER, "/remote.php/dav/calendars/" + USER
        if (path + "/").startswith(files + "/"): return self.dav(path[len(files):].rstrip("/") or "/")
        if path.rstrip("/") == "/remote.php/dav" and self.command == "SEARCH": return self.search()
        if (path + "/").startswith(cals + "/"): return self.caldav(path[len(cals):].strip("/"))
        if path.startswith("/ocs/v2.php/"):
            if self.headers.get("OCS-APIRequest") != "true": return self.ocs([], 412, "CSRF check failed")
            return self.api(path[11:])
        if path in ("/core/preview", "/core/preview.png"): return self.preview()
        if path.startswith("/apps/memories/api/"): return self.memories(path[len("/apps/memories/api/"):])
        self.say(404, "<html>no such page</html>", "text/html")
    do_GET = do_POST = do_PUT = do_DELETE = do_HEAD = do_PROPFIND = do_PROPPATCH = do_REPORT = do_SEARCH = do_MKCOL = do_MOVE = do

    def switch(self, path):
        m = self.mock
        if path == "/mock/approve":
            waiting = [f for f in m.flows.values() if "token" not in f]
            for f in waiting: f["token"] = secrets.token_urlsafe(54); m.tokens.add(f["token"])
            return self.say(200, json.dumps({"granted": len(waiting)}))
        if path == "/mock/set": m.faults.update({k: v if k == "only" else int(v) for k, v in self.q.items()})
        elif path == "/mock/clear": m.faults.clear()
        elif path == "/mock/reset": m.reset()
        elif path == "/mock/2fa": m.second = True
        elif path == "/mock/revoke": m.tokens.clear()
        elif path == "/mock/no_apps": m.no_apps = True
        elif path == "/mock/status": m.told = True; m.status.update({k: v or None for k, v in self.q.items()})
        elif path == "/mock/state":
            return self.say(200, json.dumps({"tokens": len(m.tokens), "status": m.status, "shares": m.shares, "files": sorted(m.files), "faves": sorted(p for p in m.files if m.files[p].fav), "seen": m.seen[-400:], "notices": len(m.notices)}))
        else: return self.say(404)
        self.say(200, "{}")

    # -- login --
    def flow(self, path):
        m = self.mock
        root = "http://%s%s" % (self.headers.get("Host"), m.base)
        if path == "/login/v2" and self.command == "POST":
            t = secrets.token_urlsafe(96)
            m.flows[t] = {}
            return self.say(200, json.dumps({"poll": {"token": t, "endpoint": root + ("" if m.pretty else "/index.php") + "/login/v2/poll"}, "login": root + ("" if m.pretty else "/index.php") + "/login/v2/flow/" + secrets.token_urlsafe(96)}))
        if path == "/login/v2/poll" and self.command == "POST":
            t = json.loads(self.body or b"{}").get("token") if "json" in self.headers.get("Content-Type", "") else dict(urllib.parse.parse_qsl(self.body.decode())).get("token")
            if "token" not in m.flows.get(t, {}): return self.say(404, "[]")
            return self.say(200, json.dumps({"server": root, "loginName": LOGIN, "appPassword": m.flows.pop(t)["token"]}))
        self.say(200, "<html>Connect to your account</html>", "text/html")

    # -- files --
    def prop(self, path, q):
        m, n = self.mock, self.mock.files[path]
        folder, name = n.data is None, tag(q)[0]
        if name == "oc:size": return m.size(path)
        v = {"d:resourcetype": "<d:collection/>" if folder else "", "d:getlastmodified": email.utils.formatdate(n.when, usegmt=True), "d:getetag": "&quot;%s&quot;" % n.etag, "oc:fileid": n.id, "oc:id": "%08docabcdef" % n.id, "oc:favorite": n.fav,
             "oc:permissions": "RG" if path.startswith("/Empty") or path == "/Documents/data.json" else "RGDNVCK" if folder else "RGDNVW", "nc:has-preview": "true" if not folder and mime(path) in ("image/jpeg", "image/png", "text/plain", "text/markdown") else "false",
             "oc:share-types": "".join("<oc:share-type>3</oc:share-type>" for s in m.shares if s["path"] == path)}
        if path != "/": v["d:displayname"] = esc(path.rpartition("/")[2])
        if not folder: v.update({"d:getcontenttype": mime(path), "d:getcontentlength": len(n.data)})
        return v.get(name)

    def describe(self, path, props):
        good, bad = [], []
        for q in props:
            v = self.prop(path, q); name, uri = tag(q)
            extra = ' xmlns:x9="%s"' % uri if name.startswith("x9:") else ""
            (bad if v is None else good).append("<%s%s/>" % (name, extra) if v is None or v == "" else "<%s>%s</%s>" % (name, v, name))
        href = quote("%s/remote.php/dav/files/%s%s" % (self.mock.base, USER, path)) + ("/" if self.mock.files[path].data is None and path != "/" else "")
        def stat(p, s): return "<d:propstat><d:prop>%s</d:prop><d:status>HTTP/1.1 %s</d:status></d:propstat>" % ("".join(p), s) if p else ""
        return "<d:response><d:href>%s</d:href>%s%s</d:response>" % (href, stat(good, "200 OK"), stat(bad, "404 Not Found"))

    def xml(self):
        try: return ET.fromstring(self.body)
        except ET.ParseError: return None

    def dav(self, path):
        m, c = self.mock, self.command
        if c != "MKCOL" and path not in m.files or path.endswith("/gone.txt") and c == "GET": return self.dav_error(404, "NotFound", "File with name /%s could not be located" % path)
        n = m.files.get(path)
        x = self.xml() if self.body else None
        if self.body and x is None or c in ("PROPFIND", "REPORT", "PROPPATCH") and x is None: return self.dav_error(400, "BadRequest", "The XML cannot be read")
        if c == "PROPFIND":
            props = [e.tag for e in x.find("{DAV:}prop")]
            return self.multi([self.describe(p, props) for p in [path] + (m.children(path) if self.headers.get("Depth") != "0" and n.data is None else [])])
        if c == "REPORT":
            if x.tag != "{%s}filter-files" % NS["oc"]: return self.dav_error(415, "ReportNotSupported", "no such report")
            props = [e.tag for e in x.find("{DAV:}prop")]
            return self.multi([self.describe(p, props) for p in m.under(path) if m.files[p].fav])
        if c == "PROPPATCH":
            v = next(x.iter("{%s}favorite" % NS["oc"]), None)
            if v is not None: n.fav = int((v.text or "0") in ("1", "true"))
            return self.multi(["<d:response><d:href>%s</d:href><d:propstat><d:prop><oc:favorite/></d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>" % quote(urllib.parse.unquote(self.path))])
        if c in ("GET", "HEAD"): return self.send_file(n, mime(path)) if n.data is not None else self.dav_error(501, "NotImplemented", "This is the WebDAV interface.")
        if c in ("DELETE", "MOVE"):
            if path.endswith("/locked.txt"): return self.dav_error(423, "Locked", '"%s" is locked' % path)
            if path == "/" or self.prop(path, "{%s}permissions" % NS["oc"]) == "RG": return self.dav_error(403, "Forbidden", "")
        if c == "DELETE":
            for p in [path] + m.under(path): del m.files[p]
            return self.say(204)
        if c == "MKCOL":
            parent = path.rpartition("/")[0] or "/"
            if path in m.files: return self.dav_error(405, "MethodNotAllowed", "The resource you tried to create already exists")
            if parent not in m.files: return self.dav_error(409, "Conflict", "Parent node does not exist")
            if parent.startswith("/Empty"): return self.dav_error(403, "Forbidden", "")
            if path.endswith("/too much"): return self.dav_error(507, "InsufficientStorage", "")
            m.files[path] = Node(None, time.time()); return self.say(201)
        if c == "MOVE":
            to = urllib.parse.unquote(urllib.parse.urlparse(self.headers["Destination"]).path); top = m.base + "/remote.php/dav/files/" + USER
            if not to.startswith(top + "/"): return self.dav_error(403, "Forbidden", "elsewhere")
            to = to[len(top):].rstrip("/")
            if to in m.files and self.headers.get("Overwrite", "T") == "F": return self.dav_error(412, "PreconditionFailed", "The destination node already exists, and the overwrite header is set to false")
            for p in [path] + m.under(path): m.files[to + p[len(path):]] = m.files.pop(p)
            return self.say(201)
        self.dav_error(501, "NotImplemented", c)

    def send_file(self, n, kind):
        data, head = n.data, {"ETag": '"%s"' % n.etag, "Accept_Ranges": "bytes", "Last_Modified": email.utils.formatdate(n.when, usegmt=True)}
        want = re.match(r"bytes=(\d*)-(\d*)$", self.headers.get("Range", ""))
        if want and self.headers.get("If-Range", head["ETag"]) == head["ETag"] and (want[1] or want[2]):
            a = int(want[1]) if want[1] else max(0, len(data) - int(want[2]))
            b = min(int(want[2]) if want[1] and want[2] else len(data) - 1, len(data) - 1)
            if a >= len(data) or b < a: return self.dav_error(416, "RequestedRangeNotSatisfiable", "The start offset (%d) exceeded the size of the entity (%d)" % (a, len(data)))
            return self.say(206, data[a:b + 1], kind, Content_Range="bytes %d-%d/%d" % (a, b, len(data)), **head)
        self.say(200, data, kind, **head)

    def search(self):
        m, x = self.mock, self.xml()
        b = x.find("{DAV:}basicsearch") if x is not None else None
        if b is None: return self.dav_error(400, "BadRequest", "xml")
        props = [e.tag for e in b.find("{DAV:}select/{DAV:}prop")]
        top = re.sub(r"^/?files/%s" % USER, "", b.find("{DAV:}from/{DAV:}scope/{DAV:}href").text).rstrip("/") or "/"
        if top not in m.files: return self.dav_error(404, "NotFound", "")

        def value(p, e):
            v = self.prop(p, e.find("{DAV:}prop")[0].tag)
            return "" if v is None else str(v).replace("&lt;", "<").replace("&gt;", ">").replace("&amp;", "&")

        def fits(p, e):
            k, lit = e.tag[6:], e.findtext("{DAV:}literal") or ""
            if k in ("and", "or"): return (all if k == "and" else any)(fits(p, c) for c in e)
            if k == "not": return not fits(p, e[0])
            if k == "is-collection": return m.files[p].data is None
            if k == "like": return re.fullmatch(re.escape(lit).replace("%", ".*").replace("_", "."), value(p, e), re.I | re.S) is not None
            if k == "eq": return value(p, e) == lit
            if k in ("gte", "lt"):                     # as SearchDAV and Nextcloud: a time as ISO 8601
                import datetime
                if tag(e.find("{DAV:}prop")[0].tag)[0] != "d:getlastmodified": raise ValueError(k)
                t = datetime.datetime.strptime(lit, "%Y-%m-%dT%H:%M:%S%z").timestamp()
                return m.files[p].when >= t if k == "gte" else m.files[p].when < t
            raise ValueError(k)
        where = b.find("{DAV:}where")
        try: hits = [p for p in m.under(top) if where is None or not len(where) or fits(p, where[0])]
        except (ValueError, AttributeError) as e: return self.dav_error(400, "BadRequest", "Unsupported: %s" % e)
        for o in reversed(b.findall("{DAV:}orderby/{DAV:}order")):
            key = {"d:getlastmodified": lambda p: m.files[p].when, "oc:size": m.size, "d:displayname": lambda p: p.rpartition("/")[2].lower()}.get(tag(o.find("{DAV:}prop")[0].tag)[0])
            if not key: return self.dav_error(400, "BadRequest", "that cannot be sorted by")
            hits.sort(key=key, reverse=o.find("{DAV:}descending") is not None)
        lim = b.find("{DAV:}limit")
        if lim is not None: a = int(lim.findtext(FIRST) or 0); hits = hits[a:a + int(lim.findtext("{DAV:}nresults"))]
        self.multi([self.describe(p, props) for p in hits])

    # -- calendars --
    def caldav(self, name):
        m, top = self.mock, "%s/remote.php/dav/calendars/%s/" % (self.mock.base, USER)
        cals = {"personal": ("Personal", "#0082c9"), "work": ("Arbete & möten", "#e9322d")}
        def reply(sub, props): return "<d:response><d:href>%s%s</d:href><d:propstat><d:prop>%s</d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>" % (top, sub, props)
        if m.no_apps: return self.dav_error(404, "NotFound", "Principal with name %s not found" % USER)
        if self.command == "PROPFIND":
            kinds = {"tasks": "<cal:calendar/>", "inbox": "<cal:schedule-inbox/>", "outbox": "<cal:schedule-outbox/>", "trashbin": "<nc:trash-bin/>"}
            r = [reply("", "<d:resourcetype><d:collection/></d:resourcetype>")]
            for k, (n, c) in cals.items():
                r.append(reply(k + "/", '<d:displayname>%s</d:displayname><d:resourcetype><d:collection/><cal:calendar/></d:resourcetype><cal:supported-calendar-component-set><cal:comp name="VEVENT"/><cal:comp name="VTODO"/></cal:supported-calendar-component-set>'
                               '<x1:calendar-color>%s</x1:calendar-color>' % (esc(n), c)))
            for k, t in kinds.items(): r.append(reply(k + "/", "<d:resourcetype><d:collection/>%s</d:resourcetype>" % t + ('<cal:supported-calendar-component-set><cal:comp name="VTODO"/></cal:supported-calendar-component-set>' if k == "tasks" else "")))
            return self.multi(r, True)
        if self.command == "REPORT" and name in cals:
            span = next(self.xml().iter("{%s}time-range" % NS["cal"]))
            a, b = (calendar.timegm(time.strptime(span.get(k), "%Y%m%dT%H%M%SZ")) for k in ("start", "end"))
            if b <= a: return self.dav_error(400, "BadRequest", "time-range")
            # what repeats is given as it is, not expanded: some servers do that, and the app must cope. tests/server.py has one that expands
            return self.multi([reply("%s/%s.ics" % (name, u), "<cal:calendar-data>%s</cal:calendar-data>" % esc(t).replace("\r", "&#13;")) for c, u, t in m.events if c == name and u != "old"], True)
        self.dav_error(404, "NotFound", "")

    # -- pictures and films --
    def preview(self):
        m = self.mock
        path = next((p for p, n in list(m.files.items()) if str(n.id) == self.q["fileId"]), None) if "fileId" in self.q else self.q.get("file")
        w, h, keep = int(self.q.get("x", 32)), int(self.q.get("y", 32)), self.q.get("a") in ("1", "true")
        if path not in m.files or not mime(path).startswith("image/"): return self.say(404, "[]")
        key = (path, w, h, keep)
        if key not in m.previews:
            from PIL import Image, ImageOps
            im = Image.open(io.BytesIO(m.files[path].data)).convert("RGB")
            w, h = min(w, im.width), min(h, im.height)
            if keep: im.thumbnail((w, h))
            else: im = ImageOps.fit(im, (w, h))
            b = io.BytesIO(); png = path.endswith("png"); im.save(b, "PNG" if png else "JPEG", quality=80)
            m.previews[key] = (b.getvalue(), "image/png" if png else "image/jpeg")
        self.say(200, *m.previews[key])

    def memories(self, path):                              # lib/Controller/VideoController.php and go-vod/api of Memories 11.1.5; vod=2: go-vod of before
        m, vod = self.mock, self.mock.faults.get("vod", 1)
        def no(status, text): self.say(status, json.dumps({"message": text}))
        if not vod: return self.say(404, "<html>no such page</html>", "text/html")
        if path == "config": return self.say(200, json.dumps({"version": "11.1.5", "vod_disable": vod == 3, "video_default_quality": "0"}))
        p = path.split("/")
        if len(p) != 5 or p[:2] != ["video", "transcode"]: return self.say(404, "<html>no such page</html>", "text/html")
        client, fileid, leaf = p[2:]
        if vod == 3: return no(403, "Transcoding disabled")
        if not re.fullmatch("[0-9a-fA-F]{8,128}", client): return no(400, "Missing parameters: client (invalid)")
        film = next((q for q, n in list(m.files.items()) if str(n.id) == fileid and n.data is not None), None)
        if not film: return no(404, "File not found")
        got = m.ladder(film)
        if not got: return no(500, "Transcoder returned 500")
        steps, secs = got; ts = vod == 2; names = [s[0] for s in steps]; end = "ts" if ts else "m4s"
        ask = "?codecs=" + self.q["codecs"] if self.q.get("codecs") else ""
        if leaf == "index.m3u8":
            t = "#EXTM3U\n#EXT-X-VERSION:6\n#EXT-X-INDEPENDENT-SEGMENTS\n" if not ts else "#EXTM3U\n"
            for n, w, h, b in steps: t += ("#EXT-X-STREAM-INF:BANDWIDTH=%d,RESOLUTION=%dx%d,FRAME-RATE=%s\n%s.m3u8%s\n" if ts else "#EXT-X-STREAM-INF:PROGRAM-ID=0,BANDWIDTH=%d,RESOLUTION=%dx%d,FRAME-RATE=%s\n%s.m3u8%s\n") % (b, w, h, "25" if ts else "25.000", n, ask)
            return self.say(200, t, "application/x-mpegURL")
        if leaf.endswith(".m3u8"):
            q = leaf[:-5]
            if q not in names: return no(500, "Transcoder returned 404")
            if q == "direct" and not ts and (film, "probed") not in m.previews: m.previews[film, "probed"] = 1; return no(409, "Conflict")
            t = "#EXTM3U\n#EXT-X-VERSION:%s\n#EXT-X-MEDIA-SEQUENCE:0\n#EXT-X-PLAYLIST-TYPE:VOD\n#EXT-X-TARGETDURATION:3\n" % ("4" if ts else '7\n#EXT-X-MAP:URI="%s-init.m4s%s"' % (q, ask))
            k, left = 0, secs
            while left > 0: t += "#EXTINF:%.3f,nodesc\n%s-%06d.%s%s\n" % (min(3, left), q, k, end, ask); k += 1; left -= 3
            return self.say(200, t + "#EXT-X-ENDLIST\n", "application/x-mpegURL")
        w = re.fullmatch(r"(\w+)-(init|\d{6})\." + end, leaf)
        if not w or w[1] not in names: return no(500, "Transcoder returned 404")
        path = os.path.join(m.segments(film, w[1], ts), leaf)
        if not os.path.exists(path): return no(500, "Transcoder returned 404")
        self.say(200, open(path, "rb").read(), "video/MP2T" if ts else "video/mp4")

    # -- OCS --
    def api(self, path):
        m, c = self.mock, self.command
        body = {}
        if self.body: body = json.loads(self.body) if "json" in self.headers.get("Content-Type", "") else dict(urllib.parse.parse_qsl(self.body.decode()))
        if path == "/core/getapppassword":
            if self.kind == "token": return self.ocs([], 403, "You cannot request an new apppassword with an apppassword")
            t = secrets.token_urlsafe(54); m.tokens.add(t); return self.ocs({"apppassword": t})
        if path == "/core/apppassword" and c == "DELETE":
            if self.kind != "token": return self.ocs([], 403, "no app password in use")
            m.tokens.discard(base64.b64decode(self.headers["Authorization"][6:]).decode().partition(":")[2]); return self.ocs([])
        if path == "/cloud/user":
            used = m.size("/")
            return self.ocs({"enabled": True, "id": USER, "quota": {"free": 5368709120 - used, "used": used, "total": 5368709120, "relative": 0.4, "quota": 5368709120}, "email": LOGIN, "displayname": NAME, "display-name": NAME, "groups": ["users"], "language": "sv", "locale": ""})
        if path == "/cloud/capabilities":
            v = [int(x) for x in VERSION.split(".")]
            return self.ocs({"version": {"major": v[0], "minor": v[1], "micro": v[2], "string": VERSION, "edition": "", "extendedSupport": False}, "capabilities": {}})
        if path.startswith("/apps/files_sharing/api/v1/shares"):
            where = self.q.get("path") if c == "GET" else body.get("path")
            if where not in m.files: return self.ocs([], 404, "Wrong path, file/folder does not exist")
            if c == "GET": return self.ocs([s for s in m.shares if s["path"] == where])
            if str(body.get("shareType")) != "3": return self.ocs([], 400, "Unknown share type")
            if where.endswith("latin1.txt"): return self.ocs([], 403, "Public link sharing is disabled by the administrator")
            t = secrets.token_urlsafe(12)[:15]
            s = {"id": str(len(m.shares) + 1), "share_type": 3, "uid_owner": USER, "permissions": int(body.get("permissions", 1)), "path": where, "token": t, "share_with": None, "password": None, "expiration": None, "url": "%s/index.php/s/%s" % (m.url, t)}
            m.shares.append(s); return self.ocs(s)
        if m.no_apps: return self.ocs([], 404, "Invalid query, please check the syntax.")
        us, no = "/apps/user_status/api/v1/user_status", "/apps/notifications/api/v2/notifications"
        if path.startswith(us):
            rest = path[len(us):]
            if c == "PUT": m.told = True
            if c == "GET" and not m.told: return self.ocs([], 404, "No status for the current user")
            if c == "PUT" and rest == "/status":
                if body.get("statusType") not in ("online", "away", "dnd", "busy", "invisible", "offline"): return self.ocs([], 400, "bad status")
                m.status.update(status=body["statusType"], statusIsUserDefined=True)
            elif c == "PUT" and rest == "/message/custom": m.status.update(message=body.get("message"), icon=body.get("statusIcon"), clearAt=body.get("clearAt"), messageId=None)
            elif c == "DELETE" and rest == "/message": m.status.update(message=None, icon=None, clearAt=None, messageId=None); return self.ocs([])
            elif c != "GET" or rest: return self.ocs([], 404, "no")
            return self.ocs(m.status)
        if path.startswith(no):
            if c == "DELETE":
                left = [n for n in m.notices if str(n["notification_id"]) != path.rpartition("/")[2]]; found = len(left) != len(m.notices); m.notices = left
                return self.ocs(None, 200 if found else 404)
            return self.ocs(m.notices)
        self.ocs([], 404, "Invalid query")


def start(base="", port=0, pretty=False): return Mock(base, port, pretty)


def main():
    args, base, pretty, port = sys.argv[1:], "", False, 0
    while args and args[0].startswith("--"):
        a = args.pop(0)
        if a == "--base": base = args.pop(0)
        elif a == "--pretty": pretty = True
        elif a == "--port": port = int(args.pop(0))
        else: sys.exit(__doc__)
    m = start(base, port, pretty)
    if args: sys.exit(subprocess.call(args, env=dict(os.environ, **m.env())))
    print("\n".join("%s=%s" % kv for kv in m.env().items()), flush=True)
    try: threading.Event().wait()
    except KeyboardInterrupt: pass


if __name__ == "__main__": main()
