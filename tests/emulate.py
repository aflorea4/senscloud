#!/usr/bin/env python3
"""Runs build/pkg/Senscloud.exe, the very file for the unit, in an ARM emulator, against the made-up Nextcloud of mock_nextcloud.py.

  .venv/bin/python tests/emulate.py <story>     the stories are the functions story_... below; tests/run.py runs them all
  live needs CLOUD, CLOUD_USER and CLOUD_PASSWORD in the environment, a real server, and is skipped without them
  on the processor of an IHU 3.2; with CPU=A9 in the environment on that of a 3.0
  needs: pip install unicorn pillow; ffmpeg, openssl

From Android Auto+ (aaayd) and Senstream (gltshhh), tests/emulate.py. Windows CE, Qt, OpenGL ES, the decoder and the car are stand-ins written
from what was read out of the unit's files. So this shows that the program does what it should with them, not that the unit behaves like them.
Time is made up: work takes none, so nothing here says whether the unit is fast enough. The decoder does not decode: it gives pictures that
tell their time."""
import array
import base64
import collections
import io
import os
import re
import select
import shutil
import socket
import ssl
import struct
import subprocess
import sys
import threading
import time
import urllib.request

from PIL import Image
from unicorn import Uc, UcError, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_THUMB
from unicorn.arm_const import *

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
STORY = sys.argv[1] if len(sys.argv) > 1 else "direct"
sys.path.insert(0, os.path.join(HERE, "tests"))
import mock_nextcloud
import pdfs
PKG = os.path.join(HERE, "build", "pkg")
CPU = os.environ.get("CPU", "A15")
OUT = os.path.join(HERE, "build", "emulate", CPU + "-" + STORY)
UNIT = os.path.join(OUT, "unit")
APP = "\\HDD3\\Qt\\0x000000c5\\app\\"
DATA = os.path.join(UNIT, "HDD3", "Qt", "0x000000c5", "data")
STICK = os.path.join(UNIT, "UH1", "Senscloud")
STUBS, HEAP, HEAP_SIZE, STACKS, STACK, BACK = 0x70000000, 0x20000000, 0x10000000, 0x60000000, 0x100000, 0x700FFF00
R = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
NEVER = float("inf")
SECONDS = 8

shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(DATA)
shutil.copytree(PKG, os.path.join(UNIT, "HDD3", "Qt", "0x000000c5", "app"))


# ---- what is played: noise for sound, as any few samples of it tell where in the file they are ----
MEDIA = os.path.join(HERE, "build", "emulate-media")
os.makedirs(MEDIA, exist_ok=True)


def made(name, *args):
    path = os.path.join(MEDIA, name)
    if not os.path.exists(path):
        part = os.path.join(MEDIA, "part%d-" % os.getpid() + name); subprocess.check_call(["ffmpeg", "-v", "error", "-y", *args, part]); os.replace(part, path)
    return path


noise = lambda secs, seed=5, rate=48000: ["-f", "lavfi", "-i", "anoisesrc=r=%d:a=0.3:seed=%d:d=%s" % (rate, seed, secs)]
def film(name, secs=8, size="736x416", rate=25, extra=(), sound=("-c:a", "aac", "-aac_pns", "0", "-b:a", "192k", "-ac", "2")):
    return made(name, "-f", "lavfi", "-i", "testsrc2=s=%s:r=%d:d=%d" % (size, rate, secs), *noise(secs), "-c:v", "libx264", "-preset", "veryfast", "-pix_fmt", "yuv420p", "-g", "50", "-threads", "2", *extra, *sound)
def pcm_of(path): return array.array("h", subprocess.check_output(["ffmpeg", "-v", "error", "-i", path, "-map", "0:a:0", "-ac", "2", "-f", "s16le", "-"]))
def times_of(path): return sorted(round(float(l.strip(",\n")) * 1000) for l in subprocess.check_output(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "packet=pts_time", "-of", "csv=p=0", path], text=True).split())


uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
uc.ctl_set_cpu_model({"A9": UC_CPU_ARM_CORTEX_A9, "A15": UC_CPU_ARM_CORTEX_A15}[CPU])
uc.reg_write(UC_ARM_REG_C1_C0_2, uc.reg_read(UC_ARM_REG_C1_C0_2) | (0xF << 20))
uc.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
u32 = lambda a: struct.unpack("<I", uc.mem_read(a, 4))[0]
i32 = lambda a: struct.unpack("<i", uc.mem_read(a, 4))[0]
s32 = lambda v: v - (1 << 32) if v >> 31 else v
w32 = lambda a, *v: uc.mem_write(a, struct.pack("<%dI" % len(v), *[x & 0xFFFFFFFF for x in v]))


def cstr(a):
    b = b""
    while b"\0" not in b: b += bytes(uc.mem_read(a + len(b), 16))
    return b[:b.index(b"\0")].decode("latin-1")


def wstr(a, n=None):
    out = ""
    while n is None or len(out) < n:
        c = struct.unpack("<H", uc.mem_read(a + 2 * len(out), 2))[0]
        if n is None and not c: break
        out += chr(c)
    return out


wput = lambda a, t: uc.mem_write(a, t.encode("utf-16le") + b"\0\0")

# ---- memory ----
uc.mem_map(HEAP, HEAP_SIZE)
uc.mem_map(STUBS, 0x100000)
uc.mem_map(STACKS, 96 * STACK)
heap_at, sizes, spare, used, most_used = HEAP, {}, {}, 0, 0


def alloc(n):
    global heap_at, used, most_used
    n = max(8, (n + 7) & ~7); used += n; most_used = max(used, most_used)
    if spare.get(n):
        a = spare[n].pop(); uc.mem_write(a, b"\0" * n)
    else:
        a, heap_at = heap_at, heap_at + n + 16
        assert heap_at < HEAP + HEAP_SIZE, "out of memory"
        uc.mem_write(a + n, b"\xA5" * 16)                # a fence behind each block
    sizes[a] = n
    return a


def given_back(a): global used; n = sizes.pop(a); used -= n; spare.setdefault(n, []).append(a)


def fences():
    return [hex(a) for a, n in sizes.items() if bytes(uc.mem_read(a + n, 16)) != b"\xA5" * 16]


# ---- the program ----
exe = open(os.path.join(PKG, "Senscloud.exe"), "rb").read()
pe = struct.unpack_from("<I", exe, 0x3C)[0]
opt = pe + 24
entry, base = struct.unpack_from("<I", exe, opt + 16)[0], struct.unpack_from("<I", exe, opt + 28)[0]
size = (struct.unpack_from("<I", exe, opt + 56)[0] + 0xFFF) & ~0xFFF
uc.mem_map(base, size)
for i in range(struct.unpack_from("<H", exe, pe + 6)[0]):
    vs, va, rs, ro = struct.unpack_from("<4I", exe, opt + struct.unpack_from("<H", exe, pe + 20)[0] + 40 * i + 8)
    uc.mem_write(base + va, exe[ro:ro + min(rs, vs)])
names, by_name = [], {}


def stub(name):
    if name not in by_name:
        by_name[name] = STUBS + 4 * len(names)
        uc.mem_write(by_name[name], b"\x70\x47\x00\xbf")      # bx lr
        names.append(name)
    return by_name[name] | 1


o = base + struct.unpack_from("<I", exe, opt + 104)[0]
while u32(o + 12):
    ilt, iat, k = base + (u32(o) or u32(o + 16)), base + u32(o + 16), 0
    while u32(ilt + 4 * k):
        n = cstr(base + u32(ilt + 4 * k) + 2)
        w32(iat + 4 * k, alloc(32) if n.startswith("?staticMetaObject") else stub(n))
        k += 1
    o += 20

# ---- threads: one runs until it waits ----
now, stop, STARTED = 1000.0, None, time.time()
threads, current, stacks = [], None, list(range(96))


class Thread:
    def __init__(self, fn, args, name, reserved=0):
        self.name, self.wake, self.on, self.then, self.reserved = name, now, None, None, reserved or 0x100000
        self.place = stacks.pop(0)
        self.low = STACKS + STACK * self.place
        self.top = self.low + STACK - 64
        uc.mem_write(self.low, b"\xCD" * (STACK - 64))
        for r in R: uc.reg_write(r, 0)
        for r, a in zip(R, args): uc.reg_write(r, a & 0xFFFFFFFF)
        sp = self.top
        for i, a in enumerate(args[4:]): w32(sp + 4 * i, a)
        uc.reg_write(UC_ARM_REG_SP, sp)
        uc.reg_write(UC_ARM_REG_LR, BACK | 1)
        uc.reg_write(UC_ARM_REG_PC, fn)
        self.ctx, self.pc = uc.context_save(), fn

    def used(self):
        b = bytes(uc.mem_read(self.low, STACK - 64))
        return len(b) - (len(b) - len(b.lstrip(b"\xCD")))


def run(t, result=None):
    global current, stop
    current, stop = t, None
    uc.context_restore(t.ctx)
    if result is not None: uc.reg_write(R[0], result & 0xFFFFFFFF)
    try: uc.emu_start(t.pc, BACK)
    except UcError as e:
        print("CRASH in", t.name, e, "pc %x lr %x sp %x" % tuple(uc.reg_read(r) for r in (UC_ARM_REG_PC, UC_ARM_REG_LR, UC_ARM_REG_SP)))
        raise
    if stop is None:
        t.wake = NEVER
        if t in threads: threads.remove(t); stacks.append(t.place)
        return "ended"
    t.pc = uc.reg_read(UC_ARM_REG_LR)
    t.ctx = uc.context_save()
    return stop


def pause(why, until, on=None, then=None):
    """on: a condition that ends the wait early; then: called at its end, gives what the function returns"""
    global stop
    assert not in_call, "the GUI thread waits in " + why
    stop = why
    current.wake, current.on, current.then = until, on, then
    uc.emu_stop()


in_call = 0


def call(fn, *args):
    """calls a function of the program on the GUI thread, which waits in exec()"""
    global in_call, current
    before, current = current, gui
    uc.context_restore(gui.ctx)
    for r, v in zip(R, args): uc.reg_write(r, v & 0xFFFFFFFF)
    uc.reg_write(UC_ARM_REG_LR, BACK | 1)
    in_call = 1
    uc.emu_start(fn, BACK)
    in_call = 0; current = before
    return uc.reg_read(R[0])


# ---- the stand-ins ----
files, events, next_handle, locks, last_error = {}, {}, 100, {}, 0
props, links, timers, full_asked, updates, tiles, next_frame = {}, {}, {}, [], 0, [], 0
layout = (0, 0, 0, 0, 0, 0, 0)
born, pending, wave_done, mutexes, missing = [], [], [], {}, set()


Told = collections.namedtuple("Told", "at lines name size picture")      # what the driver display was told


class Car: sound_free, listener, hu, log, opened, writes, end, told, display = True, 0, 0, [], 0, [], 0, 0, []
Car.mode, shared, maps = 1, {}, {}                      # the display's mode; the unit's named memories
Car.stick_room = 8 << 30
Car.memory = NEVER                                     # the largest piece that the unit gives
class Gl: calls, bound, unit, blend, tex, shown, shapes, mix, first, size, quads, base, textures, pages = {}, {}, 0, False, {}, [], 0, None, None, None, [], 0, 10, []


class Decoder:
    comp, cb, state, ports, buffers, inputs, free_out, log, broken, held, no_times = 0, 0, 1, {}, {0: [], 1: []}, [], [], [], 0, [], 0


def real(path): return os.path.join(UNIT, *[p for p in path.split("\\") if p])
def arg(i): return uc.reg_read(R[i]) if i < 4 else u32(uc.reg_read(UC_ARM_REG_SP) + 4 * (i - 4))


def handle(v):
    global next_handle
    next_handle += 4
    files[next_handle] = v
    return next_handle


def variant(a):
    kind, v = u32(a), u32(a + 4)
    return s32(v) if kind == 1 else wstr(u32(v))


def later(fn, *args): pending.append((fn, args))           # on a thread of its own, made when nothing else runs


def find_data(a, path, name):
    st = os.stat(os.path.join(path, name))
    d = os.path.isdir(os.path.join(path, name))
    uc.mem_write(a, b"\0" * 560)
    w32(a, 0x10 if d else 0x80); uc.mem_write(a + 20, struct.pack("<Q", int((st.st_mtime + 11644473600) * 10 ** 7))); w32(a + 28, 0, st.st_size)
    wput(a + FIND_NAME, name)


FIND_NAME = 40                                         # Windows CE has dwOID in front of the name


class Net: socks, permits, engine, calls, cb, error, https, cut, waits = {}, set(), 0, [], 0, 0, 0, False, False
Net.hosts, Net.speed, Net.asked = {"cloud.test": "127.0.0.1"}, 0, []      # speed: bytes a second of the unit's time that come over a film's or song's connection, 0 as fast as it can
Net.film, Net.left = None, NEVER                       # the connection that a film or a song comes over, and how many bytes of it may still come


def net_ready(s, write):
    """real time passes here, while the unit's stands: the server is a real one"""
    if s not in Net.socks: return True
    if Net.cut or (s == Net.film and Net.left < 1 and not write): return False
    if write: return True
    Net.waits = True
    return bool(select.select([Net.socks[s]], [], [], .001)[0])


# ---- what is on the screen: the letters themselves, by their places in the font's picture ----
font = open(os.path.join(HERE, "content", "font.bin"), "rb").read()
FW, FH, FN = struct.unpack_from("<3H", font, 4)
letter_at = {(g[2], g[3]): (chr(g[0]), g[1]) for g in (struct.unpack_from("<6H2hH", font, 12 + 18 * i) for i in range(FN)) if g[4]}


def letters():
    out, b = [], b"".join(Gl.quads)
    for i in range(0, len(b) - 263, 44):
        v = struct.unpack_from("<4f4B4f2f", b, i)
        if v[11] != 1: continue
        g = letter_at.get((round(v[12] * FW), round(v[13] * FH)))
        if g and v[7] > 100: e = struct.unpack_from("<2f", b, i + 5 * 44); out.append((g[0], g[1], (v[0] + e[0]) / 2, (v[1] + e[1]) / 2))
    return out[::1]


def screen(): return "".join(c for c, *_ in letters())
def sees(s): return s.replace(" ", "") in screen()
def where(s, last=False):
    l, s = letters(), s.replace(" ", ""); t = "".join(c for c, *_ in l); i = t.rfind(s) if last else t.find(s)
    if i < 0: raise SystemExit("FAIL  %r is not on the screen: %s" % (s, t[:600]))
    part = l[i:i + len(s)]; return sum(x[2] for x in part) / len(part), sum(x[3] for x in part) / len(part)


def omx_state(new):
    Decoder.state = new
    Decoder.log.append(("state", new))
    later(u32(Decoder.cb), Decoder.comp, 0, 0, 0, new, 0)


