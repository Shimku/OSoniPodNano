#!/usr/bin/env python3
"""TempleOS in NanoEmu, used the way a person uses it: "templeos" in the
bundle's boot slot (its Home tile), the TempleOS kit's folder on the test
volume.

  templeos/tests/templeos_emu.py LINUX_BIN QEMU OUT TEMPLEOS_SQFS TEMPLEOS_SH

LINUX_BIN: an os-tiles linux.bin with the "templeos" target; TEMPLEOS_SQFS:
templeos/make-templeos-image.sh's. The iPod is held on its side: taps are in
the 432 x 240 view (tests/linux_tile_emu.py's tap). Steps (screenshots in
OUT/shots for a person to look at):
  start     templeos.sh began, the image mounted
  runs      QEMU's display says TempleOS runs (the saved machine loaded),
            within 3 minutes; the screen is TempleOS's and the keyboard's
  type      "Dir;" typed six times on the on-screen keyboard (Shift, d,
            i, r, ;, then Enter): the screen changes (TempleOS lists its
            home folder six times)
  follow    after Dir;, the view is at the left edge and has gone down to
            the next prompt (kernel log)
  sound     "Beep;": TempleOS's PC speaker, through QEMU's OSS sound,
            in the iPod's sound out (NanoEmu's audio.wav), for about its
            0.5 s (TempleOS keeps time: machine.txt's -icount)
  zoom      Volume -: full width, then the whole screen; Volume + back
  hide      Home hides the keyboard, Home brings it back (the kernel log)
  double    Volume + from one to one: double
  click     pad (touch's first mode): the pointer pushed into the bottom
            left corner, slid onto TempleOS's "Help & Index" link (whole
            screen, keyboard hidden), a tap: the help opens
  esc       Shift Esc closes it (without saving: Esc saves, onto the CD)
  tap       tap mode (fn, mode): a tap on the link itself opens it
  menu      win: TempleOS's pull-down menu; win again: gone
  ctrl-m    Ctrl, m: the personal menu
  f1        F1 (fn layer): help
  game      "FlapBat;" typed on the keyboard: the game (compiled before the
            machine was saved, templeos/nano-patch.hc) starts, a space
            closes its first message (top left: often outside the view),
            Shift Esc ends it and the games list is back
  terminal  Shift Esc at the command line ends the terminal: a new one
            opens by itself (white, not TempleOS's blue background)
  frames    the kernel log has TempleOS's frames a second (QEMU's VGA
            counts them; a click waits for two of them)
  always    no STOPPED from templeos.sh, QEMU still running, no Oops,
            segfault or OOM kill
  exit      Home held 2 s restarts the iPod
"""
import os, re, sys, time

BIN, Q, W, SQFS, SH = (os.path.abspath(a) for a in sys.argv[1:6])
R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
T = os.path.join(R, "tests")
sys.path.insert(0, T)
os.makedirs(W, exist_ok=True)
src = open(os.path.join(T, "linux_tile_emu.py")).read()
src = src[:src.index("\ne = Emu()")]
d = os.path.join(W, "vol")
args = [sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "80",
        "--add", SQFS + "=TempleOS/templeos.sqfs", "--add", SH + "=TempleOS/templeos.sh"]
src = src.replace('[sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "48"]', repr(args))
src = src.replace('n7slot.write_target(bytearray(open(BIN, "rb").read()), "linux")',
                  'n7slot.write_target(bytearray(open(BIN, "rb").read()), "templeos")')
assert '"templeos")' in src
# the iPod's sound out, recorded (the sound step)
src = src.replace('m = "nano7,entry=0x0a000000,cpsr=0xd3,nand-store=%s" % store',
                  'm = "nano7,entry=0x0a000000,cpsr=0xd3,nand-store=%s,audio-out=%s" % (store, os.path.join(W, "audio.wav"))')
assert "audio-out" in src
g = {"__file__": os.path.join(T, "linux_tile_emu.py"), "__name__": "templeos"}
sys.argv = [g["__file__"], BIN, Q, W]
exec(compile(src, g["__file__"], "exec"), g)
from PIL import Image, ImageChops, ImageStat  # noqa: E402

fails = []


def step(k, ok, note=""):
    print("  %s %s %s" % ("PASS" if ok else "FAIL", k, note), flush=True)
    if not ok:
        fails.append(k)


SHOTS = os.path.join(W, "shots")


