#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""mkpmos.py: postmarketOS for the iPod nano 7G, made on a Mac or Linux from
postmarketOS's and Alpine's own armv7 packages: no VM, no root, no apk.

  mkpmos.py lock OUT.lock                      resolve WORLD against today's
                                               indexes (signatures checked)
  mkpmos.py image LOCK OUT.sqfs [--cache DIR]  fetch, check, unpack, set up,
                                               then mksquashfs

What apk and the packages' install scripts would do is done here, in
Python, for the packages this image has (each step names the script it
stands for): the /usr merge (postmarketos-base, merge-usr --bins),
busybox's links (busybox --install -s), the users and groups
(addgroup/adduser in alpine-baselayout and busybox), the OpenRC runlevels
(postmarketos-base-openrc, postmarketos-ui-buffyboard-openrc), and apk's
own database (/usr/lib/apk/db/installed), so apk and fastfetch see the
packages. The rest of the setup for the iPod is in OVERLAY and rootfs/.

Every package is checked: the indexes' RSA signatures with the keys in
keys/ (Alpine's and postmarketOS's, as in alpine-keys and
postmarketos-keys), each package's control part against the index's
SHA-1, and its files against the SHA-256 in its .PKGINFO.

Needs: python3 (3.8+), curl, openssl, mksquashfs 4.6 with lz4.
"""
import base64, hashlib, io, os, re, subprocess, sys, tarfile, tempfile, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
PMOS_REL, ALPINE_REL, ARCH = "v26.12", "v3.25", "armv7"
REPOS = [
    ("pmos", "https://mirror.postmarketos.org/postmarketos/%s/%s/" % (PMOS_REL, ARCH)),
    ("main", "https://dl-cdn.alpinelinux.org/alpine/%s/main/%s/" % (ALPINE_REL, ARCH)),
    ("community", "https://dl-cdn.alpinelinux.org/alpine/%s/community/%s/" % (ALPINE_REL, ARCH)),
]
# What is installed (apk's "world"): postmarketOS's base (as on every
# postmarketOS device), OpenRC, and the buffyboard console UI's parts
# (postmarketos-ui-buffyboard without its base-ui, which brings Wi-Fi,
# sound servers and Mesa for a phone: the iPod has none of those, and 57 MB),
# and pam-rundir from base-ui (/run/user for OpenRC's user services).
WORLD = ["postmarketos-base", "openrc", "buffyboard", "postmarketos-ui-buffyboard-openrc", "kbd",
         "fastfetch", "nano", "htop", "tzdata", "pam-rundir"]
# PMOS_UI=sxmo (an experiment): Sxmo, postmarketOS's phone interface, on X11
# and dwm instead of the console: Xorg on the framebuffer (fbdev, libinput),
# tinydm to log the user in and start it, D-Bus; its own files in
# rootfs-sxmo/ over rootfs/.
UI = os.environ.get("PMOS_UI", "console")
if UI == "sxmo":
    WORLD = ["postmarketos-base", "openrc", "sxmo-utils-dwm", "xorg-server", "xf86-video-fbdev",
             "xf86-input-libinput", "tinydm", "tinydm-openrc", "dbus", "dbus-openrc", "xrefresh",
             "buffyboard", "postmarketos-ui-buffyboard-openrc", "kbd",
             "fastfetch", "nano", "htop", "tzdata", "pam-rundir"]
# Services postmarketos-base-openrc and the UI turn on that the iPod has no
# use for: no network (sshd, networkmanager, unudhcpd on USB), stage 1's
# zram swap already on (swapfile, postmarketos-zram-swap), no modules
# and no RTC device (modules, hwclock: the kernel sets the clock).
OFF = {"sshd", "networkmanager", "unudhcpd.usb0", "swapfile", "postmarketos-zram-swap", "modules", "hwclock"}
MTIME = 1796083200            # 2026-12-01, every file: the same inputs give the same image
USER, UID = "user", 10000     # pmbootstrap's default user name and uid
# The /usr merge (merge-usr --bins, run by postmarketos-base): these are
# symlinks into /usr, everything packages put in them goes there.
MERGE = [("bin", "usr/bin"), ("sbin", "usr/bin"), ("usr/sbin", "usr/bin"), ("lib", "usr/lib")]
LINKS = [("bin", "usr/bin"), ("sbin", "usr/bin"), ("lib", "usr/lib"), ("usr/sbin", "bin")]


def log(m):
    print("mkpmos: " + m, file=sys.stderr, flush=True)


# ---- indexes --------------------------------------------------------------

def parse_index(text, repo):
    out = []
    for block in text.split("\n\n"):
        r = {"repo": repo}
        for line in block.splitlines():
            if len(line) > 2 and line[1] == ":":
                r[line[0]] = line[2:]
        if "P" in r:
            r["deps"] = r.get("D", "").split()
            r["provides"] = r.get("p", "").split()
            r["install_if"] = r.get("i", "").split()
            out.append(r)
    return out


def vkey(v):
    out = []
    for t in re.findall(r"\d+|[A-Za-z_]+|-r\d+", v):
        if t.isdigit():
            out.append((1, int(t), ""))
        elif t.startswith("-r"):
            out.append((2, int(t[2:]), ""))
        else:
            pre = {"_alpha": -4, "_beta": -3, "_pre": -2, "_rc": -1}.get(t, 0)
            out.append((0 if pre < 0 else 1, pre, t))
    return out


def dep_name(d):
    d = d.lstrip("!")
    if d.startswith("/"):
        return d
    return re.split(r"[<>=~]", d, maxsplit=1)[0]


def curl(url, out):
    subprocess.run(["curl", "-sfL", "--retry", "3", "-A", "apk-tools/2", "-o", out + ".part", url], check=True)
    os.rename(out + ".part", out)


def gz_members(data):
    out, pos = [], 0
    while pos < len(data):
        d = zlib.decompressobj(31)
        raw = d.decompress(data[pos:]) + d.flush()
        used = len(data) - pos - len(d.unused_data)
        out.append((data[pos:pos + used], raw))
        pos += used
    return out


def tar_entries(raw):
    out = []
    t = tarfile.open(fileobj=io.BytesIO(raw), mode="r:")
    try:
        for m in t:
            out.append((m, t.extractfile(m).read() if m.isreg() else None))
    except tarfile.ReadError:
        pass        # apk's signature and control parts end without tar's end blocks
    return out


def load_indexes(cache):
    """[(repo, APKINDEX text, sha256 of APKINDEX.tar.gz)], signatures checked."""
    out = []
    for repo, url in REPOS:
        fn = os.path.join(cache, "APKINDEX-%s-%s.tar.gz" % (repo, PMOS_REL if repo == "pmos" else ALPINE_REL))
        if not os.path.exists(fn):
            curl(url + "APKINDEX.tar.gz", fn)
        data = open(fn, "rb").read()
        (sig_gz, sig_raw), (body_gz, body_raw) = gz_members(data)[:2]
        (m, sig), = [(m, d) for m, d in tar_entries(sig_raw) if m.name.startswith(".SIGN.RSA")]
        algo = "-sha256" if m.name.startswith(".SIGN.RSA256.") else "-sha1"
        key = os.path.join(HERE, "keys", m.name.split(".", 3)[3])
        if not os.path.exists(key):
            sys.exit("mkpmos: %s is signed with %s, which keys/ does not have" % (repo, os.path.basename(key)))
        with tempfile.TemporaryDirectory() as td:
            open(td + "/sig", "wb").write(sig)
            open(td + "/body", "wb").write(body_gz)
            r = subprocess.run(["openssl", "dgst", algo, "-verify", key, "-signature", td + "/sig", td + "/body"],
                               capture_output=True, text=True)
        if r.returncode != 0:
            sys.exit("mkpmos: the %s index's signature does not check out (%s)" % (repo, r.stderr.strip()))
        text = dict((m.name, d) for m, d in tar_entries(body_raw))["APKINDEX"].decode()
        out.append((repo, text, hashlib.sha256(data).hexdigest()))
        log("index %s: signature good (%s)" % (repo, os.path.basename(key)))
    return out


class Index:
    def __init__(self, indexes):
        self.by_name, self.providers = {}, {}
        for prio, (repo, text, _) in enumerate(indexes):
            for p in parse_index(text, repo):
                p["prio"] = prio
                cur = self.by_name.get(p["P"])
                # postmarketOS's repository first (it overrides some of Alpine's)
                if cur is None or prio < cur["prio"] or (prio == cur["prio"] and vkey(p["V"]) > vkey(cur["V"])):
                    self.by_name[p["P"]] = p
        for p in self.by_name.values():
            for pv in p["provides"]:
                self.providers.setdefault(pv.split("=", 1)[0], []).append(p)

    def candidates(self, name):
        if name in self.by_name:
            return [self.by_name[name]]
        return sorted(self.providers.get(name, []), key=lambda p: (-int(p.get("k") or 0), p["prio"], p["P"]))

    def resolve(self, world):
        chosen, missing = {}, []
        provided = set()
        todo = list(reversed([(w, "world") for w in world]))
        def add(p, why):
            chosen[p["P"]] = p
            provided.add(p["P"])
            provided.update(x.split("=", 1)[0] for x in p["provides"])
            todo.extend((d, p["P"]) for d in reversed(p["deps"]))
        while todo:
            dep, parent = todo.pop()
            if dep.startswith("!"):
                continue
            name = dep_name(dep)
            if name in provided:
                continue
            c = self.candidates(name)
            if not c:
                missing.append("%s (for %s)" % (dep, parent))
                continue
            add(c[0], parent)
            # install_if: a package comes in when everything it names is in
            for p in sorted(self.by_name.values(), key=lambda p: p["P"]):
                if p["install_if"] and p["P"] not in chosen and all(dep_name(x) in provided for x in p["install_if"]):
                    add(p, "install_if")
        # a package another chosen package provides under its own name
        # (openrc-user-pam: "provides = openrc-user=..."): apk takes the
        # provider it already has and never installs the plain one
        for n in sorted(chosen):
            if n not in world and any(q != n and any(x.split("=", 1)[0] == n for x in chosen[q]["provides"])
                                      for q in chosen):
                del chosen[n]
        return chosen, missing


# ---- lock -------------------------------------------------------------------

def cmd_lock(out, cache):
    os.makedirs(cache, exist_ok=True)
    idx = load_indexes(cache)
    chosen, missing = Index(idx).resolve(WORLD)
    if missing:
        sys.exit("mkpmos: nothing provides " + ", ".join(missing))
    with open(out, "w") as f:
        f.write("# postmarketOS %s on Alpine %s, %s; mkpmos.py lock\n" % (PMOS_REL, ALPINE_REL, ARCH))
        for repo, _, sha in idx:
            f.write("index %s %s\n" % (repo, sha))
        f.write("world %s\n" % " ".join(WORLD))
        for n in sorted(chosen):
            p = chosen[n]
            f.write("pkg %s %s %s %s %s\n" % (p["P"], p["V"], p["repo"], p["C"], p.get("S", "0")))
    log("%s: %d packages, %.1f MB installed" % (out, len(chosen), sum(int(p.get("I") or 0) for p in chosen.values()) / 1e6))


# ---- image ------------------------------------------------------------------

def canon(path):
    path = path.strip("/")
    for a, b in MERGE:
        if path == a or path.startswith(a + "/"):
            return b + path[len(a):]
    return path


class Root:
    """The image's files: path -> [type, mode, uid, gid, linkname, data]."""
    def __init__(self):
        self.f = {}
        self.owner = {}       # path -> package
    def mkdir(self, p, mode=0o755):
        p = p.strip("/")
        if not p:
            return
        parts = p.split("/")
        for i in range(1, len(parts) + 1):
            q = "/".join(parts[:i])
            if q not in self.f:
                self.f[q] = [tarfile.DIRTYPE, mode if q == p else 0o755, 0, 0, "", None]
    def put(self, p, data, mode=0o644, uid=0, gid=0):
        p = p.strip("/")
        self.mkdir(os.path.dirname(p))
        self.f[p] = [tarfile.REGTYPE, mode, uid, gid, "", data]
    def link(self, p, target):
        p = p.strip("/")
        self.mkdir(os.path.dirname(p))
        self.f[p] = [tarfile.SYMTYPE, 0o777, 0, 0, target, None]
    def read(self, p):
        e = self.f.get(p.strip("/"))
        return e[5] if e and e[0] == tarfile.REGTYPE else None


