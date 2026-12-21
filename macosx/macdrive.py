# SPDX-License-Identifier: MIT
"""macdrive: drives Mac OS X 10.1 in this computer's qemu-system-ppc for
make-macosx-image.py, the way a person at the Mac would: keys and the mouse
through QMP (QEMU's machine protocol), the screen read back as pictures.

The single-user console (a root shell at boot, text on the screen only) is
read by its font: the console draws 8 x 16 cells, so con_learn() types a line
of every character it needs, finds each one's cell in the echo, and from
then on con_lines() reads any line of the screen as text. No picture of the
Mac's is stored here: the font is learnt from the Mac itself at each build.
"""
import json, os, shutil, socket, struct, subprocess, tempfile, time, zlib


class Shot:
    """a screenshot: QEMU's screendump (PPM), RGB bytes; Python's own modules only"""
    def __init__(self, path):
        d = open(path, "rb").read()
        parts, i = [], 0
        while len(parts) < 4:			# P6, width, height, maxval, then one whitespace byte
            while d[i:i + 1].isspace():
                i += 1
            if d[i:i + 1] == b"#":
                i = d.index(b"\n", i) + 1
                continue
            j = i
            while not d[j:j + 1].isspace():
                j += 1
            parts.append(d[i:j])
            i = j
        if parts[0] != b"P6" or parts[3] != b"255":
            raise SystemExit("screendump: not a PPM this reads")
        self.w, self.h = int(parts[1]), int(parts[2])
        self.rgb = d[i + 1:i + 1 + self.w * self.h * 3]

    def __eq__(self, o):
        return isinstance(o, Shot) and self.rgb == o.rgb

    def diff_box(self, o):
        """(x0, y0, x1, y1) of what differs from o, or None"""
        rows = [y for y in range(self.h) if self.rgb[y * self.w * 3:(y + 1) * self.w * 3] != o.rgb[y * self.w * 3:(y + 1) * self.w * 3]]
        if not rows:
            return None
        xs = []
        for y in rows:
            a, b = self.rgb[y * self.w * 3:(y + 1) * self.w * 3], o.rgb[y * self.w * 3:(y + 1) * self.w * 3]
            px = [x for x in range(self.w) if a[x * 3:x * 3 + 3] != b[x * 3:x * 3 + 3]]
            xs += [px[0], px[-1]]
        return min(xs), rows[0], max(xs) + 1, rows[-1] + 1

    def bits(self, x, y, w, h):
        """the box as 0/1 a pixel (light or dark), row by row"""
        out = bytearray()
        for yy in range(y, y + h):
            r = self.rgb[(yy * self.w + x) * 3:(yy * self.w + x + w) * 3]
            out += bytes(1 if r[k] + r[k + 1] + r[k + 2] > 384 else 0 for k in range(0, len(r), 3))
        return bytes(out)

    def save_png(self, path):
        raw = b"".join(b"\0" + self.rgb[y * self.w * 3:(y + 1) * self.w * 3] for y in range(self.h))
        chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
        open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", self.w, self.h, 8, 2, 0, 0, 0))
                               + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