def shot(name):
    e.shot(name)
    return os.path.join(SHOTS, name + ".png")


def diff(a, b):
    return ImageStat.Stat(ImageChops.difference(Image.open(a).convert("RGB"), Image.open(b).convert("RGB"))).mean[0]


# the on-screen keyboard (templeos/qemu/nano-ui.c): 5 rows of 26 px from
# y 110, 12 columns of 36 px
def key(row, col):
    return (col * 36 + 18, 110 + row * 26 + 13)


K = {"shift": key(3, 0), "d": key(2, 3), "i": key(1, 8), "r": key(1, 4), ";": key(2, 10), "ent": key(3, 11),
     "b": key(3, 5), "e": key(1, 3), "p": key(1, 10), "f": key(2, 4), "l": key(2, 9), "a": key(2, 1),
     "t": key(1, 5), "spc": key(4, 4)}
# more, by column (space is 4 wide); mode and F1 on the fn layer
KEY = dict(K, esc=key(0, 0), win=key(4, 1), ctrl=key(2, 0), m=key(3, 7), fn=key(4, 0), mode=key(3, 3), F1=key(0, 1))


def sound_seconds():
    """seconds of sound in the iPod's sound out (NanoEmu's audio.wav, 44.1
    kHz stereo, its header not yet finished). NanoEmu writes only what the
    iPod plays, so the silence between sounds is not in it: counted in
    tenths of a second that are not silent"""
    import struct
    try:
        b = open(os.path.join(W, "audio.wav"), "rb").read()[44:]
    except OSError:
        return 0.0
    n = len(b) // 2
    smp = struct.unpack("<%dh" % n, b[:n * 2])
    q = 44100 * 2 // 10
    return sum(1 for i in range(0, n, q) if max(abs(x) for x in smp[i:i + q]) > 300) / 10.0

