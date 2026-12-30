#!/usr/bin/env python3
"""Runs build/pkg/AAProdigyHud.dll, the very file for the unit, in an ARM emulator inside a stand-in of the car's DIMManager.exe.

  python tests/hudhelper.py        needs: python build.py package; pip install unicorn pillow

Nothing of the car's program is in here: only its addresses, as hud/helper.c has them, with functions behind them that do what helper.c says
of the car's. The sum over the program's code is put right in the loaded helper, or it would refuse. So this shows what the helper asks of the
car and when, and not that the car does it. Time is made up."""
import io, os, struct, sys, zlib
from PIL import Image
from unicorn import Uc, UcError, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_ARM, UC_PROT_READ
from unicorn.arm_const import *

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DLL = open(os.path.join(HERE, "build", "pkg", "AAProdigyHud.dll"), "rb").read()
STUBS, BACK, HEAP, STACKS, LOCKED = 0x70000000, 0x7000F000, 0x20000000, 0x60000000, 0x50000000
REGS = [getattr(__import__("unicorn.arm_const", fromlist=["x"]), "UC_ARM_REG_R%d" % i) for i in range(13)]
fails = 0


def check(what, good, more=""):
    global fails
    print("%s %s%s" % ("ok   " if good else "FAIL ", what, "" if good else "  " + repr(more)[:600])); fails += not good


def png(w, h, seed, least=0):
    b = io.BytesIO(); im = Image.new("RGBA", (w, h)); im.putdata([((x * seed) & 255, (y * 7) & 255, seed & 255, 255) for y in range(h) for x in range(w)]); im.save(b, "PNG"); return b.getvalue().ljust(least, b"\0")