class Mac:
    def __init__(self, qemu, firmware, work, args, log="qemu.log"):
        self.w = work
        os.makedirs(work, exist_ok=True)
        # the control socket in a short folder of its own: a socket's path
        # has at most 103 bytes (a Mac), and the work folder may be deep
        self.sd = tempfile.mkdtemp(prefix="macq")
        self.qs = os.path.join(self.sd, "q.sock")
        cmdline = [qemu, "-L", firmware] + args + ["-display", "none", "-monitor", "none", "-serial", "none",
                                                  "-qmp", "unix:%s,server=on,wait=off" % self.qs]
        self.p = subprocess.Popen(cmdline, stdout=open(os.path.join(work, log), "w"), stderr=subprocess.STDOUT)
        for _ in range(200):
            try:
                self.s = socket.socket(socket.AF_UNIX)
                self.s.connect(self.qs)
                break
            except OSError:
                if self.p.poll() is not None:
                    raise SystemExit("QEMU stopped at once: %s (%s)" % (open(os.path.join(work, log)).read().strip()[-300:], os.path.join(work, log)))
                time.sleep(0.1)
        else:
            raise SystemExit("no QMP socket from QEMU")
        self.f = self.s.makefile("rw")
        self.f.readline()
        self.cmd("qmp_capabilities")
        self.pos = None			# the pointer, once corner() has put it somewhere known
        self.font = {}

    # ---- QMP ----
    def cmd(self, ex, **a):
        self.f.write(json.dumps({"execute": ex, "arguments": a} if a else {"execute": ex}) + "\n")
        self.f.flush()
        while True:
            r = json.loads(self.f.readline())
            if "return" in r or "error" in r:
                if "error" in r:
                    raise SystemExit("QMP %s: %s" % (ex, r["error"]))
                return r["return"]

    def quit(self):
        if self.p.poll() is None:		# (after halt the Mac has powered off already)
            try:
                self.cmd("quit")
            except Exception:
                pass
        try:
            self.p.wait(timeout=60)
        except subprocess.TimeoutExpired:
            self.p.kill()
            self.p.wait()
        for x in (self.f, self.s):
            try:
                x.close()
            except Exception:
                pass
        shutil.rmtree(self.sd, ignore_errors=True)

    # ---- the screen ----
    def shot(self, name=None):
        ppm = os.path.join(self.w, "shot.ppm")
        self.cmd("screendump", filename=ppm)
        im = Shot(ppm)
        os.unlink(ppm)
        if name:
            im.save_png(os.path.join(self.w, name + ".png"))
        return im

    def settle(self, quiet=4.0, most=300.0, every=1.0):
        """until the screen has not changed for QUIET seconds (at most MOST)"""
        t0 = time.time()
        prev, still = self.shot(), time.time()
        while time.time() - t0 < most:
            time.sleep(every)
            im = self.shot()
            if im != prev:
                prev, still = im, time.time()
            elif time.time() - still >= quiet:
                return im
        return prev

    # ---- keys ----
    PLAIN = {" ": "spc", ".": "dot", "-": "minus", "/": "slash", "\n": "ret", "=": "equal", ";": "semicolon",
             "'": "apostrophe", ",": "comma", "[": "bracket_left", "]": "bracket_right", "\\": "backslash",
             "`": "grave_accent"}
    SHIFT = {"~": "grave_accent", "_": "minus", "\"": "apostrophe", "(": "9", ")": "0", "|": "backslash", "*": "8",
             ">": "dot", "<": "comma", ":": "semicolon", "&": "7", "$": "4", "!": "1", "@": "2", "#": "3", "%": "5",
             "^": "6", "+": "equal", "?": "slash", "{": "bracket_left", "}": "bracket_right"}

    def keys(self, *ks, hold=0.08):
        ev = lambda down, kk: [{"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": k}}} for k in kk]
        self.cmd("input-send-event", events=ev(True, ks))
        time.sleep(hold)
        self.cmd("input-send-event", events=ev(False, list(reversed(ks))))
        time.sleep(0.12)

    def type(self, text):
        for ch in text:
            if ch.isupper():
                self.keys("shift", ch.lower())
            elif ch in self.SHIFT:
                self.keys("shift", self.SHIFT[ch])
            else:
                self.keys(self.PLAIN.get(ch, ch))

    # ---- the mouse (ADB, relative; exact once Mac OS X's acceleration is off) ----
    def rel(self, dx, dy):
        while dx or dy:
            sx, sy = max(-60, min(60, dx)), max(-60, min(60, dy))
            self.cmd("input-send-event", events=[{"type": "rel", "data": {"axis": "x", "value": sx}},
                                                 {"type": "rel", "data": {"axis": "y", "value": sy}}])
            dx -= sx
            dy -= sy
            time.sleep(0.02)

    def corner(self):
        self.rel(-1400, -900)
        self.pos = [0, 0]

    def move(self, x, y):
        if self.pos is None:
            self.corner()
        self.rel(x - self.pos[0], y - self.pos[1])
        self.pos = [x, y]

    def button(self, down):
        self.cmd("input-send-event", events=[{"type": "btn", "data": {"down": down, "button": "left"}}])

    def click(self, x, y, n=1, ctrl=False):
        self.move(x, y)
        time.sleep(0.3)
        if ctrl:
            self.cmd("input-send-event", events=[{"type": "key", "data": {"down": True, "key": {"type": "qcode", "data": "ctrl"}}}])
            time.sleep(0.2)
        for _ in range(n):
            self.button(True)
            time.sleep(0.1)
            self.button(False)
            time.sleep(0.15)
        if ctrl:
            time.sleep(0.2)
            self.cmd("input-send-event", events=[{"type": "key", "data": {"down": False, "key": {"type": "qcode", "data": "ctrl"}}}])

    def drag(self, x0, y0, x1, y1, steps=20):
        self.move(x0, y0)
        time.sleep(0.5)
        self.button(True)
        time.sleep(0.3)
        for i in range(1, steps + 1):
            self.move(x0 + (x1 - x0) * i // steps, y0 + (y1 - y0) * i // steps)
            time.sleep(0.05)
        time.sleep(0.3)
        self.button(False)
        time.sleep(1.5)

    # ---- the single-user console: 8 x 16 cells, read by the font it draws ----
    CW, CH = 8, 16
    LEARN = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789./-_:=#%+,()@;<>\"[]$*|?&{}~^"

    def _cell(self, im, col, row):
        return im.bits(col * self.CW, row * self.CH, self.CW, self.CH)

    def con_learn(self):
        """types an echo of LEARN and learns each character's cell from the line it prints"""
        self.type("echo '" + self.LEARN + "'\n")
        time.sleep(2)
        im = self.shot()
        rows = im.h // self.CH
        blank = bytes(self.CW * self.CH)
        # the echo's output: the last row whose first cells are not blank and that is not the prompt
        for row in range(rows - 1, -1, -1):
            cells = [self._cell(im, c, row) for c in range(len(self.LEARN))]
            if all(c != blank for c in cells[:20]) and len(set(cells)) >= len(set(self.LEARN)) - 2:
                break
        else:
            raise SystemExit("the console's echo was not found (see %s)" % self.w)
        self.font = {blank: " "}
        for ch, c in zip(self.LEARN, cells):
            self.font.setdefault(c, ch)
        if len(self.font) < len(set(self.LEARN)):
            raise SystemExit("the console's font: only %d of %d characters apart" % (len(self.font), len(set(self.LEARN)) + 1))

    def con_lines(self, im=None):
        im = im or self.shot()
        cols, rows = im.w // self.CW, im.h // self.CH
        out = []
        for row in range(rows):
            out.append("".join(self.font.get(self._cell(im, c, row), "?") for c in range(cols)).rstrip())
        return out

    def con_run(self, line, mark, most=120):
        """types LINE (a shell command) followed by an echo of MARK, and waits until MARK
        shows on a line of its own; returns the screen's lines from the command on"""
        self.type(line + "; echo " + mark + "\n")
        t0 = time.time()
        while time.time() - t0 < most:
            time.sleep(1)
            ls = self.con_lines()
            if mark in ls:			# its own line (the command line has "echo " before it)
                return ls
        raise SystemExit("no %s within %d s after: %s (see %s)" % (mark, most, line, self.w))
