#!/usr/bin/env python3
"""Make the read-only Android image for the nano test bundle from a Google
Android SDK system image (downloaded at build time and checked; neither it
nor anything taken from it is kept in git).

  mkandroid.py REL OUTDIR [--dl DIR] [--keep-apps]
  -> OUTDIR/android-REL.sqfs  (squashfs, lz4, 16 KB blocks)
     OUTDIR/android-REL.txt   what was changed

The root is the image's ramdisk with its system partition at /system.
Changes (all listed in the .txt): init.rc no longer mounts flash
partitions (stage 1 has put the whole image under a RAM overlay) and does
not start the phone, Bluetooth, VPN, adb and dump services; build.prop gets
the nano's screen density and small Dalvik heaps; the iPod's buttons and
touch screen get Android key layout / input files (android/files); apps
that are not needed to reach the home screen are left out unless
--keep-apps.

Runs on Linux and on macOS (android-extra/mac/make-android-images.sh) as
a normal user: the ramdisk (cpio) and the yaffs2 system images of 1.x-2.2
are read here in Python, ext4 system images with e2fsprogs' debugfs, and
every file's owner and mode come from the image itself (a mksquashfs
pseudo file), with fixed timestamps, so the same input gives the same
squashfs on both (checked against android-extra/SHA256SUMS-images.txt).
Needs: python3 (3.9+), curl, debugfs (2.3 and up), mksquashfs 4.6 with lz4.
"""
import gzip, hashlib, io, os, re, shutil, stat, struct, subprocess, sys, zipfile

# its helpers (pkgxml.py, oatpatch.py) sit next to it; under python3 -I the
# script's own folder is not on the import path, so it is put there
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

B = "https://dl.google.com/android/repository/"
S = B + "sys-img/android/"
# REL: (url, sha1, name inside the zip, system format, label)
# sha1: as listed in Google's repository XML: platform zips in
# dl.google.com/android/repository/repository2-1.xml, system images in
# .../sys-img/android/sys-img2-1.xml (all ten checked 2026-11-29; 4.2 added 2026-12-04).
RELS = {
    "1.5": (B + "android-1.5_r04-linux.zip", "5c134b7df5f4b8bd5b61ba93bdaebada8fa3468c", "android-1.5_r04-linux/images/", "yaffs2", "Android 1.5 (API 3, armeabi)"),
    "1.6": (B + "android-1.6_r03-linux.zip", "483ed088e45bbdf3444baaf9250c8b02e5383cb0", "android-1.6_r03-linux/images/", "yaffs2", "Android 1.6 (API 4, armeabi)"),
    "2.1": (B + "android-2.1_r03.zip", "5ce51b023ac19f8738500b1007a1da5de2349a1e", "android-2.1_r03-linux/images/", "yaffs2", "Android 2.1 (API 7, armeabi)"),
    "2.2": (B + "android-2.2_r03.zip", "231262c63eefdff8fd0386e9ccfefeb27a8f9202", "android-2.2_r03-linux/images/", "yaffs2", "Android 2.2 (API 8, armeabi)"),
    "2.3": (S + "armeabi-v7a-10_r05.zip", "8537616a7add47cce24c60f18bc2429e3dc90ae3", "armeabi-v7a/", "ext4", "Android 2.3.7 (API 10, armeabi-v7a)"),
    "4.0": (S + "armeabi-v7a-15_r05.zip", "03d7ed95a9d3b107e3f2e5b166d017ea12529e70", "armeabi-v7a/", "ext4", "Android 4.0.4 (API 15, armeabi-v7a)"),
    "4.1": (S + "armeabi-v7a-16_r06.zip", "69b944b0d5a18c8563fa80d7d229af64890f724e", "armeabi-v7a/", "ext4", "Android 4.1 (API 16, armeabi-v7a)"),
    "4.2": (S + "armeabi-v7a-17_r06.zip", "a18a3fd0958ec4ef52507f58e414fc5c7dfd59d6", "armeabi-v7a/", "ext4", "Android 4.2.2 (API 17, armeabi-v7a)"),
    "4.4": (S + "armeabi-v7a-19_r05.zip", "d1a5fd4f2e1c013c3d3d9bfe7e9db908c3ed56fa", "armeabi-v7a/", "ext4", "Android 4.4 (API 19, armeabi-v7a)"),
    "5.0": (S + "armeabi-v7a-21_r04.zip", "8c606f81306564b65e41303d2603e4c42ded0d10", "armeabi-v7a/", "ext4", "Android 5.0 (API 21, armeabi-v7a)"),
    "7.0": (S + "armeabi-v7a-24_r07.zip", "3454546b4eed2d6c3dd06d47757d6da9f4176033", "armeabi-v7a/", "ext4", "Android 7.0 (API 24, armeabi-v7a)"),
}
# services that need hardware the nano does not have, or are not needed
DROP_SERVICES = {"ril-daemon", "bluetoothd", "dbus", "hfag", "hsag", "opush", "pbap", "racoon",
                 "mtpd", "adbd", "flash_recovery", "dumpstate", "qemud", "goldfish-setup",
                 "goldfish-logcat", "bootanim", "sdcard", "fingerprintd", "gatekeeperd",
                 "perfprofd", "bluetooth", "hciattach", "keystore", "drm", "console_ro"}
# apps kept by default (package file names without .apk); everything else goes
KEEP_APPS = {"Launcher", "Launcher2", "Launcher3", "SystemUI", "SettingsProvider", "Settings", "PackageInstaller",
             "DefaultContainerService", "LatinIME", "ApplicationsProvider", "Calculator",
             "Term", "InputDevices", "FusedLocation", "Shell", "ExternalStorageProvider",
             "MediaProvider", "DownloadProvider", "TelephonyProvider", "WallpaperCropper",
             "Keyguard", "PrintSpooler", "BackupRestoreConfirmation", "CertInstaller",
             "KeyChain", "ProxyHandler", "SharedStorageBackup",
             "UserDictionaryProvider",   # LatinIME 1.6 dies without user_dictionary
             "Browser", "AlarmClock", "DeskClock",   # stock apps to try (usability pass)
             # the SDK images' first-boot app: sets device_provisioned=1 and disables itself.
             # Without it the Home key did nothing in 1.6 to 4.0 (KeyguardViewMediator
             # treats an unprovisioned device as input-restricted; NanoEmu, 2 Dec). It runs
             # at every start here, as /data is in RAM (and once more later: the
             # stage-1 init's setup-again.sh).
             "SdkSetup"}
# More of the SDK image's own apps per release (5 Dec, after the ninth iPod
# test: "five apps is too few, about nine or ten if the start takes about as
# long"). Every app here costs start-up time on every start (its code is
# compiled at each start: /data is in RAM): on the iPod 2.3 reached its home
# screen in about 1 min 30 s with five apps and Frozen Bubble, 1 min 50 s
# with kit-10's fourteen. Google's own Music (it finds no songs: no SD card),
# Spare Parts, Dev Tools (and 1.6's Gestures Builder), plus the keyboard where
# a release's lean image had none: 2.2 (with the contacts and user dictionary
# providers it needs) and 4.0. 4.0's keyboard fits since the low memory
# killer (os-tiles-10): at the iPod's speed (NanoEmu icount, 5 Dec) home 64 s
# with it, 72 s without, the Browser's keyboard up 5 s after a tap, every key
# check passed. 4.2 stays without one: with it, Home from the app list took
# over 30 s instead of 2 and swap had 1.5 of 56 MB free at home. --keep NAME
# puts any other one back. The F-Droid apps are not in the images: they go in
# the iPod's Android/apps folder (android/rootfs/init).
KEEP_MORE = {
    "1.6": {"Music", "SpareParts", "Development", "GestureBuilder"},
    "2.2": {"LatinIME", "ContactsProvider", "UserDictionaryProvider", "Music", "SpareParts", "Development"},
    "2.3": {"Music", "SpareParts", "Development"},
    "4.0": {"LatinIME", "UserDictionaryProvider", "Music", "Development"},
    "4.2": {"Music", "Development"},
    "4.4": {"Music", "Development"},
}
# Open-source apps from F-Droid's archive (builds that run on these
# releases): name: (URL, SHA-256 from F-Droid's index, first release).
# Not in the images since kit-11: --get-apps downloads them for the iPod's
# Android/apps folder, where a person adds and deletes apps in Finder.
# DEFAULT_APPS go there with the images; the rest wait in the kit's
# more-apps folder.
EXTRA_APKS = {
    "FrozenBubble": ("https://f-droid.org/archive/org.jfedor.frozenbubble_13.apk",
                     "93b2e25005974b6168b3c6fba98c9aec96a30109d5f06e3fe23a18b4b86fdd60", "1.5"),     # GPL-2.0+
    "OpenSudoku": ("https://f-droid.org/archive/cz.romario.opensudoku_1105.apk",
                   "84d7778cae3560ccb3cc9b3e03d9fe7974d55d50d9cc775ecbb4e7d7b632d75e", "1.5"),       # GPL-3.0
    "Notepad": ("https://f-droid.org/archive/bander.notepad_12.apk",
                "f10b04137a7d9968f65171d97c56d793e559a76584f388589f52def440cb7ae3", "1.5"),          # Apache-2.0
    "Arity": ("https://f-droid.org/archive/arity.calculator_27.apk",
              "7b494b4c0fa0ec3c3047fc980d12b82b8049e125c91baf571df8071e3126dcc9", "1.5"),            # Apache-2.0
    "ReplicaIsland": ("https://f-droid.org/archive/com.replica.replicaisland_14.apk",
                      "35d900fabe6bbc05899c3fcc0fb5926a5a901d807889d0d111b34a1e87d7acde", "1.6"),    # Apache-2.0
    "Blockinger": ("https://f-droid.org/archive/org.blockinger.game_14.apk",
                   "0c51e2255401eeb16ada6ea4eaa8aec1c2b715a789b12a004355a3812fe1c111", "2.2"),       # GPL-3.0+
    # a keyboard without a dictionary (its main.dict is empty) for 4.2 and
    # 4.4, which have none of their own (Android's LatinIME and its
    # dictionaries cost them too much memory); as an Android/apps app it is
    # a system app, which Android takes as the keyboard when there is no
    # other; 2.2 and 4.0 keep LatinIME as theirs (two keyboards there)
    "HackersKeyboard": (("https://f-droid.org/repo/org.pocketworkstation.pckeyboard_1039003.apk",
                         "https://f-droid.org/archive/org.pocketworkstation.pckeyboard_1039003.apk"),
                        "36af50bbb34a83ce2badf6d0cfd44281b3480849f09746182074f2daa8e357ad", "2.2"),  # Apache-2.0
}
# Blockinger instead of Replica Island since kit-15: nothing an app saves
# lasts on the iPod, and Replica Island's long intro and level progress
# start over at every start (his call, 6 Dec); Blockinger stays upright
# and needs 2.2 or later (1.6 leaves it out, NanoEmu, 6 Dec)
DEFAULT_APPS = {"FrozenBubble", "OpenSudoku", "Blockinger", "HackersKeyboard"}