e = g["Emu"]()
try:
    step("start", bool(e.wait(r"templeos: start", 120)), "templeos.sh began")
    t0 = time.time()
    m = e.wait(r"nano display: TempleOS runs", 180)
    step("runs", bool(m), "%.0f s after templeos.sh began" % (time.time() - t0) if m else "not by 3 minutes")
    time.sleep(6)
    a = shot("01-templeos")
    mean = ImageStat.Stat(Image.open(a).convert("L")).mean[0]
    step("screen", mean > 40, "mean brightness %.0f (TempleOS's white windows, the dark keyboard)" % mean)

    # where the view is (Power twice: the keyboard hidden and back, each a
    # line in the kernel log), before and after typing
    def view_now():
        n = len(re.findall(r"nano display: zoom", e.text()))
        e.key("p"); time.sleep(2); e.key("p"); time.sleep(2)
        zl = re.findall(r"nano display: (zoom [^\r\n]*)", e.text())[n:]
        m = re.search(r"view (-?\d+) (-?\d+)", zl[0]) if zl else None
        return (int(m.group(1)), int(m.group(2))) if m else None, zl[0] if zl else "no line"
    v0, _ = view_now()
    a = shot("01b-templeos")
    # six times: one terminal fills the screen (templeos/nano-patch.hc), so
    # it takes that much output to push the prompt below the view
    for k in ("shift", "d", "i", "r", ";") * 6 + ("ent",):
        e.tap(*K[k])
    time.sleep(10)
    b = shot("02-dir")
    step("type", diff(a, b) > 1.0, "Dir; typed (six times): the screen changed by %.1f" % diff(a, b))
    # one to one, TempleOS's command line in its left window: the view stays
    # at its left edge (typing there never sends it to the window beside it)
    # and goes down with the output to the next prompt (TempleOS's cursor)
    v1, line = view_now()
    step("follow", bool(v0 and v1) and v1[0] == 0 and v1[1] > v0[1],
         "%s (before typing: view %s)" % (line, "%d %d" % v0 if v0 else "?"))

    before = sound_seconds()
    for k in ("shift", "b", "e", "e", "p", ";", "ent"):
        e.tap(*K[k])
    time.sleep(6)
    shot("02b-beep")
    beep = sound_seconds() - before
    step("sound", 0.2 <= beep <= 1.0, "Beep; played %.1f s (TempleOS's Beep is 0.5 s; 4 s when its clock ran slow)" % beep)
    def slide(x0, y0, x1, y1):
        """a finger put down, moved two pixels at a time, lifted"""
        n = max(abs(x1 - x0), abs(y1 - y0)) // 2 + 1
        e.touch(x0, y0, True); time.sleep(0.05)
        for i in range(1, n + 1):
            e.touch(x0 + (x1 - x0) * i // n, y0 + (y1 - y0) * i // n, True); time.sleep(0.03)
        e.touch(x1, y1, False); time.sleep(0.3)

    def until(base, name, thresh, limit=30):
        """screenshots every 2 s until the screen differs from base by more
        than thresh (or limit s): the last one, the difference, the time"""
        t0 = time.time()
        while True:
            time.sleep(2)
            p = shot(name)
            d = diff(base, p)
            if d > thresh or time.time() - t0 >= limit:
                return p, d, time.time() - t0

    def tapk(*keys):
        for k in keys:
            e.tap(*KEY[k])
        time.sleep(0.5)


    n0 = len(re.findall(r"nano display: zoom", e.text()))
    e.key("down"); time.sleep(3)
    shot("03-full-width")
    e.key("down"); time.sleep(3)
    shot("04-whole-screen")
    e.key("up"); e.key("up"); time.sleep(3)
    zl = re.findall(r"nano display: (zoom [^\r\n]*)", e.text())[n0:]
    zs = [re.sub(r", view .*", "", z) for z in zl]
    step("zoom", zs[:4] == ["zoom full width, keyboard shown", "zoom whole screen, keyboard shown",
                            "zoom full width, keyboard shown", "zoom one to one, keyboard shown"], " / ".join(zl[:4]))

    e.key("home"); time.sleep(3)
    shot("05-keyboard-hidden")
    e.key("home"); time.sleep(3)
    zl = re.findall(r"nano display: (zoom [^\r\n]*)", e.text())[n0 + 4:]
    zs = [re.sub(r", view .*", "", z) for z in zl]
    step("hide", zs[:2] == ["zoom one to one, keyboard hidden", "zoom one to one, keyboard shown"], " / ".join(zl[:2]))


    # Volume + from one to one: double
    n3 = len(re.findall(r"nano display: zoom", e.text()))
    e.key("up"); time.sleep(3)
    shot("05b-double")
    zl = re.findall(r"nano display: (zoom [^\r\n]*)", e.text())[n3:]
    step("double", bool(zl) and zl[0].startswith("zoom double, keyboard shown"), zl[0] if zl else "no line")
    e.key("down"); time.sleep(2)


    # the whole screen, keyboard hidden: TempleOS's 640 x 480 at half size
    # in the middle of the view (56 px each side); "Help & Index" is at
    # about (40, 51) of TempleOS's screen
    e.key("down"); e.key("down"); e.key("home"); time.sleep(3)
    c0 = shot("06-whole-hidden")
    # pad, touch's first mode: two long slides down and left push the pointer
    # into TempleOS's bottom left corner (0, 479); a slide of 20, -214 view
    # pixels (40, -428 of TempleOS's at half size) takes it to the link; a
    # tap anywhere clicks where it is
    slide(380, 20, 60, 220)
    slide(380, 20, 60, 220)
    slide(100, 226, 120, 12)
    e.tap(200, 120)
    c1, d, w = until(c0, "07-help", 5.0)
    step("click", d > 5.0, "pad: the pointer slid onto Help & Index, a tap: the help opens (%.1f, %.0f s)" % (d, w))
    # Shift Esc closes it without saving (Esc saves, and TempleOS's files
    # are on its CD: an error); the keyboard shown again
    e.key("home"); time.sleep(3)
    h1 = shot("08-help-keyboard")
    tapk("shift", "esc")
    h2, d, w = until(h1, "09-help-closed", 2.0)
    step("esc", d > 2.0, "Shift Esc: the help closed (%.1f, %.0f s)" % (d, w))
    # tap mode (fn, mode, abc): a tap on the link clicks it where it is
    tapk("fn", "mode", "fn")
    e.key("home"); time.sleep(3)
    d0 = shot("10-tap-mode")
    e.tap(56 + 40 // 2, 51 // 2)
    d1, d, w = until(d0, "11-tap-help", 5.0)
    step("tap", d > 5.0, "tap mode: a tap on Help & Index opens it (%.1f, %.0f s)" % (d, w))
    e.key("home"); time.sleep(3)
    g0 = shot("11b-tap-help-keyboard")
    tapk("shift", "esc")
    until(g0, "11c-closed", 2.0)
    tapk("fn", "mode", "mode", "fn")		# tap, pan, pad again
    # TempleOS's pull-down menu: win held (tapped once), let go (again)
    k0 = shot("12-before-menu")
    tapk("win"); time.sleep(6)
    k1 = shot("13-menu")
    tapk("win"); time.sleep(6)
    k2 = shot("14-menu-gone")
    step("menu", diff(k0, k1) > 1.0 and diff(k1, k2) > 1.0,
         "win: the pull-down menu (%.1f), win again: gone (%.1f)" % (diff(k0, k1), diff(k1, k2)))
    # Ctrl M: TempleOS's personal menu; Esc
    tapk("ctrl", "m")
    m1, d, w = until(k2, "15-ctrl-m", 2.0)
    step("ctrl-m", d > 2.0, "Ctrl, m: the personal menu (%.1f, %.0f s)" % (d, w))
    tapk("shift", "esc")
    f0, _, _ = until(m1, "16-before-f1", 2.0)
    time.sleep(2)
    f0 = shot("16-before-f1")
    tapk("fn", "F1", "fn")
    f1, d, w = until(f0, "17-f1", 2.0)
    step("f1", d > 2.0, "F1: help (%.1f, %.0f s)" % (d, w))
    tapk("shift", "esc")
    f2, _, _ = until(f1, "18-after", 2.0)
    # a game from the start screen's list, typed at the command line:
    # FlapBat; (its first message closed with a space, then Shift Esc ends
    # it: the list again). The clicks above left TempleOS's cursor on the
    # Help & Index link, and typing goes where it is: End (fn layer) takes
    # it to the end, the command line
    time.sleep(3)
    tapk("fn")
    e.tap(*key(2, 4))
    tapk("fn")
    time.sleep(3)
    g0 = shot("19-before-game")
    for k in ("shift", "f", "l", "a", "p", "shift", "b", "a", "t", ";", "ent"):
        e.tap(*K[k])
    g1, d1, w1 = until(g0, "20-game-message", 2.0, 20)
    tapk("spc")
    time.sleep(15)
    g2 = shot("21-game")
    tapk("shift", "esc")
    g3, d3, w3 = until(g2, "22-game-ended", 5.0, 60)
    step("game", diff(g0, g2) > 5.0 and d3 > 5.0,
         "FlapBat; its message (%.1f, %.0f s), playing (%.1f), Shift Esc: ended (%.1f, %.0f s)" % (d1, w1, diff(g0, g2), d3, w3))
    time.sleep(5)
    shot("23-after-game")
    time.sleep(3)
    tapk("shift", "esc")
    time.sleep(25)
    f2 = shot("24-terminal-again")
    bright = ImageStat.Stat(Image.open(f2).convert("L").crop((132, 0, 240, 432))).mean[0]
    step("terminal", bright > 150, "Shift Esc at the command line, then a new terminal: mean brightness %.0f (the blue background: about 30)" % bright)

    t = e.text()
    m = re.search(r"nano display: TempleOS draws ([0-9.]+) frames a second", t)
    step("frames", bool(m) and float(m.group(1)) > 0,
         "TempleOS's frames counted (QEMU's VGA): %s a second" % (m.group(1) if m else "no line"))
    bad = [l for l in t.splitlines() if re.search(r"templeos: STOPPED|QEMU ended|Oops|segfault|Out of memory: Killed", l)]
    # (and TempleOS's own debugger: a black screen of white text)
    dark = ImageStat.Stat(Image.open(f2).convert("L").crop((0, 0, 240, 432))).mean[0]
    step("no-debugger", dark > 40, "the screen at the end: mean brightness %.0f (TempleOS's debugger is black)" % dark)
    step("always", not bad, (bad or [""])[0][-140:])
    for l in t.splitlines():
        if "templeos:" in l or "nano display:" in l:
            print("   ", l.strip()[-150:])
    # the way out, as everywhere: Home held 2 s restarts the iPod (the kernel)
    at = len(e.text())
    e.key("home", hold=2.6)
    step("exit", bool(e.wait(r"Home held for 2 seconds, restarting the iPod", 20, at)), "Home held 2 s")
finally:
    e.p.kill()
print("RESULT %s" % ("PASS" if not fails else "FAIL " + " ".join(fails)))
