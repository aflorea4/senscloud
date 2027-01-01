#!/usr/bin/env python3
"""The app on a Mac: the real QML and all of core/, against a Nextcloud. The mouse is the finger.

    CLOUD=https://cloud.example.com .venv/bin/python tools/preview.py      opens a window; the login of the last time is kept (build/preview-data)
    .venv/bin/python tools/preview.py                                     the same against the made-up server of tests/mock_nextcloud.py
    .venv/bin/python tools/preview.py --shots <folder>                    goes through every page by itself and saves what it sees, with no window
    .venv/bin/python tools/preview.py --readme                            makes the pictures of the README again (docs/screenshots)

The last two use a made-up server with painted pictures and need no network. Playing is only pretended: a still picture and a clock, as
the decoder and the sound are the unit's. The USB stick is the folder $STICK (what was saved is in its Senscloud folder). Needs PySide6-Essentials, pillow and ffmpeg."""
import ctypes as C
import datetime
import math
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.request

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path[:0] = [os.path.join(HERE, "tests"), os.path.join(HERE, "tools")]
import bearssl  # noqa: E402
import mupdf  # noqa: E402

OUT = os.path.join(HERE, "build", "host-ui")
W, H = 736, 416                                          # of the film
FULL, TILE = (10, 56, 748, 856, 56), (8, 320, 748, 576, 499)      # x, y, w, h of the app's place, and where in it the unit's own banner ends

GLUE = r'''
#include "../../core/browse.c"
#include <stdio.h>
/* what the preview asks of browse.c, and a player that only pretends */
static ui_player fake;
static u32 since;
static const char *tag[3] = { "", "", "" };
static u32 len;
static const struct { const char *name; int id; } NAMES[] = { @NAMES@ };
int pv_id(const char *name) { for (unsigned i = 0; i < sizeof NAMES / sizeof *NAMES; i++) if (str_eq(NAMES[i].name, name)) return NAMES[i].id; return -1; }
int pv_spot(int id, int a, int b, float *at) { for (int i = spot_count - 1; i >= 0; i--) { spot *s = &spots[i]; if (s->id == id && (a == -99 || s->a == a) && (b == -99 || s->b == b)) { at[0] = s->x + s->w / 2; at[1] = s->y + s->h / 2; return 1; } } return 0; }
int pv_card(const char *name, float *at)
{
  page *p = top_page();
  for (int i = 0; p && i < spot_count; i++) if (spots[i].id == H_CARD) { item *t = item_at(spots[i].a, spots[i].b); if (t && str_eq(t->name, name)) { at[0] = spots[i].x + spots[i].w / 2; at[1] = spots[i].y + spots[i].h / 2; return 1; } }
  return 0;
}
int pv_busy(void) { page *p = top_page(); cloud_result r; cloud_did(&r); return r.busy || login_switching || (p && p->busy) || pin_state == PIN_WORKING || art_waits(); }
int pv_locked(void) { return locked; }
void pv_tags(const char *t, const char *a, const char *b, u32 ms) { tag[0] = t; tag[1] = a; tag[2] = b; len = ms; }
void pv_show(int show) { if (fake.show) { fake.show = show; since = os_ticks() - fake.at; } }
static void begin(int i, u32 from)
{
  if (i < 0 || i >= ui_count) return;
  ui_at = i;
  memset(&fake, 0, sizeof fake);
  fake.now = ui_queue[i]; fake.show = SHOW_PAUSE; fake.active = 1; fake.at = from; fake.length = len ? len : 214000; fake.next = i + 1 < ui_count; fake.film = fake.now.kind == K_VIDEO; fake.text = "";
  if (!fake.film) { str_copy(fake.title, sizeof fake.title, tag[0]); str_copy(fake.artist, sizeof fake.artist, tag[1]); str_copy(fake.album, sizeof fake.album, tag[2]); }
  since = os_ticks() - from;
}
int pv_touch(int kind, int x, int y)
{
  int r = ui_touch(kind, x, y, os_ticks());
  if (r == UI_START) begin(ui_at, ui_from);
  else if (r == UI_TOGGLE && fake.show) pv_show(fake.show == SHOW_PAUSE ? SHOW_PLAY : SHOW_PAUSE);
  else if (r == UI_STOP) { fake.show = SHOW_NOTHING; fake.active = 0; }
  else if (r == UI_SEEK) { fake.at = ui_from; since = os_ticks() - ui_from; }
  else if (r == UI_NEXT) begin(ui_at + 1, 0);
  else if (r == UI_PREV) begin(ui_at ? ui_at - 1 : 0, 0);
  return r;
}
int pv_beat(void)                                      /* 1: draw */
{
  if (fake.show == SHOW_PAUSE) { fake.at = os_ticks() - since; if (fake.at > fake.length) { if (fake.next) begin(ui_at + 1, 0); else { fake.show = SHOW_NOTHING; fake.active = 0; } } }
  if (driving && fake.film) { fake.show = SHOW_NOTHING; fake.active = 0; }
  if (ui_locked() && fake.film) { fake.show = SHOW_NOTHING; fake.active = 0; }
  ui_playing(&fake);
  return ui_moving();
}
int pv_scrolled(void) { return (int)*scroll_y; }
int pv_film(void) { return fake.film && fake.show != SHOW_NOTHING; }
char *pv_text(int which) { return which ? g_set.address : address; }
int pv_address_set(void) { return address[0] != 0; }
void pv_type_address(const char *t) { str_copy(address, sizeof address, t); moving = 1; }
void pv_set_url(const char *t) { str_copy(login_url, sizeof login_url, t); moving = 1; }
/* what is on the screen is nobody's: an address of a name, with https, for as long as a picture is taken, and the same in the link that is shared */
void pv_https(int on)
{
  static char real[160], leaf[400];
  if (on) { str_copy(real, sizeof real, g_set.address); fmt(g_set.address, sizeof g_set.address, "https://cloud.example.com"); } else str_copy(g_set.address, sizeof g_set.address, real);
  int at = str_find(dialog.link, "/index.php/s/");
  if (on && at > 0 && str_find(dialog.link, "http://") == 0) { str_copy(leaf, sizeof leaf, dialog.link + at + 10); fmt(dialog.link, sizeof dialog.link, "https://cloud.example.com%s", leaf); }
  moving = 1;
}
void pv_at(u32 at) { since = os_ticks() - at; touched = now; moving = 1; }
void pv_lang(int l) { g_set.lang = l; moving = 1; }
int pv_state(void) { return login_state; }
void pv_viewer_still(void) { touched = now - 10000; moving = 1; }
'''
LOOK_UP = r'''
/* every name leads to this Mac, so that the pictures can show an address that is nobody's */
#include <netdb.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/socket.h>
static int pv_lookup(const char *host, const char *port, const struct addrinfo *want, struct addrinfo **a) { const char *p = getenv("PREVIEW_PORT"); return getaddrinfo(p ? "127.0.0.1" : host, p ? p : port, want, a); }
#define getaddrinfo pv_lookup
#include "../../tools/host_os.c"
'''


