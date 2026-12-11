#!/usr/bin/env python3
"""webOS 1.4.5 in NanoEmu, used the way a person uses it on the iPod: started
from its Home tile ("webos" in the bundle's boot slot, no shell) or from the
Linux tile's shell, then the launcher, an app from it, the card view, Phone,
Calendar and Contacts.

  webos/tests/webos_ui_emu.py LINUX_BIN QEMU OUT WEBOS_SQFS KIT_WEBOS_DIR
      [--shell] [--tests DIR] [--mon] [--wait-launcher S] [--icount N] [--slow F] [--early-launcher] [--poll S] [--sweep ID,ID,...] [--diag S] [--diag-grep RE] [--gdb PORT] [--curated] [--timezone ZONE] [--marks LINESTART,...]

LINUX_BIN: the os-tiles linux.bin; KIT_WEBOS_DIR: the kit's iPod/webOS files
(webos.sh, touchhid, fbshim.so, fbscale, wallpaper.png). --tests: the
repository's tests folder with linux_tile_emu.py, n7slot.py and
nand_store.py (default: this repository's). --mon: a copy of webos.sh that
also logs memory and the busiest processes every 20 s (test only).
--icount N: NanoEmu counts guest time in instructions (2^N ns each), so
webOS runs at a set speed instead of the Mac's (N=2: 250 million a second).
Steps (screenshots in OUT/shots):
  first_screen  the dock, timed from the tap (the Palm logo before it)
  launcher      the dock's arrow: the launcher with its app icons (the
                icon grid is colourful, not the bare grey panel)
  memos         Memos from the launcher opens (the screen is mostly light)
  card_view     Home briefly: the card view, then the card flicked up
  phone         Phone from the dock, 6 5 6 5 typed
  calendar      Calendar from the dock (screenshot after 60 s)
  contacts      Contacts from the dock (screenshot after 60 s)
  always        no STOPPED, no Oops, segfault or OOM kill, LunaSysMgr running
"""
import os, re, shutil, subprocess, sys, time