def unpack(root, name, entries, conflicts, loaded):
    files = []
    by_name = {}
    for m, data in entries:
        if m.name.startswith("."):
            continue
        p = canon(m.name)
        by_name[m.name.rstrip("/")] = data
        if m.isdir():
            if p not in root.f:
                root.mkdir(os.path.dirname(p)) if "/" in p else None
                root.f[p] = [tarfile.DIRTYPE, m.mode & 0o7777, m.uid, m.gid, "", None]
            continue
        if m.islnk():       # a hard link inside the package: the same data again
            data = by_name.get(m.linkname.rstrip("/"))
            kind, link = tarfile.REGTYPE, ""
        elif m.issym():
            kind, link = tarfile.SYMTYPE, m.linkname
        elif m.isreg():
            kind, link = tarfile.REGTYPE, ""
        else:
            continue        # no device nodes in packages
        prev = root.owner.get(p)
        if p in root.f and root.f[p][0] != tarfile.DIRTYPE and prev != name and prev not in loaded[name][1]:
            conflicts.append("%s: %s and %s" % (p, prev, name))
        root.mkdir(os.path.dirname(p))
        root.f[p] = [kind, m.mode & 0o7777, m.uid, m.gid, link, data]
        root.owner[p] = name
        files.append((p, data, kind, link))
    return files