def build():
    """the app as a library; its path"""
    bearssl.build(OUT)
    conf = dict(re.findall(r"^(\w+)\s*=\s*([^\s;]*)", open(HERE + "/app.conf", encoding="utf-8").read(), re.M))
    s = open(HERE + "/core/browse.c").read()
    names = sorted(set(re.findall(r"\bH_[A-Z_]+\b", re.search(r"enum \{ H_NONE.*?\};", s, re.S)[0])))
    glue, look, lib = OUT + "/glue%d.c" % os.getpid(), OUT + "/look%d.c" % os.getpid(), OUT + "/libpreview%d.dylib" % os.getpid()
    open(glue, "w").write(GLUE.replace("@NAMES@", ", ".join('{ "%s", %s }' % (n, n) for n in names)))
    open(look, "w").write(LOOK_UP)
    core = [HERE + "/core/" + f for f in ("util.c", "json.c", "xml.c", "ics.c", "http.c", "cloud.c", "draw.c", "art.c", "photo.c", "qr.c", "pin.c", "text.c", "update.c", "audio.c", "mp3.c", "flac.c", "pdf.c", "places.c")]
    mu, lib_mu = mupdf.host()
    try:
        subprocess.check_call(["cc", "-std=gnu11", "-O2", "-g", "-Wall", "-Wextra", "-Wno-unused-function", "-Wno-missing-field-initializers", '-DAPP_VERSION="%s"' % conf["VersionName"], '-DAPP_ID="%s"' % conf["PackageID"], '-DUPDATE_LIST=""', "-dynamiclib", "-Wl,-undefined,dynamic_lookup", "-o", lib, "-I", HERE + "/third_party/bearssl/inc",
                               "-I", HERE + "/core", *mu, "-Wno-sign-compare", glue, look, *core, OUT + "/libbearssl.a", *lib_mu])
    finally:
        for f in (glue, look): os.remove(f)
    return lib


def loaded(lib):
    out = C.CDLL(lib); os.remove(lib)
    out.os_ticks.restype = C.c_uint
    out.pv_text.restype = C.c_char_p
    return out


