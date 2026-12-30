"""MuPDF, cut down to showing the pages of a PDF: what build.py, tools/preview.py and the tests need to compile it and core/pdf.c.
third_party/mupdf has only the files that end up in the program, unchanged; what is switched off is said here."""
import fcntl
import glob
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
M = os.path.join(HERE, "third_party", "mupdf")
OFF = ("XPS SVG CBZ IMG HTML FB2 MOBI EPUB OFFICE TXT MD OCR_OUTPUT DOCX_OUTPUT ODT_OUTPUT ICC JPX BROTLI JS BARCODE HYPHEN HYPHEN_ALL HTML_ENGINE").split()
# NO_CJK, TOFU: without the large tables and fonts for Chinese, Japanese and Korean files that bring none of their own.
# abort, exit: MuPDF's last resort ends the thread that reads the document (core/pdf.c), and not the app
DEFINES = ["-DFZ_ENABLE_%s=0" % x for x in OFF] + ("-DFZ_ENABLE_PDF=1 -DFZ_ENABLE_SPOT_RENDERING=0 -DFZ_PLOTTERS_G=1 -DFZ_PLOTTERS_RGB=1 -DFZ_PLOTTERS_CMYK=0 -DFZ_PLOTTERS_N=1 -DNO_CJK -DTOFU -DTOFU_CJK -DTOFU_SIL "
           "-DNDEBUG -DHAVE_STDINT_H -DHAVE_STDARG_H -Dabort=pdf_abort -Dexit=pdf_exit").split()
INCLUDES = [x for p in ("include", "scripts/freetype", "thirdparty/freetype/include", "scripts/libjpeg", "thirdparty/libjpeg", "thirdparty/zlib", "thirdparty/jbig2dec") for x in ("-I", os.path.join(M, p))]
# for the unit: its own small C library, plain C in place of ARM assembler, which would leave Thumb, and a look at every stack page of a large frame (__chkstk in jump.s)
UNIT = ["-w", "-nostdlibinc", "-ffunction-sections", "-fdata-sections", "-fno-ms-extensions", "-fno-ms-compatibility", "-U_WIN32", "-U_MSC_VER", "-U__arm__", "-U__thumb__", "-U__thumb2__", "-mstack-arg-probe", "-I", os.path.join(HERE, "ihu", "libc", "pdf")]


def sources(): return [os.path.join(M, *f.split("/")) for f in open(os.path.join(M, "SOURCES")).read().split()]      # FreeType's include others of its own


def flags(path):
    more = []
    if "/freetype/" in path: more = ['-DFT_CONFIG_MODULES_H="slimftmodules.h"', '-DFT_CONFIG_OPTIONS_H="slimftoptions.h"', "-DFT2_BUILD_LIBRARY"]
    if "/jbig2dec/" in path: more = ['-DJBIG_EXTERNAL_MEMENTO_H="mupdf/memento.h"']
    return DEFINES + INCLUDES + more


def name(path): return os.path.relpath(path, M).replace(os.sep, "_")[:-2] + ".o"      # some have the same one in two folders


def fonts(to, kind):
    """The 14 fonts that every reader has to have, as assembler. kind: unit, darwin or linux"""
    text = {"unit": '.section .rdata,"dr"\n', "darwin": ".section __TEXT,__const\n", "linux": '.section .note.GNU-stack,"",%progbits\n.section .rodata\n'}[kind]
    for f in sorted(glob.glob(os.path.join(M, "resources", "fonts", "urw", "*.cff"))):
        n = ("_" if kind == "darwin" else "") + "_binary_" + os.path.basename(f).replace("-", "_").replace(".", "_")
        text += '.p2align 3\n.globl %s\n%s:\n.incbin "%s"\n%s_end:\n.p2align 2\n.globl %s_size\n%s_size: .long %s_end - %s\n' % (n, n, f, n, n, n, n, n)
    if not os.path.exists(to) or open(to).read() != text: open(to, "w").write(text)
    return to


def host(out=os.path.join(HERE, "build", "host-mupdf")):
    """For this computer, built once: the flags for core/pdf.c, and the library. Tests that run at the same time wait for each other."""
    lib = os.path.join(out, "libmupdf.a")
    os.makedirs(out, exist_ok=True)
    with open(lib + ".lock", "w") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if not os.path.exists(lib) or os.path.getmtime(lib) < os.path.getmtime(os.path.abspath(__file__)):
            jobs = [["cc", "-O2", "-g1", "-w", "-fPIC", "-ffunction-sections", "-fdata-sections", *flags(f), "-c", "-o", os.path.join(out, name(f)), f] for f in sources()]
            jobs.append(["cc", "-c", "-o", os.path.join(out, "fonts.o"), fonts(os.path.join(out, "fonts.s"), "darwin" if sys.platform == "darwin" else "linux")])
            with ThreadPoolExecutor(min(8, os.cpu_count() or 4)) as pool: list(pool.map(subprocess.check_call, jobs))
            if os.path.exists(lib + ".part"): os.unlink(lib + ".part")
            subprocess.check_call(["ar", "rcs", lib + ".part"] + [j[j.index("-o") + 1] for j in jobs])
            os.replace(lib + ".part", lib)
    return DEFINES + INCLUDES, [lib, "-lm"] + (["-Wl,-dead_strip"] if sys.platform == "darwin" else ["-Wl,--gc-sections"])
