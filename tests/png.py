#!/usr/bin/env python3
"""core/png.c and the pictures of src/hudpic.c, on the PC: other programs read them, and they show what was drawn.  python tests/png.py"""
import ctypes, io, os, random, subprocess, sys, zlib
from PIL import Image
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(HERE, "build", "png"); os.makedirs(OUT, exist_ok=True)
DLL = os.path.join(OUT, "png.dll" if os.name == "nt" else "png.so")
subprocess.check_call([sys.executable, "-m", "ziglang", "cc", "-shared", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined", "-fsanitize-trap=undefined", "-mcpu=baseline"] + ([] if os.name == "nt" else ["-fPIC"]) +
                      ["-I", os.path.join(HERE, "core"), "-o", DLL] + [os.path.join(HERE, *f) for f in (("core", "png.c"), ("core", "util.c"), ("src", "hudpic.c"), ("src", "round.c"))]
                      + ([export] if (export := os.path.join(OUT, "png.def")) and os.name == "nt" and open(export, "w").write("EXPORTS\n png_write\n png_size\n hud_test_picture\n hud_arrow_picture\n png_write_letters\n hud_words_picture\n") else []))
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
WORK = lambda w, h: (32768 + 4096) * 4 + (4 * w + 1) * h
def letters(px, w, h, cap=1 << 20):
    a = (ctypes.c_uint32 * (w * h))(*px); out = (ctypes.c_ubyte * (cap + 16))(); ctypes.memset(ctypes.byref(out, cap), 0xA5, 16); room = (ctypes.c_uint32 * (WORK(w, h) // 4 + 5))(); ctypes.memset(ctypes.byref(room, WORK(w, h)), 0xA5, 16)
    n = lib.png_write_letters(out, cap, a, w, h, room); assert bytes(out)[cap:] == b"\xA5" * 16 and bytes(room)[WORK(w, h):][:16] == b"\xA5" * 16, "written past the end"; return bytes(out)[:n]
for w, h in ((1, 1), (2, 1), (1, 70), (64, 64), (200, 150), (259, 3), (700, 20), (194, 83)):
    kinds = {"one colour": [0x80FF2010] * (w * h), "noise": [rnd.getrandbits(32) for _ in range(w * h)], "few colours": [rnd.choice((0, 0xFFFFFFFF, 0xFF30D0FF)) for _ in range(w * h)], "bands": [0xFF000000 | (x // 7 * 9 + y // 5 * 1111) & 0xFFFFFF for y in range(h) for x in range(w)]}
    bad = [k for k, px in kinds.items() if not same(letters(px, w, h), px, w, h)]; check("for letters, %dx%d: read back point by point" % (w, h), not bad, bad)
check("for letters: with just enough room it is the same, with less there is none", letters(px40 := [0xFF000000 | x * y for y in range(40) for x in range(40)], 40, 40, len(q := letters(px40, 40, 40))) == q and not any(letters(px40, 40, 40, c) for c in (0, 1, 40, len(q) // 2, len(q) - 1)))
from PIL import ImageDraw, ImageFont
def font(size):
    for f in ("meiryo.ttc", "malgun.ttf", "NotoSansCJK-Regular.ttc", "arial.ttf", "DejaVuSans.ttf"):
        try: return ImageFont.truetype(f, size)
        except OSError: pass
def shade(t, korean=False):                                # as src/words.c: a row of 440 x 40, drawn three times as large
    im = Image.new("L", (1320, 120), 0); f = ImageFont.truetype("malgun.ttf", 72) if korean and os.name == "nt" else font(72); ImageDraw.Draw(im).text((0, 90), t, font=f, fill=255, anchor="ls"); return im.resize((440, 40), Image.BOX).tobytes()
def rows(a, b=None, cap=3788, w=194, h=83, **k):
    px = (ctypes.c_uint32 * (w * h))(); out = (ctypes.c_ubyte * 60000)(); room = (ctypes.c_uint32 * (WORK(w, h) // 4 + 1))(); r = (ctypes.c_char_p * 2)(shade(a, **k), shade(b, **k) if b else None)
    n = lib.hud_words_picture(out, cap, px, w, h, r, 440, 40, room)
    if not n: return 0, None
    im = Image.open(io.BytesIO(bytes(out)[:n])); im.load(); return n, im
for name, a, b, k in (("ja", "\u591c\u306e\u8857\u3092\u6b69\u3044\u3066\u3044", "\u308b\u3068\u541b\u306e\u58f0", {}), ("many strokes", "\u512a\u9e97\u9b31\u9a5a\u97ff\u5922\u95c7\u9b31", "\u8b70\u8ad6\u89b3\u89a7\u9854\u9858\u93e1\u9a5a", {}), ("ko", "\uac00\ub85c\ub4f1 \uc544\ub798 \uc6b0\ub9ac", "\ud568\uaed8 \uac77\ub358 \uac70\ub9ac", dict(korean=True)), ("en", "Walking down the", "empty street now", {}), ("wide", "WWWWMMMMWWWWMMMM", "iiii", {}), ("one", "one", None, {})):
    n, im = rows(a, b, **k); check("words, %s: %d of 3788 bytes" % (name, n), n and im.size == (194, 83) and max(im.getchannel("A").tobytes()) == 255 and im.getbbox()[2] <= 194, n); im and im.save(os.path.join(OUT, "words-%s.png" % name.replace(" ", "-")))
check("two rows do not fit a low place, one does", not rows("a", "b", h=53)[0] and rows("a", h=53)[0]); check("nothing but blanks is no picture", not rows(" ")[0]); check("too little room: none", not rows("abc", cap=300)[0])
sys.exit("FAILED" if fails else 0)
