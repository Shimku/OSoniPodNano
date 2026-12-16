#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""sysroot.py SYSROOT CACHE: the Alpine armv7 headers and libraries
buffyboard is built against (build.sh), from the same checked indexes as
the image (../mkpmos.py: signatures, each package's SHA-1 and SHA-256).
Only for building on this computer; nothing of it goes in the image."""
import base64, hashlib, os, re, sys, tarfile, io

# mkpmos.py: pmos/ in the source tree, mac/ in the postmarketOS kit
_here = os.path.dirname(os.path.abspath(__file__))
for _d in (os.path.dirname(_here), os.path.join(os.path.dirname(os.path.dirname(_here)), "mac")):
    if os.path.exists(os.path.join(_d, "mkpmos.py")):
        sys.path.insert(0, _d)
        break
import mkpmos  # noqa: E402

PKGS = ["musl", "musl-dev", "linux-headers", "libinput-libs", "libinput-dev",
        "eudev-libs", "eudev-dev", "inih", "inih-dev"]


def main():
    root, cache = sys.argv[1], sys.argv[2]
    os.makedirs(root, exist_ok=True)
    os.makedirs(cache, exist_ok=True)
    idx = mkpmos.Index(mkpmos.load_indexes(cache))
    for name in PKGS:
        p = idx.by_name[name]
        fn = os.path.join(cache, "%s-%s.apk" % (p["P"], p["V"]))
        if not os.path.exists(fn):
            mkpmos.curl(dict(mkpmos.REPOS)[p["repo"]] + "%s-%s.apk" % (p["P"], p["V"]), fn)
        data = open(fn, "rb").read()
        ms = mkpmos.gz_members(data)
        ctl, dat = ms[-2], ms[-1]
        if "Q1" + base64.b64encode(hashlib.sha1(ctl[0]).digest()).decode() != p["C"]:
            sys.exit("sysroot: %s: not the package the index lists" % fn)
        control = dict((m.name, d) for m, d in mkpmos.tar_entries(ctl[1]) if d is not None)
        dh = re.search(r"^datahash = ([0-9a-f]{64})$", control[".PKGINFO"].decode(), re.M)
        if not dh or hashlib.sha256(dat[0]).hexdigest() != dh.group(1):
            sys.exit("sysroot: %s: its files do not match its .PKGINFO" % fn)
        n = 0
        t = tarfile.open(fileobj=io.BytesIO(dat[1]), mode="r:")
        try:
            for m in t:
                if m.name.startswith(".") or ".." in m.name.split("/"):
                    continue
                dest = os.path.join(root, m.name)
                if m.isdir():
                    os.makedirs(dest, exist_ok=True)
                elif m.issym():
                    os.makedirs(os.path.dirname(dest), exist_ok=True)
                    if os.path.lexists(dest):
                        os.remove(dest)
                    os.symlink(m.linkname, dest)
                elif m.isreg():
                    os.makedirs(os.path.dirname(dest), exist_ok=True)
                    with open(dest, "wb") as f:
                        f.write(t.extractfile(m).read())
                    n += 1
        except tarfile.ReadError:
            pass
        print("sysroot: %s %s: %d files" % (p["P"], p["V"], n))


if __name__ == "__main__":
    main()
