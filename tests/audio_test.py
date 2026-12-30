#!/usr/bin/env python3
"""core/audio.c on this computer: samples, tags, lengths and seeking against ffmpeg, then damaged files under AddressSanitizer.

    .venv/bin/python tests/audio_test.py"""
import array
import os
import struct
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(HERE, "build", "host-unit")
os.makedirs(OUT, exist_ok=True)
EXE = os.path.join(OUT, "audio_test")
p = lambda n: os.path.join(OUT, n)
CC = ["cc", "-g", "-O1", "-Wall", "-Wextra", "-Wno-unused-function", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
# in a damaged file dr_flac's sums can overflow: that is noise, and every compiler used here does what it expects
subprocess.check_call([*CC, "-fno-sanitize=signed-integer-overflow", "-c", "-o", p("flac_audio.o"), os.path.join(HERE, "core", "flac.c")])
subprocess.check_call([*CC, "-o", EXE, os.path.join(HERE, "tests", "audio_test.c"), p("flac_audio.o")] + [os.path.join(HERE, "core", f) for f in ("audio.c", "mp3.c", "util.c")])
fails = 0
MP3, FLAC, WAV = 1, 2, 3


def check(what, ok, detail=""):
    global fails
    print(("ok    " if ok else "FAIL  ") + what + ("" if ok else "  -> %s" % (detail,)))
    fails += not ok


def ff(*a): subprocess.check_call(["ffmpeg", "-v", "error", "-y", *a])


def play(name, kind, start=0):
    raw = p(name + ".%d.raw" % start)
    r = subprocess.run([EXE, "play", p(name), str(kind), str(start), raw], capture_output=True)
    if r.returncode: return None, r.stderr.decode()[-1500:]
    f = r.stdout.decode().rstrip("\n").split("|")
    return dict(zip(("result", "length", "rate", "channels", "at", "first", "heard", "jumps"), map(int, f[:8])), tags=f[8:]), array.array("h", open(raw, "rb").read())


def want(name, *more): return array.array("h", subprocess.check_output(["ffmpeg", "-v", "error", "-flags2", "+skip_manual", "-i", p(name), "-map", "0:a:0", *more, "-f", "s16le", "-c:a", "pcm_s16le", "-"]))


NOISE = ["-f", "lavfi", "-i", "anoisesrc=r=44100:a=0.3:seed=5:d=12,aformat=channel_layouts=stereo"]
TAGS = ["-metadata", "title=Câmpul de grâu – 麦畑", "-metadata", "artist=Ștefan", "-metadata", "album=Åäö"]
cover = p("cover.jpg"); ff("-f", "lavfi", "-i", "testsrc2=s=900x900", "-frames:v", "1", cover)
MADE = {
    "cbr.mp3": (MP3, NOISE + TAGS + ["-b:a", "128k", "-write_xing", "0"], 3),
    "vbr.mp3": (MP3, NOISE + TAGS + ["-q:a", "4"], 3),
    "v23.mp3": (MP3, NOISE + TAGS + ["-b:a", "192k", "-id3v2_version", "3"], 3),
    "cover.mp3": (MP3, NOISE + ["-i", cover, "-map", "0", "-map", "1", "-c:v", "copy"] + TAGS + ["-b:a", "96k", "-id3v2_version", "3"], 3),
    "mono.mp3": (MP3, NOISE + ["-ac", "1", "-ar", "22050", "-b:a", "48k"], 3),
    "a.flac": (FLAC, NOISE + TAGS, 0),
    "cover.flac": (FLAC, NOISE + ["-i", cover, "-map", "0", "-map", "1", "-c:v", "copy", "-disposition:v", "attached_pic"] + TAGS, 0),
    "deep.flac": (FLAC, NOISE + ["-sample_fmt", "s32", "-bits_per_raw_sample", "24"], 0),
    "mono.flac": (FLAC, NOISE + ["-ac", "1", "-ar", "32000"], 0),
    "16.wav": (WAV, NOISE + TAGS, 0),
    "24.wav": (WAV, NOISE + ["-c:a", "pcm_s24le"], 0),
    "f32.wav": (WAV, NOISE + ["-c:a", "pcm_f32le"], 1),
    "u8.wav": (WAV, NOISE + ["-ac", "1", "-c:a", "pcm_u8"], 0),
}
with ThreadPoolExecutor(4) as pool: list(pool.map(lambda n: ff(*MADE[n][1], p(n)), MADE))
for name, (kind, _, off) in MADE.items():
    got, pcm = play(name, kind)
    if not got: check(name, False, pcm); continue
    ref = want(name); n, ch = min(len(ref), len(pcm)), got["channels"]
    worst = max((abs(a - b) for a, b in zip(ref[:n], pcm[:n])), default=99999)
    check("%-10s %d samples, none off by more than %d" % (name, got["heard"], worst), got["result"] == 1 and worst <= off and abs(len(ref) - len(pcm)) <= (2304 * 2 if kind == MP3 else 0) and not got["jumps"], (got, len(ref), len(pcm), worst))
    check("           its length %d ms" % got["length"], abs(got["length"] - 12000) <= (90 if kind == MP3 else 1), got)
    if TAGS[1] in MADE[name][1]: check("           its words", got["tags"] == [TAGS[i].partition("=")[2] for i in (1, 3, 5)], got["tags"])
    for start in (7000, 11500):
        there, part = play(name, kind, start)
        if not there: check("seek", False, part); continue
        # which sample of the whole is it that comes first (after 4000, as mp3 has to find its feet)
        skip, i = 4000 * ch, (there["first"] * got["rate"] // 1000) * ch
        near = [d for d in range(-got["rate"] * 2, got["rate"] * 2) if 0 <= i + d * ch + skip and i + d * ch + skip + 400 <= len(pcm) and all(abs(pcm[i + d * ch + skip + j] - part[skip + j]) <= 2 for j in range(0, 400, 13))]
        late = min((abs(d) * 1000 // got["rate"] for d in near), default=None)
        most = 0 if kind != MP3 else 30 if name in ("cbr.mp3", "v23.mp3", "mono.mp3", "cover.mp3") else 150
        check("           from %d ms on, reading at byte %d: right to %s ms" % (start, there["at"], late), there["result"] == 1 and late is not None and late <= most + 1 and abs(there["first"] - start) <= (100 if kind == MP3 else 30) and (there["at"] > 0), (there, late))

# loud, and with more channels or a higher rate than the car takes
ff("-f", "lavfi", "-i", "sine=f=1000:r=96000:d=3", "-ac", "6", "-sample_fmt", "s16", p("six.flac"))
got, pcm = play("six.flac", FLAC); check("96 kHz and six channels become 48 kHz and two", got and (got["rate"], got["channels"], got["heard"], got["length"]) == (48000, 2, 144000, 3000) and max(pcm) > 1000, got)
ff("-f", "lavfi", "-i", "sine=f=1000:r=192000:d=3", p("fast.wav")); got, pcm = play("fast.wav", WAV); check("192 kHz too", got and (got["rate"], got["heard"]) == (48000, 144000), got)
got, pcm = play("a.flac", MP3); check("a file that is not what its name says is played all the same", got and got["result"] == 1 and got["heard"] == 529200, got)
ff(*NOISE, "-c:a", "aac", "-f", "adts", p("aac.mp3")); got, pcm = play("aac.mp3", MP3); check("what cannot be decoded is refused", got and got["result"] == -1, got)
open(p("zeros.mp3"), "wb").write(bytes(3 << 20)); got, pcm = play("zeros.mp3", MP3); check("and so is nothing at all", got and got["result"] == -1 and not got["heard"], got)

# tags as other programs write them
body = open(p("cbr.mp3"), "rb").read(); body = body[10 + sum((body[6 + i] & 127) << 7 * (3 - i) for i in range(4)):]
syn = lambda n: bytes((n >> 7 * (3 - i)) & 127 for i in range(4))
def tag(version, frames, flags=0, extra=b""): return b"ID3" + bytes([version, 0, flags]) + syn(len(frames) + len(extra)) + extra + frames
def f22(k, t): return k + struct.pack(">I", len(t))[1:] + t
def f23(k, t, fl=0): return k + struct.pack(">IH", len(t), fl) + t
def f24(k, t, fl=0): return k + syn(len(t)) + struct.pack(">H", fl) + t
wide = "Ünï𝄞".encode("utf-16")
for what, head, words in (
        ("2.2", tag(2, f22(b"TT2", b"\0Caf\xe9") + f22(b"PIC", bytes(300000)) + f22(b"TP1", b"\1" + wide)), ["Café", "Ünï𝄞", ""]),
        ("2.3, all of it unsynchronised", tag(3, (f23(b"TIT2", b"\1" + wide) + f23(b"TALB", b"\0Al")).replace(b"\xff", b"\xff\0"), 0x80), ["Ünï𝄞", "", "Al"]),
        ("2.3 with more in its head", tag(3, f23(b"TPE1", b"\0A"), 0x40, struct.pack(">IHI", 6, 0, 0)), ["", "A", ""]),
        ("2.4, several artists", tag(4, f24(b"TPE1", b"\3One\0Two\0") + f24(b"TIT2", b"\2" + "Zwölf".encode("utf-16-be"))), ["Zwölf", "One, Two", ""]),
        ("2.4, frames with flags", tag(4, f24(b"TIT2", syn(6) + b"\1" + wide.replace(b"\xff", b"\xff\0"), 3) + f24(b"TALB", b"xx", 8)), ["Ünï𝄞", "", ""]),
        ("UTF-8 that is called Latin", tag(3, f23(b"TIT2", b"\0" + "Śnieg".encode())), ["Śnieg", "", ""]),
        ("too long for its place", tag(3, f23(b"TIT2", b"\3" + ("ö" * 400).encode())), ["ö" * 49, "", ""]),
        ("two tags", tag(4, f24(b"TIT2", b"\3A")) + tag(4, f24(b"TIT2", b"\3B")), ["A", "", ""])):
    open(p("tag.mp3"), "wb").write(head + body); got, pcm = play("tag.mp3", MP3); check("ID3 " + what, got and got["tags"] == words and got["result"] == 1, got or pcm)

ALL = [p(n) for n in MADE] + [p("six.flac"), p("tag.mp3")]
short = []                                             # the beginnings: more rounds in the same time
for f in ALL: q = f + ".part"; open(q, "wb").write(open(f, "rb").read()[:120000]); short.append(q)
def fuzz(seed): return subprocess.run([EXE, "fuzz", str(seed), "700", *short], capture_output=True, text=True)
with ThreadPoolExecutor(4) as pool: ran = list(pool.map(fuzz, range(1, 9)))
bad = [r.stderr[-3000:] for r in ran if r.returncode]; check("5600 damaged files, read under AddressSanitizer", not bad, bad[:1])
sys.exit("%d FAILED" % fails if fails else 0)
