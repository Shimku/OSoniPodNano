#!/usr/bin/env python3
"""Android's package list (/data/system/packages.xml) for the system apps
of an image, made from the APKs themselves.

Every start on the iPod is a first start: /data is in RAM. Without a
package list the package manager reads and verifies the signature of every
system app at each start (4.4 in NanoEmu at the iPod's speed: 21 s for 24
apps, with flash reads the iPod pays for). With this list in place before
it starts, it takes each app's certificate from the list, as on any second
start, and only checks apps it does not know (the iPod's own, Android/apps).

Only what the package manager needs is written: name, path, version, user
id (or shared user), flags, timestamps and the signing certificate (4.4
and 5.0: also its public key set). Permissions are left out: they are granted again
at start. The certificate is the signer's own, taken from the APK's
META-INF/*.RSA (or .DSA/.EC) PKCS#7 block; nothing is verified here.

  pkgxml.py SYSTEM_DIR API MTIME_SECONDS > packages.xml   (for testing)
"""
import base64, os, struct, sys, zipfile

# ---- binary XML (AndroidManifest.xml in an APK) -------------------------

A_VERSIONCODE, A_SHAREDUSERID, A_HASCODE, A_PERSISTENT = 0x0101021b, 0x0101000b, 0x0101000c, 0x0101000d
A_DEBUGGABLE, A_ALLOWCLEAR, A_ALLOWBACKUP, A_TASKREPARENT = 0x0101000f, 0x01010225, 0x01010280, 0x01010012
A_KILLAFTERRESTORE, A_RESTOREANY, A_LARGEHEAP, A_TARGETSDK = 0x0101029c, 0x010102ba, 0x0101035a, 0x01010270


def _strings(b, o):
    n, _, flags, start = struct.unpack_from("<IIII", b, o + 8)
    utf8 = flags & 0x100
    offs = struct.unpack_from("<%dI" % n, b, o + 28)
    out = []
    for so in offs:
        p = o + start + so
        if utf8:
            ln = b[p]; p += 1
            if ln & 0x80:
                p += 1
            bl = b[p]; p += 1
            if bl & 0x80:
                bl = ((bl & 0x7f) << 8) | b[p]; p += 1
            out.append(b[p:p + bl].decode("utf-8", "replace"))
        else:
            ln = struct.unpack_from("<H", b, p)[0]; p += 2
            if ln & 0x8000:
                ln = ((ln & 0x7fff) << 16) | struct.unpack_from("<H", b, p)[0]; p += 2
            out.append(b[p:p + 2 * ln].decode("utf-16-le", "replace"))
    return out


