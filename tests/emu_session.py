# SPDX-License-Identifier: MIT
# The NanoEmu session helper that tests/llm110_emu.py runs (exec) with its
# own globals: os, json, socket, subprocess, time, np, Q, B, W, SHOTS, say,
# bad. It was the first part of the ScummVM test's Emu class
# (tests/scummvm_emu.py, removed with ScummVM), kept here unchanged.
class Emu:
    def __init__(self, tag, d, bt=False, icount=False):
        self.tag, self.d, self.n = tag, d, 0
        self.inp, self.log = os.path.join(W, tag + ".in"), os.path.join(W, tag + ".log")
        self.qmp, self.cap = os.path.join(W, tag + ".qmp"), os.path.join(W, tag + ".wav")
        self.sbc = os.path.join(W, tag + ".sbc")
        open(self.inp, "w").close()
        if os.path.exists(self.qmp):
            os.unlink(self.qmp)
        env = dict(os.environ, NANO7_CTL_FILE=self.inp, NANO7_BT_A2DP_OUT=self.sbc)
        m = "nano7,entry=0x0a000000,cpsr=0xd3,nand-store=%s/store.bin,audio-out=%s" % (d, self.cap)
        if bt:
            m += ",bt-peer=headset"
        extra = ["-icount", "shift=0,sleep=off"] if icount else []
        # NanoEmu keeps its saved state in the current folder: run in W
        self.p = subprocess.Popen(
            [Q, "-M", m, "-device", "loader,file=%s,addr=0x0a000000,force-raw=on" % B,
             "-device", "loader,file=%s/map.bin,addr=0x0be80000,force-raw=on" % d] + extra +
            ["-display", "none", "-qmp", "unix:%s,server,nowait" % self.qmp],
            cwd=W, env=env, stdout=open(self.log, "w"), stderr=subprocess.STDOUT)
        if not self.wait("Run /init", 300 if icount else 90):
            raise SystemExit("%s: Linux did not start" % tag)
        time.sleep(4)
        for _ in range(50):
            try:
                self.s = socket.socket(socket.AF_UNIX)
                self.s.connect(self.qmp)
                break
            except OSError:
                time.sleep(0.2)
        self.f = self.s.makefile("rw")
        self.f.readline()
        self.cmd("qmp_capabilities")

    def cmd(self, ex, **a):
        self.f.write(json.dumps({"execute": ex, "arguments": a} if a else {"execute": ex}) + "\n")
        self.f.flush()
        while True:
            r = json.loads(self.f.readline())
            if "return" in r or "error" in r:
                return r

    def lines(self):
        return [l for l in open(self.log, errors="replace").read().splitlines()
                if not l.startswith("[nano7")]

    def has(self, pat):
        return any(pat in l and "echo" not in l for l in self.lines())

    def last(self, pat):
        m = [l.strip() for l in self.lines() if pat in l and "echo" not in l]
        return m[-1] if m else ""

    def count(self, pat):
        return sum(1 for l in self.lines() if pat in l and "echo" not in l)

    def wait_count(self, pat, t, n=1):
        end = time.time() + t
        while time.time() < end:
            if self.count(pat) >= n:
                return True
            time.sleep(0.5)
        return False

    def wait(self, pat, t):
        end = time.time() + t
        while time.time() < end:
            if self.has(pat):
                return True
            time.sleep(0.5)
        return False

    def sh(self, line):
        with open(self.inp, "a") as f:
            f.write(line + "\n")

    # one shell command; its output lines
    def run(self, line, t=120):
        self.n += 1
        mark = "DONE_%d" % self.n
        start = len(self.lines())
        self.sh("%s; echo %s=$?" % (line, mark))
        if not self.wait(mark + "=", t):
            bad("%s: no end of: %s" % (self.tag, line))
            return []
        return [l for l in self.lines()[start:] if mark not in l]

    def val(self, line):
        out = [l.strip() for l in self.run(line) if l.strip() and not l.strip().startswith("~ #")
               and not l.lstrip().startswith("[")]
        return out[-1] if out else ""

    # buttons: p Power, spc Play/Pause, up/down Volume, h Home (NanoEmu keys)
    def button(self, k, hold=0.25):
        for down in (True, False):
            self.cmd("input-send-event", events=[
                {"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": k}}}])
            if down:
                time.sleep(hold)
        time.sleep(0.3)

    # touch at a point of the sideways view (432 x 240, Home on the right)
    def touch(self, vx, vy, down):
        ev = [{"type": "abs", "data": {"axis": "x", "value": int((239 - vy) * 32767 / 239)}},
              {"type": "abs", "data": {"axis": "y", "value": int(vx * 32767 / 431)}}]
        if down is not None:
            ev.append({"type": "btn", "data": {"down": down, "button": "left"}})
        self.cmd("input-send-event", events=ev)

    def tap(self, x, y, hold=0.25):
        self.touch(x, y, True)
        time.sleep(hold)
        self.touch(x, y, False)
        time.sleep(0.4)

    def drag(self, x0, y0, x1, y1, hold, steps=4):
        self.touch(x0, y0, True)
        time.sleep(0.15)
        for i in range(1, steps + 1):
            self.touch(x0 + (x1 - x0) * i // steps, y0 + (y1 - y0) * i // steps, None)
            time.sleep(0.05)
        time.sleep(hold)
        self.touch(x1, y1, False)
        time.sleep(0.3)

    def shot(self, name):
        from PIL import Image
        ppm = os.path.join(W, self.tag + ".ppm")
        self.cmd("screendump", filename=ppm)
        path = os.path.join(SHOTS, name + ".png")
        Image.open(ppm).rotate(90, expand=True).save(path)
        os.unlink(ppm)
        return path