BIN, Q, W, SQFS, KD = (os.path.abspath(a) for a in sys.argv[1:6])
ARGV = list(sys.argv)
opt = lambda k, d: ARGV[ARGV.index(k) + 1] if k in ARGV else d
SHELL = "--shell" in ARGV
CURATED = "--curated" in ARGV      # webos-5's dock (Phone, Clock, Calculator, Help) and launcher (settings)
MON = "--mon" in ARGV
WAIT_L = float(opt("--wait-launcher", "20"))
R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
T = os.path.abspath(opt("--tests", os.path.join(R, "tests")))
sys.path.insert(0, T)
os.makedirs(W, exist_ok=True)
kd = KD
if MON:
    kd = os.path.join(W, "kit")
    os.makedirs(kd, exist_ok=True)
    for f in os.listdir(KD):
        shutil.copy(os.path.join(KD, f), kd)
    s = open(os.path.join(KD, "webos.sh")).read()
    mon = r'''
( prev=; while :; do sleep 20
  m=$(awk '/MemAvailable/ {a=$2} /SwapTotal/ {t=$2} /SwapFree/ {f=$2} END {printf "avail %d MB swap %d/%d MB", a/1024, (t-f)/1024, t/1024}' /proc/meminfo)
  cur=$(for p in /proc/[0-9]*; do read -r l < $p/stat 2>/dev/null && echo "$l"; done | awk '{ print $1, $2, $14+$15 }')
  top=$(echo "$cur" | awk -v prev="$prev" 'BEGIN { n=split(prev, a, ";"); for (i=1;i<=n;i++) { split(a[i], b, " "); o[b[1]]=b[2] } }
        { k=$1; t=$NF; if (k in o) { d=t-o[k]; if (d>0) printf "%s %d\n", $2, d } }' | sort -k2 -n -r | head -4 | tr '\n' ' ')
  prev=$(echo "$cur" | awk '{ printf "%s %s;", $1, $NF }')
  echo "webos-mon: $m | $top | UTC $(date -u +%H:%M), webOS $(chroot /tmp/w /bin/date +%H:%M%Z 2>/dev/null)" > /dev/kmsg
  [ -f /tmp/wo/fbscale.log ] && echo "webos-mon: $(tail -n 1 /tmp/wo/fbscale.log)" > /dev/kmsg
done ) &
'''
    DIAG = opt("--diag", "")
    if opt("--diag-grep", ""):
        mon = "DIAGRE='%s'\n" % opt("--diag-grep", "") + mon
    if DIAG:
        # test only: at DIAG s, the CPU of each of LunaSysMgr's threads over
        # 10 s, their states, and the end of webOS's own logs
        mon += r'''
( sleep %s
  p=$(pidof LunaSysMgr | cut -d' ' -f1)
  snap() { for t in /proc/$p/task/*; do read -r l < $t/stat 2>/dev/null && echo "$l"; done | awk '{ print $1, $2, $3, $14 + $15 }'; }
  snap > /tmp/diag1; sleep 10; snap > /tmp/diag2
  awk 'NR == FNR { a[$1] = $4; next } { d = $4 - a[$1]; if (d > 3) print $1, $2, $3, d }' /tmp/diag1 /tmp/diag2 |
    while read -r l; do echo "webos-diag: thread (tid name state ticks/10s) $l" > /dev/kmsg; done
  for t in /proc/$p/task/*; do echo "webos-diag: wchan $(basename $t) $(cat $t/wchan 2>/dev/null)" > /dev/kmsg; done
  busy=$(awk 'NR == FNR { a[$1] = $4; next } { d = $4 - a[$1]; if (d > m) { m = d; t = $1 } } END { print t }' /tmp/diag1 /tmp/diag2)
  i=0; while [ $i -lt 10 ]; do echo "webos-diag: syscall $busy $(cat /proc/$p/task/$busy/syscall 2>/dev/null)" > /dev/kmsg; i=$((i + 1)); done
  grep ' r-xp ' /proc/$p/maps | while read -r l; do echo "webos-diag: map $l" > /dev/kmsg; done
  echo "webos-diag: gdb now" > /dev/kmsg; sleep 60
  ls -la /tmp/w/var/log/ 2>&1 | while read -r l; do echo "webos-diag: log dir: $l" > /dev/kmsg; done
  for f in /tmp/w/var/log/messages /tmp/wo/lunasysmgr.log /tmp/wo/pmsyslogd.log /tmp/wo/powerd.log /tmp/wo/lunasysservice.log; do
    [ -f $f ] && grep -i -E "${DIAGRE:-.}" $f | grep -v 'Probe charger' | tail -n 40 | while read -r l; do echo "webos-diag: ${f##*/}: $l" | cut -c1-300 > /dev/kmsg; done
  done
  echo "webos-diag: done" > /dev/kmsg ) &
''' % DIAG
    SWEEP = opt("--sweep", "")
    if SWEEP:
        # test only: each app opened by its id, a screenshot asked for 40 s
        # later (the harness takes it at once), LunaSysMgr's CPU over the
        # next 10 s (an app still loading keeps it busy), then every app
        # (com.palm.app.*) but Phone closed
        mon += r'''
( sleep 150
  ticks() { p=$(pidof LunaSysMgr | cut -d' ' -f1); [ -n "$p" ] && awk '{ print $14 + $15 }' /proc/$p/stat || echo 0; }
  for id in %s; do
    chroot /tmp/w /usr/bin/luna-send -n 1 palm://com.palm.applicationManager/open "{\"id\":\"$id\"}" > /dev/null 2>&1 &
    echo "webos-app: open $id" > /dev/kmsg
    sleep 40
    a=$(ticks); sleep 10; b=$(ticks)
    echo "webos-app: shot $id cpu $(( (b - a) / 10 ))%%" > /dev/kmsg
    sleep 6
    r=$(chroot /tmp/w /usr/bin/luna-send -n 1 palm://com.palm.applicationManager/running '{}' 2>&1)
    [ -n "$said" ] || { echo "webos-app: running says: $(echo "$r" | cut -c1-300)" > /dev/kmsg; said=1; }
    echo "$r" | tr '}' '\n' | grep '"com\.palm\.app\.' | grep -v 'com.palm.app.phone' |
      sed -n 's/.*"process[iI]d": *"\{0,1\}\([0-9][0-9]*\).*/\1/p' | while read -r pid; do
        echo "webos-app: close $pid" > /dev/kmsg
        chroot /tmp/w /usr/bin/luna-send -n 1 palm://com.palm.applicationManager/close "{\"processId\":\"$pid\"}" > /dev/null 2>&1
      done
    sleep 8
  done
  echo "webos-app: done" > /dev/kmsg ) &
''' % " ".join(SWEEP.split(","))
    for mk in [m for m in opt("--marks", "").split(",") if m]:
        # test only: a kernel log line just before the first line that starts with mk
        j = s.index("\n" + mk) + 1
        s = s[:j] + 'echo "webos-mark: %s" > /dev/kmsg\n' % mk.split()[0] + s[j:]
    i = s.index('\nk "start') + 1
    i = s.index('\n', i) + 1              # after webos.sh's "start" line
    s = s[:i] + mon + s[i:]
    open(os.path.join(kd, "webos.sh"), "w").write(s)

