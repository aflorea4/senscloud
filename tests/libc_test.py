#!/usr/bin/env python3
"""ihu/libc/pdf/libc.c, the small C library that MuPDF has on the unit, against this computer's.

    .venv/bin/python tests/libc_test.py"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIB = os.path.join(HERE, "ihu", "libc", "pdf")
T = tempfile.mkdtemp(prefix="libc-test")
try:
    names = sorted(set(re.findall(r"^(?!typedef|static|#|size_t fz_|/)[a-z][\w *]*?\b(\w+)\(", open(LIB + "/libc.c").read(), re.M)) - {"sc_memcpy", "sc_memset"})
    open(T + "/names.h", "w").write("".join("#define %s u_%s\n" % (n, n) for n in names))
    flags = ["-O1", "-g", "-w", "-fno-builtin", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"]
    text = open(LIB + "/libc.c").read()
    text = re.sub(r"double sqrt\(double a\) \{.*?\}\n", "double __real_sqrt(double);\ndouble sqrt(double a) { return __builtin_sqrt(a); }\n", text)      # the processor's own there
    open(T + "/libc.c", "w").write(text)
    subprocess.check_call(["cc", *flags, "-ffreestanding", "-fbuiltin", "-DSC_TEST", "-nostdinc", "-I", LIB, "-idirafter", subprocess.check_output(["cc", "-print-resource-dir"], text=True).strip() + "/include" if sys.platform == "darwin" else subprocess.check_output(["cc", "-print-file-name=include"], text=True).strip(), "-include", T + "/names.h", "-c", "-o", T + "/u.o", T + "/libc.c"])
    subprocess.check_call(["cc", *flags, "-o", T + "/t", HERE + "/tests/libc_test.c", T + "/u.o", "-lm"])
    code = subprocess.run([T + "/t"]).returncode
finally: shutil.rmtree(T, ignore_errors=True)
sys.exit(code)