def edit_lines(root, path, fn):
    text = (root.read(path) or b"").decode()
    root.f[path.strip("/")][5] = fn(text).encode()


def add_group(root, name, gid=None, members=()):
    def f(text):
        lines = [l for l in text.splitlines() if l]
        if any(l.split(":")[0] == name for l in lines):
            return "\n".join(lines) + "\n"
        used = {int(l.split(":")[2]) for l in lines}
        g = gid if gid is not None else next(i for i in range(100, 1000) if i not in used)
        lines.append("%s:x:%d:%s" % (name, g, ",".join(members)))
        return "\n".join(lines) + "\n"
    edit_lines(root, "etc/group", f)


def gid_of(root, name):
    for l in root.read("etc/group").decode().splitlines():
        if l.split(":")[0] == name:
            return int(l.split(":")[2])


def add_user(root, name, uid=None, group=None, home="/dev/null", shell="/sbin/nologin", gecos=""):
    pw = root.read("etc/passwd").decode().splitlines()
    if any(l.split(":")[0] == name for l in pw):
        return
    used = {int(l.split(":")[2]) for l in pw if l}
    u = uid if uid is not None else next(i for i in range(100, 1000) if i not in used)
    g = gid_of(root, group or name)
    pw.append("%s:x:%d:%d:%s:%s:%s" % (name, u, g, gecos, home, shell))
    root.f["etc/passwd"][5] = ("\n".join(l for l in pw if l) + "\n").encode()
    # no password ("!"), changed on MTIME's day: a 0 there would make PAM
    # ask for a new one at every login
    edit_lines(root, "etc/shadow", lambda t: t.rstrip("\n") + "\n%s:!:%d:0:99999:7:::\n" % (name, MTIME // 86400))


def add_to_group(root, user, group):
    def f(text):
        out = []
        for l in text.splitlines():
            parts = l.split(":")
            if len(parts) == 4 and parts[0] == group:
                m = [x for x in parts[3].split(",") if x]
                if user not in m:
                    m.append(user)
                parts[3] = ",".join(m)
                l = ":".join(parts)
            out.append(l)
        return "\n".join(out) + "\n"
    edit_lines(root, "etc/group", f)


def users_and_groups(text):
    """("group", NAME, GID or None), ("member", USER, GROUP) and
    ("user", NAME, UID, GROUP, HOME, SHELL, GECOS) for each addgroup and
    adduser line of a package's script (busybox's options)."""
    import shlex
    out = []
    for line in text.splitlines():
        line = line.strip()
        if not re.match(r"^(addgroup|adduser)\s", line):
            continue
        try:
            words = shlex.split(line)
        except ValueError:
            continue
        cut = []
        for w in words:
            if w in ("||", "&&", ";", "|") or w.startswith(("2>", ">")):
                break
            cut.append(w)
        cmd, args, opts = cut[0], [], {}
        it = iter(cut[1:])
        for w in it:
            if w in ("-g", "-G", "-h", "-s", "-u", "-k"):
                opts[w] = next(it, "")
            elif w.startswith("-"):
                opts[w] = True
            else:
                args.append(w)
        if cmd == "addgroup":
            if len(args) == 1:
                out.append(("group", args[0], int(opts["-g"]) if str(opts.get("-g", "")).isdigit() else None))
            elif len(args) == 2:
                out.append(("member", args[0], args[1]))
        elif len(args) == 1:
            out.append(("user", args[0], int(opts["-u"]) if str(opts.get("-u", "")).isdigit() else None,
                        opts.get("-G") or None, opts.get("-h", "/home/" + args[0]),
                        opts.get("-s", "/bin/ash"), opts.get("-g", "") if isinstance(opts.get("-g"), str) else ""))
        elif len(args) == 2:
            out.append(("member", args[0], args[1]))
    return out


def installed_db(pkgs, files_of):
    """apk's /usr/lib/apk/db/installed: what apk info, apk audit and
    fastfetch's package count read."""
    out = []
    for p in pkgs:
        out.append("C:%s\nP:%s\nV:%s\nA:%s\nS:%s\nI:%s\nT:%s\nU:%s\nL:%s\no:%s\nm:%s\nt:%s\nc:%s" % (
            p["C"], p["P"], p["V"], p.get("A", ARCH), p.get("S", "0"), p.get("I", "0"), p.get("T", ""),
            p.get("U", ""), p.get("L", ""), p.get("o", p["P"]), p.get("m", ""), p.get("t", "0"), p.get("c", "")))
        if p["deps"]:
            out.append("D:" + " ".join(p["deps"]))
        if p["provides"]:
            out.append("p:" + " ".join(p["provides"]))
        if p["install_if"]:
            out.append("i:" + " ".join(p["install_if"]))
        cur = None
        for path, data, kind, link in sorted(files_of[p["P"]]):
            d, b = os.path.dirname(path), os.path.basename(path)
            if d != cur:
                out.append("F:" + d)
                cur = d
            out.append("R:" + b)
            if kind == tarfile.REGTYPE and data is not None:
                out.append("Z:Q1" + base64.b64encode(hashlib.sha1(data).digest()).decode())
        out.append("")
    return ("\n".join(out) + "\n").encode()


def cmd_image(lockf, out, cache):
    os.makedirs(cache, exist_ok=True)
    idx = load_indexes(cache)
    index = Index(idx)
    lock = [l.split() for l in open(lockf) if l.startswith("pkg ")]
    pkgs, newer = [], []
    for _, name, ver, repo, q1, size in lock:
        p = index.by_name.get(name)
        if p is None:
            sys.exit("mkpmos: %s is no longer in postmarketOS %s or Alpine %s" % (name, PMOS_REL, ALPINE_REL))
        if p["V"] != ver:   # the mirrors keep only each package's newest build
            newer.append("%s %s (tested: %s)" % (name, p["V"], ver))
        pkgs.append(p)
    if newer:
        log("%d packages are newer than the tested build: %s" % (len(newer), ", ".join(newer)))
    root = Root()
    conflicts, files_of, scripts, loaded, script_text = [], {}, {}, {}, {}
    for p in pkgs:
        fn = os.path.join(cache, "%s-%s.apk" % (p["P"], p["V"]))
        if not os.path.exists(fn):
            curl(dict(REPOS)[p["repo"]] + "%s-%s.apk" % (p["P"], p["V"]), fn)
        data = open(fn, "rb").read()
        ms = gz_members(data)
        ctl, dat = ms[-2], ms[-1]
        q1 = "Q1" + base64.b64encode(hashlib.sha1(ctl[0]).digest()).decode()
        if q1 != p["C"]:
            sys.exit("mkpmos: %s: not the package the index lists" % fn)
        control = dict((m.name, d) for m, d in tar_entries(ctl[1]) if d is not None)
        dh = re.search(r"^datahash = ([0-9a-f]{64})$", control[".PKGINFO"].decode(), re.M)
        if not dh or hashlib.sha256(dat[0]).hexdigest() != dh.group(1):
            sys.exit("mkpmos: %s: its files do not match its .PKGINFO" % fn)
        info = control[".PKGINFO"].decode()
        loaded[p["P"]] = (dat[1], set(re.findall(r"^replaces = ([^<>=~\s]+)", info, re.M)))
        scripts[p["P"]] = sorted(k for k in control if k.startswith(".") and k[1:] in
                                 ("pre-install", "post-install", "trigger"))
        script_text[p["P"]] = [(control.get(k) or b"").decode("utf-8", "replace") for k in (".pre-install", ".post-install")]
    # unpack in apk's order for shared files: a package that replaces
    # another's files (its .PKGINFO's "replaces") goes after it and keeps
    # them; otherwise by name, alpine-baselayout first (the directories)
    order, done = [], set()
    def visit(n, seen=()):
        if n in done or n in seen:
            return
        for r in sorted(loaded[n][1]):
            if r in loaded:
                visit(r, seen + (n,))
        done.add(n)
        order.append(n)
    for n in sorted(loaded, key=lambda n: (not n.startswith("alpine-baselayout"), n)):
        visit(n)
    for n in order:
        files_of[n] = unpack(root, n, tar_entries(loaded[n][0]), conflicts, loaded)
    log("%d packages unpacked and checked, %d files" % (len(pkgs), len(root.f)))
    for c in conflicts:
        log("same file in two packages, neither replacing the other (the second kept): " + c)
    have = {p["P"] for p in pkgs}

    # the /usr merge (postmarketos-base's merge-usr --bins)
    for a, b in LINKS:
        assert not any(k == a or k.startswith(a + "/") for k in root.f), a
        root.link(a, b)
    # busybox --install -s (busybox's post-install and trigger): a link for
    # every applet in its list that no other package has
    n = 0
    for lst in ("etc/busybox-paths.d/busybox", "etc/busybox-paths.d/busybox-extras"):
        bb = "/bin/busybox" if lst.endswith("/busybox") else "/bin/busybox-extras"
        for line in (root.read(lst) or b"").decode().split():
            q = canon(line)
            if q not in root.f:
                root.link(q, bb)
                n += 1
    log("busybox: %d applet links" % n)
    # users and groups: the addgroup and adduser lines of the packages'
    # pre- and post-install scripts (busybox's options), in unpack order
    for n in order:
        for text in script_text[n]:
            for cmd in users_and_groups(text):
                if cmd[0] == "group":
                    add_group(root, cmd[1], cmd[2])
                elif cmd[0] == "member":
                    add_to_group(root, cmd[1], cmd[2])
                else:
                    _, name, uid, group, home, shell, gecos = cmd
                    if group and gid_of(root, group) is None:
                        add_group(root, group)
                    add_user(root, name, uid, group or name, home, shell, gecos)
    # alpine-baselayout's post-install: /etc/shadow belongs to group shadow
    sh = root.f["etc/shadow"]
    sh[3] = gid_of(root, "shadow")
    # the user (pmbootstrap makes one: "user", uid 10000, in these groups)
    add_group(root, USER, UID)
    add_user(root, USER, UID, USER, "/home/" + USER, "/bin/ash", USER)
    for g in ("wheel", "video", "input", "audio", "netdev", "plugdev", "feedbackd"):
        if gid_of(root, g) is None:
            add_group(root, g)
        add_to_group(root, USER, g)
    root.mkdir("home/" + USER, 0o750)
    root.f["home/" + USER][2:4] = [UID, UID]
    # postmarketos-base's post-install
    root.put("etc/apk/interactive", b"")
    # OpenRC runlevels: postmarketos-base-openrc's and the UI's post-install
    # (rc-update add), less OFF
    levels = {
        "sysinit": ["udev", "udev-trigger", "udev-settle", "devfs", "dmesg", "systemd-sysusers",
                    "systemd-tmpfiles-setup-dev-early", "systemd-tmpfiles-setup-dev"],
        "boot": ["bootmisc", "hostname", "hwclock", "logbookd", "modules", "sysctl",
                 "systemd-tmpfiles-setup", "tmpfs", "unudhcpd.usb0"],
        "default": ["udev-postmount", "sshd", "swapfile", "local", "postmarketos-zram-swap",
                    "buffyboard", "networkmanager"] + (["dbus", "tinydm"] if UI == "sxmo" else []),
        "shutdown": ["killprocs", "mount-ro", "savecache", "systemd-tmpfiles-clean"],
    }
    root.link("etc/init.d/unudhcpd.usb0", "/etc/init.d/unudhcpd")
    for lvl, svcs in levels.items():
        root.mkdir("etc/runlevels/" + lvl)
        for s in svcs:
            if s in OFF:
                continue
            if "etc/init.d/" + s not in root.f:
                log("runlevel %s: no service %s, left out" % (lvl, s))
                continue
            root.link("etc/runlevels/%s/%s" % (lvl, s), "/etc/init.d/" + s)
    for lvl in ("nonetwork",):
        root.mkdir("etc/runlevels/" + lvl)
    # the iPod's own files (rootfs/: /init, inittab, deviceinfo, ...; then
    # rootfs-sxmo/ over them for PMOS_UI=sxmo)
    for rdir in [os.path.join(HERE, "rootfs")] + ([os.path.join(HERE, "rootfs-sxmo")] if UI == "sxmo" else []):
      for dp, dn, fn in os.walk(rdir):
        for f in fn:
            src = os.path.join(dp, f)
            rel = os.path.relpath(src, rdir)
            if os.path.islink(src):
                root.link(canon(rel), os.readlink(src))
                continue
            mode = 0o755 if os.access(src, os.X_OK) else 0o644
            if rel.startswith("etc/sudoers.d/"):
                mode = 0o440
            own = UID if rel.startswith("home/%s/" % USER) else 0
            root.put(canon(rel), open(src, "rb").read(), mode, own, own)
    # tests only (PMOS_TEST_SHELL=1): a root shell on the serial console,
    # which NanoEmu feeds from a file (NANO7_CTL_FILE); never in a kit's image
    if os.environ.get("PMOS_TEST_SHELL") == "1":
        edit_lines(root, "etc/inittab", lambda t: t + "hvc0::respawn:/bin/sh\n")
        log("test image: a root shell on hvc0")
    # apk's own records
    root.put("etc/apk/world", ("\n".join(sorted(WORLD)) + "\n").encode())
    root.put("etc/apk/repositories", ("".join(url.rsplit("/", 2)[0] + "\n" for _, url in REPOS)).encode())
    root.put("usr/lib/apk/db/installed", installed_db(sorted(pkgs, key=lambda p: p["P"]), files_of))
    root.mkdir("etc/apk/keys")
    for k in sorted(os.listdir(os.path.join(HERE, "keys"))):
        root.put("etc/apk/keys/" + k, open(os.path.join(HERE, "keys", k), "rb").read())
    for d in ("dev", "proc", "sys", "run", "tmp", "mnt", "var/tmp"):
        root.mkdir(d)
    root.f["tmp"][1] = root.f["var/tmp"][1] = 0o1777
    root.put("nano-os.name", ("postmarketOS %s\n" % PMOS_REL.lstrip("v")).encode())

    # the tar stream for mksquashfs -tar
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w", format=tarfile.PAX_FORMAT) as t:
        for p in sorted(root.f, key=lambda x: x.encode()):
            kind, mode, uid, gid, link, data = root.f[p]
            ti = tarfile.TarInfo(p)
            ti.type, ti.mode, ti.uid, ti.gid, ti.linkname, ti.mtime = kind, mode, uid, gid, link, MTIME
            ti.uname = ti.gname = ""
            if kind == tarfile.REGTYPE:
                ti.size = len(data or b"")
                t.addfile(ti, io.BytesIO(data or b""))
            else:
                t.addfile(ti)
    log("tar stream %.1f MB; making the squashfs image" % (buf.tell() / 1e6))
    # PMOS_CONTENTS=PATH: what is in the image, one line a file, to compare
    # with the tested build's (make-pmos-image.sh): another mksquashfs can
    # pack the same files into a different file
    lst = os.environ.get("PMOS_CONTENTS")
    if lst:
        with open(lst, "w") as f:
            for p in sorted(root.f, key=lambda x: x.encode()):
                kind, mode, uid, gid, link, data = root.f[p]
                if kind == tarfile.SYMTYPE:
                    f.write("l - - %s %s\n" % (link, p))
                elif kind == tarfile.DIRTYPE:
                    f.write("d %04o %d:%d - %s\n" % (mode, uid, gid, p))
                else:
                    f.write("f %04o %d:%d %s %s\n" % (mode, uid, gid, hashlib.sha256(data or b"").hexdigest(), p))
    if os.path.exists(out):
        os.unlink(out)
    # lz4 and 16 KB blocks, as the Sailfish and Android images: short of
    # memory the iPod reads its libraries again and again
    subprocess.run([os.environ.get("MKSQUASHFS", "mksquashfs"), "-", out, "-tar", "-comp", "lz4", "-b", "16384",
                    "-noappend", "-quiet", "-mkfs-time", str(MTIME), "-all-time", str(MTIME)],
                   input=buf.getvalue(), check=True)
    h = hashlib.sha256(open(out, "rb").read()).hexdigest()
    log("%s: %.1f MB, SHA-256 %s" % (out, os.path.getsize(out) / 1e6, h))
    n = sum(1 for p in pkgs if scripts[p["P"]])
    log("%d packages have install scripts: what they do for this image is done above "
        "(the rest is for apk upgrades and initramfs builds, not used here)" % n)


def main():
    a = sys.argv[1:]
    cache = os.path.expanduser(a[a.index("--cache") + 1]) if "--cache" in a else os.path.join(os.getcwd(), "pmos-dl")
    if a[:1] == ["lock"] and len(a) >= 2:
        cmd_lock(a[1], cache)
    elif a[:1] == ["image"] and len(a) >= 3:
        cmd_image(a[1], a[2], cache)
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
