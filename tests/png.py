#!/usr/bin/env python3
"""core/png.c and the pictures of src/hudpic.c, on the PC: other programs read them, and they show what was drawn.  python tests/png.py"""
import ctypes, io, os, random, subprocess, sys, zlib
from PIL import Image
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(HERE, "build", "png"); os.makedirs(OUT, exist_ok=True)
DLL = os.path.join(OUT, "png.dll" if os.name == "nt" else "png.so")
subprocess.check_call([sys.executable, "-m", "ziglang", "cc", "-shared", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined", "-fsanitize-trap=undefined", "-mcpu=baseline"] + ([] if os.name == "nt" else ["-fPIC"]) +
                      ["-I", os.path.join(HERE, "core"), "-o", DLL] + [os.path.join(HERE, *f) for f in (("core", "png.c"), ("core", "util.c"), ("src", "hudpic.c"), ("src", "round.c"))]
                      + ([export] if (export := os.path.join(OUT, "png.def")) and os.name == "nt" and open(export, "w").write("EXPORTS\n png_write\n png_size\n hud_test_picture\n hud_arrow_picture\n") else []))
lib = ctypes.CDLL(DLL)
fails = 0


def check(what, good, more=""):
    global fails
    print("%s %s%s" % ("ok   " if good else "FAIL ", what, "" if good else "  " + repr(more)[:300])); fails += not good


def write(px, w, h, cap=1 << 20):
    a = (ctypes.c_uint32 * (w * h))(*px); out = (ctypes.c_ubyte * (cap + 16))(*([0xA5] * 16 if cap < 16 else []))
    ctypes.memset(ctypes.byref(out, cap), 0xA5, 16); n = lib.png_write(out, cap, a, w, h)
    assert bytes(out)[cap:] == b"\xA5" * 16, "written past the end"
    return bytes(out)[:n]


def same(b, px, w, h):
    im = Image.open(io.BytesIO(b)); im.load()
    return im.size == (w, h) and im.mode == "RGBA" and im.tobytes() == b"".join(bytes((p >> 16 & 255, p >> 8 & 255, p & 255, p >> 24)) for p in px)


rnd = random.Random(5)
for w, h in ((1, 1), (2, 1), (1, 70), (64, 64), (200, 150), (259, 3), (700, 20)):
    kinds = {"one colour": [0x80FF2010] * (w * h), "noise": [rnd.getrandbits(32) for _ in range(w * h)], "few colours": [rnd.choice((0, 0xFFFFFFFF, 0xFF30D0FF)) for _ in range(w * h)], "bands": [0xFF000000 | (x // 7 * 9 + y // 5 * 1111) & 0xFFFFFF for y in range(h) for x in range(w)]}
    bad = [k for k, px in kinds.items() if not same(write(px, w, h), px, w, h)]
    check("%dx%d: read back point by point, four kinds" % (w, h), not bad, bad)
px = [0xFF000000 | x * y for y in range(40) for x in range(40)]; whole = write(px, 40, 40)
check("with just enough room it is the same, with less there is none, and nothing is written behind", write(px, 40, 40, len(whole)) == whole and not any(write(px, 40, 40, c) for c in (0, 1, 7, 40, len(whole) // 2, len(whole) - 1)))
check("no size, no picture", not lib.png_write(None, 0, None, 0, 5) and not lib.png_write(None, 0, None, 5000, 5))
for w, h in ((60, 40), (120, 90), (200, 150), (320, 240), (400, 120), (13, 9)):
    room = (ctypes.c_uint32 * (w * h))(); got = {}
    for cap in (40000, 1500, 700):
        out = (ctypes.c_ubyte * cap)(); n = lib.hud_test_picture(out, cap, room, w, h); got[cap] = n
        if n: im = Image.open(io.BytesIO(bytes(out)[:n])); im.load(); assert im.size == (w, h); im.save(os.path.join(OUT, "test-%dx%d-%d.png" % (w, h, cap)))
    check("the test picture, %dx%d" % (w, h), got[40000] and all(n <= c for c, n in got.items()), got); print("      bytes:", got)
for w, h in ((60, 40), (96, 110), (194, 83), (194, 53), (200, 150), (320, 240)):
    room = (ctypes.c_uint32 * (w * h))(); m = (ctypes.c_ubyte * (w * h * 2 + 16))(); ctypes.memset(ctypes.byref(m, w * h * 2), 0xA5, 16); got = {}
    for name, args in {"right": (1, 0, 90, 8, 0, 0), "left": (1, 0, 270, 3, 0, 0), "slight": (1, 0, 45, 5, 0, 0), "sharp": (1, 0, 135, 1, 2, 0), "straight": (1, 0, 0, -1, 0, 0), "junction": (1, 0, 270, 4, 0, 0x45), "all roads": (1, 0, 45, -1, 2, 0xEF), "round": (16, 1, 90, 2, 1, 0x45)}.items():
        out = (ctypes.c_ubyte * 40000)(); n = lib.hud_arrow_picture(out, 40000, room, m, w, h, *args); im = Image.open(io.BytesIO(bytes(out)[:n])); im.load(); im.save(os.path.join(OUT, "arrow-%s-%dx%d.png" % (name, w, h))); got[name] = n
    small = lib.hud_arrow_picture(out, 900, room, m, w, h, 1, 0, 90, 8, 0, 0); check("our arrow, %dx%d" % (w, h), im.size == (w, h) and small <= 900 and bytes(m)[w * h * 2:] == b"\xA5" * 16, got); print("      bytes:", got, "with room for 900:", small)
sys.exit("FAILED" if fails else 0)