src = open(os.path.join(T, "linux_tile_emu.py")).read()
src = src[:src.index("\ne = Emu()")]
d = os.path.join(W, "vol")
args = [sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "280", "--add", SQFS + "=webOS/webos.sqfs"]
for f in ("webos.sh", "touchhid", "fbshim.so", "fbscale", "wallpaper.png"):
    if os.path.exists(os.path.join(kd, f)):
        args += ["--add", os.path.join(kd, f) + "=webOS/" + f]
if opt("--timezone", "") not in ("", "-"):
    tzfile = os.path.join(W, "timezone.txt")
    open(tzfile, "w").write(opt("--timezone", "") + "\n")
    args += ["--add", tzfile + "=iOS/timezone"]
src = src.replace('[sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "48"]', repr(args))
TZF = opt("--timezone", "")         # test only: iOS/timezone on the test volume holds this line ("-": no file)
GDB = opt("--gdb", "")
if GDB:
    # test only: NanoEmu's GDB server on this port (the harness samples the
    # CPU's pc with arm-none-eabi-gdb when the guest says "gdb now")
    src = src.replace('"-display", "none"', '"-gdb", "tcp::%s", "-display", "none"' % GDB)
ICOUNT = opt("--icount", "")
if ICOUNT:
    # guest time from instructions (shift N: 2^N ns each), for the iPod's speed
    src = src.replace('"-display", "none"', '"-icount", "shift=%s,sleep=off", "-display", "none"' % ICOUNT)
if not SHELL:
    src = src.replace('n7slot.write_target(bytearray(open(BIN, "rb").read()), "linux")',
                      'n7slot.write_target(bytearray(open(BIN, "rb").read()), "webos")')
g = {"__file__": os.path.join(T, "linux_tile_emu.py"), "__name__": "webos"}
sys.argv = [g["__file__"], BIN, Q, W]
exec(compile(src, g["__file__"], "exec"), g)
from PIL import Image, ImageChops, ImageStat  # noqa: E402

fails = []
t_start = time.time()
SLOW = float(opt("--slow", "1"))
nap = lambda sec: time.sleep(sec * SLOW)   # waits after the first screen, times SLOW


def gtime():
    """the guest's clock: the last kernel log time stamp (with --icount it
    is not the Mac's)"""
    try:
        m = re.findall(r"\[\s*(\d+)\.\d+\]", e.text()[-20000:])
        return int(m[-1]) if m else -1
    except Exception:
        return -1


def say(m):
    print("  [%6.0f s, guest %5d s] %s" % (time.time() - t_start, gtime(), m), flush=True)


def step(k, ok, note=""):
    say("%s %s %s" % ("PASS" if ok else "FAIL", k, note))
    if not ok:
        fails.append(k)


def diff(a, b):
    return ImageStat.Stat(ImageChops.difference(Image.open(a).convert("RGB"), Image.open(b).convert("RGB"))).mean[0]


def mean(a):
    return ImageStat.Stat(Image.open(a).convert("L")).mean[0]


def upright(path):
    """the screenshot turned upright (webOS's 240 x 432), as a person sees it"""
    im = Image.open(path).convert("RGB")
    return im.rotate(-90, expand=True) if im.width > im.height else im


def colourful(path, box):
    """share of pixels in box (upright x0, y0, x1, y1) that are strongly
    coloured: icons are, the bare grey launcher panel is not"""
    im = upright(path).crop(box).convert("HSV")
    px = list(im.getdata())
    return sum(1 for h, s, v in px if s > 110 and v > 90) / max(1, len(px))


def shot(name):
    e.shot(name)
    return os.path.join(g["SHOTS"], name + ".png")


