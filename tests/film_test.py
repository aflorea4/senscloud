#!/usr/bin/env python3
"""core/mp4.c, aac.c, ts.c and hls.c on this computer: every sample's place and time, the pictures and the sound against ffmpeg, then damaged
files under AddressSanitizer.

    .venv/bin/python tests/film_test.py"""
import array
import glob
import json
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(HERE, "build", "host-unit", "film")
os.makedirs(OUT, exist_ok=True)
EXE = os.path.join(OUT, "film_test")
p = lambda n: os.path.join(OUT, n)
SAN = ["-g", "-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
FAAD = ["-w", "-DFIXED_POINT", '-DPACKAGE_VERSION="2.11.4"', "-DHAVE_STDINT_H=1", "-DHAVE_STRING_H=1", "-I", os.path.join(HERE, "third_party", "faad2", "include"), "-I", os.path.join(HERE, "third_party", "faad2")]
fails = 0


def check(what, ok, detail=""):
    global fails
    print(("ok    " if ok else "FAIL  ") + what + ("" if ok else "  -> %s" % (str(detail)[:900],)))
    fails += not ok


def compile_one(f):
    o = p(os.path.basename(f)[:-2] + (".faad.o" if "faad2" in f else ".o"))
    # shifts of negative numbers are everywhere in FAAD2, and every compiler used here does what it expects
    # and it gives its errors as a char: that has a sign in the build for the car and on a Mac, but not on Linux for ARM
    own = FAAD + ["-fsigned-char", "-fno-sanitize=shift,signed-integer-overflow"] if "faad2" in f else ["-Wall", "-Wextra", "-fsigned-char"] if f.endswith("aac.c") else ["-w"] if f.endswith(("mp3.c", "flac.c")) else ["-Wall", "-Wextra"]
    if not os.path.exists(o) or "faad2" not in f or os.path.getmtime(o) < os.path.getmtime(f): subprocess.check_call(["cc", *SAN, *own, "-c", "-o", o, f])
    return o


with ThreadPoolExecutor(8) as pool:
    objs = list(pool.map(compile_one, sorted(glob.glob(os.path.join(HERE, "third_party", "faad2", "*.c"))) + [os.path.join(HERE, "core", f) for f in ("mp4.c", "aac.c", "ts.c", "hls.c", "audio.c", "mp3.c", "flac.c", "util.c")] + [os.path.join(HERE, "tests", "film_test.c")]))
subprocess.check_call(["cc", *SAN, "-o", EXE, *objs])
run = lambda *a: subprocess.run([EXE, *map(str, a)], capture_output=True, text=True, errors="replace", timeout=100)
def ff(*a): subprocess.check_call(["ffmpeg", "-v", "error", "-y", *a])


PIC, SND = ["-f", "lavfi", "-i", "testsrc2=s=640x360:r=25:d=8"], ["-f", "lavfi", "-i", "anoisesrc=r=48000:a=0.2:seed=3:d=8,aformat=channel_layouts=stereo,lowpass=f=9000"]
X = ["-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "veryfast", "-g", "50"]
A = ["-c:a", "aac", "-b:a", "128k", "-aac_pns", "0"]      # without noise that each decoder makes for itself
MADE = {
    "plain.mp4": PIC + SND + X + A,
    "last.mov": PIC + SND + X + ["-bf", "3"] + A,
    "first.mp4": PIC + SND + X + A + ["-movflags", "+faststart"],
    "wide.mp4": ["-f", "lavfi", "-i", "testsrc2=s=1920x1080:r=30:d=4"] + X + ["-profile:v", "high"],
    "mono.mp4": PIC + SND + X + A + ["-ac", "1", "-ar", "44100"],
    "mp3.mp4": PIC + SND + X + ["-c:a", "libmp3lame"],
    "six.mp4": PIC + SND + X + A + ["-ac", "6"],
    "deep.mp4": PIC + X[:2] + ["-pix_fmt", "yuv420p10le", "-preset", "veryfast"],
    "hevc.mp4": PIC + SND + ["-c:v", "libx265", "-x265-params", "log-level=none", "-preset", "ultrafast", "-tag:v", "hvc1"] + A,
    "frag.mp4": PIC + SND + X + ["-bf", "0"] + A + ["-movflags", "+frag_keyframe+empty_moov+default_base_moof"],
    "fragold.mp4": PIC + SND + X + A + ["-movflags", "+frag_keyframe+empty_moov"],
    "song.m4a": SND + A + ["-metadata", "title=Câmpul – 麦畑", "-metadata", "artist=Ștefan", "-metadata", "album=Åäö"],
    "alac.m4a": SND + ["-c:a", "alac"],
    "a.ts": PIC + SND + X + A,
}
if not all(os.path.exists(p(n)) for n in MADE):
    with ThreadPoolExecutor(4) as pool: list(pool.map(lambda n: ff(*MADE[n], p(n)), MADE))
ff("-display_rotation", "270", "-i", p("plain.mp4"), "-c", "copy", p("turned.mov"))
he = subprocess.run(["ffmpeg", "-v", "error", "-y", *SND, "-c:a", "aac_at", "-profile:a", "4", "-b:a", "48k", p("he.m4a")]).returncode == 0      # Apple's encoder makes HE-AAC, ffmpeg's own does not
he2 = subprocess.run(["ffmpeg", "-v", "error", "-y", *SND, "-c:a", "aac_at", "-profile:a", "28", "-b:a", "32k", p("he2.m4a")]).returncode == 0

CODEC = {"h264": 1, "aac": 2, "mp3": 3}
for name in [n for n in MADE if n != "a.ts"] + ["turned.mov"] + ["he.m4a"] * he + ["he2.m4a"] * he2:
    r = run("show", p(name)); lines = r.stdout.splitlines()
    if r.returncode or not lines or lines[0] == "none": check(name, False, (r.stdout[:200], r.stderr[-1500:])); continue
    video, audio, size, h264, *words = lines[0].split("|")
    w, h, turn, length, frag = map(int, size.split())
    info = json.loads(subprocess.check_output(["ffprobe", "-v", "error", "-show_streams", "-show_packets", "-show_format", "-of", "json", p(name)]))
    ok, said = True, []
    for letter, kind, told in (("v", "video", video), ("a", "audio", audio)):
        s = next((s for s in info["streams"] if s["codec_type"] == kind), None)
        mine = [tuple(map(int, l.split()[1:])) for l in lines[1:] if l[0] == letter]
        if not s: ok = ok and told.startswith("0") and not mine; continue
        known = CODEC.get(s["codec_name"], 4)
        q = [k for k in info["packets"] if k["stream_index"] == s["index"]]
        theirs = [(int(k["pos"]), int(k["size"]), round(float(k["pts_time"]) * 1000), k["flags"][0] == "K") for k in q]
        off = max((abs(a[2] - b[2]) for a, b in zip(mine, theirs)), default=99)
        same = len(mine) == len(theirs) and all(a[0] == b[0] and a[1] == b[1] and (letter == "a" or bool(a[4]) == b[3]) for a, b in zip(mine, theirs))
        ok = ok and int(told[0]) == known and same and off <= 1
        said.append("%s %s: %d samples, times off by %d ms at most%s" % (kind, told[2:], len(mine), off, "" if same and int(told[0]) == known else " NOT THE SAME %s %s" % (mine[:3], theirs[:3])))
    check("%-11s %s" % (name, "; ".join(said)), ok, lines[0])
    if name == "turned.mov": check("            turned by %d" % turn, turn == 90)
    if name == "deep.mp4": check("            10 bits are not for the decoder", h264.split()[0] == "-1", h264)
    if name == "wide.mp4": check("            its size is %s" % h264, h264 == "1 1920 1080")
    if name == "song.m4a": check("            its words", words == ["Câmpul – 麦畑", "Ștefan", "Åäö"], words)
    if not frag: check("            its length %d ms" % length, abs(length - float(info["format"]["duration"]) * 1000) <= 1)
    if video.startswith("1"):
        r = run("pictures", p(name), p("x.h264")); md5 = lambda *a: subprocess.run(["ffmpeg", "-v", "error", *a, "-map", "0:v", "-fps_mode", "passthrough", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-", ], capture_output=True)
        a, b = md5("-f", "h264", "-i", p("x.h264")), md5("-noautorotate", "-i", p(name))
        check("            the pictures decode to the same, %d" % int(r.stdout or 0), a.stdout == b.stdout and not a.stderr and len(a.stdout) > 1000, (r.stderr[-300:], a.stderr[-300:], len(a.stdout), len(b.stdout)))
    if audio.startswith("2"):
        r = run("sound", p(name), p("x.raw")); got = r.stdout.split()
        if len(got) != 3: check("            sound", False, r.stdout + r.stderr[-1500:]); continue
        mine = array.array("h", open(p("x.raw"), "rb").read()); ch = int(got[2])
        ref = array.array("h", subprocess.check_output(["ffmpeg", "-v", "error", "-flags2", "+skip_manual", "-i", p(name), "-map", "0:a:0", "-f", "s16le", "-ac", str(ch), "-ar", got[1], "-"]))
        n, best = min(len(mine), len(ref)), None
        for shift in (0, 1024, -1024, 2048, -2048, 481, -481, 962, -962):      # frames: what a decoder has in hand when it begins
            a, b = (mine[shift * ch:], ref) if shift >= 0 else (mine, ref[-shift * ch:])
            m = min(len(a), len(b), 600000); step = max(1, m // 60000)
            noise = sum((a[i] - b[i]) ** 2 for i in range(9600, m, step)); power = sum(b[i] ** 2 for i in range(9600, m, step)) or 1
            if best is None or noise / power < best[0]: best = (noise / power, shift)
        # six channels become two in FAAD2's own mixture, and what it leaves out of HE-AAC is another's estimate: only a likeness is asked there
        most = .6 if name == "six.mp4" else .3 if name.endswith(".m4a") and name[:2] == "he" else .0005
        check("            sound at %s Hz, %s channels, %.5f of its power off (shifted by %d)" % (got[1], got[2], best[0], best[1]), best[0] <= most and abs(len(mine) - len(ref)) <= 4096 * ch, (len(mine), len(ref)))

# ---- going to a place
for name in ("last.mov", "plain.mp4"):
    ok, seen = True, []
    packets = json.loads(subprocess.check_output(["ffprobe", "-v", "error", "-select_streams", "v", "-show_packets", "-of", "json", p(name)]))["packets"]
    keys = [round(float(k["pts_time"]) * 1000) for k in packets if k["flags"][0] == "K"]
    for ms in (0, 1999, 2000, 3500, 7900, 99999):
        got = {l[0]: int(l.split()[3]) for l in run("go", p(name), ms).stdout.splitlines()}
        want = max(k for k in keys if k <= ms); seen.append((ms, got))
        ok = ok and got.get("v") == want and (ms > 7990 or -22 <= got["a"] - ms <= 0)
    check("%s: the picture to begin with is the last key before, the sound just there" % name, ok, (seen, keys))

# ---- MPEG-TS
r = run("ts", p("a.ts"), p("t.h264"), p("t.aac"))
sums = lambda *a: subprocess.check_output(["ffmpeg", "-v", "error", *a, "-f", "md5", "-"])
check("MPEG-TS with AAC: pictures and sound are the same", r.returncode == 0 and sums("-f", "h264", "-i", p("t.h264"), "-map", "0:v", "-fps_mode", "passthrough") == sums("-i", p("a.ts"), "-map", "0:v", "-fps_mode", "passthrough") and sums("-i", p("t.aac"), "-map", "0:a") == sums("-i", p("a.ts"), "-map", "0:a"), r.stderr[-800:])

# ---- playlists, as go-vod's code writes them
MASTER = "#EXTM3U\n" + "".join("#EXT-X-STREAM-INF:BANDWIDTH=%d,RESOLUTION=%s,FRAME-RATE=25\n%s.m3u8\n" % x for x in ((900000, "854x480", "480p"), (2000000, "1280x720", "720p"), (4000000, "1920x1080", "1080p"), (9000000, "3840x2160", "max"), (9000000, "3840x2160", "direct")))
LIST = "#EXTM3U\n#EXT-X-VERSION:7\n#EXT-X-PLAYLIST-TYPE:VOD\n#EXT-X-TARGETDURATION:4\n#EXT-X-MAP:URI=\"720p-init.m4s\"\n" + "".join("#EXTINF:%s,\n720p-%06d.m4s\n" % (d, i) for i, d in enumerate(("3.040", "3", "2.5"))) + "#EXT-X-ENDLIST\n"
open(p("m.m3u8"), "w").write(MASTER); open(p("l.m3u8"), "w").write(LIST)
check("the quality: the best up to the one wanted", [run("list", p("m.m3u8"), q).stdout.strip() for q in (480, 720, 1080)] == ["480p.m3u8", "720p.m3u8", "1080p.m3u8"])
open(p("d.m3u8"), "w").write("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=9,RESOLUTION=640x360\ndirect.m3u8\n"); check("the original copied only when there is nothing else", run("list", p("d.m3u8"), 720).stdout.strip() == "direct.m3u8")
open(p("b.m3u8"), "w").write("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=9,RESOLUTION=3840x2160\nmax.m3u8\n")
check("one that is too large for the decoder is none", run("list", p("b.m3u8"), 720).stdout.strip() == "none")
check("the parts and their times", run("list", p("l.m3u8")).stdout.split("\n")[:4] == ["3 parts, 8540 ms, init 720p-init.m4s", "0 720p-000000.m4s", "3040 720p-000001.m4s", "6040 720p-000002.m4s"], run("list", p("l.m3u8")).stdout)
open(p("e.m3u8"), "w").write(LIST.replace("720p-000001.m4s", "https://other.example/x").replace("720p-000002.m4s", "../../../x"))
check("a name that leads elsewhere is not followed", run("list", p("e.m3u8")).stdout.count("?") == 2)

# ---- damaged ones
small = {}
for n, src in (("f1.mp4", ["-i", p("last.mov"), "-t", "1", "-c", "copy"]), ("f2.mp4", ["-i", p("frag.mp4"), "-t", "1", "-c", "copy", "-movflags", "+frag_keyframe+empty_moov+default_base_moof"]), ("f3.ts", ["-i", p("a.ts"), "-t", "0.4", "-c", "copy"]), ("f4.m4a", ["-i", p("he2.m4a" if he2 else "song.m4a"), "-t", "1", "-c", "copy"])): ff(*src, p(n)); small[n] = 120
small["l.m3u8"] = small["m.m3u8"] = 3000
jobs = [(n, s, k) for n, k in small.items() for s in range(3)]
with ThreadPoolExecutor(4) as pool: res = list(pool.map(lambda j: run("fuzz", p(j[0]), j[1], j[2]), jobs))
bad = [(j, (r.stderr or r.stdout)[:1800]) for j, r in zip(jobs, res) if r.returncode]
check("%d damaged files: nothing read or written where it should not be; %s" % (sum(j[2] for j in jobs), ", ".join(r.stdout.strip() for r in res[::3])), not bad, bad[:1])
sys.exit("%d FAILED" % fails if fails else 0)