class Car:
    """one unit: DIMManager with the helper in it, and the app's side of the shared memory"""
    SERVICE, DATA, WINDOWS, HANDLERS = 0x165244, 0x165724, 0x96864, 0x94B2C
    CALLS = {0x160B8: "draw", 0x15E1C: "area", 0x16128: "forget", 0x23754: "connected", 0x37E28: "find", 0x3804C: "read", 0x1A8E0: "make_head", 0x1AAD8: "make_items", 0x166E8: "drop",
             **{a: "make" for a in (0x1C3E4, 0x1CEC8, 0x1D230, 0x1DB40, 0x1E120)}, **{a: "drop" for a in (0x16ADC, 0x16BD8, 0x16CD8, 0x16E38, 0x16F38)}}
    SLOTS = {0xBD0D4: "bool_at", 0xBD0DC: "int_at", 0xBD0E4: "string_at", 0xBD12C: "set_string", 0xBD45C: "event_make", 0xBD470: "event_post"}

    def __init__(s, delay=400, room=6000, locked=False):
        s.uc = uc = Uc(UC_ARCH_ARM, UC_MODE_ARM); uc.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A15)
        uc.reg_write(UC_ARM_REG_C1_C0_2, uc.reg_read(UC_ARM_REG_C1_C0_2) | 0xF << 20); uc.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
        for a, n in ((0x10000, 0x170000), (STUBS, 0x10000), (HEAP, 0x800000), (STACKS, 0x40000), (0x10000000, 0x100000)): uc.mem_map(a, n)
        uc.mem_map(LOCKED, 0x100000, UC_PROT_READ)
        s.heap, s.names, s.by_name, s.now, s.delay, s.room, s.locked = HEAP, [], {}, 20000, delay, room, locked
        s.texts, s.signs, s.frames, s.events, s.forgotten, s.asleep, s.tables, s.net, s.thread = {}, {}, [], [], 0, False, [], 0, None
        # the program
        s.w32(0x10000, 0x5A4D); s.w32(0x1003C, 0x100); s.w32(0x10100, 0x4550); s.w32(0x10108, 0x60F0631F)
        for a in s.CALLS: s.w32(a, 0xE12FFF1E)
        for a, n in s.SLOTS.items(): s.w32(a, s.stub(n))
        # the helper
        pe = struct.unpack_from("<I", DLL, 0x3C)[0]; opt = pe + 24; base = struct.unpack_from("<I", DLL, opt + 28)[0]; assert base == 0x10000000
        for i in range(struct.unpack_from("<H", DLL, pe + 6)[0]):
            vs, va, rs, ro = struct.unpack_from("<4I", DLL, opt + struct.unpack_from("<H", DLL, pe + 20)[0] + 40 * i + 8); uc.mem_write(base + va, DLL[ro:ro + min(rs, vs)])
        o = base + struct.unpack_from("<I", DLL, opt + 104)[0]
        while s.u32(o + 12):
            ilt, iat, k = base + (s.u32(o) or s.u32(o + 16)), base + s.u32(o + 16), 0
            while s.u32(ilt + 4 * k): s.w32(iat + 4 * k, s.stub(s.cstr(base + s.u32(ilt + 4 * k) + 2))); k += 1
            o += 20
        image = bytes(uc.mem_read(base, 0x80000)); at = image.index(struct.pack("<2I", 0x60F0631F, 0x82D70)); s.w32(base + at + 8, zlib.crc32(bytes(uc.mem_read(0x11000, 0x82D70))))
        # what the car has made
        s.service, s.window, s.handler, s.data, s.state, s.keeper, s.queue = (s.alloc(512) for _ in range(7))
        s.w32(s.SERVICE, s.service); s.w32(s.service + 48, s.window); s.w32(s.window, s.WINDOWS, s.handler); s.w32(s.handler, s.HANDLERS); s.w32(s.handler + 444, 1)
        s.w32(s.DATA, s.data); s.w32(s.data + 52, s.state); s.w32(s.data + 0x90, s.keeper, s.queue); s.w32(s.state + 196, 1, 2); s.w32(s.queue + 128, 0, 0, 30)
        s.share, s.picture = s.alloc(4096), s.alloc(0xC010); s.w32(s.share, 0x48554431, 3); s.alive, s.turns = True, 0
        uc.hook_add(UC_HOOK_CODE, s.on_stub, begin=STUBS, end=STUBS + 0xEFFF); uc.hook_add(UC_HOOK_CODE, s.on_car, begin=0x11000, end=0x3FFFF)
        s.call(base + struct.unpack_from("<I", DLL, opt + 16)[0], (base, 1, 0), 0x10000); assert s.thread
        s.set_regs(s.thread[0], (s.thread[1],), 0x20000); s.pc = s.thread[0]; s.context = uc.context_save()

    # memory
    def u32(s, a): return struct.unpack("<I", s.uc.mem_read(a, 4))[0]
    def w32(s, a, *v): s.uc.mem_write(a, struct.pack("<%dI" % len(v), *[x & 0xFFFFFFFF for x in v]))
    def ints(s, a, n=16): return list(struct.unpack("<%di" % n, s.uc.mem_read(a, 4 * n)))
    def alloc(s, n): a = s.heap; s.heap += (n + 15) & ~15; assert s.heap < HEAP + 0x800000; return a
    def cstr(s, a): b = bytes(s.uc.mem_read(a, 100)); return b[:b.index(0)].decode()
    def wstr(s, a):
        t = ""
        while (c := struct.unpack("<H", s.uc.mem_read(a + 2 * len(t), 2))[0]): t += chr(c)
        return t

    def stub(s, n):
        if n not in s.by_name: s.by_name[n] = STUBS + 4 * len(s.names); s.names.append(n); s.w32(s.by_name[n], 0xE12FFF1E)
        return s.by_name[n]

    # running
    def set_regs(s, pc, args, stack):
        s.uc.reg_write(UC_ARM_REG_CPSR, 0x1F | (0x20 if pc & 1 else 0))      # first: each mode has a stack of its own
        for i, v in enumerate(args): s.uc.reg_write(REGS[i], v)
        s.uc.reg_write(UC_ARM_REG_SP, STACKS + stack - 64); s.uc.reg_write(UC_ARM_REG_LR, BACK)

    def go(s, pc):
        """on from pc until the end, or until the helper sleeps; the processor's stops go to the helper's own net as Windows does it"""
        while True:
            try:
                s.uc.emu_start(pc, BACK); return
            except UcError as e:
                assert s.net, "%s at %x, called from %x" % (e, s.uc.reg_read(UC_ARM_REG_PC), s.uc.reg_read(UC_ARM_REG_LR))
                record, context, info = s.alloc(80), s.alloc(256), s.alloc(8); sp = s.uc.reg_read(UC_ARM_REG_SP); psr = s.uc.reg_read(UC_ARM_REG_CPSR); lr, at = s.uc.reg_read(UC_ARM_REG_LR), s.uc.reg_read(UC_ARM_REG_PC)
                s.w32(record, 0xC0000005, 0, 0, at); s.w32(context, 0, *[s.uc.reg_read(r) for r in REGS], sp, lr, at, psr); s.w32(info, record, context)
                s.set_regs(s.net, (info,), 0x3F000); s.uc.emu_start(s.net, BACK)
                assert s.uc.reg_read(UC_ARM_REG_R0) == 0xFFFFFFFF, "nobody catches it: %s at %x" % (e, at)
                v = struct.unpack("<18I", s.uc.mem_read(context, 72))
                for r, x in zip(REGS, v[1:14]): s.uc.reg_write(r, x)
                s.uc.reg_write(UC_ARM_REG_CPSR, v[17]); s.uc.reg_write(UC_ARM_REG_SP, v[14]); s.uc.reg_write(UC_ARM_REG_LR, v[15]); pc = v[16] | (v[17] >> 5 & 1)

    def call(s, fn, args, stack): s.set_regs(fn, args, stack); s.go(fn)

    def run(s, ms):
        """the unit for so long: the helper's thread from sleep to sleep, and in between the events on the car's own thread"""
        end = s.now + ms
        while s.now < end:
            s.uc.context_restore(s.context); s.go(s.pc)
            s.pc = s.uc.reg_read(UC_ARM_REG_LR); s.context = s.uc.context_save()      # it sleeps; on behind the call
            s.uc.context_restore(s.context); s.uc.reg_write(UC_ARM_REG_PC, s.pc); s.context = s.uc.context_save()
            if s.alive: s.w32(s.share + 48, s.u32(s.share + 48) + 1)
            for to, e in s.events:
                table = s.u32(e); s.call(s.u32(table + 4), (e, to), 0x30000); s.call(s.u32(table), (e, 0), 0x30000)
            s.events = []

    def on_stub(s, uc, a, size, _):
        n = s.names[(a - STUBS) // 4]; r = [uc.reg_read(REGS[i]) for i in range(4)]; out = 0
        if n == "Sleep": s.now += r[0]; uc.emu_stop(); return
        elif n == "GetTickCount": out = s.now
        elif n == "LocalAlloc": out = s.alloc(r[1])
        elif n == "CreateThread": s.thread = (r[2], r[3]); out = 5
        elif n == "GetModuleFileNameW": t = "\\Windows\\DIMManager.exe" if not r[0] else "\\Temp\\AAProdigyHud3.dll"; uc.mem_write(r[1], t.encode("utf-16le") + b"\0\0"); out = len(t)
        elif n == "LoadLibraryW": out = 7
        elif n.startswith("GetProcAddress"): out = s.stub("AddVectoredExceptionHandler")
        elif n == "AddVectoredExceptionHandler": s.net = r[1]; out = 1
        elif n == "CreateFileMappingW": sp = uc.reg_read(UC_ARM_REG_SP); out = {"AAProdigy_hud": 11, "AAProdigy_hud_picture": 12}[s.wstr(s.u32(sp + 4))]; assert s.u32(sp) == (4096 if out == 11 else 0xC010)
        elif n == "MapViewOfFile": out = {11: s.share, 12: s.picture}[r[0]]
        elif n == "CloseHandle": out = 1
        elif n == "CreateEventW": s.entered = s.wstr(r[3]); out = 9
        elif n == "GetLastError": out = 5
        elif n == "int_at" or n == "string_at": assert 0 <= r[1] < 16; out = r[0] + 4 * r[1]
        elif n == "bool_at": assert 0 <= r[1] < 16; out = r[0] + r[1]
        elif n == "set_string": s.texts[r[0]] = s.wstr(r[1]); out = r[0]
        elif n == "event_make": t = s.alloc(36); s.w32(t, *[BACK] * 9); s.w32(r[0], t)
        elif n == "event_post": s.events.append((r[0], r[1]))
        else: raise AssertionError("not known here: " + n)
        uc.reg_write(UC_ARM_REG_R0, out)

    def on_car(s, uc, a, size, _):
        n = s.CALLS.get(a); r = [uc.reg_read(REGS[i]) for i in range(4)]; out = 0
        if not n: raise AssertionError("jumped to %x" % a)
        if n == "make": s.w32(r[0], *[s.alloc(64) for _ in range(20)]); out = r[0]
        elif n == "make_items": s.w32(r[0], 0, *[s.alloc(64) for _ in range(7)]); out = r[0]
        elif n == "draw":
            g = s.ints(r[0], 22); lanes = s.ints(s.u32(r[1] + 8), 2) if s.u32(r[1] + 4) else []; files = {}
            for kind in [1, 7, 10] + lanes:
                w, h = (90, 60) if kind == 10 else (150, 100); b = png(w, h, 10 * g[14] + kind, s.room if kind == 10 else 0); at = LOCKED + len(s.tables) * 0x4000 if s.locked else s.alloc(len(b)); uc.mem_write(at, b); files[kind] = (at, len(b), b)
                s.tables.append(kind)
            s.signs[g[6]] = dict(direction=g[14], ready=s.now + s.delay, files=files, number=len(s.signs))
        elif n == "find": g = s.signs.get(r[2]); out = g["number"] if g and s.now >= g["ready"] else 0xFFFFFFFF
        elif n == "read":
            g = next(x for x in s.signs.values() if x["number"] == r[1]); f = g["files"].get(r[2]); out = f[0] if f else 0
            s.w32(s.u32(uc.reg_read(UC_ARM_REG_SP)), f[1] if f else 0)
        elif n == "area":
            i = r[1]; kinds = s.ints(s.u32(i + 8)); strings = s.u32(i + 28); cross = s.u32(i + 36); shown = {}
            for k in kinds:
                if k > 32: at, m, _b = s.signs[cross]["files"][k - 32]; shown[k - 32] = bytes(uc.mem_read(at, m))
            s.frames.append(dict(at=s.now, away=s.u32(r[0] + 4) == 0, direction=s.signs[cross]["direction"] if shown else None, files=shown, far=s.texts.get(strings + 4, ""), road=s.texts.get(strings + 8, ""), line=s.texts.get(strings + 28, "")))
            out = not s.asleep
        elif n == "forget": s.signs.clear(); s.forgotten += 1
        elif n == "connected": out = not s.asleep
        uc.reg_write(UC_ARM_REG_R0, int(out))

    # the app
    def tell(s, road, direction=6, active=1, arrow=1, far="350 m", same=False):
        if not same: s.turns += 1
        t = lambda x, n: x.encode("utf-16le").ljust(2 * n, b"\0")[:2 * n]
        s.w32(s.share + 52, s.u32(s.share + 52) | 1)
        s.uc.mem_write(s.share + 56, struct.pack("<2I9i", active, s.turns, arrow, 1, direction, 0, 19, 1, 2 * direction, 0, 0) + bytes(36) + t("", 32) + t(far, 32) + t(road, 64) + t(far + " " + road, 128)); s.w32(s.share + 52, s.u32(s.share + 52) + 1)
    def give(s, b, w=90, h=60): q = s.u32(s.picture) | 1; s.w32(s.picture, q, w, h, len(b)); s.uc.mem_write(s.picture + 16, b); s.w32(s.picture, q + 1)
    def new(s): f, s.frames = s.frames, []; return f
    trace = property(lambda s: struct.unpack("<8I", s.uc.mem_read(0x10000000 + bytes(s.uc.mem_read(0x10000000, 0x80000)).index(b"HUDTRACE"), 32)))
    status = property(lambda s: s.u32(s.share + 12)); place = property(lambda s: s.ints(s.share + 648, 8)); put = property(lambda s: s.u32(s.share + 680))


LEFT, RIGHT = 6, 2
c = Car(); check("only entered: its thread is made, and the event says that the entry was called", c.trace[2:6] == (3, 1, 1, 2) and c.entered == "AAProdigy_hud_entered_3" and not c.u32(c.share + 684), c.trace)
c.run(1500); check("in its rounds: said in its data and in the memory", c.trace[5:] == (9, 0, 0x48554431) and c.u32(c.share + 684) == 9, (c.trace, c.u32(c.share + 684)))
c = Car(); c.w32(c.share, 0); c.set_regs(c.pc, (c.thread[1],), 0x20000); c.go(c.pc); check("memory that is not the app's: it ends, and its data says why", c.trace[5:] == (5, 0, 0) and c.status == 0 and not c.u32(c.share + 684), c.trace)
fits = lambda frames, words: all(f["away"] or f["direction"] is None or words[f["road"]] == f["direction"] for f in frames)      # an arrow only ever with the words that belong to it
c = Car(); c.run(1500); check("it finds the program and is ready", c.status == 2 and not c.frames, (c.status, c.u32(c.share + 16)))
c.tell("A", LEFT); c.run(1500); f = c.new(); check("the first turn: its words at once, then its arrow too", f[0]["direction"] is None and f[0]["road"] == "A" and f[-1]["direction"] == LEFT and set(f[-1]["files"]) == {1, 7, 10}, f)
check("the measures of the car's arrow are told", c.place[:4] == [6000, 90, 60, 0x806], c.place)
c.tell("A", LEFT, far="300 m", same=True); c.run(400); f = c.new(); check("another distance: with the same arrow", f and f[-1]["far"] == "300 m" and f[-1]["direction"] == LEFT, f)
c.tell("B", RIGHT); c.run(3000); f = c.new(); check("another arrow: the last turn stays whole until it is drawn, never words alone, never an arrow with the words of another turn", f and all(x["direction"] is not None for x in f) and f[-1]["direction"] == RIGHT and f[-1]["road"] == "B" and fits(f, {"A": LEFT, "B": RIGHT}), f)
c.delay = 5000; c.tell("C", LEFT); at = c.now; c.run(3000); f = c.new(); check("it takes the car long: after 1.5 s the words of the new turn, without an arrow", f and f[-1]["road"] == "C" and f[-1]["direction"] is None and 1400 <= f[0]["at"] - at <= 2000 and fits(f, {"B": RIGHT, "C": LEFT}), [(x["at"] - at, x["road"], x["direction"]) for x in f])
c.run(4000); f = c.new(); check("and its arrow when it is there", f[-1]["direction"] == LEFT and f[-1]["road"] == "C", f)
c.delay = 600; c.tell("D", RIGHT); c.run(300); c.tell("E", LEFT); c.run(300); c.tell("F", RIGHT); c.run(3000); f = c.new(); check("turns that follow at once: the last one is shown, and none is mixed", f[-1]["road"] == "F" and f[-1]["direction"] == RIGHT and fits(f, {"C": LEFT, "D": RIGHT, "E": LEFT, "F": RIGHT}), f)
c.tell("G", arrow=0); c.run(1000); f = c.new(); check("a turn without an arrow: the words at once, and no arrow of another", f and f[0]["direction"] is None and f[0]["road"] == "G", f)
c.tell("H", LEFT); c.run(2000); c.new(); c.tell("", active=0); c.run(1000); f = c.new(); check("the end: taken away, and the signs forgotten", f[-1]["away"] and c.forgotten == 1 and not c.signs, f)
c.tell("I", LEFT); c.run(2000); c.new(); c.alive = False; c.run(5000); f = c.new(); check("the app is gone: taken away after three seconds", f[-1]["away"] and c.forgotten == 2, f); check("without a fault", c.status == 2 and not c.u32(c.share + 28))

c = Car(); mine = png(90, 60, 3); c.run(1500); c.tell("A", LEFT); c.run(1500); before = c.new()[-1]["files"]; c.give(mine); c.run(2500); f = c.new()[-1]; got = f["files"]
check("our picture: in the place of the head-up display's arrow, in a file as long as the car's", c.put == 1 and got[10].startswith(mine) and len(got[10]) == len(before[10]) and not any(got[10][len(mine):]), (c.put, len(got[10])))
im = Image.open(io.BytesIO(got[10])); im.load(); check("it can be read with what is behind its end", im.size == (90, 60)); check("the driver display's arrows are the car's", got[1] == before[1] and got[7] == before[7]); check("the words stay", f["line"] == "350 m A")
c.tell("B", RIGHT); c.run(3000); f = c.new(); check("the next turn: ours again, and the car's arrow is not to be seen in between", f and all(x["files"][10].startswith(mine) for x in f if x["files"]) and f[-1]["road"] == "B", [(x["road"], x["direction"]) for x in f])
second = png(90, 60, 77); c.give(second); c.run(2500); check("another picture of ours takes its place", c.new()[-1]["files"][10].startswith(second))
c.give(b""); c.run(4000); f = c.new()[-1]; check("none any more: the car's arrow, drawn anew", f["direction"] == RIGHT and f["files"][10] == c.signs[max(c.signs)]["files"][10][2], f["direction"])
c.give(bytes(7000)); c.run(2500); check("larger than the car's: left out", c.put == 2 and c.new()[-1]["files"][10][:4] == b"\x89PNG", c.put); c.give(png(80, 60, 3), 80, 60); c.run(2500); check("other measures: left out", c.put == 3 and Image.open(io.BytesIO(c.new()[-1]["files"][10])).size == (90, 60), c.put)
c.w32(c.picture, c.u32(c.picture) | 1); c.run(3000); check("half written: not touched", Image.open(io.BytesIO(c.new()[-1]["files"][10])).size == (90, 60)); check("without a fault", c.status == 2 and not c.u32(c.share + 28))

c = Car(locked=True); c.run(1500); c.tell("A", LEFT); c.run(1500); c.new(); c.give(mine); c.run(4000); f = c.new()
check("memory that cannot be written: caught, everything taken away, and nothing more is done", c.status == 4 and c.u32(c.share + 28) == 0xC0000005 and f[-1]["away"], (c.status, hex(c.u32(c.share + 28)), f[-1:])); c.tell("B", RIGHT); c.run(3000); check("also with the next turn", not c.new())
sys.exit("FAILED: %d" % fails if fails else 0)