# The home screen of each release (see nano-launcher.sql in main): the
# launcher's database version (read from a database the launcher made itself,
# NanoEmu, 6 Dec) and its items: (component, title, container, screen, cellX,
# cellY, spanX, spanY, itemType). Container -100 is the home screen, -101
# 4.x's dock (screen and cellX = place in the dock; the app list button is
# place 2); itemType 0 an app, 1001 1.6's search bar. 2.2 and 2.3 have fixed
# Phone and Browser buttons beside the app list button, not in the database.
LAUNCHER_FAVORITES = ("CREATE TABLE favorites (_id INTEGER PRIMARY KEY,title TEXT,intent TEXT,container INTEGER,"
                      "screen INTEGER,cellX INTEGER,cellY INTEGER,spanX INTEGER,spanY INTEGER,itemType INTEGER,"
                      "appWidgetId INTEGER NOT NULL DEFAULT -1,isShortcut INTEGER,iconType INTEGER,iconPackage TEXT,"
                      "iconResource TEXT,icon BLOB,uri TEXT,displayMode INTEGER)")
LAUNCHER_GESTURES = ("CREATE TABLE gestures (_id INTEGER PRIMARY KEY,title TEXT,intent TEXT,itemType INTEGER,"
                     "iconType INTEGER,iconPackage TEXT,iconResource TEXT,icon BLOB)")
_A = {"calc": "com.android.calculator2/.Calculator", "alarm": "com.android.alarmclock/.AlarmClock",
      "clock": "com.android.deskclock/.DeskClock", "music": "com.android.music/.MusicBrowserActivity",
      "settings": "com.android.settings/.Settings", "dev": "com.android.development/.Development",
      "spare": "com.android.spare_parts/.SpareParts", "gestures": "com.android.gesture.builder/.GestureBuilderActivity",
      "browser": "com.android.browser/.BrowserActivity"}
# run by init (service nanohomescreen) with the stage-1 init's busybox
HOME_SCREEN_SH = r'''B=/nano/busybox
D=/data/data/com.android.launcher
i=0
while [ ! -d $D ] && [ $i -lt 1800 ]; do $B usleep 100000; i=$((i + 1)); done
if [ ! -d $D ]; then log -p e -t nano7 "home screen: no launcher folder after 3 minutes"; exit 0; fi
if [ -e $D/databases/launcher.db ]; then log -p w -t nano7 "home screen: the launcher was first, its own layout stays"; exit 0; fi
u=$($B stat -c %u $D); g=$($B stat -c %g $D)
$B mkdir -p $D/databases && $B chown $u:$g $D/databases && $B chmod 771 $D/databases
/system/xbin/sqlite3 $D/databases/nano-launcher.db < /system/etc/nano-launcher.sql
$B chown $u:$g $D/databases/nano-launcher.db && $B chmod 660 $D/databases/nano-launcher.db
if [ -e $D/databases/launcher.db ]; then $B rm -f $D/databases/nano-launcher.db; log -p w -t nano7 "home screen: the launcher was first, its own layout stays"
else $B mv $D/databases/nano-launcher.db $D/databases/launcher.db && log -p i -t nano7 "home screen: the image's apps ($i tries)"; fi
'''
def _home(screen, rows):
    return [(_A[k], t, -100, screen, x, y, 1, 1, 0) for y, row in rows for x, (k, t) in row]
def _dock(slots):
    return [(_A[k], t, -101, p, p, 0, 1, 1, 0) for p, (k, t) in slots]
HOME_SCREEN = {
    "1.6": (4, [(None, None, -100, 1, 0, 0, 4, 1, 1001)] + _home(1, [
        (2, [(0, ("calc", "Calculator")), (1, ("alarm", "Alarm Clock")), (2, ("music", "Music")), (3, ("settings", "Settings"))]),
        (3, [(0, ("dev", "Dev Tools")), (1, ("spare", "Spare Parts")), (2, ("browser", "Browser")), (3, ("gestures", "Gestures Builder"))])])),
    "2.2": (8, _home(2, [
        (2, [(0, ("calc", "Calculator")), (1, ("alarm", "Alarm Clock")), (2, ("music", "Music")), (3, ("settings", "Settings"))]),
        (3, [(1, ("dev", "Dev Tools")), (2, ("spare", "Spare Parts"))])])),
    "2.3": (8, _home(2, [
        (2, [(0, ("calc", "Calculator")), (1, ("clock", "Clock")), (2, ("music", "Music")), (3, ("settings", "Settings"))]),
        (3, [(1, ("dev", "Dev Tools")), (2, ("spare", "Spare Parts"))])])),
    "4.0": (9, _dock([(0, ("calc", "Calculator")), (1, ("clock", "Clock")), (3, ("settings", "Settings")), (4, ("browser", "Browser"))])
            + _home(2, [(3, [(1, ("music", "Music")), (2, ("dev", "Dev Tools"))])])),
    "4.2": (12, _dock([(0, ("calc", "Calculator")), (1, ("clock", "Clock")), (3, ("settings", "Settings")), (4, ("browser", "Browser"))])
            + _home(2, [(3, [(1, ("music", "Music")), (2, ("dev", "Dev Tools"))])])),
    # 4.4 still has Launcher2 (database version 12, NanoEmu, 6 Dec)
    "4.4": (12, _dock([(0, ("calc", "Calculator")), (1, ("clock", "Clock")), (3, ("settings", "Settings")), (4, ("browser", "Browser"))])
            + _home(2, [(3, [(1, ("music", "Music")), (2, ("dev", "Dev Tools"))])])),
    # 5.0's Launcher2 has 4.4's table plus profileId, which its own upgrade
    # adds to a version 12 database ("ALTER TABLE favorites ADD COLUMN
    # profileId", in its code); without this list its home screen showed
    # the Browser alone (NanoEmu, 9 Dec: Google's layout names apps the
    # image leaves out). Music and Dev Tools are not in the 5.0 image.
    "5.0": (12, _dock([(0, ("calc", "Calculator")), (1, ("clock", "Clock")), (3, ("settings", "Settings")), (4, ("browser", "Browser"))])),
}


def fetch256(url, sha256, dl):
    """url: one address, or several tried in turn (F-Droid moves an app's
    older builds from repo/ to archive/ when newer ones come)"""
    urls = [url] if isinstance(url, str) else list(url)
    os.makedirs(dl, exist_ok=True)
    path = os.path.join(dl, os.path.basename(urls[0]))
    if not os.path.exists(path) or hashlib.sha256(open(path, "rb").read()).hexdigest() != sha256:
        for k, u in enumerate(urls):
            r = subprocess.run(["curl", "-fL", "--retry", "3", "-o", path + ".part", u])
            if r.returncode == 0:
                break
            if k == len(urls) - 1:
                sys.exit("%s: could not download it (curl %d)" % (u, r.returncode))
        os.rename(path + ".part", path)
    h = hashlib.sha256(open(path, "rb").read()).hexdigest()
    if h != sha256:
        sys.exit("%s: sha256 %s, expected %s" % (path, h, sha256))
    return path


PROPS = {
    "ro.sf.lcd_density": "120",          # 240 x 432 on 1.5": ldpi
    "dalvik.vm.heapsize": "24m",         # CDD 2.x: at least 16 MB per app (ldpi/mdpi)
    "dalvik.vm.heapstartsize": "2m",
    "dalvik.vm.heapgrowthlimit": "16m",
    "dalvik.vm.jit.codecachesize": "0",  # 4.4 low-RAM advice (source.android.com low-ram)
    "ro.config.low_ram": "true",         # 4.4+: ActivityManager.isLowRamDevice()
    "ro.config.max_starting_bg": "2",
    "config.disable_bluetooth": "true",
    "ro.radio.noril": "yes",
    "keyguard.no_require_sim": "true",
    "ro.kernel.android.checkjni": "0",
    "persist.sys.language": "en",
    # Google's SDK images are "eng" builds, where StrictMode flashes a red
    # border round the screen whenever an app's main thread reads or writes
    # storage, and writes a report of each case to DropBox (4.0 on the iPod,
    # 4 Dec: red borders all the time). On eng builds only this property
    # turns that off (StrictMode.conditionallyEnableDebugLogging, 4.0.4 and
    # 4.2.2); "persist.sys.strictmode.visual" alone does not. 2.3's StrictMode
    # has no flash and no such switch.
    "persist.sys.strictmode.disable": "true",
}


def log(m):
    print("mkandroid: " + m, flush=True)


def fetch(url, sha1, dl):
    os.makedirs(dl, exist_ok=True)
    path = os.path.join(dl, os.path.basename(url))
    if not os.path.exists(path):
        subprocess.run(["curl", "-fL", "--retry", "3", "-o", path + ".part", url], check=True)
        os.rename(path + ".part", path)
    h = hashlib.sha1(open(path, "rb").read()).hexdigest()
    if h != sha1:
        sys.exit("%s: sha1 %s, expected %s" % (path, h, sha1))
    return path


def tool(name, extra=()):
    """a host tool: $NAME (e.g. DEBUGFS=...), PATH, or the usual places"""
    env = os.environ.get(name.upper())
    if env:
        return env
    for d in os.environ.get("PATH", "").split(os.pathsep) + list(extra):
        p = os.path.join(d, name)
        if os.access(p, os.X_OK):
            return p
    sys.exit("mkandroid: %s not found (see android-extra/README.txt)" % name)


def put(root, meta, rel, mode, uid, gid, data=None, target=None):
    """write one entry of an image under root and keep its owner and mode"""
    path = os.path.join(root, rel)
    t = stat.S_IFMT(mode)
    if os.path.lexists(path) and not os.path.isdir(path):
        os.unlink(path)
    if t == stat.S_IFDIR:
        os.makedirs(path, exist_ok=True)
    elif t == stat.S_IFLNK:
        os.symlink(target, path)
    elif t == stat.S_IFREG:
        with open(path, "wb") as f:
            f.write(data or b"")
    else:
        return          # device nodes: none needed (Android's init makes /dev)
    meta[rel] = (stat.S_IMODE(mode), uid, gid)


def read_cpio(blob, root, meta):
    """newc cpio (the ramdisk)"""
    o = 0
    while o + 110 <= len(blob):
        h = blob[o:o + 110]
        if h[:6] not in (b"070701", b"070702"):
            sys.exit("mkandroid: ramdisk: not a newc cpio")
        f = [int(h[6 + 8 * i:14 + 8 * i], 16) for i in range(13)]
        mode, uid, gid, size, namesize = f[1], f[2], f[3], f[6], f[11]
        name = blob[o + 110:o + 110 + namesize - 1].decode()
        o = (o + 110 + namesize + 3) & ~3
        data = blob[o:o + size]
        o = (o + size + 3) & ~3
        if name == "TRAILER!!!":
            break
        if name in (".", ""):
            meta[""] = (stat.S_IMODE(mode), uid, gid)
            continue
        put(root, meta, name, mode, uid, gid, data, data.decode() if stat.S_ISLNK(mode) else None)


def read_yaffs2(img, root, meta):
    """yaffs2 as written by Android's mkyaffs2image (2048 + 64 byte chunks,
    packed tags at the start of the spare): what unyaffs does"""
    CH, SP = 2048, 64
    names = {1: ""}
    data = open(img, "rb").read()
    o, n = 0, len(data) // (CH + SP)
    i = 0
    while i < n:
        chunk = data[i * (CH + SP):i * (CH + SP) + CH]
        _, obj, _, nbytes = struct.unpack_from("<IIII", data, i * (CH + SP) + CH)
        i += 1
        if nbytes != 0xffff:
            continue
        typ, parent = struct.unpack_from("<II", chunk, 0)
        name = chunk[10:266].split(b"\0")[0].decode()
        mode, uid, gid = struct.unpack_from("<III", chunk, 268)
        size, equiv = struct.unpack_from("<Ii", chunk, 292)
        alias = chunk[300:460].split(b"\0")[0].decode("utf-8", "replace") if typ == 2 else ""
        rel = (names.get(parent, "") + "/" + name).lstrip("/")
        names[obj] = rel
        if typ == 1:                                    # file: its data chunks follow
            body, left = [], size
            while left > 0 and i < n:
                nb = struct.unpack_from("<I", data, i * (CH + SP) + CH + 12)[0]
                take = min(left, nb)
                body.append(data[i * (CH + SP):i * (CH + SP) + take])
                left -= take
                i += 1
            put(root, meta, rel, stat.S_IFREG | (mode & 0o7777), uid, gid, b"".join(body))
        elif typ == 2:
            put(root, meta, rel, stat.S_IFLNK | 0o777, uid, gid, target=alias)
        elif typ == 3:
            put(root, meta, rel, stat.S_IFDIR | (mode & 0o7777), uid, gid)
        elif typ == 4:                                  # hard link: a copy
            src = os.path.join(root, names[equiv])
            put(root, meta, rel, stat.S_IFREG | meta[names[equiv]][0], uid, gid, open(src, "rb").read())