def manifest(apk):
    """{'package', 'sharedUserId', 'versionCode', 'app': {attr id: value}, 'targetSdk'}"""
    b = zipfile.ZipFile(apk).read("AndroidManifest.xml")
    o, strs, resmap, info = 8, [], [], {"app": {}}
    while o < len(b):
        typ, hsz, size = struct.unpack_from("<HHI", b, o)
        if typ == 0x0001:
            strs = _strings(b, o)
        elif typ == 0x0180:
            resmap = list(struct.unpack_from("<%dI" % ((size - hsz) // 4), b, o + hsz))
        elif typ == 0x0102:
            ns, name, astart, asize, acount = struct.unpack_from("<IIHHH", b, o + 16)
            tag = strs[name]
            attrs = {}
            for i in range(acount):
                a = o + 16 + astart + i * asize
                ans, aname, raw, _, _, dtype, data = struct.unpack_from("<IIIHBBI", b, a)
                rid = resmap[aname] if aname < len(resmap) else None
                if dtype == 0x03:
                    val = strs[data]
                elif dtype in (0x10, 0x11, 0x12):
                    val = data if dtype != 0x12 else bool(data)
                else:
                    val = strs[raw] if raw != 0xffffffff else data
                if dtype == 0x01:                 # a resource reference: the default applies
                    continue                      # (Launcher2's largeHeap is @bool, false here)
                attrs[strs[aname]] = val          # by name (system apps keep the names)
                if rid:
                    attrs[rid] = val
            if tag == "manifest":
                info["package"] = attrs.get("package")
                info["sharedUserId"] = attrs.get(A_SHAREDUSERID)
                info["versionCode"] = attrs.get(A_VERSIONCODE, 0)
            elif tag == "uses-sdk":
                info["targetSdk"] = attrs.get(A_TARGETSDK)
            elif tag == "application":
                info["app"] = attrs
        o += size
    return info


# ---- the signer's certificate --------------------------------------------

def _tlv(b, o):
    """(tag, header length, content length) at o"""
    tag, ln = b[o], b[o + 1]
    if ln < 0x80:
        return tag, 2, ln
    n = ln & 0x7f
    return tag, 2 + n, int.from_bytes(b[o + 2:o + 2 + n], "big")


def _children(b, o):
    tag, h, n = _tlv(b, o)
    p, end, out = o + h, o + h + n, []
    while p < end:
        t, hh, nn = _tlv(b, p)
        out.append((t, p, hh + nn))
        p += hh + nn
    return out


def signer_cert(apk):
    """DER of the first certificate in the APK's signature block"""
    z = zipfile.ZipFile(apk)
    blocks = sorted(n for n in z.namelist() if n.startswith("META-INF/") and n.rsplit(".", 1)[-1].upper() in ("RSA", "DSA", "EC"))
    if not blocks:
        return None
    b = z.read(blocks[0])
    ci = _children(b, 0)                          # ContentInfo: OID, [0] SignedData
    sd = _children(b, ci[1][1])[0]                # [0] EXPLICIT -> SignedData SEQUENCE
    for t, p, ln in _children(b, sd[1]):
        if t == 0xa0:                             # [0] IMPLICIT certificates
            first = _children(b, p)[0]
            return b[first[1]:first[1] + first[2]]
    return None


def public_key(cert):
    """DER of the certificate's SubjectPublicKeyInfo"""
    tbs = _children(cert, 0)[0]
    items = _children(cert, tbs[1])
    if items[0][0] == 0xa0:                       # explicit version
        items = items[1:]
    t, p, ln = items[5]                           # serial, sig alg, issuer, validity, subject, spki
    return cert[p:p + ln]


# ---- packages.xml ---------------------------------------------------------

F_SYSTEM, F_DEBUGGABLE, F_HAS_CODE, F_PERSISTENT = 1, 2, 4, 8
F_TASK_REPARENTING, F_ALLOW_CLEAR, F_SCREENS, F_ALLOW_BACKUP = 32, 64, 0x3e00, 0x8000
F_KILL_AFTER_RESTORE, F_RESTORE_ANY, F_XLARGE, F_LARGE_HEAP, F_PRIVILEGED = 0x10000, 0x20000, 0x80000, 0x100000, 1 << 30
PREDEFINED = {"android.uid.system": 1000, "android.uid.phone": 1001, "android.uid.log": 1007,
              "android.uid.nfc": 1027, "android.uid.bluetooth": 1002, "android.uid.shell": 2000}


F_SUPPORTS_RTL = 0x400000


def flags_of(m, priv):
    """ApplicationInfo.flags as PackageParser sets them (4.4)"""
    a = m["app"]
    f = F_SYSTEM | F_SCREENS | F_XLARGE
    f |= F_HAS_CODE if a.get("hasCode", True) else 0
    f |= F_ALLOW_CLEAR if a.get("allowClearUserData", True) else 0
    if a.get("allowBackup", True):
        f |= F_ALLOW_BACKUP
        if a.get("backupAgent"):
            f |= F_KILL_AFTER_RESTORE if a.get("killAfterRestore", True) else 0
            f |= F_RESTORE_ANY if a.get("restoreAnyVersion", False) else 0
    f |= F_PERSISTENT if a.get("persistent", False) else 0
    f |= F_DEBUGGABLE if a.get("debuggable", False) else 0
    f |= F_TASK_REPARENTING if a.get("allowTaskReparenting", False) else 0
    f |= F_LARGE_HEAP if a.get("largeHeap", False) else 0
    f |= F_SUPPORTS_RTL if a.get("supportsRtl", False) else 0
    f |= F_PRIVILEGED if priv else 0
    return f


def build_prop(sysdir, key):
    for l in open(os.path.join(sysdir, "build.prop"), errors="replace"):
        if l.startswith(key + "="):
            return l.split("=", 1)[1].strip()
    return None


def packages_xml(sysdir, api, mtime, off=()):
    """(packages.xml, package-restrictions.xml or None) for the image's
    system apps, in the format of API level api: 21 (5.0: each app in a
    folder of its own, key sets of version 1, the build's fingerprint and
    the signature database's version), 19 (4.4, with key sets), 17 (4.2),
    9 to 16 (2.3, 4.0: only the system flag is kept, components switched
    off are listed in the package) or 8 and below (2.2: one timestamp).
    off: (package, component) pairs switched off at start."""
    ms = mtime * 1000
    times = 'ft="%x" it="%x" ut="%x"' % (ms, ms, ms) if api >= 9 else 'ts="%d"' % ms
    apks = [("/system/framework/framework-res.apk", os.path.join(sysdir, "framework", "framework-res.apk"), api >= 19)]
    for sub, priv in (("app", False), ("priv-app", True)):
        d = os.path.join(sysdir, sub)
        for f in sorted(os.listdir(d)) if os.path.isdir(d) else []:
            if f.endswith(".apk") and not f.startswith("nano-"):
                apks.append(("/system/%s/%s" % (sub, f), os.path.join(d, f), priv))
            elif api >= 21 and os.path.isfile(os.path.join(d, f, f + ".apk")):
                # 5.0: /system/app/NAME/NAME.apk, and the package's code path is the folder
                apks.append(("/system/%s/%s" % (sub, f), os.path.join(d, f, f + ".apk"), priv))
    offby = {}
    for pk, cl in off:
        offby.setdefault(pk, []).append(cl)
    certs, keys, pk_ids, shared, next_uid, pkgs = [], [], {}, {}, 10000, []
    for path, local, priv in apks:
        m, c = manifest(local), signer_cert(local)
        if m.get("package") and c:
            pkgs.append((path, priv, m, c))
    out = ["<?xml version='1.0' encoding='utf-8' standalone='yes' ?>", "<packages>"]
    if api >= 21:
        # 5.0 clears every app's code cache when the fingerprint differs,
        # and below signature database version 3 (SIGNATURE_MALFORMED_RECOVER)
        # it collects every certificate again however unchanged the app
        out.append('    <last-platform-version internal="%d" external="%d" fingerprint="%s" />'
                   % (api, api, build_prop(sysdir, "ro.build.fingerprint") or ""))
        out.append('    <database-version internal="3" external="3" />')
    elif api >= 8:
        out.append('    <last-platform-version internal="%d" external="%d" />' % (api, api if api >= 17 else 0))
    out.append("    <permission-trees />")
    for path, priv, m, c in pkgs:
        su = m.get("sharedUserId")
        if su:
            if su not in shared:
                uid = PREDEFINED.get(su) if api >= 14 or su != "android.uid.nfc" else 1025
                if uid is None:
                    uid = next_uid; next_uid += 1
                shared[su] = [uid, c]
            idattr = 'sharedUserId="%d"' % shared[su][0]
        else:
            idattr = 'userId="%d"' % next_uid; next_uid += 1
        if c in certs:
            cert = '<cert index="%d" />' % certs.index(c)
        else:
            certs.append(c)
            cert = '<cert index="%d" key="%s" />' % (len(certs) - 1, c.hex())
        if api >= 21:
            lib = "" if path.startswith("/system/framework/") else ' nativeLibraryPath="%s/lib"' % path
            flags = flags_of(m, priv)
        elif api >= 17:
            lib = "" if path.startswith("/system/framework/") else ' nativeLibraryPath="/data/app-lib/%s"' % os.path.basename(path)[:-4]
            flags = flags_of(m, priv and api >= 19)
        elif api >= 9:
            lib = "" if path.startswith("/system/framework/") else ' nativeLibraryPath="/data/data/%s/lib"' % m["package"]
            flags = F_SYSTEM
        else:
            lib, flags = "", F_SYSTEM
        fl = 'system="true"' if api < 5 else 'flags="%d"' % flags     # 1.6 writes system="true"
        out += ['    <package name="%s" codePath="%s"%s %s %s version="%d" %s>' % (
                    m["package"], path, lib, fl, times, m.get("versionCode") or 0, idattr),
                '        <sigs count="1">', "            " + cert, "        </sigs>"]
        if api >= 19:
            k = public_key(c)
            if k not in pk_ids:
                keys.append(k); pk_ids[k] = len(keys)
            if api >= 21:       # 5.0 reuses a certificate only with a proper signing key set
                out.append('        <proper-signing-keyset identifier="%d" />' % pk_ids[k])
            out.append('        <signing-keyset identifier="%d" />' % pk_ids[k])
        if api < 17 and m["package"] in offby:
            out += ["        <disabled-components>"] + ['            <item name="%s" />' % c2 for c2 in offby[m["package"]]] + ["        </disabled-components>"]
        out.append("    </package>")
    for su, (uid, c) in sorted(shared.items(), key=lambda x: x[1][0]):
        out += ['    <shared-user name="%s" userId="%d">' % (su, uid), '        <sigs count="1">',
                '            <cert index="%d" />' % certs.index(c), "        </sigs>", "    </shared-user>"]
    if api >= 19:
        out += ['    <keyset-settings version="1">' if api >= 21 else "    <keyset-settings>", "        <keys>"]
        for i, k in enumerate(keys, 1):
            out.append('            <public-key identifier="%d" value="%s" />' % (i, base64.encodebytes(k).decode()))
        out += ["        </keys>", "        <keysets>"]
        for i in range(1, len(keys) + 1):
            out += ['            <keyset identifier="%d">' % i, '                <key-id identifier="%d" />' % i, "            </keyset>"]
        out += ["        </keysets>", '        <lastIssuedKeyId value="%d" />' % len(keys),
                '        <lastIssuedKeySetId value="%d" />' % len(keys), "    </keyset-settings>"]
    out += ["</packages>", ""]
    restr = None
    if api >= 17:
        restr = ("<?xml version='1.0' encoding='utf-8' standalone='yes' ?>\n<package-restrictions>\n"
                 + "".join('    <pkg name="%s">\n        <disabled-components>\n%s        </disabled-components>\n    </pkg>\n'
                           % (pk, "".join('            <item name="%s" />\n' % c2 for c2 in cls)) for pk, cls in offby.items())
                 + "    <preferred-activities />\n</package-restrictions>\n")
    return "\n".join(out), restr


if __name__ == "__main__":
    sys.stdout.write(packages_xml(sys.argv[1], int(sys.argv[2]), int(sys.argv[3]))[0])