def decode():
    """a whole picture goes in; pictures come out in the order of their times, two later, as with B-pictures"""
    while Decoder.inputs and Decoder.free_out:
        end = next((i for i, d in enumerate(Decoder.inputs) if d[2] & 0x10), None)
        if end is None: return
        done, Decoder.inputs = Decoder.inputs[:end + 1], Decoder.inputs[end + 1:]
        for *_, b in done: later(u32(Decoder.cb + 4), Decoder.comp, 0, b)
        assert done[0][0][:4] == b"\0\0\0\1" or done[0][0][:3] == b"\0\0\1"
        Decoder.held.append(done[0][1] // 1000); Decoder.held.sort()
        if len(Decoder.held) <= 2: continue
        ms, b, p = Decoder.held.pop(0), Decoder.free_out.pop(0), Decoder.ports[1]
        line, lines = p[14], p[15]
        y = bytearray(bytes([ms // 40 & 255]) * (line * lines)); y[:4] = struct.pack("<I", ms)
        if p[12] * p[13] > 1280 * 720: y[:8] = y[line:line + 8] = bytes(c for c in struct.pack("<I", ms) for _ in "12")      # the app makes one point of four: the time has to outlive that
        for i in range(p[13], lines): y[i * line:(i + 1) * line] = b"\xEE" * line       # below the picture: never to be seen
        uv = bytes((i & 1) * 100 + 50 for i in range(line)) * (lines // 2)
        uc.mem_write(u32(b + 8), bytes(y) + uv); w32(b + 0x10, len(y) + len(uv)); w32(b + 0x40, 0x10)
        w32(b + 0x38, ms * 1000 & 0xFFFFFFFF, ms * 1000 >> 32) if not Decoder.no_times else w32(b + 0x38, 0, 0)      # and one that tells no times
        Decoder.log.append(("picture", ms))
        later(u32(Decoder.cb + 8), Decoder.comp, 0, b)


def on_call(_uc, at, _size, _):
    global updates, last_error
    n = names[(at - STUBS) // 4]
    r = 0
    if n == "EnterCriticalSection":
        o = locks.get(arg(0))
        assert o is None or o[0] is current, "%s waits for a lock that %s holds while it sleeps" % (current.name, o[0].name)
        locks[arg(0)] = (current, (o[1] if o else 0) + 1); return
    if n == "LeaveCriticalSection":
        o = locks[arg(0)]; assert o[0] is current
        locks[arg(0)] = (current, o[1] - 1) if o[1] > 1 else None; return
    if n == "GetTickCount": r = int(now)
    elif n == "LocalAlloc": r = alloc(arg(1)) if arg(1) <= Car.memory else 0
    elif n == "LocalFree": given_back(arg(0))
    elif n == "memcpy": uc.mem_write(arg(0), bytes(uc.mem_read(arg(1), arg(2)))); return
    elif n == "Sleep": return pause("Sleep", now + max(1, arg(0)))
    elif n == "CreateEventW": r = handle(None); events[r] = bool(arg(2))
    elif n == "EventModify": events[arg(0)] = arg(1) == 3; r = 1
    elif n == "WaitForSingleObject":
        e, ms = arg(0), arg(1)
        if e in mutexes: assert mutexes[e] is None; mutexes[e] = current; uc.reg_write(R[0], 0); return

        def end():
            if events[e]: events[e] = False; return 0
            return 258
        return pause("Wait", now + ms, lambda: events[e], end)
    elif n == "InitializeCriticalSection": pass
    elif n in ("GetSystemTime", "GetLocalTime"):         # the car stands in a country two hours before UTC
        t = time.gmtime(STARTED + now / 1000 + (7200 if n == "GetLocalTime" else 0)); uc.mem_write(arg(0), struct.pack("<8H", t.tm_year, t.tm_mon, (t.tm_wday + 1) % 7, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, 0))
    elif n == "GetDiskFreeSpaceExW": uc.mem_write(arg(1), struct.pack("<Q", Car.stick_room)); r = int(os.path.isdir(real(wstr(arg(0)))))
    elif n == "CreateFileMappingW":                      # only what the unit has made may be opened; nothing new may stay
        assert arg(0) == 0xFFFFFFFF and arg(2) == 4
        r = handle(None); maps[r] = shared.get(wstr(arg(5))); last_error = 183 if maps[r] else 0
    elif n == "MapViewOfFile": assert arg(1) == 4, "only for reading"; r = maps[arg(0)]
    elif n == "UnmapViewOfFile": assert arg(0) in shared.values(); r = 1
    elif n.startswith("?GetMonitorMode"): assert current is not gui; r = Car.mode
    elif n == "CreateMutexW": r = handle("mutex"); mutexes[r] = None
    elif n == "ReleaseMutex": mutexes[arg(0)] = None; r = 1
    elif n == "MoveFileW":
        a, b = real(wstr(arg(0))), real(wstr(arg(1)))
        if os.path.exists(a) and not os.path.exists(b): os.rename(a, b); r = 1
    elif n == "GetLastError": r = last_error
    elif n == "GetModuleFileNameW": wput(arg(1), APP + "Senscloud.exe"); r = len(APP) + 13
    # files
    elif n == "CreateFileW":
        p, w, how = real(wstr(arg(0))), arg(1) & 0x40000000, arg(4)
        try: r = handle(open(p, "rb" if not w else "r+b" if how == 4 and os.path.exists(p) else "w+b"))
        except OSError: r, last_error = 0xFFFFFFFF, 2
    elif n == "ReadFile": d = files[arg(0)].read(arg(2)); uc.mem_write(arg(1), d); w32(arg(3), len(d)); r = 1
    elif n == "WriteFile": files[arg(0)].write(bytes(uc.mem_read(arg(1), arg(2)))); w32(arg(3), arg(2)); r = 1
    elif n == "SetFilePointer": files[arg(0)].seek(s32(arg(1)), arg(3)); r = files[arg(0)].tell()
    elif n == "GetFileSize": files[arg(0)].flush() if files[arg(0)].writable() else 0; r = os.fstat(files[arg(0)].fileno()).st_size
    elif n == "FlushFileBuffers": files[arg(0)].flush(); r = 1
    elif n == "CloseHandle":
        f = files.pop(arg(0), None); r = 1
        if hasattr(f, "close"): f.close()
    elif n == "DeleteFileW":
        try: os.remove(real(wstr(arg(0)))); r = 1
        except OSError: pass
    elif n == "CreateDirectoryW":
        try: os.mkdir(real(wstr(arg(0)))); r = 1
        except OSError: pass
    elif n == "GetFileAttributesW": p = real(wstr(arg(0))); r = 0xFFFFFFFF if not os.path.exists(p) else 0x10 if os.path.isdir(p) else 0x80
    elif n == "FindFirstFileW":
        d, _, pat = wstr(arg(0)).rpartition("\\")
        d, (a, _, z) = real(d), pat.lower().partition("*")
        got = sorted((f for f in os.listdir(d) if f.lower() == pat.lower() or "*" in pat and f.lower().startswith(a) and f.lower().endswith(z)), reverse=True) if os.path.isdir(d) else []      # a stick has no order
        if not got: r = 0xFFFFFFFF
        else: find_data(arg(1), d, got[0]); r = handle([d, got[1:]])
    elif n == "FindNextFileW":
        d, rest = files[arg(0)]
        if rest: find_data(arg(1), d, rest.pop(0)); r = 1
    elif n == "FindClose": files.pop(arg(0)); r = 1
    elif n == "wsprintfW":
        f, k, out, i = wstr(arg(1)), 2, "", 0
        while i < len(f):
            if f[i] != "%": out += f[i]; i += 1; continue
            j = i + 1
            while f[j] in "0123456789": j += 1
            out += wstr(arg(k)) if f[j] == "s" else ("%" + f[i + 1:j + 1]) % arg(k); k += 1; i = j + 1
        wput(arg(0), out); r = len(out)
    elif n == "CreateThread": born.append((arg(2), arg(3), arg(1))); w32(arg(5), 0x500 + len(all_threads) + len(born)); r = handle(None)
    elif n == "GlobalMemoryStatus": w32(arg(0), 32, 40, 512 << 20, 300 << 20, 0, 0, 1024 << 20, 900 << 20)
    elif n == "CeGenRandom": uc.mem_write(arg(1), os.urandom(arg(0))); r = 1
    # the firewall, and the network: real sockets, but only to where the program has asked leave for
    elif n == "FwpmEngineOpen0": w32(arg(4), 0x99)
    elif n == "FwpmSubLayerAdd0": pass
    elif n == "FwpmFilterAdd0":
        c = u32(arg(1) + 84); assert u32(arg(1) + 80) == 2 and u32(arg(1) + 24) & 8
        Net.permits.add((u32(c + 24), u32(c + 28 + 24)))
    elif n == "WSAStartup": pass
    elif n == "WSAGetLastError": r = Net.error
    elif n == "gethostbyname":
        name = cstr(arg(0)); Net.calls.append(("name", name)); assert (17, 53) in Net.permits
        if name in Net.hosts and not Net.cut: a = alloc(40); w32(a, 0, 0, 2 | 4 << 16, a + 16, a + 24, 0, struct.unpack("<I", socket.inet_aton(Net.hosts[name]))[0]); r = a
        else: Net.error = 11001
    elif n == "socket": r = 0x700 + 4 * len(Net.calls); Net.calls.append(("socket",)); Net.socks[r] = socket.socket()
    elif n == "ioctlsocket": pass
    elif n == "connect":
        port = int.from_bytes(bytes(uc.mem_read(arg(1) + 2, 2)), "big"); Net.calls.append(("connect", port)); r = 0xFFFFFFFF
        if (6, port) not in Net.permits: Net.error = 10013
        else:
            ip = socket.inet_ntoa(bytes(uc.mem_read(arg(1) + 4, 4))); assert ip in Net.hosts.values()
            try: Net.socks[arg(0)].settimeout(20); Net.socks[arg(0)].connect((ip, Net.https if port == 443 and ip == "127.0.0.1" else port)); Net.error = 10035
            except OSError: Net.error = 10061
    elif n == "select":
        rd, wr, bad, tv = arg(1), arg(2), arg(3), arg(4); a = rd or wr; s = u32(a + 4); ms = u32(tv) * 1000 + u32(tv + 4) // 1000

        def ready():
            if net_ready(s, bool(wr)): w32(a, 1); w32(bad, 0); return 1
            return 0
        return pause("select", now + max(1, ms), lambda: net_ready(s, bool(wr)), ready)
    elif n == "recv":
        try: d = Net.socks[arg(0)].recv(min(arg(2), Net.left) if arg(0) == Net.film else arg(2)); Net.left -= len(d) if arg(0) == Net.film else 0; uc.mem_write(arg(1), d); r = len(d)
        except OSError: r = 0xFFFFFFFF
    elif n == "send":
        d = bytes(uc.mem_read(arg(1), arg(2)))
        if d.startswith(b"GET ") and (b"\r\nRange: bytes=" in d or b"/video/transcode/" in d): Net.film = arg(0); Net.asked.append((d.split()[1].decode(), int((re.findall(rb"bytes=(\d+)-", d) or [b"0"])[0]), now))
        try: Net.socks[arg(0)].sendall(d); r = arg(2)
        except OSError: r = 0xFFFFFFFF
    elif n == "closesocket": Net.socks.pop(arg(0)).close()
    elif n in ("CeSetThreadPriority", "AddVectoredExceptionHandler"): r = 1
    elif n == "LoadLibraryW": name = wstr(arg(0)); r = 0 if name in missing else handle(name); last_error = 126 if not r else 0
    elif n == "GetProcAddressW": name = wstr(arg(1)); r = 0 if name in missing else stub(name)
    # the decoder
    elif n in ("OMX_Init", "OMX_Deinit", "OMXR_SetLogMode"): pass
    elif n == "OMX_FreeHandle": Decoder.log.append(("freed", Decoder.state, sum(len(b) for b in Decoder.buffers.values())))
    elif n == "OMX_GetHandle":
        assert cstr(arg(1)) == "OMX.RENESAS.VIDEO.DECODER.H264"
        assert os.path.exists(os.path.join(DATA, "decoder.try")), "opened without the marker"
        c = Decoder.comp = alloc(0x80); Decoder.cb = arg(3); Decoder.state = 1; Decoder.inputs, Decoder.free_out, Decoder.held, Decoder.buffers = [], [], [], {0: [], 1: []}
        Decoder.ports = {0: [0x60, 0, 0, 0, 4, 2, 0x4000] + [0] * 17, 1: [0x60, 0, 1, 1, 6, 4, 1 << 20] + [0] * 17}      # small ones: pictures come in pieces
        for off, f in ((0x14, "omx.command"), (0x18, "omx.get"), (0x1C, "omx.set"), (0x38, "omx.allocate"), (0x3C, "omx.free"), (0x40, "omx.empty"), (0x44, "omx.fill")): w32(c + off, stub(f))
        w32(arg(0), c); Decoder.log.append(("opened",))
        if Decoder.broken: r = 0x80001000
    elif n == "omx.command": assert arg(1) == 0; omx_state(arg(2)) if arg(2) != 2 or Decoder.state == 3 else setattr(Decoder, "want_idle", True)
    elif n in ("omx.get", "omx.set"):
        what, a = arg(1), arg(2)
        if what == 0x01000004: w32(a + 8, 2, 0)
        elif what == 0x02000001:
            p = Decoder.ports[u32(a + 8)]
            if n == "omx.get": w32(a, *p)
            else:
                p[:] = struct.unpack("<24I", uc.mem_read(a, 96))
                if p[2]: p[6] = p[14] * p[15] * 3 // 2
    elif n == "omx.allocate":
        port, room = arg(2), arg(4)
        b = alloc(0x4C); data = alloc(room); w32(b, 0x4C, 0, data, room); w32(arg(1), b); Decoder.buffers[port].append(b)
        if sum(len(x) for x in Decoder.buffers.values()) == 10 and getattr(Decoder, "want_idle", False): Decoder.want_idle = False; omx_state(2)
    elif n == "omx.free":
        assert Decoder.state == 1, "buffers freed in state %d" % Decoder.state
        b = arg(2); Decoder.buffers[arg(1)].remove(b)
        given_back(u32(b + 8)); given_back(b)
    elif n == "omx.fill": assert u32(arg(1) + 0x10) == 0; Decoder.free_out.append(arg(1)); decode()
    elif n == "omx.empty":
        b = arg(1); assert Decoder.state == 3
        Decoder.inputs.append((bytes(uc.mem_read(u32(b + 8), u32(b + 0x10))), u32(b + 0x38) | u32(b + 0x3C) << 32, u32(b + 0x40), b)); decode()
    # Qt
    elif n == "?fromWCharArray@QString@@SA?AV1@PBGH@Z": t = wstr(arg(1), arg(2)); a = alloc(2 * len(t) + 2); wput(a, t); w32(arg(0), a); r = arg(0)
    elif n.startswith("?utf16@"): r = u32(arg(0))
    elif n.startswith("?fromLocalFile"): w32(arg(0), u32(arg(1))); r = arg(0)
    elif n.startswith("?setSource"): props["source"] = wstr(u32(arg(1)))
    elif n == "??0QVariant@@QAA@H@Z": w32(arg(0), 1, arg(1)); r = arg(0)
    elif n == "??0QVariant@@QAA@ABVQString@@@Z": s = alloc(4); w32(s, u32(arg(1))); w32(arg(0), 2, s); r = arg(0)
    elif n.startswith("?setProperty"): props[cstr(arg(1))] = variant(arg(2)); r = 1
    elif n.startswith("?rootObject"): r = 0x7000F000
    elif n.startswith("?connect@"): links[cstr(arg(2))[1:]] = (arg(3), cstr(arg(4))[1:], arg(5)); w32(arg(0), 1); r = arg(0)
    elif n.startswith("?startTimer"): timers[len(timers) + 1] = [arg(1), now + arg(1), arg(0)]; r = len(timers)
    elif n.startswith("?killTimer"): timers[arg(1)][1] = NEVER
    elif n.startswith("?timerId"): r = u32(arg(0))
    elif n.startswith("?installEventFilter@QObject"): links["events"] = arg(1)
    elif n.startswith("?type@QEvent"): r = u32(arg(0))
    elif n.startswith("?key@QKeyEvent"): r = u32(arg(0) + 4)
    elif n.startswith("?isAutoRepeat@QKeyEvent"): r = u32(arg(0) + 8)
    elif n.startswith("?update@"): updates += 1
    elif n.startswith("?exec@"): return pause("exec", NEVER)
    elif n == "?getWidgetAttribute@QIVIBuiltInSystemUI@@QBA?AUSystemUI_LayoutInfo@@XZ": w32(arg(1), *layout); r = arg(1)
    elif n.startswith("?requestFullScreenView"): full_asked.append(now)
    elif n.startswith("?requestGetStartUp"): w32(arg(1), 0, 0, 0, 0); r = arg(1)
    elif n.startswith("?registerApp"): tiles.append(wstr(u32(arg(1))))
    # OpenGL ES
    elif n.startswith("gl"):
        Gl.calls[n] = Gl.calls.get(n, 0) + 1
        if n in ("glGetShaderiv", "glGetProgramiv"): w32(arg(2), 1)
        elif n == "glGetIntegerv": w32(arg(1), 7)
        elif n == "glGetVertexAttribiv": w32(arg(2), 0)
        elif n in ("glCreateShader", "glCreateProgram"): r = Gl.calls[n]
        elif n == "glGetUniformLocation": r = {"y": 1, "c": 2, "s": 3}[cstr(arg(1))]
        elif n in ("glEnable", "glDisable") and arg(0) == 0x0BE2: Gl.blend = n == "glEnable"
        elif n == "glBlendFuncSeparate": Gl.mix = tuple(arg(i) for i in range(4))
        elif n == "glGenTextures": w32(arg(1), *range(Gl.textures + 1, Gl.textures + 1 + arg(0))); Gl.textures += arg(0)
        elif n == "glActiveTexture": Gl.unit = arg(0) - 0x84C0
        elif n == "glBindTexture": Gl.bound[Gl.unit] = arg(1)
        elif n in ("glTexImage2D", "glTexSubImage2D"):
            w, h = (arg(3), arg(4)) if n == "glTexImage2D" else (arg(4), arg(5)); Gl.tex[Gl.bound[Gl.unit]] = (w, h, arg(6), arg(8)); Gl.pages += [(w, h, arg(6), tuple(uc.mem_read(arg(8) + (h // 2 * w + w // 2) * 3, 3)))] if arg(6) == 0x1907 and max(w, h) > 700 and arg(8) else []
        elif n == "glVertexAttribPointer" and arg(0) == 0: Gl.corners = arg(5)
        elif n == "glDrawArrays" and arg(0) == 5:
            w, h, _k, a = Gl.tex[Gl.bound[0]]; ms = u32(a); Gl.size = struct.unpack("<16f", uc.mem_read(Gl.corners, 64))
            if not Gl.shown or Gl.shown[-1][1] != ms:
                Gl.shown.append((now, ms))
                if len(Gl.shown) % 40 == 1:                 # all of it: the picture and nothing from beside it
                    y, uv = bytes(uc.mem_read(a, w * h)), bytes(uc.mem_read(Gl.tex[Gl.bound[1]][3], w * h // 2))
                    assert set(y[4:]) == {ms // 40 & 255} and uv == bytes((i & 1) * 100 + 50 for i in range(w)) * (h // 2), "a damaged picture"
        elif n == "glDrawArrays": Gl.shapes += arg(2); Gl.quads.append(bytes(uc.mem_read(Gl.corners + 44 * arg(1), 44 * arg(2))))
    # sound: played at the speed of the clock
    elif n == "waveOutOpen": w32(arg(0), 77); f = struct.unpack("<HHI", uc.mem_read(arg(2), 8)); Car.opened, Car.end = f[2], now; Car.log.append(("open", arg(1), f[2]))
    elif n in ("waveOutPrepareHeader", "waveOutUnprepareHeader"): pass
    elif n == "waveOutReset": wave_done.clear(); Car.end = now
    elif n == "waveOutWrite":
        a, length = u32(arg(1)), u32(arg(1) + 4); begin = max(Car.end, now); Car.end = begin + length / 4 / Car.opened * 1000
        Car.writes.append((begin, bytes(uc.mem_read(a, length)))); wave_done.append((Car.end, arg(1)))
    elif n == "waveOutClose": Car.log.append(("close", now))
    # QtVictoriaIF
    elif n.startswith("?GetInstance@QVICIF"): r = 0x7000F100
    elif "@QVICIFStreamCore@@" in n and not n.startswith("?GetInstance"):
        assert current is gui, "the network framework is called on another thread than the window's"
        if n.startswith("?SetOn"): assert not Net.cb; Net.cb = arg(1); r = 1
        elif n.startswith("?SetOff"): Net.cb = 0; r = 1
        elif n.startswith("?RequestStreamConnection"): Net.calls.append(("register", bytes(uc.mem_read(u32(arg(1)), u32(arg(1) + 4))).decode())); r = 1
        else:
            Net.calls.append(("control", arg(1))); r = 1
            if arg(1) == 0: later(u32(u32(Net.cb) + 8), Net.cb, 0, 0, 0)
    elif n.startswith("?SetOnEventCallback"): Car.listener = arg(1); r = 1
    elif n.startswith("?RequestSetNowPlayingInfo@QVICIFBuiltInDIM"):
        assert current is not gui and not [1 for o in locks.values() if o and o[0] is current], "the driver display is called on the window's thread, or with a lock"
        said = []
        for i in range(1, 6):
            p, k = u32(arg(i)), u32(arg(i) + 4); b = bytes(uc.mem_read(p, k)) if k else b""
            assert not k or (k > 1 and b.find(0) == k - 1), "a length that does not count the 0 at the end: %r" % b
            said.append(b[:-1].decode())
        d = open(real(said[4]), "rb").read() if said[4] else None      # the car reads it now
        assert d is None or 8 <= len(d) <= 153599
        Car.display.append(Told(now, said[:4], said[4].rpartition("\\")[2], Image.open(io.BytesIO(d)).size if d else None, d)); r = 1
    elif n.startswith("?AddEventCallback@QVICIFHUInfo"): Car.hu = arg(1); r = 1
    elif n.startswith("?RequestAudioOutputE"):               # it asks the listener, on the same thread, before it returns
        uc.reg_write(R[0], Car.listener); uc.reg_write(R[1], int(Car.sound_free)); uc.reg_write(UC_ARM_REG_PC, u32(u32(Car.listener) + 16)); return
    elif n.startswith("?GetWaveDeviceId"): w32(arg(2), 5); r = 1
    elif n.startswith("?ReportStoppedOut"): Car.told += 1; r = 1
    elif n.startswith(("?RequestSetMuteStatus", "?SetOff")): r = 1
    elif n.startswith("??0"): r = arg(0)
    uc.reg_write(R[0], r & 0xFFFFFFFF)


uc.hook_add(UC_HOOK_CODE, on_call, begin=STUBS, end=STUBS + 0xEFFF)


# ---- Qt's side of the signals: the slot is found by name in the program's hand-written meta-object, as Qt does it ----
def slot_id(receiver, name):
    meta = call(u32(u32(receiver)), receiver)
    strings, data = u32(meta + 4), u32(meta + 8)
    text = lambda i: bytes(uc.mem_read(strings + 16 * i + i32(strings + 16 * i + 12), i32(strings + 16 * i + 4))).decode()
    count, at = u32(data + 16), u32(data + 20)
    for i in range(count):
        if text(u32(data + 4 * (at + 5 * i))) + "()" == name: return i, u32(meta + 12)
    raise SystemExit("no slot " + name)


ids = {}


def emit(signal, *values):
    receiver, slot, _how = links[signal]
    if signal not in ids: ids[signal] = slot_id(receiver, slot)
    a = SCRATCH
    w32(a, 0, *[a + 64 + 4 * i for i in range(len(values))])
    if values: w32(a + 64, *values)
    call(ids[signal][1], receiver, 0, ids[signal][0], a)


def advance(ms):
    """lets the unit run for this long; the screen takes a frame 60 times a second"""
    global now, updates, next_frame
    end = now + ms
    while True:
        while pending: threads.append(Thread(*pending.pop(0), "callback"))
        while born:
            fn, a, reserve = born.pop(0)
            t = Thread(fn, (a,), "thread %d" % len(all_threads), reserve); threads.append(t); all_threads.append(t)
        for x in [x for x in wave_done if x[0] <= now]: wave_done.remove(x); w32(x[1] + 16, u32(x[1] + 16) | 1)
        ran = False
        for t in list(threads):
            if t.wake <= now or (t.on and t.on()):
                then, t.on, t.then = t.then, None, None
                run(t, then() if then else None); ran = True
        for i, t in list(timers.items()):
            if t[1] <= now: t[1] = now + t[0]; w32(SCRATCH + 128, i); call(u32(u32(t[2]) + 4 * TIMER_EVENT), t[2], SCRATCH + 128)
        if updates and now >= next_frame: updates = 0; next_frame = now + 1000 / 60; Gl.shapes = 0; Gl.quads = []; emit("afterRendering()"); emit("frameSwapped()")
        if ran and any(t.wake <= now or (t.on and t.on()) for t in threads) or born or pending: continue
        if now >= end: return
        soon = [end] + [t.wake for t in threads if t.wake > now] + [t[1] for t in timers.values() if t[1] > now] + [x[0] for x in wave_done] + ([next_frame] if updates else [])
        now = max(now + .01, min(soon) if not Net.waits else min(min(soon), now + 2)); Net.waits = False


def until(what, ms=20000):
    end = now + ms
    while now < end:
        if what(): return True
        advance(50)
    return bool(what())


def place(state):
    global layout
    layout = {2: (0, 0, 0, 0, 0, 0, 2), 3: (8, 320, 748, 576, 8, 499, 3), 4: (10, 56, 748, 856, 10, 56, 4), 1: (0, 0, 0, 0, 0, 0, 1)}[state]
    emit("notifyWillSetWidgetState()"); advance(100); emit("notifyDidSetWidgetState()"); advance(100)


def tap_on(s, last=False): tap(*map(int, where(s, last)))
def tap(x, y): emit("finger(int,int,int)", 0, x, y); advance(80); emit("finger(int,int,int)", 1, x, y); advance(40)
def car_button(code, kinds=(6, 7), repeated=0):
    """a button of the car, as the unit's Qt gives it to the window: 6 down, 7 up. What the app answers: 1, it was for us"""
    shell, r = links["events"], 0
    for kind in kinds: w32(SCRATCH + 192, kind, code, repeated); r = call(u32(u32(shell) + 4 * EVENT_FILTER), shell, 0, SCRATCH + 192) & 0xFF
    advance(40); return r


PLAY, PREV, NEXT = 0x01000086, 0x01000082, 0x01000083


def tell_car(who, slot, *a): call(u32(u32(who) + 4 * slot), who, *a)


def the_log():
    d = os.path.join(DATA, "logs")
    return "".join(open(os.path.join(d, f), encoding="latin-1", newline="").read() for f in sorted(os.listdir(d)) if f.endswith(".log"))


EVENT_FILTER, TIMER_EVENT, SCRATCH, all_threads, fails = 5, 6, alloc(256), [], []


def check(what, ok, detail=""):
    print(("ok    " if ok else "FAIL  ") + what + ("" if ok else "  -> %s" % (detail,)))
    if not ok: fails.append(what)


def start(state=3):
    global layout, gui
    layout = {3: (8, 320, 748, 576, 8, 499, 3), 4: (10, 56, 748, 856, 10, 56, 4)}[state]
    cmd = alloc(256); wput(cmd, '0x00000004 0x000000c5 "" "" 0:3:1:0:0x0a:2')
    gui = Thread(base + entry, (1, 0, cmd), "GUI"); all_threads.append(gui)
    check("start-up reaches the event loop", run(gui) == "exec" and props["source"].endswith("\\app\\qml\\main.qml"))
    advance(2500)


# ---- the measurement: which moment of the clip is heard at a time, found by the samples themselves ----
NEAR = 40                                              # the decoder for AAC counts with whole numbers, ffmpeg does not
signs = {}
def spot_in(s, pcm):
    """where in the file these samples are, by their signs first: noise has no two places alike"""
    if id(pcm) not in signs: signs[id(pcm)] = (pcm, bytes(49 if v > 0 else 48 for v in pcm[::2]))
    want = b"".join(b"." if abs(v) <= NEAR else b"1" if v > 0 else b"0" for v in s[:192:2])
    for f in re.finditer(b"(?=" + want + b")", signs[id(pcm)][1]):
        k = f.start()
        if 2 * k + 960 <= len(pcm) and all(abs(s[i] - pcm[2 * k + i]) <= NEAR for i in range(0, 960, 7)): return k
    return None


def heard(first_ms, pcm):
    """[(from, to, the clip's time minus the clock)] for each stretch of sound"""
    out, at = [], None
    for begin, d in Car.writes:
        s = array.array("h", d)
        near = lambda k: 0 <= k and 2 * k + 960 <= len(pcm) and all(abs(s[i] - pcm[2 * k + i]) <= NEAR for i in range(0, 960, 7))
        if at is None or not near(at):
            if not any(s): at = None; continue               # silence at the end
            at = spot_in(s, pcm)
            if at is None: continue
        out.append((begin, begin + 10, first_ms + at / 48 - begin)); at += 480
    return out


def sync(first_ms, pcm, since=0):
    """how much later than its sound each picture has come, in ms"""
    parts, late = heard(first_ms, pcm), []
    for t, ms in Gl.shown[since:]:
        d = next((d for a, b, d in parts if a <= t < b), None)
        if d is not None: late.append(t + d - ms)
    return late


# ---- the server ----
MIDDLE = (10 + 374, 56 + 428)                          # of the full screen: play and pause of a film
SONG_PLAY, SONG_PREV, SONG_NEXT, SONG_BACK, SONG_ON = (384, 774), (158, 774), (610, 774), (266, 774), (502, 774)
FILM_BACK, FILM_ON = (266, 484), (502, 484)
BAR_LEFT, BAR_WIDTH, SONG_BAR, FILM_BAR = 122, 524, 686, 862
said = lambda *w: all(x in the_log() for x in w)
starts = lambda: re.findall(r"play: a (film|song)( from the stick|), from (\d+) ms, number (\d+) of (\d+)", the_log())
left_out = lambda: " 0 left out" in the_log().rpartition("[player] at")[2]
freed = lambda: bool(Decoder.log) and Decoder.log[-1] == ("freed", 1, 0) and not os.path.exists(os.path.join(DATA, "decoder.try"))
silent = lambda ms=800: (lambda w: (advance(ms), len(Car.writes) == w)[1])((advance(100), len(Car.writes))[1])
stands = lambda ms=1000: (lambda n: (advance(ms), len(Gl.shown) == n)[1])((advance(300), len(Gl.shown))[1])
goes = lambda ms=4000: until(lambda n=len(Gl.shown): len(Gl.shown) > n + 20, ms)
sounds = lambda ms=9000: until(lambda w=len(Car.writes): len(Car.writes) > w + 40, ms)
settings = lambda: open(os.path.join(DATA, "settings.txt"), encoding="utf-8", newline="").read() if os.path.exists(os.path.join(DATA, "settings.txt")) else ""


def serve(**files):
    """the made-up Nextcloud, with a folder of our own things"""
    m = mock_nextcloud.start(); put(m, "/Trip", None); return m


def put(m, path, data): m.files[path] = mock_nextcloud.Node(open(data, "rb").read() if isinstance(data, str) else data, time.time() - 86400)


def signed_in(m, **more):
    """as after an earlier sign-in"""
    m.tokens.add("made-up-app-password")
    v = {"address": m.url, "token": "made-up-app-password", "user": mock_nextcloud.USER, "login": mock_nextcloud.LOGIN, "name": mock_nextcloud.NAME, "check_certificate": 1, "language": 0, "update_check": 0, "previews": 0, **more}
    open(os.path.join(DATA, "settings.txt"), "w", encoding="utf-8").write("".join("%s=%s\r\n" % x for x in v.items()) + "end=1\r\n")


def into(*names):
    """from the first page through folders and to the file"""
    check("the first page", until(lambda: sees("Files") and sees("Music"), 9000), screen()[:300]); advance(300)
    for n in ("Files", *names): open_it(n)
def open_it(n):
    if not until(lambda: sees(n), 9000): scroll_to(n)
    advance(400); tap_on(n)
def hold_it(n):
    """a finger kept on a card: its details"""
    if not until(lambda: sees(n), 9000): scroll_to(n)
    advance(400); x, y = map(int, where(n)); emit("finger(int,int,int)", 0, x, y); advance(900); emit("finger(int,int,int)", 1, x, y); advance(400)
def back(): tap(40, 100); advance(700)
def film_back(): tap(100, 250); advance(300); back()     # the first touch brings the controls back


def scroll_to(s):
    for _ in range(12):
        if sees(s): break
        emit("finger(int,int,int)", 0, 400, 700); [(advance(16), emit("finger(int,int,int)", 2, 400, 700 - 25 * i)) for i in range(1, 9)]; emit("finger(int,int,int)", 1, 400, 500); advance(1200)


def fine():
    if sees("The video was stopped"): tap_on("Cancel", True); advance(300)
def to_top():
    for _ in range(4): emit("finger(int,int,int)", 0, 400, 400); [(advance(16), emit("finger(int,int,int)", 2, 400, 400 + 40 * i)) for i in range(1, 9)]; emit("finger(int,int,int)", 1, 400, 720); advance(600)
def drive(on): tell_car(Car.hu, 2, *((3, 1) if on else (0, 0))); advance(400)
def take_sound(): Car.sound_free = False; tell_car(Car.listener, 6, 0)



# ---- signing in and looking round ----
def key(ch):
    if ch.isupper(): tap(84, 871)
    signs = ch not in "1234567890abcdefghijklmnopqrstuvwxyz.-/" and ch.lower() == ch
    if signs: tap_on("#+=", True)
    l = [x for x in letters() if x[0] == ch and x[1] == 1 and x[3] > 574]
    tap(int(l[-1][2]), int(l[-1][3]))
    if signs: tap_on("#+=", True)
def write(text):
    for ch in text: key(ch)
def connect(address):
    write(address); check("the address is typed on the screen's keys", sees(address.replace("https://", "")), screen()[:200]); tap_on("Connect", True)


UPDATE_LIST = re.search(r"(?m)^UpdateList\s*=\s*([^\s;]*)", open(os.path.join(HERE, "app.conf"), encoding="utf-8").read())      # empty or gone: the app does not ask


def story_first():
    """the first start: small, full, nothing goes online by itself"""
    start(3)
    check("the page knows its place", [props[k] for k in ("safeX", "safeY", "safeWidth", "safeHeight", "freeY")] == [8, 320, 748, 576, 499], props)
    check("small it asks for the full screen, and leaves OpenGL as it was", sees("Open full screen to sign in") and not Gl.blend and Gl.mix == (7, 7, 7, 7), screen())
    place(2); check("the tile has the app's name", "Senscloud" in tiles, tiles); place(3); advance(200); check("open, the name is taken back, as the app draws it itself", tiles[-1] == "" and sees("Senscloud"), (tiles, screen())); place(1); check("with another app in its place it is given again", tiles[-1] == "Senscloud", tiles); place(3); tap_on("Full screen", True); check("the button asks the unit for it", len(full_asked) == 1, full_asked)
    place(4); advance(10000); check("the address is asked for", sees("Address of your Nextcloud"), screen())
    if not (UPDATE_LIST and UPDATE_LIST[1]): check("nothing goes online before the user connects, not for an update either", not Net.calls and not Net.permits, Net.calls)
    check("the car has not been asked for its sound, nor the decoder opened", not Car.log and not Decoder.log and not Car.told)
    drive(1); check("while driving there is no keyboard", not sees("qwertyuiop"), screen()); drive(0); check("standing there is", sees("qwertyuiop"), screen())
    os.makedirs(STICK); advance(12000); logs = os.path.join(STICK, "Logs")
    check("the log goes to a stick with our folder", os.path.isdir(logs) and any(f.startswith("view-") for f in os.listdir(logs)), os.listdir(STICK))


def story_password():
    """by name and password: a wrong one, the right one; signing out gives the app password back"""
    m = serve(); start(4); connect(m.url); check("the way to the phone first", until(lambda: sees("Use a password"), 20000), screen()[:300] + the_log()[-900:]); tap_on("Use a password"); advance(300)
    write("anna"); tap_on("Password or app password"); tap(384, 340); advance(100); write("wrong"); tap_on("Sign in", True)
    check("a wrong password is told in words", until(lambda: sees("Wrong name or password"), 20000), screen()[:400] + the_log()[-600:]); check("and nothing is kept", not m.tokens and not re.search(r"token=\S", settings()), settings()[:300])
    tap(384, 340); [tap(666, 871) for _ in range(5)]; write(mock_nextcloud.PASSWORD); tap_on("Sign in", True)
    check("the right one: the first page", until(lambda: sees("Files") and sees("Calendar"), 20000), screen()[:400] + the_log()[-900:])
    kept = re.search(r"token=(\S*)", settings())[1]
    check("an app password is kept, not the password", kept in m.tokens and mock_nextcloud.PASSWORD not in settings(), settings()[:300])
    check("leave was asked for names and this port only", Net.permits - {(17, 53)} == {(6, m.port)}, Net.permits)
    tap(710, 104); check("the settings", until(lambda: sees("Language"), 5000), screen()); scroll_to("Sign out"); tap_on("Sign out", True); advance(500); check("it asks", sees("Sign out?"), screen()); tap_on("Sign out", True)
    check("signed out: the app password is void on the server and gone here", until(lambda: not m.tokens, 20000) and until(lambda: kept not in settings(), 5000) and until(lambda: sees("Address of your Nextcloud"), 5000), (m.tokens, screen()[:300]))
    check("nothing private is in the log", not [w for w in (kept, "127.0.0.1", "anna", mock_nextcloud.PASSWORD, "Vinter") if w in the_log()])


def story_flow():
    """by phone: the code, the grant; the login is kept; a session the server ends"""
    m = serve(); start(4); connect(m.url); check("a code to scan", until(lambda: sees("Scan this with your phone"), 20000) and Gl.shapes > 1500, screen()[:300] + the_log()[-900:])
    advance(4000); check("it waits", sees("Scan this") and not m.tokens); urllib.request.urlopen(m.approve).read()
    check("allowed on the phone: the first page comes", until(lambda: sees("Files") and sees("Calendar"), 20000), screen()[:300] + the_log()[-900:]); kept = re.search(r"token=(\S*)", settings())[1]
    check("the login is kept for the next start", kept in m.tokens and len(kept) > 20, settings()[:200])
    check("the server was registered with the unit's network framework before the first connection", [c[0] for c in Net.calls][:4] == ["register", "control", "socket", "connect"] and Net.calls[0][1] == "http://127.0.0.1:%d/" % m.port, Net.calls[:4])
    advance(30000); check("with nothing to fetch the registration is given back", [c for c in Net.calls if c[0] == "control"][-1] == ("control", 1), Net.calls[-3:])
    log = the_log(); check("the log has the requests, without who, where and what", "[http]" in log and not [w for w in (kept, "127.0.0.1", "anna", "Anna") if w in log], log[-900:])
    m.tokens.clear(); tap_on("Files"); check("a session that the server has ended is told, and one can sign in again", until(lambda: sees("session has expired"), 20000), screen()[:400])


def story_pdf():
    """a PDF from the server: MuPDF in the program for the unit, with its own small C library"""
    m = serve(); signed_in(m); photo = mock_nextcloud.picture("p1.jpg", 1600, 1200, 1); files = {"Book.pdf": pdfs.book(5, (1600, 1200, photo)), "Colours.pdf": pdfs.colours(12, junk=3 << 20), "Shut.pdf": pdfs.locked(), "Torn.pdf": pdfs.insurance()[:900]}
    for k, v in files.items(): m.files["/Papers/" + k] = mock_nextcloud.Node(v, time.time() - 86400, 0)
    m.files["/Papers"] = mock_nextcloud.Node(None, time.time() - 86400, 0); start(4); into("Papers")
    def like(c, k): return all(abs(a - b) <= 2 for a, b in zip(c, (17 * k, 0, 128)))
    def drawn(): return len(re.findall(r"a page: drawn", the_log()))
    open_it("Colours"); check("a PDF opens", until(lambda: drawn() >= 2, 60000), (screen(), the_log()[-600:])); advance(500); w, h, _, middle = Gl.pages[0]; check("its first page has its size and colour", (w, h) == (1024, 768) and like(middle, 0), Gl.pages[:3]); check("the second is fetched ahead", like(Gl.pages[1][3], 1), Gl.pages[:3])
    def swipe(): emit("finger(int,int,int)", 0, 650, 500); [(advance(16), emit("finger(int,int,int)", 2, 650 - 50 * i, 500)) for i in range(1, 9)]; emit("finger(int,int,int)", 1, 250, 500); advance(700)
    n = drawn(); swipe(); check("a swipe leafs on", until(lambda: drawn() > n, 60000), the_log()[-500:]); check("the third is the third", like(Gl.pages[2][3], 2), Gl.pages[:4]); drive(1); check("closed while driving", sees("Not while driving"), screen()); drive(0); tap(40, 100); advance(900)
    n = drawn(); open_it("Book"); check("one with letters, curves and a photo", until(lambda: drawn() > n + 1, 120000), the_log()[-700:]); tap(384, 450); advance(80); tap(384, 450); advance(1200); check("larger: the part on the screen anew", until(lambda: Gl.pages[-1][0] > 700 and Gl.pages[-1][:2] != Gl.pages[-2][:2], 60000), Gl.pages[-3:])
    print("      ", re.findall(r"\[pdf\] a page: [^\n]*", the_log())); tap(384, 450); advance(500); tap(40, 100); advance(500); back() if not sees("Shut") else None; open_it("Shut") if sees("Shut") else None; check("one with a password says so", until(lambda: sees("protected with a password"), 20000), (screen(), the_log()[-500:])); back(); open_it("Torn"); check("half of one: shown or told, and nothing hangs", until(lambda: sees("damaged") or drawn() > n + 3, 40000), (screen(), the_log()[-500:])); back(); advance(1500)
    check("all of it is given back", until(lambda: not [t for t in threads if t.name == "pdf"], 9000), [t.name for t in threads]); check("its names are not in the log", not [k for k in ("Colours", "Book", "Papers", "Shut") if k in the_log()])


def story_browse():
    """folders, a text, pictures, the calendar; what is closed while driving"""
    m = serve(); signed_in(m, previews=1); start(4); check("the first page with its previews", until(lambda: sees("Files") and len(Gl.tex) > 3, 20000), (len(Gl.tex), screen()[:300]))
    check("nothing on the way failed", not re.search(r": (401|5\d\d) after", the_log()), the_log()[-900:]); open_it("Files"); open_it("Bilar"); check("a folder with letters of its own", until(lambda: sees("däcktryck.txt"), 9000), screen())
    tap_on("däcktryck"); check("a text", until(lambda: sees("Fram2,4bar"), 9000), screen()); drive(1); check("closed while driving", sees("Not while driving") and not sees("Fram2,4bar"), screen()); drive(0); check("and open again", sees("Fram2,4bar"), screen())
    back(); back(); open_it("Many files"); check("a folder with 700 files", until(lambda: sees("file 1.txt"), 9000), screen()); back(); back(); tap_on("Photos"); check("the photos", until(lambda: len(Gl.tex) > 10, 20000), len(Gl.tex)); back()
    open_it("Calendar"); check("the calendar", until(lambda: sees("Car service") and sees("Ziua Ioanei"), 9000), screen())
    check("in the car's own time, two hours before UTC", sees(time.strftime("%H:00", time.gmtime(int(STARTED) + 2 * 3600 + 7200))), (screen(), time.strftime("%H:00", time.gmtime(int(STARTED) + 4 * 3600))))


def story_tls():
    """https by name, with a certificate that is known and with ones that are not"""
    m = serve(); use = tls_front({"own": 0, "good": 1}, m.port); start(4); connect("https://cloud.test")
    check("a certificate of nobody known is refused, in words", until(lambda: sees("certificate is not trusted"), 20000) and not m.seen, screen()[:400] + the_log()[-600:])
    use[0] = "other"; tap_on("Connect", True); advance(500); check("one for another address, too", until(lambda: sees("for a different address"), 20000) and not m.seen, screen()[:400])
    use[0] = "own"; tap_on("Validate"); advance(200); tap_on("Connect", True); check("and connects", until(lambda: sees("Use a password"), 20000), screen()[:300])
    tap_on("Other server"); advance(300); tap_on("Validate"); use[0] = "good"; advance(9000); tap_on("Connect", True); check("with a known one", until(lambda: sees("Use a password"), 20000), screen()[:300] + the_log()[-900:]); urllib.request.urlopen(m.approve).read()
    check("signed in", until(lambda: sees("Files") and sees("Calendar"), 20000), screen()[:300])
    check("port 443 as the unit knows it", ("register", "https://cloud.test:443/") in Net.calls and (6, 443) in Net.permits and "certificate checked" in the_log(), Net.calls[:5])
    into("Films"); open_it("Moov last"); check("a film over https", until(lambda: len(Gl.shown) > 60, 20000), the_log()[-1500:]); film_back()


def pump(a, b):
    try:
        while True:
            x = a.recv(65536)
            if not x: break
            b.sendall(x)
    except OSError: pass
    for s in (a, b):
        try: s.shutdown(socket.SHUT_RDWR)
        except OSError: pass


def tls_front(names, port):
    """https in front of the server, with certificates of an authority of our own; which one is used can be changed"""
    d = os.path.join(OUT, "certificates"); os.makedirs(d); sh = lambda *a: subprocess.run(["openssl", *a], cwd=d, check=True, capture_output=True); names = {**names, "other": 1}
    sh("req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", "ca.key", "-out", "ca.crt", "-days", "3000", "-subj", "/CN=Test", "-not_before", "20260101000000Z", "-not_after", "20330101000000Z")
    for n, ca in names.items():
        host = "elsewhere.test" if n == "other" else "cloud.test"
        open(d + "/ext", "w").write("subjectAltName=DNS:" + host); sh("req", "-newkey", "rsa:2048", "-nodes", "-keyout", n + ".key", "-out", n + ".csr", "-subj", "/CN=" + host)
        sh("x509", "-req", "-in", n + ".csr", "-extfile", "ext", "-out", n + ".crt", *(["-CA", "ca.crt", "-CAkey", "ca.key", "-CAcreateserial"] if ca else ["-signkey", n + ".key"]), "-not_before", "20260101000000Z", "-not_after", "20330101000000Z")
    shutil.copy(d + "/ca.crt", os.path.join(UNIT, "HDD3", "Qt", "0x000000c5", "app", "content", "cacert.pem"))
    listen = socket.socket(); listen.bind(("127.0.0.1", 0)); listen.listen(20); use = [next(iter(names))]

    def one(c):
        try:
            x = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); x.load_cert_chain("%s/%s.crt" % (d, use[0]), "%s/%s.key" % (d, use[0])); c = x.wrap_socket(c, server_side=True); s = socket.create_connection(("127.0.0.1", port))
        except OSError: return
        threading.Thread(target=pump, args=(c, s), daemon=True).start(); pump(s, c)

    def accept():
        while True: threading.Thread(target=one, args=(listen.accept()[0],), daemon=True).start()
    threading.Thread(target=accept, daemon=True).start(); Net.https = listen.getsockname()[1]
    return use


# ---- music ----
TONES = ("-metadata", "artist=The Test Tones", "-metadata", "album=Noise Floor")
def songs(m):
    """four songs of noise, each in another format"""
    out = {}
    for k, (name, secs, how) in enumerate((("1 Wave.wav", 20, ["-c:a", "pcm_s16le"]), ("2 Flat.flac", 9, ["-c:a", "flac"]), ("3 Press.mp3", 9, ["-b:a", "256k", "-id3v2_version", "3"]), ("4 Four.m4a", 9, ["-c:a", "aac", "-aac_pns", "0", "-b:a", "192k"]))):
        out[k] = made(name, *noise(secs, 11 + k), "-ac", "2", *how, "-metadata", "title=%s song" % ("First", "Second", "Third", "Fourth")[k], *TONES); put(m, "/Trip/" + name, out[k])
    return [pcm_of(p) for p in out.values()]


def played(pcm, since, until_=None):
    """(how many ms of this song were heard, its first and last ms, the largest gap in it)"""
    w = Car.writes[since:until_]; at, spots = None, []
    for _, d in w:
        s = array.array("h", d); near = lambda k: 0 <= k and 2 * k + 960 <= len(pcm) and all(abs(s[i] - pcm[2 * k + i]) <= NEAR for i in range(0, 960, 7))
        if at is None or not near(at):
            if not any(s): continue
            at = spot_in(s, pcm)
            if at is None: continue
        spots.append(at); at += 480
    if not spots: return 0, 0, 0, 0
    return len(spots) * 10, spots[0] // 48, (spots[-1] + 480) // 48, max([0] + [(b - a - 480) // 48 for a, b in zip(spots, spots[1:])])


def story_music():
    """songs in four formats, sample by sample; one after the other; seeking, repeat, shuffle; a broken one; a connection that is cut"""
    m = serve(); pcm = songs(m); signed_in(m); start(4); into("Trip"); w = len(Car.writes); open_it("1 Wave"); check("a song plays, without the video decoder", sounds(15000) and not Decoder.log, the_log()[-1500:])
    check("its title, artist and album are on the screen", until(lambda: sees("First song") and sees("The Test Tones"), 3000), screen())
    check("the next one is fetched while it plays", until(lambda: any("Flat" in a for a, *_ in Net.asked), 9000), Net.asked)
    tap(BAR_LEFT + BAR_WIDTH * 17 // 20, SONG_BAR); advance(300); a = len(Car.writes); check("the bar: on from there", until(lambda: len(Car.writes) > a + 50, 5000)); n, first, last, gap = played(pcm[0], a + 20, a + 50); check("at %.1f s, the very samples of the file" % (first / 1000), n == 300 and abs(first - 17000) < 700 and not gap, (n, first, last, gap))
    until(lambda: len(starts()) >= 3 and sees("Second song"), 9000); b = len(Car.writes); check("then the next one by itself", starts()[-1][2:] == ("0", "2", "4"), starts())
    check("and the next, and the last", until(lambda: len(starts()) >= 4 and sees("Third song"), 15000) and until(lambda: len(starts()) >= 5 and sees("Fourth song"), 15000), (starts(), screen())); until(lambda: "read to the end" in the_log() and silent(600), 20000)
    for k, name, most in ((1, "FLAC", 0), (2, "MP3", 60), (3, "M4A", 60)):
        n, first, last, gap = played(pcm[k], b - 60); check("%s: heard from %d to %d ms of 9000, no sample missing between" % (name, first, last), n >= 8800 and first <= most and last >= 8900 and not gap, (n, first, last, gap))
    check("at the end of the list it stops, and shows play", silent() and starts()[-1][3] == "4", starts())
    check("and the list is there again", sees("4 Four"), screen()); open_it("4 Four"); check("the last one again", sounds()); tap(*SONG_NEXT); advance(1000); check("there is none after it", starts()[-1][3] == "4", starts())
    check("the car's previous button, soon after the start: the one before", car_button(PREV) == 1 and until(lambda: starts()[-1][2:4] == ("0", "3"), 5000), starts()); advance(7000)
    n = len(starts()); car_button(PREV); check("later: the same one from its beginning", until(lambda: len(starts()) > n, 5000) and starts()[-1][2:4] == ("0", "3"), starts()); sounds()
    car_button(PLAY); check("the car's play button pauses", silent()); a = len(Car.writes); car_button(PLAY); check("and goes on", sounds()); x, y = played(pcm[2], a - 1, a), played(pcm[2], a, a + 20)
    check("just where it was: %d ms after %d" % (y[1], x[2]), y[0] == 200 and 0 <= x[2] - y[1] <= 120, (x, y))
    n = len(Car.writes); car_button(PLAY, (6,), 1); advance(400); check("a button that is held does not count again", len(Car.writes) > n + 20); car_button(PLAY, (7,)); check("a press of which only the end is told does", silent()); car_button(PLAY, (7,)); check("each time", sounds())
    check("another key is not for the app", car_button(0x01000013) == 0)
    tap(*SONG_BACK); advance(1500); check("10 s back: from the beginning", starts()[-1][2] == "0", starts())
    print("---- repeat and shuffle"); tap(566, 874); advance(200); check("repeat all", sees("Repeat all"), screen()); n = len(starts()); car_button(NEXT); until(lambda: len(starts()) > n, 5000); sounds(); car_button(NEXT); check("round to the first", until(lambda: starts()[-1][3] == "1", 5000), starts()); sounds()
    tap(566, 874); advance(200); check("repeat one", sees("Repeat one"), screen()); car_button(NEXT); check("next goes on all the same", until(lambda: starts()[-1][3] == "2", 5000), starts()); n = len(starts()); check("but at its end it comes again", until(lambda: len(starts()) > n, 15000) and starts()[-1][2:4] == ("0", "2"), starts()); tap(566, 874); advance(200); check("repeat off", sees("Repeat off"), screen())
    tap(197, 874); advance(300); sounds(); seen = {re.search(r"(First|Second|Third|Fourth) ?song", screen())[1]}; titles = lambda: re.search(r"(First|Second|Third|Fourth) ?song", screen())
    for _ in range(3): n = len(starts()); car_button(NEXT); until(lambda: len(starts()) > n and titles(), 5000); until(lambda: titles() and titles()[1] not in seen, 4000); seen.add(titles()[1])
    check("shuffled, each comes once", len(seen) == 4, (seen, starts())); n = len(starts()); car_button(NEXT); advance(800); check("and then it ends", len(starts()) == n, starts()); tap(197, 874); advance(300)
    print("---- a cut connection"); back(); m.faults.update(cut=700000, only="1 Wave", times=1); put(m, "/Trip/1 Wave.wav", os.path.join(MEDIA, "1 Wave.wav")); [back() for _ in range(1)]; open_it("Trip"); advance(1500); n = len(Net.asked); w = len(Car.writes); open_it("1 Wave"); until(lambda: len(starts()) and sounds(), 9000)
    check("it is asked for again from where it broke", until(lambda: len([x for x in Net.asked[n:] if "1%20Wave" in x[0]]) >= 2, 20000) and [x[1] for x in Net.asked[n:] if "1%20Wave" in x[0]][1] > 600000, Net.asked[n:]); until(lambda: sees("Second song"), 30000)
    x = played(pcm[0], w); check("and not a sample is missing: %d ms, largest gap %d ms" % (x[0], x[3]), x[0] >= 19800 and not x[3], x)


def story_badsongs():
    """broken and gone files, a server that fails, a login that ends"""
    m = serve(); good = made("2 Flat.flac", *noise(9, 12), "-ac", "2", "-c:a", "flac")
    for k in range(1, 9): put(m, "/Trip/%d.mp3" % k if k != 2 else "/Trip/2.flac", good if k == 2 else b"\0" * 40000 if k % 2 else b"RIFF" + os.urandom(3000))
    signed_in(m); start(4); into("Trip"); open_it("1.mp3"); check("a broken song is told, and the next one plays", until(lambda: sees("cannot be played"), 9000) and sounds(15000) and starts()[-1][3] == "2", (starts(), screen(), the_log()[-900:]))
    advance(10000); check("the message goes", until(lambda: True, 100)); check("three broken ones in a row: it stops, and says so", until(lambda: starts()[-1][3] == "5" and silent(2000), 30000) and "it cannot be played" in the_log(), (starts(), screen()))
    n = len(starts()); advance(5000); check("and stays so", len(starts()) == n and until(lambda: "songs" in screen() or "cannot" in screen(), 1000), screen())
    back(); m.faults.update(fail=503, only="2.flac"); put(m, "/Trip/2.flac", good); back(); open_it("Trip"); advance(1500); open_it("2.flac"); check("a server that fails: it says so, and tries again", until(lambda: sees("503"), 30000), (screen(), the_log()[-900:]))
    m.faults.clear(); check("and plays when it is back", sounds(60000), the_log()[-900:]); m.files.pop("/Trip/3.mp3"); tap(710, 104); advance(300)
    m.tokens.clear(); check("without a login the music ends", until(lambda: silent(1500), 30000), the_log()[-600:])


# ---- films ----
def check_film(name, times, pcm, n, a, skipped=0):
    end = until(lambda: "read to the end" in the_log()[a:] and freed(), 30000); advance(800); got = [ms for _, ms in Gl.shown[n:]]
    check("%s: every picture but the decoder's last two is shown, once and in order: %d of %d" % (name, len(got), len(times)), end and len(got) >= len(times) - 3 and all(abs(x - y) <= 1 for x, y in zip(got, times)), (len(got), got[:6], times[:6], the_log()[-700:]))
    if pcm: late = sync(0, pcm, n + 1); check("each with its sound: %.0f to %.0f ms after it" % (min(late or [999]), max(late or [999])), len(late) > len(got) - 14 and min(late) > -5 and max(late) < 35, late[:20])
    check("no picture was left out, and the decoder is given back", left_out() and freed(), the_log().rpartition("[player] at")[2][:300])


def story_direct():
    """films as they are: the tables at the end and at the beginning; pause, seek, the small place, the buttons"""
    m = serve(); plain, bframes = film("last.mp4", extra=("-bf", "0")), film("first.mp4", extra=("-bf", "3", "-movflags", "+faststart")); put(m, "/Trip/Last.mp4", plain); put(m, "/Trip/First.mp4", bframes)
    signed_in(m); start(4); check("the unit has a decoder, and that is known", "a decoder for films: there" in the_log()); into("Trip"); Decoder.no_times = 1; a = len(the_log()); open_it("Last.mp4"); check("it begins", until(lambda: len(Gl.shown) > 3, 9000), the_log()[-1500:])
    l, t, _, _, r_, _, _, _, _, b = Gl.size[:10]; check("the picture fills the width, in the middle", (round(l), round(r_)) == (10, 758) and abs((t + b) / 2 - 484) < 1 and abs((r_ - l) / (b - t) - 736 / 416) < .01, Gl.size)
    check_film("tables at the end, a decoder that tells no times", times_of(plain), pcm_of(plain), 0, a); Decoder.no_times = 0
    print("---- B-pictures"); n, a = len(Gl.shown), len(the_log()); open_it("First.mp4"); check_film("tables first", times_of(bframes), pcm_of(bframes), n, a); pcm = pcm_of(bframes)
    print("---- pause and seek"); check("at its end the list is there again", sees("Last.mp4"), screen()); open_it("First.mp4"); check("once more: from the start", goes(9000) and starts()[-1][2] == "0", starts()); advance(3600); check("the buttons have gone", Gl.shapes == 0, Gl.shapes); n = Gl.calls["glDrawArrays"]; advance(1000); check("only the picture is drawn then, at the pace of the screen", 50 <= Gl.calls["glDrawArrays"] - n <= 62, Gl.calls["glDrawArrays"] - n)
    tap(*MIDDLE); check("the first touch only brings them back", not stands(400)); tap(*MIDDLE); check("the second one pauses: picture and sound stand", stands() and silent()); w, n = len(Car.writes), len(Gl.shown); tap(*MIDDLE); check("and goes on", goes()); late = sync(0, pcm, n); check("still with its sound", late and min(late) > -5 and max(late) < 35, late[:9])
    tap(100, 250); tap(*MIDDLE); advance(300); n = len(Gl.shown); tap(BAR_LEFT + BAR_WIDTH * 3 // 8, FILM_BAR); check("the bar: on from there", until(lambda: len(Gl.shown) > n + 20, 9000), the_log()[-900:]); at = int(starts()[-1][2])
    got = [ms for _, ms in Gl.shown[n:]]; check("at %d ms, wanted %d: the first picture is of that time, not of the last whole one before" % (got[1], at), abs(at - 3000) < 200 and -45 <= got[1] - at <= 90 and got[1:] == sorted(got[1:]), (at, got[:6])); late = sync(0, pcm, n + 2); check("with its sound: %.0f to %.0f ms" % (min(late or [99]), max(late or [99])), len(late) > 10 and min(late) > -5 and max(late) < 35, late[:9])
    asked = [x for x in Net.asked if "First.mp4" in x[0]]; check("what is there already is not fetched again", len(asked) <= 2, asked)
    check("the car's play button pauses the film", car_button(PLAY) == 1 and stands()); car_button(PLAY); goes(); place(3); check("made small it goes on", goes() and Gl.size[0] > 8 and round(Gl.size[1]) == 499 and round(Gl.size[13]) == 896, Gl.size); place(4)
    print("---- leaving")
    for ms in (0, 30, 150, 400, 900, 2500):
        if not sees("First.mp4") or sees("+30"): film_back()
        place(4); advance(200); open_it("First.mp4"); advance(ms); place(2); advance(1500); o, f, w = Decoder.log.count(("opened",)), sum(x[0] == "freed" for x in Decoder.log), len(Car.writes); advance(400)
        check("left %4d ms after play: decoder given back, silent" % ms, o == f and len(Car.writes) == w and freed(), (o, f, Decoder.log[-4:])); place(4); advance(200); check("the page is there", sees("First.mp4"), screen()); back() if sees("+30") or not sees("Last.mp4") else None


def story_films():
    """the films of phones and cameras in the made-up Nextcloud: turned, silent, broken, others that need the server"""
    m = serve(); signed_in(m); mock = lambda k: os.path.join(mock_nextcloud.MEDIA, k); start(4); into("Films"); open_it("Phone"); check("a phone's film held upright", until(lambda: len(Gl.shown) > 20, 9000), the_log()[-1500:])
    v = [Gl.size[i:i + 4] for i in range(0, 16, 4)]; w, h = max(x[0] for x in v) - min(x[0] for x in v), max(x[1] for x in v) - min(x[1] for x in v); check("is shown upright: %d x %d" % (w, h), abs(w / h - 360 / 640) < .01 and "turned by 90" in the_log(), v)
    top = sorted(v, key=lambda x: (x[1], x[0]))[:2]; check("turned clockwise: the picture's lower left corner is at the top left", top[0][2:] == (0, 1) or (top[0][2] < .01 and top[0][3] > .9), v)
    film_back(); n, a = len(Gl.shown), len(the_log()); open_it("No sound"); check_film("without sound", times_of(mock("f-silent.mp4")), None, n, a); d = [t - ms for t, ms in Gl.shown[n + 5:]]; check("evenly, by the ticks (within %.0f ms)" % (max(d) - min(d)), max(d) - min(d) < 25)
    n, a = len(Gl.shown), len(the_log()); open_it("B-frames"); check_film("High profile, B-pictures", times_of(mock("f-b.mp4")), None, n, a)
    print("---- through the server: MP4 in fragments")
    def by_server(name, long, first=0):
        n, w, a = len(Gl.shown), len(Car.writes), len(the_log()); open_it(name); check("%s: the server makes it anew" % name, until(lambda: len(Gl.shown) > n + 10, 30000) and "through the server's transcoder" in the_log()[a:], (screen(), the_log()[-1500:]))
        until(lambda: "read to the end" in the_log()[a:] and freed(), 40000); advance(600); got = [ms for _, ms in Gl.shown[n:]]; step = [y - x for x, y in zip(got, got[1:])]
        check("%d pictures, none missing between %d and %d ms" % (len(got), got[0], got[-1]), got[0] - first < 100 and got[-1] - first > long - 200 and step and min(step) > 0 and max(step) <= 67, (got[:5], got[-5:], [s for s in step if s > 50][:5], the_log()[-900:]))
        check("with sound, and the decoder given back", len(Car.writes) - w > long / 10 - 40 and freed() and left_out(), (len(Car.writes) - w, Decoder.log[-1:], the_log().rpartition("[player] at")[2][:200]))
    by_server("HEVC", 8000); by_server("Film.mkv", 8000)
    open_it("Film.mkv"); check("again", goes(20000)); n, k = len(Gl.shown), len(Net.asked); tap(100, 250); tap(BAR_LEFT + BAR_WIDTH * 5 // 8, FILM_BAR); check("seeking: on from there", until(lambda: len(Gl.shown) > n + 25, 20000), the_log()[-900:]); got = [ms for _, ms in Gl.shown[n + 1:]]; at = int(starts()[-1][2]); check("at the right time: %d ms wanted" % at, abs(at - 5000) < 300 and "0:0" in screen(), (at, got[:4]))
    part = [x[0] for x in Net.asked[k:] if "m4s" in x[0] and "init" not in x[0]]; check("only from the part it is in", part and "-000001." in part[0] or "-000002." in part[0], part[:3]); film_back()
    print("---- MPEG-TS, as old servers give it"); m.faults["vod"] = 2; by_server("Film.mkv", 8000, 1400); m.faults.pop("vod"); n = len(Decoder.log); open_it("Broken"); check("a broken file: in words, and no harm", until(lambda: sees("cannot be played") or sees("damaged") or sees("server"), 30000) and silent(), (screen(), the_log()[-900:]))


def story_fullhd():
    """the largest picture there may be, 1920 x 1088, and what it takes of the memory"""
    m = serve(); f = film("hd.mp4", 5, "1920x1088", 25, ("-bf", "2", "-b:v", "6M")); put(m, "/Trip/HD.mp4", f); signed_in(m); start(4); into("Trip"); n, a = len(Gl.shown), len(the_log()); open_it("HD.mp4"); check_film("1920 x 1088", times_of(f), pcm_of(f), n, a); place(2); advance(3000); check("no memory was refused", "no memory" not in the_log() and "gives only" not in the_log())


def story_noserver():
    """a server without the transcoder: what cannot be played is told, with the reason; a unit without the decoder"""
    m = serve(); m.faults["vod"] = 0; missing.add("libomxr_core.dll") if CPU == "A9" else None; signed_in(m); put(m, "/Trip/Big.mp4", film("big.mp4", 2, "2560x1440")); put(m, "/Trip/Ten.mp4", film("ten.mp4", 2, extra=("-pix_fmt", "yuv420p10le"))); start(4); advance(3000)
    into("Films")
    if CPU == "A9":
        open_it("Moov last"); check("without the decoder: a note in place of play", until(lambda: sees("no video decoder"), 5000) and not Decoder.log and not starts(), screen()); back(); back(); open_it("Music"); open_it("Night drive"); check("music works, M4A too", sounds(15000), the_log()[-900:]); return
    open_it("HEVC"); advance(6000); check("HEVC: the reason", sees("HEVC") and (sees("Memories") or sees("server")) and not Decoder.log, (screen(), the_log()[-600:])); back(); open_it("Film.mkv"); advance(3000); check("MKV: too", sees("Memories") and not Decoder.log, screen()); back()
    open_it("Broken"); check("broken", until(lambda: sees("damaged") or sees("cannot be played"), 9000) and not Decoder.log, (screen(), the_log()[-600:])); back(); back(); open_it("Trip"); open_it("Big.mp4"); check("too large a picture", until(lambda: sees("more pixels"), 9000) and not Decoder.log, (screen(), the_log()[-600:])); back()
    open_it("Ten.mp4"); check("ten bits a colour", until(lambda: sees("10 bit"), 9000) and not Decoder.log, (screen(), the_log()[-600:])); back()
    Car.memory = 1 << 20; print("---- too little memory"); back(); open_it("Films"); open_it("Moov last"); check("without memory it says so", until(lambda: sees("memory"), 9000) and not Decoder.log, (screen(), the_log()[-600:]))


def story_moving():
    """a film only while parked, or when a passenger says so for this one time; music goes on"""
    m = serve(); songs(m); put(m, "/Trip/Film.mp4", film("last.mp4", extra=("-bf", "0"))); signed_in(m); start(4); into("Trip"); open_it("Film.mp4"); check("parked it plays", until(lambda: len(Gl.shown) > 40, 9000)); drive(1); advance(800)
    n = len(Gl.shown); advance(600); check("the car moves: the film ends, silent, and the decoder is given back", len(Gl.shown) == n and silent() and freed() and "a film ends: the car moves" in the_log(), (Decoder.log[-1], the_log()[-500:])); check("and the screen says why", sees("The video was stopped") and sees("must not watch"), screen()); o = Decoder.log.count(("opened",))
    tap(*MIDDLE); advance(800); car_button(PLAY); advance(800); car_button(PLAY); advance(1500); check("no button starts it again", Decoder.log.count(("opened",)) == o and len(Gl.shown) == n, the_log()[-500:])
    if not sees("Film.mp4") or sees("+30"): back()
    tap_on("Film.mp4") if sees("Film.mp4") else None; advance(1500); check("nor does the list", Decoder.log.count(("opened",)) == o and len(Gl.shown) == n, screen()); drive(0); advance(3000); check("standing again it does not go on by itself", len(Gl.shown) == n)
    drive(1); advance(500)
    if sees("Cancel"): tap_on("Cancel", True); advance(300)
    hold_it("Film.mp4"); tap_on("I am a passenger"); check("a passenger is asked, with a warning", sees("Only for passengers") and sees("must not watch"), (screen(), the_log()[-1500:])); advance(400); n = len(Gl.shown); tap(*map(int, where("I am a passenger", True))); check("then it plays on the road, for this once", until(lambda: len(Gl.shown) > n + 40, 9000) and "for this film only" in the_log(), (screen(), the_log()[-600:]))
    film_back(); advance(800); check("closed, it is over", silent() and freed()); n = len(Gl.shown); tap_on("Film.mp4"); advance(1500); check("and the next time it is asked anew", len(Gl.shown) == n and sees("I am a passenger"), screen()); back(); drive(0); advance(500)
    fine(); open_it("1 Wave"); check("a song", sounds()); drive(1); w = len(Car.writes); advance(3000); check("goes on on the road", len(Car.writes) > w + 280, len(Car.writes) - w); car_button(NEXT); check("the car's buttons work", until(lambda: starts()[-1][3] == "2", 5000), starts()); sounds(); place(2); w = len(Car.writes); advance(3000); check("the app is left: it goes on", len(Car.writes) > w + 280, len(Car.writes) - w)
    if CPU == "A9": back(); back()


# ---- the car ----
def story_sound():
    """another source takes the sound, with a film, a song, a pause, and nothing; the car gives it back; it refuses it"""
    m = serve(); pcm = songs(m); f = film("last.mp4", extra=("-bf", "0")); put(m, "/Trip/Film.mp4", f); signed_in(m); start(4); into("Trip"); open_it("Film.mp4"); until(lambda: len(Gl.shown) > 40, 9000); take_sound(); t = now; advance(300)
    check("silent at once, and the car is told", Car.log[-1][0] == "close" and Car.log[-1][1] - t < 30 and Car.told == 1, (Car.log, Car.told, t)); check("the film waits, and says so", stands() and sees("another source") or sees("taken"), screen())
    Car.sound_free = True; n = len(Gl.shown); tell_car(Car.listener, 4, 1); advance(200); check("the car gives it back: it goes on by itself", goes(), the_log()[-600:]); late = sync(0, pcm_of(f), n); check("still with its sound: %.0f to %.0f ms after it" % (min(late or [99]), max(late or [99])), len(late) > 10 and min(late) > -5 and max(late) < 35, late[:9])
    tap(100, 250); tap(*MIDDLE); check("paused by the user", stands()); told = Car.told; take_sound(); advance(300); check("taken while nothing plays: the car is told all the same, once", Car.told == told + 1, (told, Car.told)); Car.sound_free = True; tell_car(Car.listener, 4, 1); advance(500); check("what the user paused stays so when the sound comes back", stands() and silent())
    take_sound(); advance(300); w = len(Car.writes); tap(*MIDDLE); advance(350); check("the first question is refused: no sound yet", len(Car.writes) == w); Car.sound_free = True; check("it is asked again, and the film has its sound", until(lambda: len(Car.writes) > w + 50, 3000) and "no sound: the ticks" not in the_log(), the_log()[-500:]); film_back(); advance(1000)
    print("---- a song"); open_it("1 Wave"); sounds(); take_sound(); advance(300); check("a song waits", silent()); drive(1); Car.sound_free = True; tell_car(Car.listener, 4, 1); check("and goes on when the sound comes back, also on the road", sounds(3000), the_log()[-500:]); drive(0)
    print("---- a film and the road"); back() if not sees("Film.mp4") else None; open_it("Film.mp4"); goes(9000); take_sound(); advance(300); drive(1); n = len(Gl.shown); Car.sound_free = True; tell_car(Car.listener, 4, 1); advance(1500); check("a film never goes on by itself on the road", len(Gl.shown) == n and freed(), the_log()[-500:]); drive(0); advance(1500); check("nor when it ends", len(Gl.shown) == n); fine()
    print("---- the car gives no sound at all"); Car.sound_free = False; tell_car(Car.listener, 6, 0); back() if not sees("Film.mp4") or sees("+30") else None; n, w = len(Gl.shown), len(Car.writes); open_it("Film.mp4"); check("a film's pictures come all the same", until(lambda: len(Gl.shown) > n + 60, 15000), the_log()[-600:]); d = [t - ms for t, ms in Gl.shown[n + 20:]]; check("evenly, by the ticks (within %.0f ms)" % (max(d) - min(d)), max(d) - min(d) < 25)
    tap(100, 250); advance(300); check("nothing is played, and the screen says why", len(Car.writes) == w and sees("not allowing audio"), screen()); film_back(); open_it("1 Wave"); advance(4000); check("a song says so, and waits", len(Car.writes) == w and sees("not allowing audio"), screen())


def story_noback():
    """without the "given back" of the car: the listener is only told that it was lost"""
    m = serve(); songs(m); signed_in(m); start(4); into("Trip"); open_it("1 Wave"); sounds(); take_sound(); advance(20000); check("it waits, as long as it takes", silent() and sees("source"), screen()); Car.sound_free = True; tap(*SONG_PLAY); check("play takes it back", sounds(3000))


def unit_memory(name, n):
    """as the unit makes it: its size first, then what a program gets to see. Returns the address of that"""
    a = shared[name] = alloc(n + 4); w32(a, n); return a + 4


def car_says(word, slow=0):
    """HMIManager calls a function of the car's own Android Auto: written word by word over the call before; the memory keeps it"""
    a = shared["UI_FUNCDB_QUEUE_FUNCTION_00"] + 4
    for i, v in enumerate((0x210000, word)): w32(a + 16 + 4 * i, v); advance(slow)


def story_reversing():
    """the reversing camera comes up while a film plays: it waits, and goes on when the camera is gone. After Senstream's PR 59"""
    info = unit_memory("UI_FUNCDB_SHAREDINFO_MEMORY", 0x43C4); wput(info + 0x88, "ANDROIDAUTO"); w32(info + 0x80, 1)
    q = unit_memory("UI_FUNCDB_QUEUE_FUNCTION_00", 0x2010); w32(q, 0x2000); w32(q + 16, 0x210000, 0)
    m = serve(); songs(m); put(m, "/Trip/Long.mp4", film("long.mp4", 240, "320x180", 25, ("-bf", "0", "-g", "250"))); signed_in(m); start(4); advance(2500); into("Trip"); open_it("Long.mp4"); check("a word from before the app was there is no news", until(lambda: len(Gl.shown) > 40, 9000), screen())
    waits, on = lambda: stands(), lambda: goes(3000)
    w32(q + 16, 0x210004, 0); advance(50); w32(q + 16, 0x210000); advance(1); w32(q + 20, 4); advance(100); check("a call that is still being written is not taken for a 0", on())
    car_says(0); a = len(Car.log); advance(100); check("R is chosen: the film waits before the camera is there, and says why", waits() and sees("reversing") and Car.log[a][0] == "close", (screen(), Car.log[a:]))
    Car.mode = 6; advance(9000); check("as long as the camera is up", waits())
    Car.mode = 1; advance(4000); check("the display's mode is back, but the camera is still there until the car says so: seen in a car", waits())
    car_says(4); check("and goes on by itself", on() and not sees("reversing"), screen())
    Car.mode = 6; check("R once more, without a word: the display's mode tells", waits()); Car.mode = 1; check("on again", on())
    car_says(1); check("no mode, but words", waits()); car_says(4); check("on again after a word too", on())
    car_says(0); advance(500); Car.mode = 6; advance(1000); Car.mode = 1; advance(20000); check("the word that it is over does not come", waits()); check("after half a minute it goes on without", goes(15000)); car_says(4)
    tap(100, 250); tap(*MIDDLE); check("paused by hand", waits()); Car.mode = 6; advance(1500); Car.mode = 1; check("it stays paused after the camera", waits()); tap(*MIDDLE); check("until play is pressed", on())
    Car.mode = 6; advance(1000); take_sound(); advance(300); Car.mode = 1; check("another source took the sound meanwhile: it stays paused", waits()); Car.sound_free = True; tap(*MIDDLE); check("play", on())
    drive(1); advance(1000); check("driving still ends it", freed() and silent()); drive(0); fine(); car_says(0); advance(500); open_it("Long.mp4"); check("a word while nothing played does not hold up the next film", goes(9000), screen()); film_back(); check("nothing of it stays on the disk", not os.path.exists(os.path.join(DATA, "mode.try"))); car_says(4)
    print("---- music, and the setting"); open_it("1 Wave"); sounds(); Car.mode = 6; w = len(Car.writes); advance(1500); check("music plays on while the reversing camera is up", len(Car.writes) > w + 120); Car.mode = 1; advance(1500); back(); back(); back(); tap(710, 104); scroll_to("Pause when reversing"); tap_on("Pause when reversing"); advance(400); tap_on("Music and video", True); advance(400); check("the setting is kept", "reverse_pause=1" in settings(), settings()[-400:])
    if not sounds(1500): car_button(PLAY); sounds()
    Car.mode = 6; check("with Music and video, music waits too", until(lambda: silent(600), 2000)); Car.mode = 1; check("and goes on", sounds(3000)); tap_on("Pause when reversing"); advance(400); tap_on("Never"); advance(400); back(); into("Trip"); open_it("Long.mp4"); goes(9000); Car.mode = 6; check("with Never, a film goes on too", goes(3000) and not stands(500)); Car.mode = 1


def story_slow():
    """a connection that is slower than the film: it waits for more; Automatic goes down on the server's way; a tunnel; a dead connection"""
    m = serve(); long = film("longfast.mp4", 240, "320x180", 25, ("-bf", "0", "-g", "250", "-movflags", "+faststart")); put(m, "/Trip/Long.mp4", long); fast = film("sixty.mp4", 60, "320x180", 60, ("-bf", "0", "-g", "120", "-movflags", "+faststart")); put(m, "/Trip/Sixty.mp4", fast); rate = os.path.getsize(long) / 240; signed_in(m); start(4); into("Trip"); dry = lambda: the_log().count("nothing left to play"); Net.left = 0
    def feed(secs): Net.left += int(rate * secs)
    n = len(Net.asked); open_it("Long.mp4"); until(lambda: len(Net.asked) > n, 9000); check("while nothing comes it says that it is busy, and nothing is shown", not Gl.shown and not Car.writes); Net.left = 10 ** 6
    check("it begins", goes(20000), the_log()[-900:]); check("what came is played, then it waits", until(lambda: dry() == 1, 60000) and silent(), the_log()[-600:]); feed(1); check("a little is not enough", silent(1500)); feed(12); check("more is: it goes on", goes(9000)); n = len(Gl.shown); late = [b - a for (_, a), (_, b) in zip(Gl.shown, Gl.shown[1:])]; check("by the wait no more is lost than the two pictures the decoder had in it: a step of %d ms" % max(late), max(late) <= 130, max(late))
    Net.left = NEVER; until(lambda: int((re.findall(r"(\d+) kB fetched ahead", the_log()) or [0])[-1]) > 2000, 60000); n, k = dry(), len(Net.asked); Net.cut = True; advance(6000); Net.cut = False; check("a tunnel of six seconds is not noticed", dry() == n and goes(2000), the_log()[-600:])
    print("---- paused for three minutes"); tap(100, 250); tap(*MIDDLE); check("it stands", stands()); advance(180000); check("the connection is not given up", "given up" not in the_log(), the_log()[-600:]); tap(*MIDDLE); check("and it goes on", goes()); film_back()

    print("---- sixty pictures a second"); rate = os.path.getsize(fast) / 60; advance(1500); Net.left = int(rate * 12); k = dry(); open_it("Sixty.mp4"); check("it begins", goes(9000), the_log()[-900:])
    check("it runs dry", until(lambda: dry() > k, 60000), the_log()[-600:]); advance(500); n, t = len(Gl.shown), now; Net.left = NEVER; check("and goes on soon after more has come, though there is no room for two seconds of it", until(lambda: len(Gl.shown) > n + 20, 15000)); check("within %.0f ms" % (now - t), now - t < 3000, the_log()[-900:]); film_back()

def story_steps():
    """Automatic quality on the server's way: twice dry within three minutes, then the lowest, from the same place"""
    m = serve(); put(m, "/Trip/Long.mkv", film("long.mkv", 100, "1280x720", 10, ("-bf", "0", "-b:v", "1M"))); signed_in(m); start(4); advance(4000); into("Trip"); dry = lambda: the_log().count("nothing left to play"); Net.left = 0; open_it("Long.mkv"); until(lambda: any("m4s" in a for a, *_ in Net.asked), 40000)
    def run_dry(size, ms=60000): n = dry(); Net.left += size; return until(lambda: dry() > n, ms)
    check("it runs dry", run_dry(3 * 10 ** 6), the_log()[-900:]); k = len(Net.asked); check("once is not enough", len(starts()) == 1); at = Gl.shown[-1][1]; Net.left += 2 * 10 ** 6; until(lambda: dry() >= 2 or len(starts()) > 1, 60000); check("the second time it goes down", until(lambda: len(starts()) == 2 and "automatic quality goes down" in the_log(), 9000), (starts(), the_log()[-900:]))
    Net.left = NEVER; seen = Gl.shown[-1][1]; check("from the same place: %s ms, the last picture was at %d ms" % (starts()[-1][2], seen), abs(int(starts()[-1][2]) - seen) < 700); check("it asks for 480 lines", until(lambda: any("/480p" in x[0] for x in Net.asked[k:]), 20000), Net.asked[-5:]); check("and plays on", goes(20000), the_log()[-900:]); film_back()


def story_decoder():
    """a run that ended in the decoder, one that does not open, one that then does"""
    m = serve(); put(m, "/Trip/Film.mp4", film("last.mp4", extra=("-bf", "0"))); songs(m); signed_in(m); open(os.path.join(DATA, "decoder.try"), "w").write("1"); open(os.path.join(DATA, "mode.try"), "w").write("1"); missing.add("?GetInstance@QVICIFBuiltInDIM@@SAPAV1@XZ"); start(4); into("Trip"); open_it("Film.mp4"); advance(1500)
    check("after a run that ended there play only warns", not Decoder.log and (sees("closed") or sees("ended")), screen()); check("and says so until play is pressed", not Gl.shown); Decoder.broken = 1; tap(*MIDDLE); check("a decoder that does not open: it says so, and nothing hangs", until(lambda: Decoder.log and sees("decoder") or sees("video"), 9000) and until(lambda: silent(500), 5000), (screen(), the_log()[-700:]))
    check("no marker stays behind", not os.path.exists(os.path.join(DATA, "decoder.try"))); Decoder.broken = 0; n = len(Gl.shown); tap(*MIDDLE); check("the next time it works", until(lambda: len(Gl.shown) > n + 20, 9000), (screen(), the_log()[-700:])); film_back(); open_it("1 Wave"); check("music", sounds()); advance(3000)
    check("a unit without the driver display is left alone", not Car.display and "cannot be reached" in the_log(), the_log()[-900:]); check("the display is not asked for its mode when the app ended there before", "its mode: it is left alone" in the_log())


# ---- the stick, the driver display, the PIN ----
def story_stick():
    """a file goes to the stick; songs and films from it play without internet"""
    m = serve(); pcm = songs(m); signed_in(m); start(4); into("Documents"); hold_it("Service receipt"); check("its details", until(lambda: sees("Save to USB stick"), 5000), screen()); tap_on("Save to USB stick"); check("without a stick it says so", until(lambda: sees("No USB stick found"), 9000), screen()); tap_on("OK") if sees("OK") else advance(4000)
    os.makedirs(os.path.dirname(STICK)); Car.stick_room = 100000; tap_on("Save to USB stick"); check("nor on a full one", until(lambda: sees("not enough space"), 9000), (screen(), the_log()[-500:])); tap_on("OK") if sees("OK") else advance(4000)
    Car.stick_room = 8 << 30; check("and nothing lies there", not os.path.isdir(STICK) or not os.listdir(STICK)); tap_on("Save to USB stick"); check("then it is saved", until(lambda: sees("Saved"), 15000), (screen(), the_log()[-500:])); at = os.path.join(STICK, "Service receipt.pdf")
    check("whole, under its name, nothing beside it", open(at, "rb").read() == m.files["/Documents/Service receipt.pdf"].data and [f for f in os.listdir(STICK) if f != "Logs"] == ["Service receipt.pdf"], os.listdir(STICK)); tap_on("OK") if sees("OK") else advance(4000)
    tap_on("Save to USB stick"); until(lambda: len(os.listdir(STICK)) > 1 and not [f for f in os.listdir(STICK) if f.endswith(".part")] and sees("Saved"), 15000); check("a second time beside it", "Service receipt (2).pdf" in os.listdir(STICK), os.listdir(STICK)); tap_on("OK") if sees("OK") else advance(4000)
    back(); back(); hold_it("Documents"); check("a folder has its details", sees("Save to USB stick"), screen()); tap_on("Save to USB stick"); docs = {p[11:]: n.data for p, n in m.files.items() if p.startswith("/Documents/") and n.data is not None and p[11:] != "gone.txt"}; there = lambda: {os.path.relpath(os.path.join(d, f), os.path.join(STICK, "Documents")): open(os.path.join(d, f), "rb").read() for d, _, fs in os.walk(os.path.join(STICK, "Documents")) for f in fs}
    check("a whole folder, with those in it, is there byte for byte", until(lambda: sees("Saved"), 30000) and there() == docs and len(docs) > 1, (sorted(there()), sorted(docs), the_log()[-500:])); advance(4000); tap_on("Save to USB stick"); check("a second time nothing is fetched", until(lambda: len(re.findall(r"saved to the stick: yes, \d+ files, 1 left out", the_log())) == 2, 20000) and there() == docs, (the_log()[-500:], sorted(there()))); advance(4000); shutil.rmtree(os.path.join(STICK, "Documents")); back()
    for k in ("1 Wave.wav", "2 Flat.flac"): shutil.copy(os.path.join(MEDIA, k), STICK)
    f = film("last.mp4", extra=("-bf", "0")); shutil.copy(f, os.path.join(STICK, "Åka hem.mp4")); shutil.copy(film("big.mp4", 2, "2560x1440"), os.path.join(STICK, "Zu groß.mkv")); m.stop(); Net.cut = True; [back() for _ in range(3)]; to_top(); scroll_to("On the USB stick"); tap_on("On the USB stick")
    check("the stick's files, in order", until(lambda: sees("1 Wave"), 9000) and sees("Åka hem"), screen()); n, w = len(Net.asked), len(Car.writes); tap_on("2 Flat"); check("a song from the stick", sounds(9000) and starts()[-1][1], (starts(), the_log()[-600:])); until(lambda: silent(500), 20000); x = played(pcm[1], w); check("every sample of it: %d ms" % x[0], x[0] >= 8900 and not x[3], x)
    n, a = len(Gl.shown), len(the_log()); open_it("Åka hem"); check_film("a film from the stick", times_of(f), pcm_of(f), n, a); check("nothing was asked of the net", not [x for x in Net.asked if "usb" in x[0]]); open_it("Zu gro"); check("a film of another kind on it: told why", until(lambda: sees("MP4 and MOV"), 5000) and not starts()[-1:] == n, screen()); back(); shutil.rmtree(os.path.dirname(STICK)); open_it("1 Wave") if sees("1 Wave") else None; advance(3000); check("the stick is pulled out: it says so", sees("USB stick"), (screen(), the_log()[-500:]))


def song_covers():
    """the pictures of songs, as a real server has them: cover.jpg for all of one album"""
    One = mock_nextcloud.One; prop, preview = One.prop, One.preview; Covers.asked = []
    def with_cover(self, path, q): return "true" if q.endswith("}has-preview") and "/100% Honey/" in path else prop(self, path, q)
    def of_song(self):
        n = next((p for p, n in self.mock.files.items() if str(n.id) == self.q.get("fileId")), "")
        if "/100% Honey/" not in n: return preview(self)
        Covers.asked.append(n)
        for _ in range(3000):
            if not Covers.held: break
            time.sleep(.01)
        if Covers.broken: return self.say(500)
        im = Image.open(os.path.join(mock_nextcloud.MEDIA, "cover.jpg")).convert("RGB")
        if "Șosea" in n: im = im.transpose(Image.Transpose.FLIP_TOP_BOTTOM)
        b = io.BytesIO(); im.resize((int(self.q["x"]), int(self.q["y"]))).save(b, "JPEG", quality=92); self.say(200, b.getvalue(), "image/jpeg")
    One.prop, One.preview = with_cover, of_song
class Covers: asked, held, broken = [], False, False


def story_display():
    """what plays, on the driver display: cover, titles, a slow server, the setting, the end"""
    song_covers()
    m = serve(); songs(m); signed_in(m, previews=1, repeat=1); start(4); told = Car.display; NOTHING = ["", "", "", ""]; advance(3000); check("nothing is told before something plays", not told and "[dim]" not in the_log(), told)
    since = lambda k, title, picture=None: [x for x in told[k:] if x.lines[3] == title and (picture is None or bool(x.picture) == picture)]; brief = lambda k=0: [x[:4] for x in told[k:]]
    into("Music", "Zoë"); open_it("100% Honey"); open_it("02 Uphill"); check("title, artist, album and cover", until(lambda: since(0, "Uphill", True), 30000) and told[-1].lines == ["Senscloud", "Zoë & the Bees", "100% Honey", "Uphill"] and told[-1].size == (200, 200), brief()); d = told[-1].picture
    check("the cover is a PNG of %d bytes" % len(d), d[:8] == b"\x89PNG\r\n\x1a\n" and len(d) < 153600); want = Image.open(os.path.join(mock_nextcloud.MEDIA, "cover.jpg")).convert("RGB").resize((200, 200)); got = Image.open(io.BytesIO(d)); off = sum(abs(a - b) for a, b in zip(want.tobytes(), got.tobytes())) / 120000; check("it is the song's: %.1f of 255 off" % off, off < 9)
    check("it goes twice, and no more", len(since(0, "Uphill", True)) <= 2, brief())
    Covers.held = True; until(lambda: sees("Șosea"), 15000); k = len(told); check("the next song's text does not wait for its cover for long", until(lambda: since(0, "Șosea"), 9000) and not since(0, "Șosea", True), brief()); Covers.held = False; time.sleep(.3); advance(2000); x = since(0, "Șosea", True); check("the cover follows, another one", x and x[-1].picture != d, brief()); check("no pile of pictures", len([f for f in os.listdir(DATA) if f.startswith("cover")]) <= 2, os.listdir(DATA))
    n = len(told); k = 0; check("the next song by itself", until(lambda: since(0, "Șosea"), 9000), brief()); take_sound(); k = len(told); advance(5000); check("another source has the sound: nothing more is sent", len(told) == k, brief(k)); Car.sound_free = True; car_button(PLAY); advance(5000); check("back: told again", since(k, "Șosea"), brief(k))
    print("---- the setting"); [back() for _ in range(5)]; tap(710, 104); scroll_to("Song in the driver display"); k = len(told); tap_on("Song in the driver display"); advance(9000); check("turned off: cleared", told[k:] and all((y.lines, y.picture) == (NOTHING, None) for y in told[k:]), brief(k)); tap_on("Song in the driver display"); advance(500); back()
    into("Trip"); k = len(told); open_it("1 Wave"); check("a song without a cover: the text alone", until(lambda: since(k, "First song"), 15000), brief(k)); back(); m.files["/Trip/no tags.wav"] = mock_nextcloud.Node(open(made("bare.wav", *noise(9), "-ac", "2", "-bitexact"), "rb").read(), 1); back(); open_it("Trip"); k = len(told); open_it("no tags"); check("one without tags: its name", until(lambda: since(k, "no tags"), 15000), brief(k))
    check("no title in the log", not [w for w in ("Uphill", "Honey", "First song", "no tags", "Zo") if w in the_log()]); k = len(told); run(gui, 0); advance(590); check("it is cleared before the app is gone", [x for x in told[k:] if x.lines == NOTHING], brief(k))


def pad(digits):
    for d in digits:
        l = [x for x in letters() if x[0] == d and x[1] == 2 and x[3] > 300]; tap(int(l[-1][2]), int(l[-1][3]))


def story_lock():
    """the PIN: set, wrong, right, left, forgotten; what is told while it is locked"""
    m = serve(); songs(m); put(m, "/Trip/Film.mp4", film("last.mp4", extra=("-bf", "0"))); signed_in(m); start(4); until(lambda: sees("Files"), 9000); tap(710, 104); scroll_to("Set a PIN"); tap_on("Set a PIN"); advance(300); pad("271828"); advance(300); check("once more", sees("Once more"), screen()); pad("271828")
    check("the PIN is set", until(lambda: sees("The PIN is set"), 20000) or "pin=" in settings(), (screen(), the_log()[-500:])); check("it is not in the settings, nor in the log", "271828" not in settings() + the_log() and re.search(r"pin=1 \d+ \S{20}", settings()), settings()[:500]); back(); into("Trip"); open_it("Film.mp4"); check("a film plays", goes(9000))
    told = Car.display; place(2); advance(1500); check("left: the film ends, the decoder is given back", freed() and silent()); place(4); advance(500); check("back: locked", sees("Enter your PIN") and not sees("Trip") and "[pin] locked" in the_log(), screen())
    pad("111111"); check("a wrong one", until(lambda: sees("Wrong PIN"), 20000), screen()); check("counted on the disk", re.search(r"pin_tries=1", settings()), settings()[:300]); o = len(Decoder.log); car_button(PLAY); advance(1500); check("the car's play button does not start the film behind the lock", len(Decoder.log) == o, the_log()[-400:])
    pad("271828"); check("the right one opens it", until(lambda: not sees("Enter your PIN") and not sees("Wrong"), 20000), screen()); check("the page is as it was", sees("Film.mp4"), screen()); back() if sees("+30") or not sees("1 Wave") else None; open_it("1 Wave"); sounds(); until(lambda: told and told[-1].lines[3] == "First song", 9000); check("the driver display has the song", told and told[-1].lines[3] == "First song", told[-1:])
    place(2); w = len(Car.writes); k = len(told); advance(6000); check("left with a song: it goes on", len(Car.writes) > w + 550, len(Car.writes) - w); check("the driver display is emptied", told[-1].lines == ["", "", "", ""] and not told[-1].picture, [x[:4] for x in told[k:]]); n = len(starts()); car_button(NEXT); check("the car's buttons work", until(lambda: len(starts()) > n, 5000) and sounds()); advance(4000)
    check("and nothing is told of the next song", told[-1].lines == ["", "", "", ""] and not [x for x in told[k:] if "song" in x.lines[3]], [x[:4] for x in told[k:]]); place(3); advance(400); check("small: locked, no title", sees("Locked") and not sees("song") and not sees("Test Tones"), screen()); place(4); advance(400); check("full: no title on the pad", sees("Enter your PIN") and not sees("song"), screen())
    pad("271828"); until(lambda: not sees("Enter your PIN"), 20000); check("opened: the display has it again", until(lambda: "song" in told[-1].lines[3], 9000), [x[:4] for x in told[-3:]]); check("no digit in the log, nor which key", "271828" not in the_log() and len(set(re.findall(r"pressed: [^\n]*(?:pin|PIN|digit)[^\n]*", the_log()))) <= 1, set(re.findall(r"pressed: [^\n]*(?:pin|PIN|digit)[^\n]*", the_log())))


def story_locked():
    """a start with a PIN and a login"""
    m = serve(); signed_in(m); start(4); until(lambda: sees("Files"), 9000); tap(710, 104); scroll_to("Set a PIN"); tap_on("Set a PIN"); advance(300); pad("314159"); advance(300); pad("314159"); until(lambda: re.search(r"pin=1 \d+ \S{20}", settings()), 20000); advance(500); kept = settings()
    env = {**os.environ, "SENSCLOUD_SETTINGS": kept}; r_ = subprocess.run([sys.executable, os.path.abspath(__file__), "restart"], env=env, capture_output=True, text=True); print(r_.stdout, end=""); check("the next start", r_.returncode == 0, r_.stderr[-600:])


def story_places():
    """a film goes on where it was left, and after the car was off what played last does, too"""
    import base64, json
    m = serve(); songs(m); put(m, "/Trip/Long.mp4", film("long.mp4", 50, "320x180")); signed_in(m); start(4); into("Trip"); open_it("Long.mp4"); check("a film", until(lambda: len(Gl.shown) > 300, 40000)); film_back(); advance(800); check("is closed", silent() and freed())
    open_it("Long.mp4"); check("and goes on from there", until(lambda: sees("Continues where you stopped"), 9000), screen()); check("from the same second on", re.search(r"0:1\d", screen()), screen()); film_back(); advance(800)
    open_it("1 Wave"); check("a song", sounds()); advance(3000); place(2); advance(500); files_ = {f: open(os.path.join(DATA, f), "rb").read() for f in ("settings.txt", "places.txt", "last.bin")}; check("no name in the places", b"Long" not in files_["places.txt"] and b"Trip" not in files_["places.txt"] and files_["places.txt"].endswith(b"end\r\n"), files_["places.txt"])
    env = {**os.environ, "SENSCLOUD_FILES": json.dumps({k: base64.b64encode(v).decode() for k, v in files_.items()})}; r_ = subprocess.run([sys.executable, os.path.abspath(__file__), "resumed"], env=env, capture_output=True, text=True); print(r_.stdout, end=""); check("the next start", r_.returncode == 0, r_.stderr[-600:])


def story_resumed():
    """from story_places: another start, with its files"""
    import base64, json
    kept = os.environ.get("SENSCLOUD_FILES")
    if not kept: return
    os.makedirs(DATA, exist_ok=True)
    for k, v in json.loads(kept).items(): open(os.path.join(DATA, k), "wb").write(base64.b64decode(v))
    start(4); check("it offers what played last", until(lambda: sees("Continue") and sees("1 Wave"), 9000), screen()); tap_on("Continue"); check("and it plays", sounds(9000), the_log()[-600:]); check("not from the beginning", not sees("0:00") and starts()[-1][3] == "1", (screen(), starts())); fine()


def story_restart():
    """from story_locked: another start, with its settings"""
    kept = os.environ.get("SENSCLOUD_SETTINGS")
    if not kept: return
    os.makedirs(DATA, exist_ok=True); open(os.path.join(DATA, "settings.txt.new"), "w").write(kept)      # as after a power cut between deleting the old file and renaming the new one
    start(4); check("it starts locked, from the file a power cut left behind", sees("Enter your PIN") and not sees("Files"), screen()); pad("314158"); check("wrong", until(lambda: sees("Wrong PIN"), 20000), screen()); pad("314159"); check("right", until(lambda: sees("Files"), 20000), screen())


# ---- a real server ----
def story_live():
    """a server of one's own, over TLS: sign in, look round, a film with a seek, sign out. Nothing of it is written down: no address, name or title is printed"""
    import urllib.parse
    if not all(os.environ.get(k) for k in ("CLOUD", "CLOUD_USER", "CLOUD_PASSWORD")): print("skipped: CLOUD, CLOUD_USER and CLOUD_PASSWORD are not set"); os._exit(0)
    u = urllib.parse.urlparse(os.environ["CLOUD"]); port = u.port or 443; Net.hosts = {u.hostname: socket.gethostbyname(u.hostname)}; Net.https = port; hush = lambda t: "(kept back)"
    start(4); write(u.hostname); tap_on("Connect", True); check("the server is reached over https", until(lambda: sees("Use a password"), 60000), hush(0)); tap_on("Use a password"); advance(300); write(os.environ["CLOUD_USER"]); tap(384, 340); advance(100); write(os.environ["CLOUD_PASSWORD"]); tap_on("Sign in", True)
    ok = until(lambda: sees("Files") and sees("Calendar"), 60000); check("signed in", ok, hush(0))
    if not ok: return
    try:
        advance(5000); check("the certificate was checked", "certificate checked" in the_log()); open_it("Calendar"); advance(3000); check("the calendar is read", not sees("cannot be read"), hush(0)); back(); open_it("Files"); check("the files", until(lambda: sees("Nextcloud intro") or not advance(300), 20000)); name = "Nextcloud intro"; scroll_to(name); check("the film is in the list", sees(name), hush(0)); tap_on(name)
        check("the film plays", until(lambda: len(Gl.shown) > 60, 90000), hush(0)); a, b = Gl.shown[10], Gl.shown[-1]; check("at the speed it should: %.2f" % ((b[1] - a[1]) / (b[0] - a[0])), abs((b[1] - a[1]) / (b[0] - a[0]) - 1) < .05); print("      ", re.findall(r"H\.264, [^\n]*", the_log())[-1:])
        n = len(Gl.shown); tap(100, 250); tap(BAR_LEFT + BAR_WIDTH // 2, FILM_BAR); check("on from the middle", until(lambda: len(Gl.shown) > n + 60, 90000), hush(0)); at = int(starts()[-1][2]); got = Gl.shown[n + 2][1]; check("at %d ms, wanted %d" % (got, at), abs(got - at) < 100); check("no picture was left out", left_out()); film_back(); check("the decoder is given back", freed()); print("       kB fetched:", sum(map(int, re.findall(r"(\d+) kB/s came", the_log()))) * 10, "about")
    finally:
        place(4)
        for _ in range(6): back() if not sees("Calendar") else None
        tap(710, 104); advance(800); scroll_to("Sign out"); tap_on("Sign out", True); advance(500); tap_on("Sign out", True); check("signed out", until(lambda: sees("Address of your Nextcloud"), 60000)); check("and the app password was given back", until(lambda: re.search(r"DELETE /ocs[^\n]*: 200", the_log()), 30000), hush(0))
        check("nothing private is in the log", not [w for w in (u.hostname, os.environ["CLOUD_USER"], os.environ["CLOUD_PASSWORD"], "intro") if w in the_log()], hush(0))
        shutil.rmtree(DATA)


# ---- one story, and what holds after each ----
if "story_" + STORY not in globals(): sys.exit("no such story: " + STORY)
sys.setrecursionlimit(5000)
globals()["story_" + STORY]()
place(2); advance(800)
check("nothing was written past the end of a block", not fences(), fences())
print("       memory: %.1f MB at most, with the decoder's own buffers" % (most_used / 1048576))
low = [(t.name, t.used(), t.reserved) for t in all_threads]
print("       stacks, kB used of kB reserved:", " ".join("%d/%d" % (u // 1024, r // 1024) for _, u, r in low[1:]))
check("no thread uses more than four fifths of its stack", all(u < r * .8 for _, u, r in low), low)
open(os.path.join(OUT, "view.log"), "w").write(the_log()) if STORY != "live" else None
sys.exit("%s: %d FAILED" % (STORY, len(fails)) if fails else 0)