def read_ext4(img, root, meta, prefix):
    """ext4 with debugfs (rdump for the files, ls -p for owners and modes)"""
    dbg = tool("debugfs", ["/sbin", "/usr/sbin", "/usr/local/opt/e2fsprogs/sbin",
                           "/opt/homebrew/opt/e2fsprogs/sbin"])
    os.makedirs(root, exist_ok=True)
    subprocess.run([dbg, "-R", "rdump / " + root, img], check=True,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    dirs = [""]
    for d, ds, fs in os.walk(root):
        for x in ds:
            dirs.append(os.path.relpath(os.path.join(d, x), root))
    cmds = os.path.join(os.path.dirname(img), "debugfs.cmds")
    open(cmds, "w").write("".join('ls -p "/%s"\n' % x for x in dirs))
    out = subprocess.run([dbg, "-f", cmds, img], check=True, capture_output=True).stdout.decode("utf-8", "replace")
    cur = None
    for line in out.splitlines():
        m = re.match(r'debugfs: ls -p "/(.*)"$', line)
        if m:
            cur = m.group(1)
            continue
        f = line.split("/")
        if cur is None or len(f) < 7 or f[5] == ".." or (f[5] == "." and cur):
            continue
        if int(f[1] or 0) == 0:     # unused directory slot
            continue
        if f[5] == ".":     # the volume's root
            meta[prefix] = (stat.S_IMODE(int(f[2], 8)), int(f[3]), int(f[4]))
            continue
        rel = (cur + "/" + f[5]).lstrip("/")
        mode = int(f[2], 8)
        meta[(prefix + "/" + rel).lstrip("/")] = (stat.S_IMODE(mode), int(f[3]), int(f[4]))
    os.unlink(cmds)


def check_case(meta, root):
    """macOS volumes are usually case-insensitive: two names that differ
    only in case would land on one file (1.6 to 4.4 have none; 7.0 has
    two ringtones, fine on a case-sensitive volume)"""
    probe = os.path.join(root, ".Case-Probe")
    open(probe, "w").close()
    insensitive = os.path.exists(probe.lower())
    os.unlink(probe)
    if not insensitive:
        return
    seen = {}
    for rel in meta:
        k = rel.lower()
        if k in seen and seen[k] != rel:
            sys.exit("mkandroid: %s and %s differ only in case; build on a case-sensitive volume" % (seen[k], rel))
        seen[k] = rel


def pseudo(root, meta, path, extra=()):
    """owners and modes of every entry, for mksquashfs -pf"""
    lines = list(extra)
    lines.append('/ m %o %d %d' % meta.get("", (0o755, 0, 0)))
    for d, ds, fs in os.walk(root):
        ds.sort()
        for x in sorted(ds + fs):
            p = os.path.join(d, x)
            rel = os.path.relpath(p, root)
            st = os.lstat(p)
            if rel in meta:
                mode, uid, gid = meta[rel]
            elif stat.S_ISDIR(st.st_mode):
                mode, uid, gid = 0o755, 0, 0
            else:
                mode, uid, gid = (0o755 if st.st_mode & 0o100 else 0o644), 0, 0
            if stat.S_ISLNK(st.st_mode):
                mode = 0o777
            lines.append('"%s" m %o %d %d' % (rel, mode, uid, gid))
    open(path, "w").write("\n".join(lines) + "\n")
    return len(lines)


def file_contexts_bin(path):
    """the (regex, file type, context) lines of a compiled SELinux
    file_contexts.bin (libselinux label_file format, versions 2 to 4, as
    in 7.0: only the regex text is used, the compiled PCRE data skipped)"""
    b = open(path, "rb").read()
    o = [0]

    def take(fmt):
        v = struct.unpack_from(fmt, b, o[0])[0]
        o[0] += 4
        return v

    def raw(n):
        o[0] += n
        return b[o[0] - n:o[0]]
    if take("<I") != 0xf97cff8a:
        sys.exit("%s: not a compiled file_contexts" % path)
    ver = take("<I")
    if not 2 <= ver <= 4:
        sys.exit("%s: version %d not known" % (path, ver))
    raw(take("<I"))                         # PCRE version text
    for _ in range(take("<I")):             # stems
        raw(take("<I") + 1)
    specs = []
    for _ in range(take("<I")):
        ctx = raw(take("<I")).rstrip(b"\0").decode()
        rx = raw(take("<I")).rstrip(b"\0").decode()
        mode = take("<I") if ver >= 3 else 0
        take("<i")                          # stem
        take("<I")                          # has meta characters
        if ver >= 4:
            take("<I")                      # prefix length
        raw(take("<I"))                     # compiled regex
        raw(take("<I"))                     # study data
        specs.append((rx, mode, ctx))
    if o[0] != len(b):
        sys.exit("%s: %d bytes left over" % (path, len(b) - o[0]))
    return specs


def selinux_labels(root, meta, specs):
    """security.selinux of every entry, as restorecon would give it: the
    last matching line wins (the compiled file is in libselinux's order)"""
    comp = [(re.compile("^(?:%s)$" % rx), mode, ctx) for rx, mode, ctx in reversed(specs)]
    labels = {}
    for d, ds, fs in os.walk(root):
        for x in ds + fs + ([None] if d == root else []):
            p = d if x is None else os.path.join(d, x)
            rel = os.path.relpath(p, root)
            path = "/" if rel == "." else "/" + rel
            st = os.lstat(p)
            ftype = stat.S_IFMT(st.st_mode)
            for rx, mode, ctx in comp:
                if (not mode or mode == ftype) and rx.match(path):
                    if ctx != "<<none>>":
                        labels["" if rel == "." else rel] = ctx
                    break
    return labels


def drop_services(rc, names, notes, fname):
    out, skip = [], False
    for line in rc.splitlines():
        s = line.strip()
        m = re.match(r"service\s+(\S+)", s)
        if m:
            skip = m.group(1) in names
            if skip:
                notes.append("%s: service %s not started" % (fname, m.group(1)))
        elif re.match(r"on\s", s) or s.startswith("import "):
            skip = False
        if not skip:
            out.append(line)
    return "\n".join(out) + "\n"


def patch_rc(root, notes):
    for fname in sorted(os.listdir(root)):
        if not fname.endswith(".rc"):
            continue
        p = os.path.join(root, fname)
        rc = open(p, errors="replace").read()
        new = []
        for line in rc.splitlines():
            s = line.strip()
            if re.match(r"mount\s+(yaffs2|ext4|emmc|ext3|vfat)\s", s) or \
               re.match(r"mount\s+rootfs\s+rootfs\s+/\s+ro\s+remount", s) or \
               re.match(r"mount_all\s", s) or \
               re.match(r"init_user0$", s):
                # init_user0 (7.0): init runs "vdc --wait cryptfs init_user0"
                # and waits for vold forever when vold is not up (7.0 run 21:07:
                # init in poll, vdc sleeping, no vold, nothing else started)
                notes.append("%s: dropped '%s'" % (fname, s))
                new.append("    # nano: " + s)
                continue
            new.append(line)
        rc = drop_services("\n".join(new), DROP_SERVICES, notes, fname)
        open(p, "w").write(rc)


# ART (5.0 and up): use the prebuilt boot image in place instead of a
# relocated copy in /data (tmpfs = RAM; 5.0 run 17:25 died of OOM with
# 20 MB of shmem at 19 s), and never compile apps to native code at boot
ART_PROPS = {
    "dalvik.vm.extra-opts": "-Xnorelocate",
    "dalvik.vm.dex2oat-filter": "interpret-only",
    "dalvik.vm.image-dex2oat-filter": "interpret-only",
}
# 5.0's compressed swap: MB and algorithm (NANO_ZRAM5="MB ALG" to try others)
ZRAM5 = tuple(os.environ.get("NANO_ZRAM5", "80 zstd").split())


# Speed and memory (measured in NanoEmu at the iPod's speed, 7 Dec; real
# start time follows both the emulated time and the flash read):
#   pkgxml   Android's package list ready-made (see pkgxml.py) and apps that
#            only start to sit in the background switched off (OFF below)
#   vm       swap read back one page at a time (page-cluster 0, for zram)
#   heap     Dalvik keeps less free heap per process (4.1+ honour it)
#   svc      4.4's location and telephony services off
#   lean44   4.4 without apps the nano cannot use (SdkSetup, certificate
#            installer, PAC proxy, file-picker storage, fused location,
#            hardware keyboard layouts)
#   anim0    window, transition and animator animations off (4.x)
#   trimpre  4.4's zygote no longer preloads the network and encryption stack
#   ra4      read-ahead 4 KB on the image (stage 1 sets 16): a page Android
#            needs again costs less flash (4.4 in use: 31% fewer flash pages)
#   b8k      8 KB squashfs blocks instead of 16 (less decompressed per fault)
#   bg2      at most two cached background apps (4.x)
#   dc5      5.0: the boot image linked into /data/dalvik-cache, so dex2oat
#            can compile the apps in Android/apps (off: see below)
#   bg0      apps close as they are left (4.x, Developer options' "No background
#            processes"; 4.4, 9 Dec: 22-27 MB swap free instead of 10-27,
#            eight app opens in 31 s instead of 41). Stage 1 (os-tiles-18 on)
#            turns bg2's 2 into 0 in the image's script at every start, so
#            the images keep bg2 and stay the same files as android-images-14
#   (4.4 in use with ra4+bg2+b8k: 44% fewer flash pages, apps open in about
#   half the time: Settings 6.7 s instead of 10.8, Clock 11.4 instead of 22.6)
# NANO_PERF=name,name... (or "none") replaces the list, for tests.
DEFAULT_PERF = {"1.6": {"pkgxml", "vm", "ra4", "b8k"}, "2.2": {"pkgxml", "vm", "ra4", "b8k"},
                "2.3": {"pkgxml", "vm", "ra4", "b8k"},
                "4.0": {"pkgxml", "vm", "ra4", "b8k", "heap", "anim0", "bg2"},
                "4.2": {"pkgxml", "vm", "ra4", "b8k", "heap", "anim0", "bg2"},
                "4.4": {"pkgxml", "vm", "ra4", "b8k", "heap", "anim0", "bg2", "svc", "lean44", "trimpre"},
                # 5.0 (research): 4.4's settings that need no framework patch
                # (ART's prebuilt boot image must stay valid; trimpre is a
                # 4.4-only format) and the package list in 5.0's own format
                "5.0": {"pkgxml", "vm", "ra4", "b8k", "heap", "anim0", "bg2", "svc", "lean44"}}
PERF = set()


def perf_for(rel):
    e = os.environ.get("NANO_PERF")
    if e is not None:
        return {x for x in e.split(",") if x and x != "none"}
    return set(DEFAULT_PERF.get(rel, ()))


def set_props(path, notes, rel=""):
    props = dict(PROPS, **(ART_PROPS if rel >= "5" else {}))
    if "heap" in PERF:
        # Dalvik keeps less free heap in each process (low-RAM advice, 4.1+)
        props.update({"dalvik.vm.heaptargetutilization": "0.75", "dalvik.vm.heapminfree": "512k",
                      "dalvik.vm.heapmaxfree": "2m"})
    if "svc" in PERF and rel >= "4.4":
        # 4.4's (and 5.0's) SystemServer switches: no location or telephony services
        # (config.disable_network too broke SystemUI, Settings and Browser:
        # "missing IConnectivityManager", NanoEmu, 7 Dec)
        props.update({"config.disable_location": "true", "config.disable_telephony": "true"})
    if rel >= "5":
        # 5.0+: apps must draw in software, as 1.6-4.4 do: the nano's GL is
        # libagl (GLES 1.x) and 5.0's hwui needs GLES 2.0, so the launcher's
        # RenderThread died with "Failed to choose config" (NanoEmu 7 Dec).
        # 4.x gets that from a framework patch (GLES20Canvas.isAvailable),
        # which 5.0's boot.oat cannot have. AOSP's own switch: GLES20Canvas
        # reports hardware drawing unavailable, and EGL loads the software
        # renderer libGLES_android.so, when ro.kernel.qemu=1 and
        # ro.kernel.qemu.gles=0 (the SDK emulator without a GPU). Its other
        # effects here: no Bluetooth service, and init's "start adbd" (adbd
        # is not in the image).
        props.update({"ro.kernel.qemu": "1", "ro.kernel.qemu.gles": "0"})
    if rel >= "4" and ("--lean" in sys.argv or rel in ("4.0", "4.2", "4.4", "5.0")):
        # Launcher2 shows no first-run hints ("clings") in a test harness:
        # in run 00:15 they covered the home screen and slowed it down
        props["ro.test_harness"] = "1"
    lines = open(path, errors="replace").read().splitlines() if os.path.exists(path) else []
    keep = [l for l in lines if l.split("=", 1)[0].strip() not in props]
    keep += ["# nano7 (android/mkandroid.py)"] + ["%s=%s" % kv for kv in props.items()]
    open(path, "w").write("\n".join(keep) + "\n")
    notes.append("%s: set %s" % (os.path.basename(path), ", ".join("%s=%s" % kv for kv in props.items())))


def get_apps(default_dir, more_dir, dl):
    """mkandroid.py --get-apps DEFAULT_DIR MORE_DIR [--dl DIR]: every app in
    EXTRA_APKS from F-Droid (checked by SHA-256), DEFAULT_APPS into
    DEFAULT_DIR (for the iPod's Android/apps), the others into MORE_DIR,
    each as NAME.apk; a line per app with its first Android release"""
    for d in (default_dir, more_dir):
        os.makedirs(d, exist_ok=True)
    for name, (url, sha256, first) in sorted(EXTRA_APKS.items()):
        apk = fetch256(url, sha256, os.path.join(dl, "f-droid"))
        dest = default_dir if name in DEFAULT_APPS else more_dir
        for d in (default_dir, more_dir):
            if d != dest and os.path.exists(os.path.join(d, name + ".apk")):
                os.unlink(os.path.join(d, name + ".apk"))
        shutil.copyfile(apk, os.path.join(dest, name + ".apk"))
        print("  %-14s Android %s and up  %s" % (name, first, "Android/apps (on the iPod)" if dest == default_dir else os.path.basename(more_dir)))


def main():
    if sys.argv[1] == "--get-apps":
        dl = sys.argv[sys.argv.index("--dl") + 1] if "--dl" in sys.argv else "dl"
        return get_apps(os.path.abspath(sys.argv[2]), os.path.abspath(sys.argv[3]), dl)
    rel, out = sys.argv[1], os.path.abspath(sys.argv[2])
    global PERF
    PERF = perf_for(rel)
    dl = sys.argv[sys.argv.index("--dl") + 1] if "--dl" in sys.argv else os.path.join(out, "dl")
    keep_apps = "--keep-apps" in sys.argv
    keep_names = {sys.argv[i + 1] for i, a in enumerate(sys.argv) if a == "--keep" and i + 1 < len(sys.argv)}
    keep_names |= KEEP_MORE.get(sys.argv[1], set())
    # research (7.0): SELinux labels from the image's file_contexts as
    # squashfs xattrs; the images for the tile are made without
    labels_on = "--selinux-labels" in sys.argv
    # 4.0 is always lean since run 22:14 (home 58 s instead of 157 s, apps
    # open, swap not full at home); 2.2 since run 01:43 (the full image ran
    # out of swap after Calculator, 01:37; lean: all four apps, 34 of 57 MB
    # swap free at home); --lean is kept for trying it elsewhere
    lean = "--lean" in sys.argv or rel in ("2.2", "4.0", "4.2", "4.4", "5.0")	# 4.2 since 4 Dec, as 4.0; 4.4 as 4.2
    url, sha1, inner, fmt, label = RELS[rel]
    z = fetch(url, sha1, os.path.join(dl, "android-sdk"))
    work = os.path.join(out, "work-" + rel)
    shutil.rmtree(work, ignore_errors=True)
    root = os.path.join(work, "root")
    os.makedirs(root)
    notes = ["%s from %s (sha1 %s)" % (label, os.path.basename(url), sha1),
             "speed and memory settings: " + (", ".join(sorted(PERF)) or "none")]
    meta = {}
    with zipfile.ZipFile(z) as zf:
        for n in ("ramdisk.img", "system.img"):
            with zf.open(inner + n) as src, open(os.path.join(work, n), "wb") as dst:
                shutil.copyfileobj(src, dst, 1 << 20)
    rd = open(os.path.join(work, "ramdisk.img"), "rb").read()
    read_cpio(gzip.decompress(rd), root, meta)
    sysdir = os.path.join(root, "system")
    os.makedirs(sysdir, exist_ok=True)
    img = os.path.join(work, "system.img")
    sysmeta = {}
    if fmt == "yaffs2":
        read_yaffs2(img, sysdir, sysmeta)
    else:
        if open(img, "rb").read(4) == b"\x3a\xff\x26\xed":
            subprocess.run([tool("simg2img"), img, img + ".raw"], check=True)
            os.replace(img + ".raw", img)
        read_ext4(img, sysdir, sysmeta, "")
        lf = os.path.join(sysdir, "lost+found")
        if os.path.isdir(lf):
            shutil.rmtree(lf)
    for k, v in sysmeta.items():
        meta[("system/" + k) if k else "system"] = v
    meta = {k: v for k, v in meta.items() if not k.startswith("system/lost+found")}
    # 5.0 and up ship ringtone and notification sounds whose names differ
    # only in case (ANDROMEDA.ogg, Andromeda.ogg), which a Mac volume keeps
    # as one file. Every sound of such a pair is left out (both names, so
    # the image is the same on every Mac); the nano has no phone. Anything
    # else that differs only in case still stops the build (check_case).
    # 1.6 to 4.4 have no such names and keep all theirs, as tested.
    if rel >= "5":
        snd = "system/media/audio/"
        groups = {}
        for k in meta:
            if k.startswith(snd):
                groups.setdefault(k.lower(), set()).add(k)
        gone = sorted(n for g in groups.values() if len(g) > 1 for n in g)
        for n in gone:
            p = os.path.join(root, n)
            if os.path.lexists(p):
                os.unlink(p)
            meta.pop(n, None)
        if gone:
            notes.append("left out %d sounds whose names differ only in case: %s" % (
                len(gone), " ".join(os.path.basename(n) for n in gone)))
    check_case(meta, root)
    for d, ds, fs in os.walk(root):     # readable for mksquashfs; the real modes are in meta
        for x in ds + fs:
            p = os.path.join(d, x)
            if not os.path.islink(p):
                os.chmod(p, os.lstat(p).st_mode | (0o700 if x in ds else 0o600))
    os.unlink(img)
    os.unlink(os.path.join(work, "ramdisk.img"))
    patch_rc(root, notes)
    set_props(os.path.join(sysdir, "build.prop"), notes, rel)
    # software GL (libagl, GLES 1.1) instead of the emulator's host GL pipe
    egl = os.path.join(sysdir, "lib", "egl")
    if os.path.isdir(egl):
        for f in os.listdir(egl):
            if "emulation" in f:
                os.unlink(os.path.join(egl, f))
                notes.append("removed /system/lib/egl/" + f)
        if os.path.exists(os.path.join(egl, "egl.cfg")) or rel < "5":
            open(os.path.join(egl, "egl.cfg"), "w").write("0 0 android\n")
            notes.append("egl.cfg: 0 0 android (software GL)")
        # 4.4 and up: the EGL loader always skips a file named libGLES_android.so
        # unless it detects the emulator without GPU (Loader.cpp); the same
        # library under another libGLES_*.so name is loaded as the driver
        # (5.0 and up: the emulator-without-GPU mode below asks for this
        # exact name, so the library keeps it)
        sw = os.path.join(egl, "libGLES_android.so")
        if "4.4" <= rel < "5" and os.path.exists(sw):
            os.rename(sw, os.path.join(egl, "libGLES_swagl.so"))
            notes.append("renamed /system/lib/egl/libGLES_android.so -> libGLES_swagl.so")
    here = os.path.dirname(os.path.abspath(__file__))
    def dexpatch(base, cls_names, method, val, shown=None):
        """make method (in each of cls_names found) return val, in
        /system/framework/BASE.odex, or in the classes.dex of BASE.jar; a BASE
        with a folder (priv-app/Keyguard) is a system app's .odex or .apk"""
        if "/" in base:
            odex, jar = os.path.join(sysdir, base + ".odex"), os.path.join(sysdir, base + ".apk")
        else:
            fw = os.path.join(sysdir, "framework")
            odex, jar = os.path.join(fw, base + ".odex"), os.path.join(fw, base + ".jar")
        tmp = None
        if os.path.exists(odex):
            target = odex
        else:
            tmp = target = os.path.join(work, "classes.dex")
            with zipfile.ZipFile(jar) as z:
                open(tmp, "wb").write(z.read("classes.dex"))
                items = [(i, z.read(i.filename)) for i in z.infolist()]
        done = [c for c in cls_names if subprocess.run(
            [sys.executable, os.path.join(here, "dexpatch.py"), target, c, method, str(val)],
            stdout=subprocess.DEVNULL).returncode == 0]
        if not done:
            sys.exit("dexpatch: no %s in %s" % (method, base))
        if tmp:
            # same entries, order and times (the same input gives the same image)
            with zipfile.ZipFile(jar, "w") as z:
                for i, data in items:
                    z.writestr(i, open(tmp, "rb").read() if i.filename == "classes.dex" else data)
            os.unlink(tmp)
        notes.append("%s: %s.%s() -> %s" % (base, done[0].strip("L;").replace("/", "."), method, shown or
                                             ("does nothing" if val == "void" else "true" if val else "false")))
    # 4.x: no GLES 2.0 here, so hwui must report "not available": with no GLES
    # 2.0 on the nano (software EGL is GLES 1.x only), apps that ask for
    # hardware drawing die in HardwareRenderer; every process draws in software
    if "4" <= rel < "5":
        dexpatch("framework", ["Landroid/view/GLES20Canvas;"], "isAvailable", 0)
    # trimpre (4.4): the zygote no longer preloads the
    # network and encryption stack (HTTPS, certificates, Apache HTTP, NFC,
    # WebKit glue: about a quarter of the list); the few processes that need
    # one of these classes load it themselves. The jar's classes.dex entry
    # stays byte for byte (the .odex checks its CRC and time).
    if "trimpre" in PERF:
        fj = os.path.join(sysdir, "framework", "framework.jar")
        TRIM = ("com.android.org.bouncycastle.", "com.android.org.conscrypt.", "org.apache.harmony.security.",
                "org.apache.http.", "android.net.http.", "javax.net.ssl.", "android.nfc.", "android.webkit.",
                "org.ccil.cowan.", "com.android.okhttp.", "android.media.videoeditor.")
        if os.path.exists(fj):
            with zipfile.ZipFile(fj) as z:
                items = [(i, z.read(i.filename)) for i in z.infolist()]
            n0 = n1 = 0
            zout = []
            for i, data in items:
                if i.filename == "preloaded-classes":
                    lines = data.decode().splitlines()
                    keep = [l for l in lines if l.startswith("#") or not l.strip() or not l.strip().startswith(TRIM)]
                    n0, n1 = sum(1 for l in lines if l.strip() and not l.startswith("#")), sum(1 for l in keep if l.strip() and not l.startswith("#"))
                    data = ("\n".join(keep) + "\n").encode()
                zout.append((i, data))
            if n0:
                with zipfile.ZipFile(fj, "w") as z:
                    for i, data in zout:
                        z.writestr(i, data)
                notes.append("framework.jar preloaded-classes: %d -> %d (network and encryption classes no longer preloaded)" % (n0, n1))
    # Home: Android ignores Home until the lock screen's monitor believes the
    # device is set up (device_provisioned). It reads the flag once and then
    # waits to be told of a change; when SdkSetup writes it at the first start,
    # the settings provider raises sys.settings_secure_version (through init,
    # without waiting) and then tells the monitor, which can re-read its cached
    # 0 before the new number lands: Home then does nothing until the next start
    # (NanoEmu: 1.6 and 2.2 about 1 start in 6, 2.3 too, 5 Dec). Writing the
    # flag again later did not help: the provider skips a write of the value it
    # already has (SettingsCache), so nothing is told. Every start here is a
    # first start, so the monitor's answer is made "set up" outright.
    if rel < "4.4":
        dexpatch("android.policy", ["Lcom/android/internal/policy/impl/KeyguardUpdateMonitor;",
                                    "Lcom/android/internal/policy/impl/keyguard/KeyguardUpdateMonitor;"],
                 "isDeviceProvisioned", 1)
    elif rel < "5":
        # 4.4 moved the lock screen and its monitor into an app of their own
        # (5.0: into SystemUI; see the 5.0 notes below)
        dexpatch("priv-app/Keyguard", ["Lcom/android/keyguard/KeyguardUpdateMonitor;"], "isDeviceProvisioned", 1)
    # No lock screen: with the device "set up" from the start, Android would
    # show its lock screen at boot (2.3 in NanoEmu, 5 Dec: the launcher never
    # came to the front), and if it ever goes to sleep (its screen-off
    # timeout; the screen is kept on, see nanostay in the stage-1 init) a
    # button would wake it into the lock screen: on the iPod 4.0 woke into one
    # that touch could not open (ninth test, 5 Dec). 4.x has a switch for it
    # (isLockScreenDisabled); 1.6-2.3 do not, so their doKeyguard() returns
    # at once.
    if "4" <= rel < "5":
        # (4.4 split the framework in two: framework2 has LockPatternUtils)
        dexpatch("framework2" if rel >= "4.4" else "framework", ["Lcom/android/internal/widget/LockPatternUtils;"],
                 "isLockScreenDisabled", 1)
    elif rel < "4":
        dexpatch("android.policy", ["Lcom/android/internal/policy/impl/KeyguardViewMediator;"], "doKeyguard", "void")
    # No "not responding" handling and no slow-start stack dumps: a slow app
    # is left to finish. On the iPod (kit-12 test, 5 Dec) 4.0 spent 331 of
    # the 593 s after its first slow service handling "not responding"
    # (ANR): each one has the app and system_server stop every thread to
    # write out their stacks (165 such dumps in 12 minutes; one stalled
    # Frozen Bubble 4.4 s), then kills the app, which starts again and is
    # slow again (the keyboard 7 times, SystemUI 3, the clock and Settings 2
    # each). 4.x also dumps an app's stacks every 0.5 s while one of its
    # screens is slow to open (logAppTooSlow, on every build that is not a
    # "user" build, and the SDK images are not): Frozen Bubble took 45 s to
    # open. 2.3 had one ANR at its start (9 s, 6 dumps). So appNotResponding()
    # (1.6: appNotRespondingLocked()) and logAppTooSlow() do nothing. Home
    # still goes home, holding Home still restarts the iPod, and
    # system_server's own watchdog stays. 5.0: the same, in services.odex's
    # compiled code (android/oatpatch.py; the jar is stripped, and services
    # is not part of ART's boot image, so the boot image stays valid). In
    # NanoEmu (7 Dec) 5.0's SystemUI took longer than the 20 s a service
    # gets to start, was killed as a background ANR, started again and was
    # killed again, four times in five minutes. 5.0's logAppTooSlow already
    # returns at once (Google's own "if (true || IS_USER_BUILD) return").
    if rel < "5":
        dexpatch("services", ["Lcom/android/server/am/ActivityManagerService;"],
                 "appNotRespondingLocked" if rel < "2" else "appNotResponding", "void")
    elif rel < "6":
        import oatpatch
        so = os.path.join(sysdir, "framework", "arm", "services.odex")
        notes.append("services.odex: " + oatpatch.patch(so, "Lcom/android/server/am/ActivityManagerService;",
                                                        "appNotResponding"))
        # 5.0 on the iPod (kit-22, 10 Dec): with the ready-made package list
        # Android no longer counts a start as its first, and then shows its
        # "Android is upgrading..." box from the first boot step that asks
        # for one (fstrim, then "Optimizing app N of M" for each app in
        # Android/apps, then "Starting apps") until boot is complete. Its
        # spinner kept SurfaceFlinger at 25% of the CPU on the iPod and the
        # system server drawing it the whole time; the iPod took 25 minutes
        # to its home screen instead of 13. The box goes (the first start
        # never showed one either), and so do the two kinds of dexopt that
        # cannot work here with /data in RAM and dc5 off: at every start for
        # each app in Android/apps, and twice at each opening of one (in
        # NanoEmu 7 attempts in one run, each dex2oat failing on the boot
        # image, crashing with SIGABRT, debuggerd writing a tombstone and the
        # system server copying it to its dropbox). The apps run from their
        # dex as they did after each failed attempt.
        if "pkgxml" in PERF:
            notes.append("services.odex: " + oatpatch.patch(so, "Lcom/android/server/am/ActivityManagerService;",
                                                            "showBootMessage"))
        if "dc5" not in PERF:
            notes.append("services.odex: " + oatpatch.patch(so, "Lcom/android/server/pm/PackageManagerService;",
                                                            "performBootDexOpt@V"))
            notes.append("services.odex: " + oatpatch.patch(so, "Lcom/android/server/am/ActivityManagerService;",
                                                            "ensurePackageDexOpt"))
        # The system server's watchdog: once started (during the start, before
        # the home screen) it kills the system server when one of its threads
        # has not answered for 60 s, and Android then starts again from its
        # zygote. On the iPod's CPU and flash a healthy start has such
        # minutes: NanoEmu at the iPod's pace (tests/android_tile_emu.py
        # --ipod-speed, 10 Dec) killed android-images-15's system server in
        # ActivityManagerService.systemReady at 690 s and began again, so the
        # "Android is upgrading" box came back (the iPod showed it three
        # times and took 25 minutes); the other runs had 30 s warnings, each
        # costing about 10 s of stack dumps. Its thread now ends at once: no
        # checks, no dumps, no kills. Holding Home 2 s still restarts the
        # iPod if Android ever stops answering.
        notes.append("services.odex: " + oatpatch.patch(so, "Lcom/android/server/Watchdog;", "run"))
        # An app's process gets 10 s from its start to report in, then the
        # activity manager kills it ("start timeout"). At the iPod's pace
        # that killed the launcher while 5.0 was starting, SystemUI twice,
        # and Settings and Clock as they were opened (NanoEmu --ipod-speed,
        # 10 Dec). The 10 s (a long in startProcessLocked's literal pool) is
        # now 2 minutes: a slow start finishes, and a process that died
        # before reporting in is still cleared away.
        notes.append("services.odex: " + oatpatch.patch_long(
            so, "Lcom/android/server/am/ActivityManagerService;", "startProcessLocked@VLLLLLL", 10000, 120000))
    if "4" <= rel < "5":
        dexpatch("services", ["Lcom/android/server/am/ActivityManagerService;"], "logAppTooSlow", "void")
    # No motion sensor: Android's orientation listener then has no answer,
    # and the window manager keeps the rotation it last had for every screen
    # that leaves the choice to the device (most do, the home screen too).
    # After a landscape app (Replica Island) the home screen and every app
    # after it stayed sideways (iPod, 4.0, kit-13, 6 Dec). The listener's
    # answer is made "upright" (rotation 0, the panel's own portrait); apps
    # that ask for landscape still get it. (Tile releases only, as above.)
    if rel < "4.4":
        dexpatch("framework", ["Landroid/view/WindowOrientationListener;"],
                 "getProposedRotation" if rel >= "4" else "getCurrentRotation", 0, "0 (upright)")
    elif rel < "5":
        # 4.4 moved the listener into the window policy
        dexpatch("android.policy", ["Lcom/android/internal/policy/impl/WindowOrientationListener;"],
                 "getProposedRotation", 0, "0 (upright)")
    # 4.4's emulator image has no stagefright, which the stage-1 helper uses
    # for its "ready" click (and the tile test for its sound check). A small
    # stand-in plays a click of its own straight into the sound bridge
    # (/dev/eac: 16-bit stereo 44100 Hz PCM, android/tile/eacpipe.c): 40 ms
    # of a square wave near 1.8 kHz fading out, then 0.5 s of silence (40 ms
    # alone was less than the sound driver takes before it starts: the codec
    # came on and off with nothing played, NanoEmu, 6 Dec), made with integers
    # only, so every Mac writes the same bytes. Apps' sound goes through
    # AudioFlinger as on the other releases.
    sf = os.path.join(sysdir, "bin", "stagefright")
    if rel >= "4.4" and not os.path.exists(sf):
        n, half = 1764, 12
        pcm = bytearray()
        for i in range(n):
            v = (6000 * (n - i) // n) * (1 if (i // half) % 2 == 0 else -1)
            pcm += struct.pack("<hh", v, v)
        pcm += bytes(4 * 22050)
        open(os.path.join(sysdir, "media", "audio", "ui", "nano-click.pcm"), "wb").write(pcm)
        open(sf, "w").write("#!/system/bin/sh\n# OSoniPodNano: 4.4's image has no stagefright; the ready click as raw\n"
                            "# PCM straight to the sound bridge\ncat /system/media/audio/ui/nano-click.pcm > /dev/eac\n")
        os.chmod(sf, 0o755)
        notes.append("added /system/bin/stagefright (a click of its own to /dev/eac; 4.4's image has none)")
    # The home screen: Google's default layout points mostly at apps these
    # images leave out (Phone, Contacts, Messaging), so the launcher showed
    # Browser alone. /system/etc/nano-launcher.sql is a launcher database
    # with the image's own apps on the home screen and in 4.x's dock. A
    # service added to init.rc (nano-home-screen.sh) has Android's own
    # sqlite3 make it as soon as the package manager has made the launcher's
    # data folder, before the launcher makes its own (/data is new at every
    # start); if the launcher is first, its own layout stays. Android's own
    # sqlite3 writes a file its SQLite reads, and the image keeps only text
    # (the same image from any Mac).
    if rel in HOME_SCREEN:
        open(os.path.join(sysdir, "etc", "nano-home-screen.sh"), "w").write(HOME_SCREEN_SH)
        with open(os.path.join(root, "init.rc"), "a") as f:
            f.write("\nservice nanohomescreen /nano/busybox sh /system/etc/nano-home-screen.sh\n"
                    "    oneshot\n    disabled\n\non boot\n    start nanohomescreen\n")
        notes.append("init.rc: service nanohomescreen (/system/etc/nano-home-screen.sh)")
    # 4.4: the iPod's own apps (Android/apps, linked into /system/app by the
    # stage-1 init) died at once: the app's process looks for its compiled
    # code under the file's real path (/nano/apps/X.apk), found none it could
    # use and could not write one, "Dex cache directory isn't writable"
    # (NanoEmu, 6 Dec). /data is in RAM and new at every start, so the cache
    # folder is opened to every app and each app writes its own.
    if "4.4" <= rel < "5":
        with open(os.path.join(root, "init.rc"), "a") as f:
            f.write("\non post-fs-data\n    chmod 0777 /data/dalvik-cache\n")
        notes.append("init.rc: /data/dalvik-cache writable by apps (the iPod's own apps)")
    # vm: kernel memory settings from Android's own
    # init.rc, after the stage-1 init's (linux.bin stays the same)
    vm = []
    if "vm" in PERF:
        vm.append("write /proc/sys/vm/page-cluster 0")       # swap in one page at a time (zram)
    # (tried and left out, NanoEmu 7 Dec: swappiness 200 kept kswapd busy with
    # 35 MB free and faults ten times higher; config.disable_network broke
    # SystemUI; skipping the zygote's preloaded resources crash-looped 4.4;
    # no Keyguard app broke Home; Dalvik's JIT and the keyboard on 4.4 cost
    # more memory than they gave)
    # anim0 (4.x): window, transition and animator
    # animations off (0) or at half length, set through the window manager
    # as soon as it is up (its binder call's number read from the image)
    if "anim0" in PERF or "anim5" in PERF:
        import dexconst
        code = None
        for f in ("framework.odex", "framework.jar", "arm/boot.oat"):   # 5.0+: the code is only in ART's boot.oat
            fp = os.path.join(sysdir, "framework", f)
            try:
                c = dexconst.constants(fp, "Landroid/view/IWindowManager$Stub;") if os.path.exists(fp) else None
            except Exception:
                c = None
            if c and c.get("TRANSACTION_setAnimationScale"):
                code = c["TRANSACTION_setAnimationScale"]
                break
        if code is None:
            sys.exit("no IWindowManager.setAnimationScale in the framework")
        bits = 0 if "anim0" in PERF else 0x3f000000          # float 0.0 or 0.5
        which = (0, 1, 2) if rel >= "4.1" else (0, 1)
        # started when Android reports its boot complete (no polling while it starts)
        extra = ""
        if ("bg2" in PERF or "bg0" in PERF) and rel >= "4":
            # at most two cached background apps (Developer options, "Background
            # process limit"; IActivityManager SET_PROCESS_LIMIT_TRANSACTION)
            c2 = None
            for f in ("framework.odex", "framework.jar", "arm/boot.oat"):
                fp = os.path.join(sysdir, "framework", f)
                try:
                    c2 = (dexconst.constants(fp, "Landroid/app/IActivityManager;") or {}).get("SET_PROCESS_LIMIT_TRANSACTION") if os.path.exists(fp) else None
                except Exception:
                    c2 = None
                if c2:
                    break
            if c2:
                lim = 0 if "bg0" in PERF else 2
                extra = "/system/bin/service call activity %d i32 %d >/dev/null 2>&1\n" % (c2, lim)
                notes.append("at most %d cached background apps (IActivityManager call %d)" % (lim, c2))
        open(os.path.join(sysdir, "etc", "nano-anim.sh"), "w").write(
            "".join("/system/bin/service call window %d i32 %d i32 %d >/dev/null 2>&1\n" % (code, w, bits) for w in which)
            + extra + "log -p i -t nano7 \"animations: scale %s\"\n" % ("0" if bits == 0 else "0.5"))
        with open(os.path.join(root, "init.rc"), "a") as f:
            f.write("\nservice nanoanim /nano/busybox sh /system/etc/nano-anim.sh\n    oneshot\n    disabled\n\n"
                    "on property:sys.boot_completed=1\n    start nanoanim\n")
        notes.append("init.rc: animations scale %s (IWindowManager call %d)" % ("0" if bits == 0 else "0.5", code))
    if "sw150" in PERF:
        vm.append("write /proc/sys/vm/swappiness 150")      # app memory swapped a bit before code is dropped
    if "ra4" in PERF:
        vm.append("write /sys/block/loop0/queue/read_ahead_kb 4")
        vm.append("write /sys/block/nanda/queue/read_ahead_kb 4")
    if "zstd" in PERF:
        # the compressed swap (made by stage 1 with lz4) remade with zstd early
        # in Android's start, while it is still nearly empty: more fits in RAM
        open(os.path.join(sysdir, "etc", "nano-zram.sh"), "w").write(
            "B=/nano/busybox\nZ=/dev/block/zram0\n[ -b $Z ] || Z=/dev/zram0\n"
            "s=$($B cat /sys/block/zram0/disksize)\n"
            "[ \"$s\" -gt 0 ] 2>/dev/null || exit 0\n"
            "$B swapoff $Z && echo 1 > /sys/block/zram0/reset && echo zstd > /sys/block/zram0/comp_algorithm && "
            "echo $s > /sys/block/zram0/disksize && $B mkswap $Z >/dev/null && $B swapon $Z && "
            "log -p i -t nano7 \"zram: zstd, $(($s / 1048576)) MB\"\n")
        with open(os.path.join(root, "init.rc"), "a") as f:
            f.write("\nservice nanozram /nano/busybox sh /system/etc/nano-zram.sh\n    oneshot\n    disabled\n\n"
                    "on post-fs\n    start nanozram\n")
    if vm:
        with open(os.path.join(root, "init.rc"), "a") as f:
            f.write("\non boot\n" + "".join("    %s\n" % c for c in vm))
        notes.append("init.rc: " + "; ".join(vm))
        if rel in HOME_SCREEN:
            version, items = HOME_SCREEN[rel]
            sql = ["PRAGMA user_version=%d;" % version, "CREATE TABLE android_metadata (locale TEXT);",
                   "INSERT INTO android_metadata VALUES('en_US');", LAUNCHER_FAVORITES + ";"]
            if rel == "1.6":
                sql.append(LAUNCHER_GESTURES + ";")
            for n, (comp, title, container, screen, x, y, sx, sy, kind) in enumerate(items, 1):
                intent = ("#Intent;action=android.intent.action.MAIN;category=android.intent.category.LAUNCHER;"
                          "launchFlags=0x10200000;component=%s;end" % comp) if comp else None
                sql.append("INSERT INTO favorites (_id,title,intent,container,screen,cellX,cellY,spanX,spanY,itemType,"
                           "appWidgetId) VALUES (%d,%s,%s,%d,%d,%d,%d,%d,%d,%d,-1);"
                           % (n, "'%s'" % title if title else "NULL", "'%s'" % intent if intent else "NULL",
                              container, screen, x, y, sx, sy, kind))
            os.makedirs(os.path.join(sysdir, "etc"), exist_ok=True)
            open(os.path.join(sysdir, "etc", "nano-launcher.sql"), "w").write("\n".join(sql) + "\n")
            notes.append("added /system/etc/nano-launcher.sql (home screen: %s)" % ", ".join(i[1] for i in items if i[1]))
    for f, d in (("iPod_nano_buttons.kl", "usr/keylayout"), ("iPod_nano_touch_screen.idc", "usr/idc")):
        os.makedirs(os.path.join(sysdir, d), exist_ok=True)
        shutil.copy(os.path.join(here, "files", f), os.path.join(sysdir, d, f))
        if f.endswith(".kl") and rel >= "5":
            # 5.0 has no WAKE / WAKE_DROPPED key flags and rejects the whole
            # file for them (stage 1 does the same to its own copy)
            p = os.path.join(sysdir, d, f)
            kl = re.sub(r"[ \t]+WAKE(_DROPPED)?", "", open(p).read())
            open(p, "w").write(kl)
        notes.append("added /system/%s/%s" % (d, f))
    # Android's power code opens /sys/power/wake_lock, wake_unlock and state
    # (the Android kernel's wakelock interface). The nano's kernel has no
    # /sys/power (CONFIG_PM off), so the open fails, PowerManagerService never
    # marks the screen as on, and every real key or touch is taken as a
    # "wake the screen" event and dropped (2.3 run 19:20: menu, back and taps
    # did nothing; dumpsys power mLastScreenOnTime=0). The three paths are
    # pointed at /nano/powr/, three null devices (char 1 3) made below: wake
    # locks and "mem"/"on" requests go nowhere, as on a device that never
    # sleeps. Same length strings, nothing else in the libraries changes.
    pw = []
    for lib in ("libhardware_legacy.so", "libpower.so"):
        lp = os.path.join(sysdir, "lib", lib)
        if not os.path.exists(lp):
            continue
        b = open(lp, "rb").read()
        n = 0
        for f in (b"wake_lock", b"wake_unlock", b"state"):
            old, new = b"\0/sys/power/" + f + b"\0", b"\0/nano/powr/" + f + b"\0"
            n += b.count(old)
            b = b.replace(old, new)
        if n:
            open(lp, "wb").write(b)
            pw.append("%s (%d)" % (lib, n))
    if pw:
        os.makedirs(os.path.join(root, "nano", "powr"), exist_ok=True)
        notes.append("power: /sys/power/{wake_lock,wake_unlock,state} -> /nano/powr/ (null devices) in " + ", ".join(pw))
    if not keep_apps:
        gone, kept = [], []
        for sub in ("app", "priv-app"):
            appdir = os.path.join(sysdir, sub)
            if not os.path.isdir(appdir):
                continue
            for f in sorted(os.listdir(appdir)):
                base = f.rsplit(".", 1)[0]
                p = os.path.join(appdir, f)
                # 2.1-2.3 LatinIME (contacts dictionary AsyncTask) dies without the contacts provider
                # 2.3 at the Bluetooth-on level thrashed (media ANR, home at 106 s)
                # with the media/download providers (13 MB process) next to contacts
                drop = rel == "2.3" and base in ("MediaProvider", "DownloadProvider")
                # 4.x: 40 MB zram filled and OOM (4.0 run 16:30) with these up at boot
                # (Settings and Calculator are kept since the usability pass: started
                # only when opened)
                drop = drop or (rel >= "4" and base in ("MediaProvider", "DownloadProvider",
                                                        "UserDictionaryProvider", "TelephonyProvider",
                                                        "WallpaperCropper", "PrintSpooler"))
                # lean (4.0, 21:50): also no keyboard, no status
                # bar, no backup/search helpers, for memory at home.
                # SystemUI is kept on 4.x since 4 Dec: from 4.0 it also draws the
                # wallpaper (ImageWallpaper), and without it the launcher's
                # see-through window was drawn over old frames on the iPod
                # (doubled clock, repeated icons; in NanoEmu the menu stayed after
                # Back). With it: 15 of 15 in NanoEmu twice, home 51 s and 54 s,
                # no process killed, swap 2-4 of 56 MB free at home
                drop = drop or (lean and base == "SystemUI" and rel < "4")
                drop = drop or (lean and base in ("LatinIME", "ApplicationsProvider",
                                                  "SharedStorageBackup", "BackupRestoreConfirmation",
                                                  "MediaProvider", "DownloadProvider", "TelephonyProvider",
                                                  "UserDictionaryProvider", "Term"))
                # SdkSetup is kept in 1.6 too since 4 Dec. It had been left out of
                # 1.6 after "keys stopped working in 2 of 3 starts" (2 Dec, an
                # older kernel: before the binder wait, the LDRD fix and others)
                # and "no home screen in 3 of 3" (3 Dec, runs made while the Mac
                # slept: pmset shows clamshell sleep 19:58-22:57, which stalls the
                # emulator). With linux.bin c9c3ff4a and the Mac awake, 1.6 with
                # SdkSetup reached its home screen in 5 of 5 starts, keys and touch
                # working (Home in 4: the 5th was the race that setup-again.sh in
                # the stage-1 init deals with; NanoEmu, 4 Dec). Without it Home did nothing in 1.6
                # (also on the iPod, 4 Dec)
                # --keep NAME (repeatable, for trying things): keep that app whatever the rules say
                # lean44: 4.4 without apps the nano cannot use:
                # SdkSetup (switched off at start anyway), the certificate installer,
                # the proxy (PAC) handler, the storage provider for the file picker,
                # fused location (location is off) and hardware keyboard layouts
                # (5.0 keeps SdkSetup: it marks the device set up, which 4.4
                # gets from a framework patch that 5.0 cannot have)
                drop = drop or ("lean44" in PERF and rel >= "4.4" and base in (
                    "SdkSetup", "CertInstaller", "ProxyHandler", "ExternalStorageProvider", "FusedLocation", "InputDevices")
                    and not (rel >= "5" and base == "SdkSetup"))
                drop = drop and base not in keep_names
                if drop or (base not in KEEP_APPS and base not in keep_names
                            and not (rel in ("2.1", "2.2", "2.3") and base == "ContactsProvider" and not lean)):
                    shutil.rmtree(p) if os.path.isdir(p) else os.unlink(p)
                    if not f.endswith(".odex"):
                        gone.append(sub + "/" + base)
                elif not f.endswith(".odex"):
                    kept.append(sub + "/" + base)
        notes.append("apps left out: " + " ".join(gone))
        notes.append("apps kept: " + " ".join(kept))
    # pkgxml: Android's package list ready-made in
    # /data/system before the package manager starts (android/pkgxml.py,
    # made here from the image's own APKs), so it does not re-verify every
    # system app's signature at each start. With it, the per-user list
    # switches off what only starts to sit in the background (Music's media
    # button receiver, Clock's alarm setup and widget, the Settings widget,
    # CryptKeeper; 4.4: SdkSetup, with the window policy taking the device
    # as set up). Opening the apps works as before.
    OFF = {"1.6": [("com.android.alarmclock", "com.android.alarmclock.AlarmInitReceiver"),
                   ("com.android.providers.downloads", "com.android.providers.downloads.DownloadReceiver"),
                   ("com.android.settings", "com.android.settings.widget.SettingsAppWidgetProvider")],
           "2.2": [("com.android.providers.contacts", "com.android.providers.contacts.ContactsUpgradeReceiver"),
                   ("com.android.alarmclock", "com.android.alarmclock.AlarmInitReceiver")],
           "2.3": [("com.android.providers.contacts", "com.android.providers.contacts.ContactsUpgradeReceiver"),
                   ("com.android.deskclock", "com.android.deskclock.AlarmInitReceiver")],
           # 4.0 and 4.2 keep CryptKeeper (Settings' first home activity): with
           # it off, SdkSetup was the first home and 4.0 never started its
           # launcher after SdkSetup switched itself off (NanoEmu, 7 Dec).
           # 4.2's location service insists on the fused provider (switched
           # off, system_server died), so that stays too.
           "4.0": [("com.android.deskclock", "com.android.deskclock.AlarmInitReceiver")],
           "4.2": [("com.android.music", "com.android.music.MediaButtonIntentReceiver"),
                   ("com.android.deskclock", "com.android.deskclock.AlarmInitReceiver")],
           "4.4": [("com.android.settings", "com.android.settings.CryptKeeper"),
                   ("com.android.settings", "com.android.settings.widget.SettingsAppWidgetProvider"),
                   ("com.android.music", "com.android.music.MediaButtonIntentReceiver"),
                   ("com.android.deskclock", "com.android.deskclock.AlarmInitReceiver"),
                   ("com.android.deskclock", "com.android.alarmclock.AnalogAppWidgetProvider"),
                   ("com.android.sdksetup", "com.android.sdksetup.DefaultActivity")],
           # 5.0 (NanoEmu, 9 Dec): without a list it started Settings for a
           # one-off profile setup (PRE_BOOT_COMPLETED), then Settings'
           # CryptKeeper and SdkSetup as home screens before the launcher (68,
           # 77 and 86 s), and Clock twice for its widgets and alarm setup.
           # SdkSetup's only job, marking the device set up, is stage 1's
           # nano-setup.sh after boot (5.0 needs no framework patch for it).
           "5.0": [("com.android.settings", "com.android.settings.CryptKeeper"),
                   ("com.android.settings", "com.android.settings.ManagedProfileSetup"),
                   ("com.android.settings", "com.android.settings.widget.SettingsAppWidgetProvider"),
                   ("com.android.deskclock", "com.android.deskclock.AlarmInitReceiver"),
                   ("com.android.deskclock", "com.android.alarmclock.AnalogAppWidgetProvider"),
                   ("com.android.deskclock", "com.android.alarmclock.DigitalAppWidgetProvider"),
                   ("com.android.browser", "com.android.browser.widget.BookmarkThumbnailWidgetProvider"),
                   ("com.android.sdksetup", "com.android.sdksetup.DefaultActivity")]}
    if "pkgxml" in PERF:
        import pkgxml
        api = {"1.6": 4, "2.2": 8, "2.3": 10, "4.0": 15, "4.2": 17, "4.4": 19, "5.0": 21}.get(rel)
        xml, restr = pkgxml.packages_xml(sysdir, api, 1262304000, OFF.get(rel, [])) if api else (None, None)
        if xml and api >= 17:
            # 4.2 and up: /data is a tmpfs of its own (stage 1), init copies the lists in
            nd = os.path.join(sysdir, "etc", "nano-data")
            os.makedirs(nd, exist_ok=True)
            open(os.path.join(nd, "packages.xml"), "w").write(xml)
            open(os.path.join(nd, "package-restrictions.xml"), "w").write(restr)
            with open(os.path.join(root, "init.rc"), "a") as f:
                f.write("\non post-fs-data\n"
                        "    mkdir /data/system 0775 system system\n"
                        "    mkdir /data/system/users 0775 system system\n"
                        "    mkdir /data/system/users/0 0700 system system\n"
                        "    copy /system/etc/nano-data/packages.xml /data/system/packages.xml\n"
                        "    chown system system /data/system/packages.xml\n"
                        "    chmod 0660 /data/system/packages.xml\n"
                        "    copy /system/etc/nano-data/package-restrictions.xml /data/system/users/0/package-restrictions.xml\n"
                        "    chown system system /data/system/users/0/package-restrictions.xml\n"
                        "    chmod 0660 /data/system/users/0/package-restrictions.xml\n")
        elif xml:
            # 2.2 to 4.0: /data is part of the root overlay, so the list goes
            # into the image itself (the disabled components inside it)
            os.makedirs(os.path.join(root, "data", "system"), exist_ok=True)
            open(os.path.join(root, "data", "system", "packages.xml"), "w").write(xml)
            meta["data/system"] = (0o775, 1000, 1000)
            meta["data/system/packages.xml"] = (0o660, 1000, 1000)
        if xml:
            notes.append("ready-made /data/system/packages.xml (%d system apps), %d components off at start: %s"
                         % (xml.count("<package "), len(OFF.get(rel, [])), ", ".join(c.split(".")[-1] for _, c in OFF.get(rel, []))))
            if any(pk == "com.android.sdksetup" for pk, _ in OFF.get(rel, [])) and "4.4" <= rel < "5":
                dexpatch("android.policy", ["Lcom/android/internal/policy/impl/PhoneWindowManager;"], "isDeviceProvisioned", 1)
            if any(pk == "com.android.sdksetup" for pk, _ in OFF.get(rel, [])) and rel >= "5":
                # 5.0 with its setup app off: the one value that app set,
                # put after boot (a framework patch, as on 4.4, cannot be
                # made to 5.0's prebuilt boot image). Without it Home did
                # nothing (NanoEmu, 9 Dec); stage 1's nano-setup.sh sets the
                # other value, user_setup_complete. A few tries: settings is
                # an app_process, slow to start while Android swaps.
                open(os.path.join(sysdir, "etc", "nano-provision.sh"), "w").write(
                    "for t in 1 2 3 4 5 6; do\n"
                    "    if [ \"$(settings get global device_provisioned 2>/dev/null)\" = 1 ]; then log -p i -t nano7 \"device set up (try $t)\"; exit 0; fi\n"
                    "    settings put global device_provisioned 1 >/dev/null 2>&1\n"
                    "    /nano/busybox sleep 10\n"
                    "done\n"
                    "log -p e -t nano7 \"device still not set up\"\n")
                with open(os.path.join(root, "init.rc"), "a") as f:
                    f.write("\nservice nanoprovision /system/bin/sh /system/etc/nano-provision.sh\n    oneshot\n    disabled\n\n"
                            "on property:sys.boot_completed=1\n    start nanoprovision\n")
                notes.append("init.rc: service nanoprovision (device_provisioned after boot; the setup app is off)")
    if "5" <= rel < "6":
        # 5.0's own wallpaper. AOSP 5.0 itself still ships Jelly Bean's
        # picture (framework-res default_wallpaper.jpg, 960 x 800); the
        # Nexus phones got this one in the same release, from AOSP's device
        # trees (device/moto/shamu at android-5.0.1_r1,
        # overlay/frameworks/base/core/res/res/drawable-nodpi/
        # default_wallpaper.jpg, 2160 x 1920, Apache-2.0; hammerhead's and
        # bullhead's are the same file). files/wallpaper-5.0.jpg is that
        # picture cut to the middle and made once, in the repo, the exact
        # size 5.0's wallpaper service asks for on the iPod ("dumpsys
        # wallpaper": mWidth=442 mHeight=432, NanoEmu 10 Dec), so it is
        # read as it is: no 960 x 800 picture decoded (3 MB) and scaled at
        # every start. It goes where the wallpaper service keeps a picked
        # one, with its size in wallpaper_info.xml (as 4.0's stage 1 does),
        # so the first start shows it; Settings' wallpaper picker still
        # changes it until the next start.
        nd = os.path.join(sysdir, "etc", "nano-data")
        os.makedirs(nd, exist_ok=True)
        shutil.copy(os.path.join(here, "files", "wallpaper-5.0.jpg"), os.path.join(nd, "wallpaper"))
        open(os.path.join(nd, "wallpaper_info.xml"), "w").write(
            "<?xml version='1.0' encoding='utf-8' standalone='yes' ?>\n<wp width=\"442\" height=\"432\" name=\"\" />\n")
        with open(os.path.join(root, "init.rc"), "a") as f:
            f.write("\non post-fs-data\n"
                    "    mkdir /data/system 0775 system system\n"
                    "    mkdir /data/system/users 0775 system system\n"
                    "    mkdir /data/system/users/0 0700 system system\n")
            for n in ("wallpaper", "wallpaper_info.xml"):
                f.write("    copy /system/etc/nano-data/%s /data/system/users/0/%s\n"
                        "    chown system system /data/system/users/0/%s\n"
                        "    chmod 0600 /data/system/users/0/%s\n" % (n, n, n, n))
        notes.append("wallpaper: the Nexus phones' 5.0 picture (AOSP device/moto/shamu, Apache-2.0), 442 x 432, from the first start")
        # 5.0's touch and key sounds: the system server loads six of them
        # into a SoundPool once it is ready and gives up after 3 x 5 s. At
        # the iPod's pace it gave up in every run (NanoEmu --ipod-speed, 10
        # Dec: "onLoadSoundEffects(), Error 1 while loading samples") and
        # released the pool while its thread was still loading; once that
        # thread then used a freed reference ("JNI ERROR (app bug): accessed
        # deleted global reference", SoundPoolThread, SIGABRT) and took the
        # system server down, so Android started over. Without the six files
        # nothing is loaded and nothing races (Android's own path for a
        # missing file); the iPod has no speaker for them. The other sounds
        # (camera_click.ogg, stage 1's click) stay.
        for n in ("Effect_Tick", "KeypressStandard", "KeypressSpacebar", "KeypressDelete",
                  "KeypressReturn", "KeypressInvalid"):
            p = os.path.join(sysdir, "media", "audio", "ui", n + ".ogg")
            if os.path.exists(p):
                os.unlink(p)
        notes.append("no touch and key sounds (the system server's SoundPool race on a slow start)")
    for d in ("data", "cache", "mnt", "sdcard", "acct", "config"):
        if not os.path.lexists(os.path.join(root, d)):
            os.makedirs(os.path.join(root, d))
    open(os.path.join(root, "android.release"), "w").write(label + "\n")
    # 4.2 and up import /init.${ro.hardware}.rc for the storage setup; the
    # nano's kernel reports "Generic DT based system". Without
    # EXTERNAL_STORAGE, android.os.Debug's static init throws and zygote dies
    # (4.4; 4.2 too: "could not import file '/init.genericdtbasedsystem.rc'",
    # then the same NullPointerException, zygote every 5 s, NanoEmu 4 Dec).
    if rel >= "4.2":
        open(os.path.join(root, "init.genericdtbasedsystem.rc"), "w").write(
            "# nano: storage part of init.goldfish.rc (RAM only)\n"
            "on init\n"
            "    mkdir /storage/sdcard 0775 system system\n"
            "    export EXTERNAL_STORAGE /storage/sdcard\n"
            "    symlink /storage/sdcard /sdcard\n"
            "    symlink /storage/sdcard /mnt/sdcard\n")
        if rel >= "5":
            # 5.0+: zygote (class main) starts on "nonencrypted", which init
            # triggers after mount_all; there is no mount_all here
            open(os.path.join(root, "init.genericdtbasedsystem.rc"), "a").write(
                "\non boot\n    trigger nonencrypted\n")
            # 5.0+: a /fstab.${ro.hardware} for vold. Without one vold has no
            # table and its fstrim thread reads a null one: at every start
            # MountService runs fstrim (/data is new each time, so there was
            # never one), vold dies of SIGSEGV at address 0 and MountService
            # never gets ready, so home never comes (NanoEmu 7 Dec, once the
            # log showed it; the runs before got there only by timing).
            # One read-only line: fstrim skips read-only file systems, and
            # nothing else reads it (mount_all is dropped above).
            open(os.path.join(root, "fstab.genericdtbasedsystem"), "w").write(
                "# nano: for vold only (android/mkandroid.py); stage 1 mounts /system\n"
                "/dev/block/loop0  /system  squashfs  ro  wait\n")
            meta["fstab.genericdtbasedsystem"] = (0o640, 0, 0)
            # 5.0+ (lean44): no iptables or ip6tables. netd runs them about
            # 185 times at every start to set up firewall chains; the
            # nano's kernel has no netfilter, so every one fails (exit 3)
            # after loading. Without the programs each attempt fails at once.
            if "lean44" in PERF:
                for b in ("iptables", "ip6tables"):
                    p = os.path.join(sysdir, "bin", b)
                    if os.path.lexists(p):
                        os.unlink(p)
                notes.append("no iptables or ip6tables (the kernel has no netfilter; netd's 185 runs at start fail at once)")
        if rel >= "7":
            # 7.0 init reads /system/etc/init/*.rc (servicemanager, logd,
            # vold, surfaceflinger...) only after mount_all, which is dropped
            # here (7.0 run 21:17: only ueventd, healthd and the console ran)
            open(os.path.join(root, "init.genericdtbasedsystem.rc"), "a").write(
                "\nimport /system/etc/init\n")
        if rel >= "7":
            # 7.0 init sets ro.hardware "unknown" here and imports
            # /init.unknown.rc (run 21:17: "could not import file
            # '/init.unknown.rc'"), so the same file under that name too
            shutil.copy(os.path.join(root, "init.genericdtbasedsystem.rc"), os.path.join(root, "init.unknown.rc"))
            # research: init's own messages (service starts, exits, parse errors)
            # on the console; 7.0 prints nothing at its default level
            open(os.path.join(root, "init.unknown.rc"), "a").write("\non early-init\n    loglevel 7\n")
        notes.append("added /init.genericdtbasedsystem.rc (EXTERNAL_STORAGE)")
    # zram size for stage 1 (android.zram= on the command line wins): 4.x and up
    # fill 24 MB of swap before the launcher draws (4.0 run, 16:17); 2.3 and
    # 2.2 in the tile too (2.3 home 55 s with swap full; 2.2 at home: swap
    # 0 of 24 MB free, 3.4 MB available, run 20:05)
    open(os.path.join(root, "android.zram"), "w").write(("24" if rel < "2.2" else ZRAM5[0] if rel >= "5" else
                                                         "56" if lean else "40") + "\n")
    if rel >= "5":
        # 5.0: 56 MB of lz4 swap was full at home, and the low memory killer
        # then closed the launcher (NanoEmu and the iPod, 7 Dec). zstd packs
        # more into the same RAM; stage 1 reads android.zalg (older ones use
        # lz4). NanoEmu, 8 Dec, at home: lz4 56 MB 0 MB swap free and 5.4 MB
        # available; zstd 80 MB 20.8 MB swap free, 10.2 MB available (61 MB
        # held in 14.4 MB). Same test side by side: lz4 lost the launcher at
        # 370 s, zstd lost nothing; Settings opened in 11 s instead of 22 s
        open(os.path.join(root, "android.zalg"), "w").write(ZRAM5[1] + "\n")
    if rel >= "5":
        # /system read-only once the stage-1 init has made its changes in it
        # (Android's init runs after them). ART takes a lock on the boot image
        # by opening it for writing and goes on if that fails, as it does on
        # a phone; on this RAM overlay the open succeeded and copied
        # boot.art, 11.8 MB, into RAM at every start (NanoEmu, 10 Dec: 13.0 MB
        # in the overlay's RAM layer with Android at home). Recursive: the
        # stage-1 init's nanologd is bound over /system/bin/logd, and
        # without it 5.0 never got to its system server (the image's own
        # logd again; NanoEmu, 10 Dec).
        with open(os.path.join(root, "init.rc"), "a") as f:
            f.write("\non init\n"
                    "    mount none /system /system bind rec\n"
                    "    mount none /system /system remount bind ro\n")
        notes.append("init.rc: /system read-only (bind, remount ro)")
    if rel >= "5" and "dc5" in PERF:
        # dex2oat for the apps in Android/apps: Android's own installd runs
        # it without -Xnorelocate (its dalvik.vm.dex2oat-flags property goes
        # in as one argument), so it wanted a relocated boot image in
        # /data/dalvik-cache, could not make one there ("Unable to relocate
        # image", then "Check failed: options->boot_class_path_"), and every
        # added app was left uncompiled at every start (NanoEmu, 9 Dec).
        # ART takes a cache image whose checksum matches the system one as
        # already relocated (ImageSpace::Create): links to /system's own
        # image are that, at no cost. The arm folder searchable (ART would
        # make it 0700), as dex2oat runs as the app's user.
        # Off by default while /data is in RAM: 5.0 compiles every app in
        # /system/app at each start (they count as system apps, which its
        # recently-used filter leaves in), and at about the iPod's speed
        # (NanoEmu -icount shift=2) the three added apps took 20 s of it,
        # home 8 s later; uncompiled, they still run. Worth it once /data
        # is kept between starts (compiled once).
        with open(os.path.join(root, "init.rc"), "a") as f:
            f.write("\non post-fs-data\n"
                    "    mkdir /data/dalvik-cache 0771 root root\n"
                    "    mkdir /data/dalvik-cache/arm 0711 root root\n"
                    "    symlink /system/framework/arm/boot.art /data/dalvik-cache/arm/system@framework@boot.art\n"
                    "    symlink /system/framework/arm/boot.oat /data/dalvik-cache/arm/system@framework@boot.oat\n")
        notes.append("init.rc: /data/dalvik-cache/arm/system@framework@boot.{art,oat} -> /system's (dex2oat of added apps)")
    sq = os.path.join(out, "android-%s.sqfs" % rel)
    if os.path.exists(sq):
        os.unlink(sq)
    pf = os.path.join(work, "pseudo.txt")
    nulls = ['"nano/powr/%s" c 666 1000 1000 1 3' % f for f in ("wake_lock", "wake_unlock", "state")] \
        if os.path.isdir(os.path.join(root, "nano", "powr")) else []
    xattr = ["-no-xattrs"]
    if labels_on:
        fc = os.path.join(root, "file_contexts.bin")
        if not os.path.exists(fc):
            sys.exit("--selinux-labels: no /file_contexts.bin in this image")
        labels = selinux_labels(root, meta, file_contexts_bin(fc))
        lab = ['"%s" x security.selinux=%s' % (k or "/", v) for k, v in sorted(labels.items())]
        nulls += lab
        xattr = ["-xattrs"]
        notes.append("SELinux labels for %d entries from /file_contexts.bin (squashfs xattrs)" % len(lab))
    pseudo(root, meta, pf, nulls)
    # fixed times, owners and modes from the image: the same file on Linux and macOS.
    # 16 KB blocks (was 64 KB): short of memory, Android reads its image again and
    # again, and each page it needs costs a whole block (NanoEmu, 2.3 at 62 MB:
    # 107 MB read and home in 32 s with 16 KB, 197 MB and 46 s with 64 KB)
    subprocess.run([tool("mksquashfs", ["/usr/local/bin", "/opt/homebrew/bin"]), root, sq,
                    "-comp", "lz4", "-b", "4096" if "b4k" in PERF else "8192" if "b8k" in PERF else "16384", "-noappend"] + xattr + ["-all-root",
                    "-pseudo-override", "-pf", pf, "-all-time", "1262304000", "-mkfs-time", "1262304000",
                    "-no-progress", "-quiet"], check=True)
    open(os.path.join(out, "android-%s.txt" % rel), "w").write("\n".join(notes) + "\n")
    shutil.rmtree(work)
    log("%s: %.1f MB" % (sq, os.path.getsize(sq) / 1e6))


main()