# ---- made-up pictures ----
def paint(w, h, seed, sky=((44, 74, 130), (246, 176, 122)), land=((92, 84, 120), (16, 22, 40)), sun=(0.68, 0.40), water=False, layers=5):
    """hills one behind the other in the haze, under a sky"""
    from PIL import Image, ImageDraw, ImageFilter
    rnd = random.Random(seed)
    mix = lambda a, b, k: tuple(int(x + (y - x) * k) for x, y in zip(a, b))
    grad = Image.linear_gradient("L").resize((w, h))
    im = Image.composite(Image.new("RGB", (w, h), sky[1]), Image.new("RGB", (w, h), sky[0]), grad)
    if sun:
        glow = Image.new("L", (w, h), 0); d = ImageDraw.Draw(glow); r = min(w, h) * 0.05; x, y = w * sun[0], h * sun[1]
        d.ellipse((x - r * 5, y - r * 5, x + r * 5, y + r * 5), fill=110); glow = glow.filter(ImageFilter.GaussianBlur(r * 2.2))
        ImageDraw.Draw(glow).ellipse((x - r, y - r, x + r, y + r), fill=255); glow = glow.filter(ImageFilter.GaussianBlur(1.2))
        im.paste((255, 240, 214), (0, 0), glow)
    d = ImageDraw.Draw(im)
    for k in range(layers):
        near = k / max(1, layers - 1); base = h * (0.52 + 0.36 * near); rough = h * (0.15 - 0.07 * near)
        waves = [(rnd.uniform(0.6, 1.6) * 2 ** i, rnd.uniform(0, 6.3), 0.55 ** i) for i in range(7)]
        pts = [(x, base - rough * sum(a * math.sin(f * x / w * 6.3 + p) for f, p, a in waves) * 0.6) for x in range(0, w + 4, 4)]
        d.polygon([(0, h)] + pts + [(w, h)], fill=mix(land[0], land[1], near))
        if water and k == layers - 2:
            d.rectangle((0, h * 0.8, w, h), fill=mix(sky[1], land[1], 0.45))
            for _ in range(140):
                yy = rnd.uniform(h * 0.805, h); xx = rnd.gauss(w * (sun[0] if sun else .5), w * (0.05 + 0.25 * (yy / h - 0.8) * 5)); l = w * rnd.uniform(0.01, 0.05)
                d.line((xx - l, yy, xx + l, yy), fill=mix(sky[1], (255, 244, 224), rnd.uniform(0.1, 0.7)), width=max(1, h // 500))
            break
    return im


LOOKS = [dict(), dict(sky=((88, 150, 206), (226, 238, 244)), land=((150, 178, 190), (34, 70, 52)), sun=None), dict(sky=((16, 20, 52), (190, 84, 98)), land=((86, 52, 92), (12, 12, 28)), sun=(0.3, 0.46)),
         dict(sky=((52, 110, 160), (250, 214, 160)), land=((120, 130, 140), (30, 44, 50)), sun=(0.5, 0.5), water=True), dict(sky=((120, 176, 214), (246, 246, 236)), land=((168, 186, 170), (58, 84, 44)), sun=(0.2, 0.2)),
         dict(sky=((30, 44, 84), (232, 142, 96)), land=((96, 74, 96), (20, 20, 34)), sun=(0.42, 0.56), water=True), dict(sky=((74, 88, 104), (206, 210, 206)), land=((138, 148, 150), (40, 54, 56)), sun=None),
         dict(sky=((10, 14, 34), (46, 74, 110)), land=((30, 46, 74), (6, 10, 20)), sun=(0.76, 0.18))]


def jpeg(im, q=88):
    import io
    b = io.BytesIO(); im.save(b, "JPEG", quality=q); return b.getvalue()


def showcase(m):
    """fills the made-up server: nothing in it is anybody's"""
    import mock_nextcloud as mn
    import pdfs
    day = lambda d: time.time() - d * 86400 - 60
    pic = lambda i, w=1440, h=1080: jpeg(paint(w, h, i, **LOOKS[i % len(LOOKS)]))
    old = {k: v.data for k, v in m.files.items()}
    cover = jpeg(paint(700, 700, 40, sky=((40, 26, 84), (244, 120, 120)), land=((120, 60, 120), (24, 14, 44)), sun=(0.5, 0.45)))
    still = jpeg(paint(736, 416, 77, sky=((40, 84, 140), (250, 196, 138)), sun=(0.62, 0.52), water=True))
    music = old["/Music/Zoë & the Bees/100% Honey/02 Uphill.mp3"]
    film = old["/Films/Moov first.mp4"]
    f = {"/": (None, 0, 0), "/Documents": (None, 2, 1), "/Photos": (None, 1, 0), "/Music": (None, 6, 0), "/Videos": (None, 9, 0), "/Travel": (None, 3, 0), "/Recipes": (None, 12, 0),
         "/Welcome.md": (b"# Welcome\n\nNotes for the road.\n\n## Before you leave\n\n- Check the tyres\n- Fill up the washer fluid\n- Download the playlist\n\n## On the way\n\nThe ferry leaves at **14:30**. Be there half an hour early, and have the booking at hand.\n\n1. Coffee in the harbour\n2. Lunch at the lighthouse\n\nDrive safely!\n", 4, 1),
         "/Packing list.txt": (b"Tent\nStove\nLantern\nBlankets\nCoffee\n", 2, 0), "/Insurance.pdf": (pdfs.insurance(), 30, 0), "/Budget.xlsx": (bytes(48000), 16, 0), "/Harbour at dusk.jpg": (pic(5), 1, 1), "/Ferry crossing.mp4": (film, 5, 0),
         "/Documents/Service book.pdf": (pdfs.book(24, (1200, 800, pic(5, 1200, 800))), 40, 0), "/Documents/Checklist.txt": (b"Oil\nTyres\nWipers\n", 3, 0), "/Travel/Route.md": (b"# Route\n\n- Day 1: the coast\n- Day 2: over the pass\n", 3, 0), "/Travel/Tickets.pdf": (pdfs.insurance(), 3, 0)}
    for i in range(14): f["/Photos/IMG_%04d.jpg" % (2041 + i)] = (pic(i + 8, *((1440, 1080) if i % 3 != 1 else (1080, 1440))), 1 + i * 2, i == 2)
    f["/Photos/Morning drive.mp4"] = (film, 4, 0)
    for n, (title, folder) in enumerate((("Northern Lights", "Paper Boats"), ("Slow Tide", "Paper Boats"), ("Harbour Road", "Paper Boats"), ("Lanterns", "Paper Boats"), ("Night Ferry", "Paper Boats"), ("First Snow", "Winter Tapes"), ("Long Way Home", "Winter Tapes"))):
        f.setdefault("/Music/" + folder, (None, 6, 0)); f["/Music/%s/%02d %s.mp3" % (folder, n + 1, title)] = (music + bytes(3000000 + n * 400000), 20 + n, n == 1)
    f["/Music/Voice memo.ogg"] = (b"OggS" + bytes(90000), 50, 0)
    m.files = {k: mn.Node(d, day(a), fav) for k, (d, a, fav) in f.items()}
    ask, show = mn.One.prop, mn.One.preview             # a server that makes pictures of songs and films, too

    def prop(self, path, q): return "true" if q.endswith("has-preview") and path.endswith((".mp3", ".mp4")) else ask(self, path, q)

    def preview(self):
        path = next((p for p, n in list(m.files.items()) if str(n.id) == self.q.get("fileId")), "")
        if path.endswith(".mp3"): return self.say(200, cover, "image/jpeg")
        if path.endswith(".mp4"): return self.say(200, still, "image/jpeg")
        return show(self)
    mn.One.prop, mn.One.preview = prop, preview
    now = datetime.datetime.now()
    d = lambda n: (now + datetime.timedelta(n)).strftime("%Y%m%d")
    ev = lambda i, n, a, b, *more: ("personal", "e%d" % i, mn.ics("e%d" % i, ["DTSTART:%sT%s00" % (d(n), a), "DTEND:%sT%s00" % (d(n), b)] + list(more)))
    m.events = [ev(1, 0, "2345", "2359", "SUMMARY:Call home"), ev(2, 1, "0830", "0915", "SUMMARY:Car service", "LOCATION:Workshop\\, Harbour Street 4"), ev(3, 1, "1230", "1330", "SUMMARY:Lunch with Maja", "LOCATION:The Lighthouse"),
                ("personal", "e4", mn.ics("e4", ["DTSTART;VALUE=DATE:" + d(2), "DTEND;VALUE=DATE:" + d(3), "SUMMARY:Family weekend"])), ev(5, 2, "1430", "1600", "SUMMARY:Ferry to the island", "LOCATION:Pier 3"),
                ev(6, 4, "0900", "1030", "SUMMARY:Project review", "LOCATION:Room 4"), ev(7, 4, "1800", "1930", "SUMMARY:Choir practice", "LOCATION:Old school"), ev(8, 6, "1000", "1100", "SUMMARY:Dentist", "LOCATION:Mill Lane 12")]
    for n, (app, s, t) in zip(m.notices, (("files_sharing", "Maja shared “Island trip” with you", ""), ("calendar", "Car service", "Starts tomorrow at 08:30"), ("comments", "New comment on “Route.md”", "Shall we take the coast road?"))): n.update(app=app, subject=s, message=t)
    return m


# ---- running it ----
class App:
    def __init__(self, lib, data, stick=None, token=None):
        self.lib, self.data = lib, data
        os.makedirs(data, exist_ok=True)
        if token:                                        # signed in already
            import mock_nextcloud as mn
            open(data + "/settings.txt", "w", newline="").write("address=http://cloud.example.com\r\ntoken=%s\r\nuser=%s\r\nlogin=%s\r\nname=%s\r\nend=1\r\n" % (token, mn.USER, mn.USER, mn.NAME))
        if stick: os.environ["STICK"] = stick
        self.film_ready = None
        lib.host_folders(HERE.encode(), data.encode())

    def film(self):
        if not self.film_ready:
            rgb = paint(W * 2, H * 2, 77, sky=((40, 84, 140), (250, 196, 138)), sun=(0.62, 0.52), water=True).resize((W, H)).tobytes()
            nv = subprocess.run(["ffmpeg", "-v", "error", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", "%dx%d" % (W, H), "-i", "-", "-vf", "scale=out_color_matrix=bt709:out_range=tv", "-pix_fmt", "nv12", "-f", "rawvideo", "-"], input=rgb, capture_output=True, check=True).stdout
            self.film_ready = C.create_string_buffer(nv[:W * H]), C.create_string_buffer(nv[W * H:])
        return self.film_ready

    def load(self):
        gl = C.CDLL("/System/Library/Frameworks/OpenGL.framework/OpenGL")
        self.find = C.CFUNCTYPE(C.c_void_p, C.c_char_p)(lambda n: C.cast(getattr(gl, n.decode()), C.c_void_p).value if hasattr(gl, n.decode()) else None)
        self.font = font = open(HERE + "/content/font.bin", "rb").read()
        if not self.lib.draw_load(self.find) or not self.lib.draw_font(font, len(font)): sys.exit("an OpenGL function or the font is missing")
        C.c_int.in_dll(self.lib, "ui_video").value = 1
        self.lib.settings_load()
        self.lib.cloud_start(); self.lib.art_start(); self.lib.ui_start()

    def draw(self):
        y, uv = self.film() if self.lib.pv_film() else (None, None)
        self.lib.draw_all(y, uv, W, H, 1, C.c_uint(self.lib.os_ticks()), 0)
        if C.c_int.in_dll(self.lib, "draw_broken").value: print("OpenGL refuses something"); os._exit(1)


class Hidden(App):
    """without a window: into a picture in memory"""
    def __init__(self, *a):
        super().__init__(*a)
        os.environ["QT_MAC_DISABLE_FOREGROUND_APPLICATION_TRANSFORM"] = "1"      # nothing in the Dock, and nobody's window loses the keyboard
        from PySide6.QtGui import QGuiApplication, QOffscreenSurface, QOpenGLContext
        from PySide6.QtOpenGL import QOpenGLFramebufferObject
        self.app = QGuiApplication(sys.argv[:1])
        self.surface = QOffscreenSurface(); self.surface.create()
        self.context = QOpenGLContext(); self.context.create()
        if not self.context.makeCurrent(self.surface): sys.exit("no OpenGL")
        self.fbo = QOpenGLFramebufferObject(768, 1024); self.fbo.bind()
        self.load(); self.rect = FULL; self.place(FULL)

    def place(self, rect):
        self.rect = rect; x, y, w, h, top = rect
        self.lib.ui_banner(top - y); self.lib.ui_place(x, top, w, y + h - top, int(rect is TILE)); self.wait(.05)

    def render(self):
        g = self.context.functions(); x, y, w, h, _ = self.rect
        g.glViewport(0, 0, 768, 1024); g.glDisable(0x0C11); g.glClearColor(0, 0, 0, 1); g.glClear(0x4000)
        g.glEnable(0x0C11); g.glScissor(x, 1024 - y - h, w, h); g.glClearColor(11 / 255, 13 / 255, 18 / 255, 1); g.glClear(0x4000); g.glDisable(0x0C11)
        self.draw()

    def wait(self, secs):
        end = time.time() + secs
        while True:
            if self.lib.pv_beat(): self.render()
            if time.time() >= end: return
            time.sleep(.012)

    def settle(self, most=15):                           # until everything has come and stands still
        end = time.time() + most
        self.wait(.25)
        while self.lib.pv_busy():
            if time.time() > end: print("  still busy"); break
            self.wait(.05)
        self.wait(.45)

    def spot(self, id_, a=-99, b=-99):
        at = (C.c_float * 2)(); n = self.lib.pv_id(id_.encode())
        if n < 0: sys.exit("there is no " + id_)
        return tuple(at) if self.lib.pv_spot(n, a, b, at) else None

    def tap_at(self, x, y, hold=.05):
        self.lib.pv_touch(0, int(x), int(y)); self.wait(hold); self.lib.pv_touch(1, int(x), int(y)); self.wait(.02)

    def tap(self, id_, a=-99, b=-99, hold=.05):
        self.wait(.03); p = self.spot(id_, a, b)
        if not p: self.shot("missing-" + id_); sys.exit("%s %d %d cannot be pressed" % (id_, a, b))
        self.tap_at(*p, hold)

    def card(self, name, hold=.05):
        for _ in range(14):
            at = (C.c_float * 2)()
            if self.lib.pv_card(name.encode(), at) and at[1] < self.rect[1] + self.rect[3] - 45: self.tap_at(at[0], at[1], hold); return
            self.swipe(400, 700, 400, 440); self.wait(.5)
        self.shot("missing-card"); sys.exit(name + " is not on the page")

    def swipe(self, x0, y0, x1, y1):
        self.lib.pv_touch(0, int(x0), int(y0))
        for i in range(1, 11): self.wait(.012); self.lib.pv_touch(2, int(x0 + (x1 - x0) * i / 10), int(y0 + (y1 - y0) * i / 10))
        self.wait(.12); self.lib.pv_touch(1, int(x1), int(y1)); self.wait(.1)

    def type(self, s):
        signs = 0
        for ch in s:
            want = int(not (ch.isalnum() or ch in "-._/ "))
            if want != signs: self.tap("H_KEY", 1001); signs = want
            if ch.isupper(): self.tap("H_KEY", 1000)
            self.tap("H_KEY", 1003 if ch == " " else ord(ch))
        if signs: self.tap("H_KEY", 1001)

    def digits(self, s):
        for ch in s: self.tap("H_PIN", int(ch))
        self.settle()

    def shot(self, name, https=1):                       # https 0: the address stays as it is. With the other one it is another login, which has nothing to continue
        self.lib.pv_https(https) if https else None; self.lib.pv_beat(); self.render(); self.lib.pv_https(0) if https else None; im = self.fbo.toImage()
        path = os.path.join(self.folder, name + ".png"); os.makedirs(self.folder, exist_ok=True)
        im = im.convertToFormat(im.Format.Format_RGB888)
        im.save(path); return path


def fresh(name):
    d = os.path.join(OUT, name); shutil.rmtree(d, ignore_errors=True); os.makedirs(d); return d


def sign_in(a, m, first=True):
    """the way of a user, up to the home page. The address on the screen is nobody's: every name leads to the made-up server"""
    a.type("cloud.example.com"); a.wait(.3)
    if first: a.shot("login")
    a.lib.pv_type_address(b"http://cloud.example.com")
    a.tap("H_CONNECT")
    for _ in range(200):
        a.wait(.05)
        if a.lib.pv_state() == 2: break
    else: a.shot("missing-link"); sys.exit("no link came")
    a.lib.pv_set_url(b"https://cloud.example.com/login/v2/flow/kP3vXr8mQz5tWb2nYc7dLf9sHj4gRe6uTa1oKi0pEwBxMvNqZyGhUcJrSdVfLtAb"); a.wait(.4)
    if first: a.shot("qr")


def approve(a, m):
    urllib.request.urlopen(m.approve, timeout=10).read()
    for _ in range(200):
        a.wait(.05)
        if a.lib.pv_state() == 3: break
    else: a.shot("missing-login"); sys.exit("the login did not come")
    a.settle()


def home(a):
    for _ in range(8):
        a.wait(.05)
        if not a.spot("H_BACK") and not a.spot("H_TILE"): a.tap_at(384, 420); a.wait(.5)      # a picture or a film without its controls: a touch brings them
        if not a.spot("H_BACK"): break
        a.tap("H_BACK"); a.wait(.25)
    a.settle()


def readme(a, m, stick):
    """the 20 pictures of README.md; docs/homebrew.md shows some of them"""
    sign_in(a, m); approve(a, m)
    a.shot("home")
    a.place(TILE); a.settle(); a.shot("tile"); a.place(FULL)
    a.tap("H_TILE", 0); a.settle(); a.shot("files")
    a.card("Insurance.pdf", .8); a.settle(); a.shot("details"); home(a)
    a.tap("H_TILE", 1); a.settle(); a.wait(.6); a.shot("photos"); a.tap("H_PHOTO_DATE"); a.wait(.4); a.shot("dates"); a.tap_at(384, 890); a.wait(.3); a.card("IMG_2044.jpg"); a.settle(); a.wait(.4); a.tap_at(384, 420); a.wait(.5); a.shot("photo"); home(a)
    a.tap("H_TILE", 0); a.settle(); a.card("Documents"); a.settle(); a.card("Service book.pdf"); a.settle(); a.wait(.4); a.tap_at(384, 420); a.wait(.5); a.swipe(600, 500, 150, 500); a.wait(.6); a.settle(); a.tap_at(384, 420); a.wait(.5); a.shot("pdf"); home(a)
    a.tap("H_TILE", 0); a.settle(); a.card("Ferry crossing.mp4"); a.wait(.8); a.lib.pv_at(47000); a.wait(.3); a.shot("video"); a.lib.ui_moving_car(1); a.wait(.6); a.shot("passenger"); a.tap_at(384, 890); a.lib.ui_moving_car(0); a.wait(.3); home(a)
    a.lib.pv_tags(b"Slow Tide", b"Paper Boats", b"Harbour Lights", 247000)
    a.tap("H_TILE", 2); a.settle(); a.card("02 Slow Tide.mp3"); a.wait(.6); a.lib.pv_at(83000); a.settle(); a.shot("player"); a.tap("H_BACK"); a.settle(); a.shot("music"); home(a)
    a.tap("H_TILE", 3); a.settle(); a.shot("calendar"); home(a)
    a.tap("H_OPEN_PLAYER"); a.wait(.3); a.tap("H_STOP"); a.wait(.4); home(a); a.settle(); a.wait(.4); a.shot("continue", 0)
    a.tap("H_SETTINGS"); a.settle(); a.shot("settings"); a.swipe(400, 800, 400, 420); a.wait(1.5)
    a.tap("H_PIN_SET"); a.digits("482915"); a.digits("482915"); home(a)
    a.tap("H_STICK"); a.settle(); a.shot("usb"); home(a)
    a.tap("H_TILE", 0); a.settle(); a.card("Photos", .8); a.settle(); m.faults["delay"] = 250; a.tap("H_SAVE"); a.wait(1.8); a.shot("saving"); m.faults.clear(); a.tap("H_SAVE_STOP"); a.wait(1); home(a)
    a.tap("H_LOCK"); a.wait(.3)
    for ch in "482": a.tap("H_PIN", int(ch))
    a.wait(.3); a.shot("lock")


def numbered(a, first):
    n = [first - 1]
    def shot(name): n[0] += 1; a.settle(6); a.shot("%02d-%s" % (n[0], name))
    return shot


def tour_files(a, m, stick):                             # from the setup on
    shot = numbered(a, 1)
    a.place(TILE); shot("tile-setup"); a.place(FULL); a.tap("H_PICK", 0); shot("languages"); a.tap("H_CLOSE")
    sign_in(a, m, False); shot("qr"); a.tap("H_USE_PASSWORD"); shot("password"); a.tap("H_USE_LINK"); a.wait(1.5); approve(a, m); shot("home")
    a.swipe(400, 800, 400, 300); shot("home-down"); a.place(TILE); shot("tile-home"); a.place(FULL); a.swipe(400, 300, 400, 900); a.settle()
    a.tap("H_TILE", 0); shot("files"); a.tap("H_GRID"); shot("files-grid"); a.tap("H_GRID"); a.tap("H_SORT"); shot("sort"); a.tap("H_CLOSE")
    a.card("Welcome.md"); shot("text"); a.tap("H_BACK"); a.settle(); a.card("Budget.xlsx", .8); shot("details-file"); a.tap("H_SHARE"); shot("share"); a.tap("H_CLOSE"); a.settle()
    a.tap("H_RENAME"); shot("rename"); a.tap("H_BACK"); a.wait(.3); a.tap("H_DELETE"); shot("delete"); a.tap("H_CLOSE"); a.settle(); home(a)
    a.tap("H_TILE", 0); a.settle(); a.card("Music"); a.settle(); a.card("Paper Boats"); shot("folder")


def tour_pictures(a, m, stick):
    shot = numbered(a, 20); a.settle()
    a.tap("H_TILE", 0); a.settle(); a.card("Ferry crossing.mp4", .8); shot("details-video"); home(a)
    a.tap("H_TILE", 1); shot("photos"); a.card("IMG_2042.jpg"); a.settle(); shot("viewer"); home(a)
    a.tap("H_TILE", 0); a.settle(); a.card("Ferry crossing.mp4"); a.wait(.8); a.lib.pv_at(47000); shot("video"); a.tap_at(384, 300); a.tap("H_DELAY_OPEN"); a.wait(.3); a.tap("H_DELAY", 1); a.tap("H_DELAY", 1); shot("video-delay"); a.tap("H_CLOSE")
    a.place(TILE); shot("tile-video"); a.lib.ui_moving_car(1); shot("tile-video-moving"); a.place(FULL); shot("video-moving"); a.tap("H_CLOSE"); a.wait(.3); shot("moving-files"); a.lib.ui_moving_car(0); home(a)
    a.tap("H_STICK"); shot("stick"); a.card("Harbour at dusk.jpg"); shot("stick-photo")


def tour_music(a, m, stick):
    shot = numbered(a, 40); a.settle()
    a.lib.pv_tags(b"Slow Tide", b"Paper Boats", b"Harbour Lights", 247000)
    a.tap("H_TILE", 2); shot("music"); a.card("02 Slow Tide.mp3"); a.wait(.6); a.lib.pv_at(83000); shot("player"); a.place(TILE); shot("tile-player"); a.place(FULL); a.tap("H_BACK"); shot("music-playing"); a.place(TILE); shot("tile-music"); a.place(FULL); home(a)
    a.tap("H_TILE", 3); shot("calendar"); a.place(TILE); shot("tile-calendar"); a.place(FULL); home(a)
    a.tap("H_TILE", 4); shot("favourites"); home(a); a.tap("H_TILE", 5); shot("notifications"); home(a)
    a.tap("H_SEARCH"); shot("search"); a.type("har"); a.tap("H_FIND"); shot("search-found"); home(a); a.tap("H_USERS", 1); shot("users")


def tour_settings(a, m, stick):
    shot = numbered(a, 60); a.settle()
    a.tap("H_SETTINGS"); shot("settings-1")
    for k in range(2, 9):
        was = a.lib.pv_scrolled(); a.swipe(400, 740, 400, 260); a.wait(1.2)
        if a.lib.pv_scrolled() < was + 60: break
        shot("settings-%d" % k)
    a.tap("H_BACK"); a.settle(); a.tap("H_SETTINGS"); a.settle(); a.swipe(400, 700, 400, 400); a.wait(1.5)
    a.tap("H_PIN_SET"); shot("pin-new"); a.digits("482915"); a.digits("482916"); shot("pin-different"); a.digits("482915"); a.digits("482915"); shot("pin-set"); home(a)
    a.tap("H_LOCK"); a.wait(.3)
    for _ in range(5): a.digits("111111")
    shot("locked-wait"); a.tap("H_FORGOT"); shot("forgot"); a.tap("H_CLOSE"); a.place(TILE); shot("tile-locked"); a.lib.ui_moving_car(1); shot("tile-locked-moving"); a.place(FULL); shot("locked-moving"); a.lib.ui_moving_car(0)


PARTS = [tour_files, tour_pictures, tour_music, tour_settings]


def tour(folder, lang):
    """every page, to look at: the parts at the same time, as most of it is waiting"""
    lib = build(); os.makedirs(folder, exist_ok=True); jobs = []
    for f in os.listdir(folder):
        if re.fullmatch(r"\d\d-[\w-]+\.png|missing-.*\.png", f): os.remove(os.path.join(folder, f))
    for k in range(len(PARTS)):
        mine = "%s.%d.dylib" % (lib, k); shutil.copy(lib, mine)
        jobs.append(subprocess.Popen([sys.executable, os.path.abspath(__file__), "--part", str(k), folder, mine], env=dict(os.environ, LANG_NUMBER=str(lang))))
    os.remove(lib)
    if any([j.wait() for j in jobs]): sys.exit("a part of the tour ended early")


def stick_folder(m):
    top = tempfile.mkdtemp(prefix="stick"); d = os.path.join(top, "Senscloud"); os.mkdir(d)
    for name in ("Harbour at dusk.jpg", "Welcome.md", "Insurance.pdf", "Ferry crossing.mp4"): open(os.path.join(d, name), "wb").write(m.files["/" + name].data)
    for name in ("03 Harbour Road.mp3", "05 Night Ferry.mp3"): open(os.path.join(d, name), "wb").write(m.files["/Music/Paper Boats/" + name].data)
    for i, f in enumerate(sorted(os.listdir(d))): t = time.time() - 86400 * (i * 2 + 1); os.utime(os.path.join(d, f), (t, t))
    return top


def hidden(folder, what, lang=0, lib=None):
    import mock_nextcloud
    m = showcase(mock_nextcloud.start()); stick = stick_folder(m)
    os.environ["PREVIEW_PORT"] = str(m.port)
    token = None
    if what in PARTS[1:]: token = "made-up-token"; m.tokens.add(token)
    try:
        a = Hidden(loaded(lib or build()), fresh("shots-data%d" % os.getpid()), stick, token); a.folder = folder
        a.lib.pv_lang(lang); a.wait(.1)
        what(a, m, stick)
    finally: shutil.rmtree(stick, ignore_errors=True); shutil.rmtree(os.path.join(OUT, "shots-data%d" % os.getpid()), ignore_errors=True); m.stop()


def small(path):                                         # fewer colours where the file would be large
    from PIL import Image
    im = Image.open(path).convert("RGB"); im.save(path, optimize=True)
    if os.path.getsize(path) > 290000: im.quantize(256, dither=Image.Dither.FLOYDSTEINBERG).save(path, optimize=True)


def window():
    os.environ["QSG_RENDER_LOOP"] = "basic"              # Python may only be called on the main thread
    from PySide6.QtCore import Qt, QTimer, QUrl
    from PySide6.QtGui import QGuiApplication
    from PySide6.QtQuick import QQuickView, QQuickWindow, QSGRendererInterface
    m = None
    if "CLOUD" not in os.environ:
        import mock_nextcloud
        m = showcase(mock_nextcloud.start()); print("made-up server: %s  sign in as %s, %s" % (m.url, mock_nextcloud.USER, mock_nextcloud.PASSWORD))
    a = App(loaded(build()), fresh("preview-mock") if m else os.path.join(HERE, "build", "preview-data"), stick_folder(m) if m and "STICK" not in os.environ else None)
    QQuickWindow.setGraphicsApi(QSGRendererInterface.GraphicsApi.OpenGL)
    app = QGuiApplication(sys.argv[:1])
    view = QQuickView(); view.setTitle("Senscloud - preview"); view.setResizeMode(QQuickView.ResizeMode.SizeRootObjectToView)
    view.setSource(QUrl.fromLocalFile(os.path.join(HERE, "qml", "main.qml")))
    if view.errors(): sys.exit("\n".join(e.toString() for e in view.errors()))
    root = view.rootObject(); view.resize(768, 1024); a.load()
    if not a.lib.pv_address_set(): a.lib.pv_type_address((os.environ.get("CLOUD") or m.url).encode())

    def place(rect):
        for k, v in zip(("safeX", "safeY", "safeWidth", "safeHeight", "freeY"), rect): root.setProperty(k, v)
        a.lib.ui_banner(rect[4] - rect[1]); a.lib.ui_place(rect[0], rect[4], rect[2], rect[1] + rect[3] - rect[4], int(rect is TILE)); view.update()

    def finger(kind, x, y):
        if a.lib.pv_touch(kind, int(x), int(y)) == 2: place(FULL)
        view.update()

    def draw(): view.beginExternalCommands(); a.draw(); view.endExternalCommands()
    def beat():
        if a.lib.pv_beat(): view.update()

    def key(e):                                          # t: the small place, d: the car moves, h: the app is hidden for a moment
        k = e.text()
        if k == "t": key.tile = not getattr(key, "tile", 0); place(TILE if key.tile else FULL)
        if k == "d": key.moving = not getattr(key, "moving", 0); a.lib.ui_moving_car(int(key.moving))
        if k == "h": a.lib.ui_shown(0); QTimer.singleShot(1500, lambda: a.lib.ui_shown(1))
    view.keyPressEvent = key
    view.afterRendering.connect(draw, Qt.ConnectionType.DirectConnection); root.finger.connect(finger)
    timer = QTimer(); timer.timeout.connect(beat); timer.start(16)
    place(FULL); view.show(); r = app.exec(); sys.stdout.flush(); os._exit(r)


if __name__ == "__main__":
    lang = int(os.environ.get("LANG_NUMBER", "0"))
    if "--shots" in sys.argv: tour(os.path.abspath(sys.argv[sys.argv.index("--shots") + 1]), lang)
    elif "--part" in sys.argv: k, to, lib = sys.argv[sys.argv.index("--part") + 1:][:3]; hidden(to, PARTS[int(k)], lang, lib)
    elif "--readme" in sys.argv:
        to = os.path.join(HERE, "docs", "screenshots"); hidden(to, readme)
        for f in os.listdir(to): small(os.path.join(to, f)) if f.endswith(".png") else None
    else: window()
    sys.stdout.flush(); os._exit(0)                      # its threads never end