e = g["Emu"]()
tap = lambda px, py: e.tap(py, 239 - px)   # webOS is upright; the view helper is landscape
try:
    if SHELL:
        step("shell", e.wait(r"nano7-boot: linux: a shell on the screen", 120))
        time.sleep(6)
        for ch in "webos":
            e.tap(*g["KEYS"][ch])
        e.tap(*g["KEYS"]["enter"])
    step("start", e.wait(r"webos: start", 300), "webos.sh began")
    t0 = time.time()
    g0 = gtime()
    logo = first = None
    while time.time() - t0 < 1800 and "webos: STOPPED" not in e.text():
        time.sleep(float(opt("--poll", "10")))
        s = shot("t%04d" % (time.time() - t0))
        m = mean(s)
        if logo is None and 0.5 < m < 40:
            logo = s
        if logo is not None and m > 60 and diff(logo, s) > 20:
            first = s
            break
    tf = time.time() - t0
    step("first_screen", first is not None, "%.0f s after webos.sh began (guest %d s)" % (tf, gtime() - g0) if first else "not by 15 minutes")
    if first and opt("--sweep", ""):
        seen, t1 = set(), time.time()
        while time.time() - t1 < 3600:
            txt = e.text()
            for m in re.finditer(r"webos-app: shot (\S+) cpu (\d+)%", txt):
                if m.group(1) not in seen:
                    seen.add(m.group(1))
                    sh = shot("app-" + m.group(1).replace("com.palm.app.", ""))
                    say("app %s: LunaSysMgr %s%% CPU 40 s after opening, screen mean %.0f" % (m.group(1), m.group(2), mean(sh)))
            if GDB and "webos-diag: gdb now" in txt and not getattr(e, "sampled", False):
                e.sampled = True
                gdb = os.path.expanduser("~/nano7/arm-gnu-toolchain-14.2.rel1-darwin-arm64-arm-none-eabi/bin/arm-none-eabi-gdb")
                for k in range(40):
                    r = subprocess.run([gdb, "-batch", "-nx", "-ex", "target remote :%s" % GDB, "-ex", "p/x $pc", "-ex", "p/x $lr",
                                        "-ex", "p/x $sp", "-ex", "p/x $cpsr", "-ex", "detach"], capture_output=True, text=True, timeout=60)
                    vals = re.findall(r"= (0x[0-9a-f]+)", r.stdout)
                    print("    gdb sample %d: pc lr sp cpsr %s" % (k, " ".join(vals)), flush=True)
                    time.sleep(0.3)
            if "webos-app: done" in txt and (not opt("--diag", "") or "webos-diag: done" in txt):
                break
            time.sleep(1)
        first = None                         # the sweep only
    if first and "--early-launcher" in ARGV:
        # the launcher as soon as the dock shows (as a person does), then a
        # look every few seconds: when do its icons come?
        tap(212, 404)
        for i in range(12):
            nap(5)
            sh = shot("00-early-%02d" % i)
            say("early launcher look %d: colourful %.3f" % (i, colourful(sh, (10, 40, 230, 340))))
        tap(212, 404)                       # the arrow again closes it
        nap(10)
        shot("00-early-closed")
    if first:
        nap(20)
        dock = shot("01-dock")
        tap(212, 404)                       # the dock's arrow: the launcher
        nap(3)
        shot("02-launcher-3s")
        nap(WAIT_L)
        la = shot("03-launcher")
        c = colourful(la, (10, 40, 230, 340))
        # Palm's page of ten apps: 0.041; webos-5's five settings: 0.011
        step("launcher", c > (0.005 if CURATED else 0.03), "icon grid colourful %.3f (bare panel ~0)" % c)
        if CURATED:
            tap(45, 60)                      # the launcher's first app (Screen & Lock)
        else:
            tap(45, 245)                     # Memos (third row, left)
        nap(45)
        me = shot("04-memos" if not CURATED else "04-launcher-app")
        step("memos" if not CURATED else "launcher_app", mean(me) > 120 and diff(la, me) > 10, "mean %.0f, difference %.1f" % (mean(me), diff(la, me)))
        e.key("home")                        # Home briefly: the card view
        nap(10)
        cv = shot("05-card-view")
        P = lambda px, py: (py, 239 - px)
        e.touch(*P(120, 240), True)          # the card flicked up (as Sailfish's test swipes)
        time.sleep(0.1)
        for k in range(1, 11):
            e.touch(*P(120, 240 - 22 * k), None)
            time.sleep(0.05)
        e.touch(*P(120, 20), False)
        nap(10)
        fl = shot("06-card-flicked")
        step("card_view", diff(me, cv) > 8 and diff(cv, fl) > 4, "card view %.1f, flicked %.1f" % (diff(me, cv), diff(cv, fl)))
        tap(22, 404)                         # Phone
        nap(30)
        ph = shot("07-phone")
        for x, y in ((120, 255), (75, 255), (120, 255), (75, 255)):   # 6 5 6 5 (dial pad guess, checked by eye)
            tap(x, y)
            nap(2)
        nap(5)
        ph2 = shot("08-phone-6565")
        step("phone", diff(fl, ph) > 8, "opened %.1f, typed %.1f" % (diff(fl, ph), diff(ph, ph2)))
        e.key("home")
        nap(10)
        if CURATED:
            # the dock's other apps: Clock, Calculator, Help; each opened,
            # then Home; at the end LunaSysMgr must be quiet (it spun at 97 %
            # of the CPU from the first app on, before webos-5)
            for name, x in (("clock", 70), ("calculator", 120), ("help", 165)):
                tap(x, 404)
                nap(35)
                sh = shot("09-dock-" + name)
                step("dock_" + name, diff(ph2, sh) > 8, "difference %.1f from Phone" % diff(ph2, sh))
                e.key("home")
                nap(10)
            g1 = gtime()
            nap(50)
            looks = [l for l in e.text().splitlines() if "webos-mon: avail" in l and
                     re.search(r"\[\s*(\d+)\.", l) and int(re.search(r"\[\s*(\d+)\.", l).group(1)) > g1]
            ticks = [int(re.search(r"\(LunaSysMgr\) (\d+)", l).group(1)) if "(LunaSysMgr)" in l else 0 for l in looks]
            quiet = looks
            worst = max(ticks) if ticks else 0
            step("quiet_after_apps", quiet and worst < 400, "LunaSysMgr at most %d%% of the CPU in %d looks after the apps (Home)" % (worst / 20, len(quiet)))
        else:
            tap(165, 404)                    # Calendar
            nap(60)
            ca = shot("09-calendar")
            e.key("home")
            nap(10)
            tap(70, 404)                     # Contacts
            nap(60)
            co = shot("10-contacts")
            step("calendar_contacts_shots", True, "by eye: shots/09-calendar.png, shots/10-contacts.png")
    txt = e.text()
    # the clock: the kernel's UTC must stay what the PMU gave at boot (plus
    # the time since), and webOS's local time must be that UTC in the zone
    # of iOS/timezone (UTC when there is none or webOS does not know it)
    m0 = re.search(r"keeping unix (\d+)", txt) or re.search(r"RTC[^\n]*unix (\d+)", txt)
    # (from when LunaSysService has applied the zone: webos.sh logs "webOS's time")
    ma = re.search(r"\[\s*(\d+)\.\d+\] webos: webOS's time", txt)
    looks = [l for l in re.findall(r"\[\s*(\d+)\.\d+\] webos-mon: avail[^\n]*UTC (\d\d):(\d\d), webOS (\d\d):(\d\d)(\S*)", txt)
             if ma and int(l[0]) > int(ma.group(1))]
    if m0 and looks:
        import datetime
        try:
            from zoneinfo import ZoneInfo
        except ImportError:
            ZoneInfo = None
        zone = TZF if TZF not in ("", "-") and ZoneInfo else "UTC"
        try:
            ZoneInfo(zone)
        except Exception:
            zone = "UTC"                 # not a zone at all: webos.sh takes UTC
        bad = []
        for t, uh, um, lh, lm, name in looks:
            want = datetime.datetime.fromtimestamp(int(m0.group(1)) + int(t), datetime.timezone.utc)
            loc = want.astimezone(ZoneInfo(zone)) if ZoneInfo else want
            for got, w in (((int(uh), int(um)), want), ((int(lh), int(lm)), loc)):
                d = abs((got[0] * 60 + got[1]) - (w.hour * 60 + w.minute))
                if min(d, 1440 - d) > 1:
                    bad.append("%s s: %02d:%02d, not %02d:%02d" % (t, got[0], got[1], w.hour, w.minute))
        step("clock", not bad, "%d looks: UTC as the PMU gave it, webOS's time in %s (%s)%s" % (len(looks), zone, looks[-1][5], ("; " + bad[0]) if bad else ""))
    step("no_stop", "webos: STOPPED" not in txt and "LunaSysMgr ended" not in txt,
         ([l for l in txt.splitlines() if "webos: STOPPED" in l or "LunaSysMgr ended" in l] or [""])[0][-120:])
    bad = [l for l in txt.splitlines() if re.search(r"Oops|segfault|Out of memory|oom-kill|Kernel panic", l)]
    step("no_crash", not bad, bad[0][-120:] if bad else "none of Oops, segfault, OOM kill, kernel panic")
    for l in txt.splitlines():
        if "webos:" in l or "webos-mon:" in l or "fbscale" in l:
            print("   ", l[l.find("]") + 1:].strip()[:200])
finally:
    try:
        e.cmd("quit")
    except Exception:
        pass
    try:
        e.p.wait(30)
    except Exception:
        e.p.kill()
    for f in ("vol", "state"):
        shutil.rmtree(os.path.join(W, f), ignore_errors=True)
    for f in ("linux-slot.bin",):
        try:
            os.unlink(os.path.join(W, f))
        except OSError:
            pass
print("RESULT", "PASS" if not fails else "FAIL " + " ".join(fails))
