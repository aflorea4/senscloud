#!/usr/bin/env python3
"""ihu/divide.s, the divisions that a Cortex-A9 has no instruction for: each against Python's, with thousands of numbers of every length, in the emulator."""
import os
import random
import struct
import subprocess
import sys
import tempfile

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB
from unicorn.arm_const import *

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
T = tempfile.mkdtemp(); elf = os.path.join(T, "divide.elf")
subprocess.check_call([sys.executable, "-m", "ziglang", "cc", "-target", "thumb-linux-musleabi", "-mcpu=cortex_a9", "-nostdlib", "-Wl,-e,__rt_udiv64", os.path.join(HERE, "ihu", "divide.s"), "-o", elf])
b = open(elf, "rb").read(); os.remove(elf); os.rmdir(T)
at, = struct.unpack_from("<I", b, 32); count, = struct.unpack_from("<H", b, 48)
S = [struct.unpack_from("<10I", b, at + 40 * i) for i in range(count)]
names = {}
for s in S:
    if s[1] == 2:
        for o in range(s[4], s[4] + s[5], 16):
            n, v = struct.unpack_from("<II", b, o); n += S[s[6]][4]; names[b[n:b.index(b"\0", n)].decode()] = v
u = Uc(UC_ARCH_ARM, UC_MODE_THUMB); u.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9); u.mem_map(0, 0x2000000); u.mem_map(0x4000000, 0x10000)
for s in S:
    if s[3] and s[1] == 1: u.mem_write(s[3], b[s[4]:s[4] + s[5]])
R = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)


def call(name, *words):
    for r, v in zip(R, words): u.reg_write(r, v & 0xFFFFFFFF)
    u.reg_write(UC_ARM_REG_SP, 0x4008000); u.reg_write(UC_ARM_REG_LR, 0x1F00001); u.emu_start(names[name] | 1, 0x1F00000)
    return [u.reg_read(r) for r in R]


rnd, bad = random.Random(7), []
for bits, wide in ((64, "64"), (32, "")):
    M = (1 << bits) - 1; words = (lambda v: (v & 0xFFFFFFFF, v >> 32 & 0xFFFFFFFF)) if wide else (lambda v: (v,))
    def got(name, divisor, value):
        r = call(name, *words(divisor & M), *words(value & M)); return (r[0] | r[1] << 32, r[2] | r[3] << 32) if wide else (r[0], r[1])
    for i in range(3000):
        a, d = rnd.getrandbits(rnd.randint(1, bits)) or 1, rnd.getrandbits(rnd.randint(1, bits))
        if got("__rt_udiv" + wide, a, d) != (d // a, d % a): bad.append(("u", bits, d, a))
        a, d = (v if v <= M >> 1 else v - M - 1 for v in (a, d)); q = abs(d) // abs(a) * (1 if (a < 0) == (d < 0) else -1)
        if got("__rt_sdiv" + wide, a, d) != (q & M, d - q * a & M): bad.append(("s", bits, d, a))
print("ok    12000 divisions" if not bad else "FAIL  divisions %s" % bad[:3]); sys.exit(bool(bad))
