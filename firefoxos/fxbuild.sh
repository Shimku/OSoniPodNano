#!/bin/sh
# Firefox OS for the iPod (experiment): a Firefox OS image its own tile
# starts the way the Android tile starts Android. Gonk, Firefox OS's base (Android's own
# lower layer without its Java), is our android-4.0 image's; on top of it
# Mozilla's Firefox OS engine (b2g) and apps (Gaia), with b2g started in
# place of Android's zygote and surfaceflinger.
#
#   sh firefoxos/fxbuild.sh ANDROID_4.0_SQFS ENGINE_TAR_GZ GAIA OUT.sqfs
#
# ENGINE_TAR_GZ: Mozilla's b2g-*.android-arm.tar.gz or b2g-18.0.en-US.eabi-arm.tar.gz
# GAIA: Mozilla's gaia.zip (gaia/profile) or a desktop build's tar.bz2 (b2g/gaia/profile)
# FX_KEEP: the apps to keep (names before .gaiamobile.org)
# FX_SOFTWARE=1: Gecko draws with its software layers only (no GPU, even
#   with the iPod's Android/gpu switch on)
# FX_DEBUG=1: Marionette on and fxquery.sh in /system/bin (runs JS in the shell)
# FX_WORK: where it unpacks (default ~/Documents/nano7-os/firefoxos-work/build)
# FX_PREBUILT: a folder with libGLES_fxgl.so, nano-permission, nano-vold,
#   nano-ril and nano-keys already built (the Firefox OS kit's): used instead
#   of building them
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
A40=$1; ENGINE=$2; GAIA=$3; OUT=$4
W=${FX_WORK:-$HOME/Documents/nano7-os/firefoxos-work/build}
mkdir -p "$W"
cd "$W"
# the Gonk base: our android-4.0 image, unpacked once
if [ ! -f root40/init.rc ]; then
	rm -rf root40
	unsquashfs -q -d root40 "$A40" >/dev/null 2>&1 || true
	[ -f root40/init.rc ] || { echo "STOPPED: could not unpack $A40"; exit 1; }
fi
rm -rf fx engine-x gaia-x
cp -cR root40 fx 2>/dev/null || cp -R root40 fx
R=fx
# the image's empty folders (unsquashfs as a user leaves some out; a temp cleaner can take them)
for d in acct cache config data dev mnt nano/powr proc sys; do mkdir -p $R/$d; done
# the engine
mkdir engine-x && tar -xzf "$ENGINE" -C engine-x
cp -R engine-x/b2g $R/system/b2g
# The screen's sleep and wake, and Android's wake locks. b2g reads
# /sys/power/wait_for_fb_sleep and wait_for_fb_wake (old Android kernels'
# earlysuspend), which this kernel has not got: the read failed at once and
# its thread went round for ever, telling the main thread "screen off, screen
# on" (both at 93% of the CPU, memory going until the low-memory killer).
# They point at a pipe no one writes to (the wait for sleep never ends) and
# a file that answers at once (the screen is on); the wake lock files at
# /nano/powr's null devices, as mkandroid does for Android's power code.
python3 -I - $R/system/b2g/b2g $R/system/b2g/libxul.so <<'PY'
import sys
pairs = ((b"/sys/power/wait_for_fb_sleep", b"/nano/powr/fb_sleep"), (b"/sys/power/wait_for_fb_wake", b"/nano/powr/fb_wake"),
         (b"/sys/power/wake_lock", b"/nano/powr/wake_lock"), (b"/sys/power/wake_unlock", b"/nano/powr/wake_unlock"))
for p in sys.argv[1:]:
    b = open(p, "rb").read(); n = 0
    for old, new in pairs:
        k = b.count(b"\0" + old + b"\0"); n += k
        b = b.replace(b"\0" + old + b"\0", b"\0" + new + b"\0" * (len(old) - len(new) + 1))
    open(p, "wb").write(b)
    print("fxbuild: %s: %d power paths -> /nano/powr" % (p.split("/")[-1], n))
PY
printf '1\n' > $R/nano/powr/fb_wake
# The engine's name (omni.ja): Mozilla's nightly calls itself Boot2Gecko
# (Settings, Device information: "Boot2Gecko 1.0.0.0-prerelease"); its
# builds for phones set Firefox OS in the same place (MOZ_B2G_OS_NAME). The
# model there is the iPod (it was the kernel's "genericdtbasedsystem").
python3 -I - $R/system/b2g/omni.ja <<'PY'
import sys, zipfile, os
p = sys.argv[1]
edits = {
    "chrome/chrome/content/settings.js": [("  let os_name = 'Boot2Gecko';\n", "  let os_name = 'Firefox OS';\n"),
                                          ("    hardware_info = libcutils.property_get('ro.hardware');\n",
                                           "    hardware_info = 'iPod nano (7th generation)';\n")],
}
zin = zipfile.ZipFile(p)
t = p + ".new"
with zipfile.ZipFile(t, "w") as zout:
    for e in zin.infolist():
        b = zin.read(e.filename)
        for old, new in edits.pop(e.filename, []):
            s = b.decode()
            if s.count(old) != 1:
                sys.exit("STOPPED: %s is not the engine's we know" % e.filename)
            b = s.replace(old, new).encode()
        zout.writestr(e, b)
zin.close()
if edits:
    sys.exit("STOPPED: omni.ja has no " + ", ".join(edits))
os.replace(t, p)
print("fxbuild: omni.ja: named Firefox OS, on an iPod nano")
PY
# Firefox OS's speech engine (Pico, 7 MB once it loads its voices) loads at
# start even with speech off: without its library it has none
rm -f $R/system/lib/libttspico.so
# the apps (Gaia's profile)
mkdir gaia-x
case "$GAIA" in
*.zip) (cd gaia-x && unzip -q "$GAIA") ; P=gaia-x/gaia/profile ;;
*.tar.bz2) tar -xjf "$GAIA" -C gaia-x b2g/gaia/profile ; P=gaia-x/b2g/gaia/profile ;;
*) echo "STOPPED: GAIA is a gaia.zip or a desktop tar.bz2"; exit 1 ;;
esac
mkdir -p $R/system/b2g/defaults/pref
cp -R $P/webapps $R/system/b2g/webapps
# a desktop build's profile has user_pref() lines (for a profile folder); in the
# engine's defaults folder, as on a phone, they must be pref(): otherwise none
# of them counts and the shell has no system app to start (shell.js line 170)
sed 's/^user_pref(/pref(/' $P/user.js > $R/system/b2g/defaults/pref/user.js
cp $P/settings.json $R/system/b2g/defaults/settings.json
KEEP=${FX_KEEP:-"system homescreen keyboard settings clock calendar gallery music browser wallpaper"}
python3 -I - $R/system/b2g/webapps "$KEEP" <<'PY'
import json, os, shutil, sys
d, keep = sys.argv[1], [k + ".gaiamobile.org" for k in sys.argv[2].split()]
w = json.load(open(os.path.join(d, "webapps.json")))
for k in list(w):
    if k not in keep:
        del w[k]
        shutil.rmtree(os.path.join(d, k), ignore_errors=True)
for x in os.listdir(d):
    if x != "webapps.json" and x not in w:
        shutil.rmtree(os.path.join(d, x), ignore_errors=True)
json.dump(w, open(os.path.join(d, "webapps.json"), "w"), indent=2)
print("fxbuild: apps:", " ".join(sorted(k.split(".")[0] for k in w)))
# the home screen's first layout (js/init.json) names Phone, Messages and the
# rest: an icon of an app that isn't there throws in page.js (xhr.open, line
# 158, outside its try) and the dock and pages are never built. Only the apps
# kept, the dock filled up to four from the pages after it
import zipfile
def edit(app, name, change):
    # one file of an app's application.zip changed, the rest as they were
    z = os.path.join(d, app + ".gaiamobile.org", "application.zip")
    zin = zipfile.ZipFile(z)
    t = z + ".new"
    with zipfile.ZipFile(t, "w") as zout:
        for e in zin.infolist():
            b = zin.read(e.filename)
            if e.filename == name:
                b = change(b)
            zout.writestr(e, b)
    zin.close()
    os.replace(t, z)
def layout(b):
    init = json.loads(b)
    def there(i):
        u = i.get("manifestURL", "")
        return u.startswith("app://") and u.split("/")[2] in w
    grid = [[i for i in page if there(i)] for page in init["grid"]]
    for page in grid[1:]:
        while len(grid[0]) < 4 and page:
            grid[0].append(page.pop(0))
    init["grid"] = [grid[0]] + [p for p in grid[1:] if p]
    # Everything.me, the page left of the home screen, searches the web:
    # off (Gaia's own switch), so the home screen starts at its clock page
    if not init.get("search_page", {}).get("enabled"):
        sys.exit("STOPPED: init.json has no search page to turn off")
    init["search_page"]["enabled"] = False
    print("fxbuild: home screen:", " | ".join(" ".join(i["name"] for i in p) for p in init["grid"]))
    return json.dumps(init, separators=(",", ":")).encode()
edit("homescreen", "js/init.json", layout)
# every app runs in b2g's own process (debug.oop.disabled) and stays there
# when left: on 64 MB an app is closed once another one, or the home
# screen, has taken its place (the window manager's own kill())
def one_app(b):
    s = b.decode()
    a = "    // Set displayedApp to the new value\n    displayedApp = iframe.dataset.frameOrigin;\n"
    c = "  // Executes when app closing transition finishes.\n  function windowClosed(frame) {\n    var iframe = frame.firstChild;\n"
    if s.count(a) != 1 or s.count(c) != 1:
        sys.exit("STOPPED: window_manager.js is not Gaia 1.0's")
    s = s.replace(a, a + "    nanoCloseLeft();\n")
    s = s.replace(c, "  // iPod nano: the apps left behind closed\n"
                     "  function nanoCloseLeft() {\n"
                     "    setTimeout(function() {\n"
                     "      for (var o in runningApps) {\n"
                     "        if (o !== homescreen && o !== displayedApp && !runningApps[o].killed)\n"
                     "          kill(o);\n"
                     "      }\n"
                     "    });\n"
                     "  }\n\n" + c + "    nanoCloseLeft();\n")
    print("fxbuild: system: an app left is closed")
    return s.encode()
edit("system", "js/window_manager.js", one_app)
# The screen never sleeps (with screen.timeout 0 below). On the iPod a
# "sleeping" screen stays lit with its last picture and drops every touch
# until Home (it looks frozen; NanoEmu 14 Dec: the taps of a test that came
# after 4 minutes did nothing). The lock screen turned the screen off after
# 10 s on its own, whatever the setting: it follows the setting now.
def no_sleep(b):
    s = b.decode()
    a = "      this._setIdleTimeout(10, true);\n"
    if s.count(a) != 1:
        sys.exit("STOPPED: screen_manager.js is not Gaia 1.0's")
    print("fxbuild: system: the lock screen does not turn the screen off")
    return s.replace(a, "      this._setIdleTimeout(this._idleTimeout, true);\n").encode()
edit("system", "js/screen_manager.js", no_sleep)
def once(s, old, new, what):
    if s.count(old) != 1:
        sys.exit("STOPPED: %s is not Gaia 1.0's" % what)
    return s.replace(old, new)
# Power (b2g.sh, below): a press locks, the screen staying on (a dark
# screen drops touches on the iPod, see above); a hold opens the power
# menu: Silent mode and Restart (the iPod restarts, as when Home is held).
# Airplane mode has no radio to turn off; Power off would leave the iPod
# frozen on its last picture (its kernel cannot turn it off)
def power_locks(b):
    return once(b.decode(), "      case 'sleep':\n        this.turnScreenOff(true);\n",
                "      case 'sleep':\n        LockScreen.lock();\n", "screen_manager.js").encode()
edit("system", "js/screen_manager.js", power_locks)
def power_menu(b):
    s = b.decode()
    s = once(s, "    if (this.isFlightModeEnabled) {\n      items.push(options.airplaneOff);\n    } else {\n      items.push(options.airplane);\n    }\n\n",
             "", "sleep_menu.js")
    s = once(s, "    items.push(options.power);\n", "", "sleep_menu.js")
    print("fxbuild: system: Power locks, a hold: Silent mode and Restart")
    return s.encode()
edit("system", "js/sleep_menu.js", power_menu)
# no radios here: the status bar's signal, data, Wi-Fi and the like, the
# notification shade's switches for them and the lock screen's network line
# ("Searching...") are not shown
def no_radios(b):
    css = ("<style>/* iPod nano: no radios */ #statusbar-signal, #statusbar-data, #statusbar-wifi, "
           "#statusbar-flight-mode, #statusbar-bluetooth, #statusbar-tethering, #statusbar-call-forwarding, "
           "#statusbar-network-activity, #statusbar-geolocation, #quick-settings, #lockscreen-connstate "
           "{ display: none !important; }</style>\n  </head>")
    s = once(b.decode("utf-8"), "</head>", css, "system/index.html")
    # the power menu's title (it has no English text of its own: the page's word shows)
    s = once(s, '<h3 data-l10n-id="deviceMenu">Phone</h3>', "<h3>iPod nano</h3>", "system/index.html")
    return s.encode("utf-8")
edit("system", "index.html", no_radios)
# Settings: the pages for hardware the iPod has not got (radios, SIM), and
# for the network (accounts, Do Not Track, Help, telemetry) are not listed
NONE = ("menuItem-airplaneMode", "menuItem-gps", "menuItem-wifi", "menuItem-callSettings", "menuItem-cellularAndData",
        "menuItem-bluetooth", "menuItem-internetSharing", "menuItem-persona", "menuItem-mail", "menuItem-simSecurity",
        "menuItem-doNotTrack", "menuItem-improveBrowserOS", "menuItem-help", "menuItem-icc")
HEADS = ("networkAndConnectivity", "accounts", "operatorServices")
def settings_list(b):
    s = b.decode("utf-8")
    i = s.find('<section role="region" id="root"')
    j = s.find("</section>", i)
    if i < 0 or j < 0:
        sys.exit("STOPPED: Settings has no root list")
    root = s[i:j]
    # (a tag's class first: the first of two class attributes counts)
    tag = lambda t, at: root[:at] + "<%s class=\"nano-none\"" % t + root[at + 1 + len(t):]
    last = lambda t, end: max(root.rfind("<%s>" % t, 0, end), root.rfind("<%s " % t, 0, end))
    for a in NONE:
        k = root.find('id="%s"' % a)
        li = last("li", k)
        if k < 0 or li < 0 or root.count('id="%s"' % a) != 1:
            sys.exit("STOPPED: Settings has no %s" % a)
        root = tag("li", li)
    for h in HEADS:
        k = root.find('<h2 data-l10n-id="%s"' % h)
        hd = last("header", k)
        if k < 0 or hd < 0:
            sys.exit("STOPPED: Settings has no %s heading" % h)
        root = tag("header", hd)
        k = root.find('<h2 data-l10n-id="%s"' % h)
        ul = min(x for x in (root.find("<ul>", k), root.find("<ul ", k)) if x >= 0)
        root = tag("ul", ul)
    s = s[:i] + root + s[j:]
    # Device information: no phone number, no software updates (none come)
    s = once(s, '        <li>\n          <small id="deviceInfo-msisdn"></small>',
             '        <li class="nano-none">\n          <small id="deviceInfo-msisdn"></small>', "settings/index.html")
    s = once(s, '        <li>\n          <small id="last-update-date"></small>',
             '        <li class="nano-none">\n          <small id="last-update-date"></small>', "settings/index.html")
    s = once(s, '      <header>\n        <h2 data-l10n-id="softwareUpdates"> Software Updates </h2>\n      </header>\n      <ul>',
             '      <header class="nano-none">\n        <h2 data-l10n-id="softwareUpdates"> Software Updates </h2>\n      </header>\n      <ul class="nano-none">',
             "settings/index.html")
    # (the title bar is fixed and the element after it is pushed down below
    # it, settings.css: with the first section hidden, the next heading is)
    s = once(s, "</head>", "<style>/* iPod nano */ .nano-none { display: none !important; } "
             "#root > header:first-child + header.nano-none + ul.nano-none + header { margin-top: 5rem; }</style>\n  </head>",
             "settings/index.html")
    print("fxbuild: settings: %d entries not listed (radios, SIM, network)" % len(NONE))
    return s.encode("utf-8")
edit("settings", "index.html", settings_list)
# The Play button (nano-keys.c passes it on as Menu, which Gecko sends to
# the system app as menu-button-press; Gaia 1.0 has no other use for it).
# Music open: it plays or pauses, the lock screen up or not (the system app
# counts presses in the setting nano.play-button, Music watches it). Music
# not open: Play opens it. (An app left is closed, above: Music plays only
# while it is the app shown.)
def add(app, name, data, page, before):
    z = os.path.join(d, app + ".gaiamobile.org", "application.zip")
    with zipfile.ZipFile(z) as zin:
        if name in zin.namelist():
            sys.exit("STOPPED: %s already has %s" % (app, name))
        e = zin.getinfo(page)
    with zipfile.ZipFile(z, "a") as zout:
        i = zipfile.ZipInfo(name, e.date_time)
        i.compress_type, i.external_attr = e.compress_type, e.external_attr
        zout.writestr(i, data)
    tag = '<script defer="" src="%s"></script>\n    ' % name
    edit(app, page, lambda b: once(b.decode("utf-8"), before, tag + before, app + "/" + page).encode("utf-8"))
SYSTEM_PLAY = '''// iPod nano: the Play button (fxbuild.sh)
'use strict';
window.addEventListener('mozChromeEvent', function nanoPlay(e) {
  if (!e.detail || e.detail.type !== 'menu-button-press')
    return;
  var origin = 'app://music.gaiamobile.org';
  if (WindowManager.getRunningApps()[origin]) {
    navigator.mozSettings.createLock().set({'nano.play-button': Date.now()});
    return;
  }
  var app = Applications.getByManifestURL(origin + '/manifest.webapp');
  if (app)
    app.launch();
});
'''
MUSIC_PLAY = '''// iPod nano: the Play button plays or pauses (fxbuild.sh)
'use strict';
if (navigator.mozSettings) {
  navigator.mozSettings.addObserver('nano.play-button', function nanoPlay() {
    if (PlayerView.isPlaying)
      PlayerView.pause();
    else if (PlayerView.audio.getAttribute('src'))
      PlayerView.play();
  });
}
'''
add("system", "js/nano_play.js", SYSTEM_PLAY, "index.html", '<script defer="" src="js/hardware_buttons.js"></script>')
add("music", "js/nano_play.js", MUSIC_PLAY, "index.html", '<script defer="" src="js/music.js"></script>')
print("fxbuild: Play plays or pauses Music, or opens it")
# Every app carries Gaia's 17 languages in each page (Settings: 668 KB of
# them, parsed each time it opens; English is 40 KB): English only, the
# language list with it. Gaia's name for itself there, "B2G OS", is the
# phones' Firefox OS; the power menu's words are the iPod's, not a phone's
WORDS = {"system": {"silent": "Silent mode", "normal": "Sound on"}}
def english(b, words={}):
    s = b.decode("utf-8")
    a = s.find('<script type="application/l10n">')
    if a < 0:
        return b
    a += len('<script type="application/l10n">')
    e = s.find("</script>", a)
    d = json.loads(s[a:e])
    en = json.loads(json.dumps(d["locales"]["en-US"]).replace("B2G OS", "Firefox OS"))
    for k, v in words.items():
        if k in en:
            en[k] = {"textContent": v}
    d = {"locales": {"en-US": en}, "default_locale": "en-US"}
    return (s[:a] + json.dumps(d, ensure_ascii=False, separators=(",", ":")) + s[e:]).encode("utf-8")
before = after = 0
for app in sorted(w):
    z = os.path.join(d, app, "application.zip")
    with zipfile.ZipFile(z) as zin:
        pages = [n for n in zin.namelist() if n.endswith(".html") and b'<script type="application/l10n">' in zin.read(n)]
        before += sum(len(zin.read(n)) for n in pages)
    a = app.split(".")[0]
    for n in pages:
        edit(a, n, lambda b: english(b, WORDS.get(a, {})))
    with zipfile.ZipFile(z) as zin:
        after += sum(len(zin.read(n)) for n in pages)
def languages(b):
    if b"English (US)" not in b:
        sys.exit("STOPPED: languages.json has no English")
    return b'{\n  "en-US"     : "English (US)"\n}\n'
edit("settings", "shared/resources/languages.json", languages)
print("fxbuild: languages: English only, the apps' pages %d KB -> %d KB" % (before // 1024, after // 1024))
PY
python3 -I - $R/system/b2g/defaults/settings.json <<'PY'
import json, sys
p = sys.argv[1]; s = json.load(open(p))
s["ftu.manifestURL"] = None            # no first-run setup
s["debug.oop.disabled"] = True         # apps in the main process
s["keyboard.launch-on-boot"] = False
s["screen.timeout"] = 0                # never sleeps (see screen_manager.js above)
# the iPod has no Wi-Fi or GPS: both start switched off (Wi-Fi was on, iPod 14 Dec)
s["wifi.enabled"] = False
s["geolocation.enabled"] = False
json.dump(s, open(p, "w"), indent=1)
PY
cat >> $R/system/b2g/defaults/pref/user.js <<'EOF'

// iPod nano (64 MB): the least memory
pref("marionette.defaultPrefs.enabled", false);
pref("devtools.debugger.remote-enabled", false);
pref("dom.ipc.processPrelaunch.enabled", false);
pref("dom.ipc.tabs.disabled", true);
pref("dom.ipc.processCount", 1);
pref("toolkit.telemetry.enabled", false);
pref("browser.cache.disk.enable", false);
pref("browser.cache.memory.capacity", 1024);
pref("image.mem.max_decoded_image_kb", 4096);
pref("image.mem.decodeondraw", true);
pref("image.mem.discardable", true);
// no update checks: Mozilla's update server for this nightly, at every start, with no network
pref("app.update.enabled", false);
pref("app.update.auto", false);
pref("media.webspeech.synth.enabled", false);
pref("javascript.options.mem.gc_allocation_threshold_mb", 4);
// Gaia 1.0 is laid out for a 320-pixel-wide screen (the phones of 2013): at
// 0.75 screen pixels to a CSS pixel the nano's 240 x 432 is 320 x 576 to it
// (its unlock button was half off the right edge)
pref("layout.css.devPixelsPerPx", "0.75");
EOF
if [ "${FX_SOFTWARE:-0}" = 1 ]; then
	cat >> $R/system/b2g/defaults/pref/user.js <<'EOF'
// no OpenGL ES 2: Gecko draws with its software layers straight into /dev/graphics/fb0
pref("layers.offmainthreadcomposition.enabled", false);
pref("layers.acceleration.disabled", true);
pref("layers.acceleration.force-enabled", false);
pref("layers.async-pan-zoom.enabled", false);
pref("layers.async-video.enabled", false);
EOF
else
	# The GPU (firefoxos/gpu: sfgl for Gecko), when the iPod's Android/gpu
	# switch is on: stage 1 then puts libGLES_fxgl.so in place of Android's
	# software GL. Gecko puts its layers together with OpenGL ES 2 on its
	# main thread (no compositor thread: its second copy of every layer
	# would not fit in 64 MB). With the switch off Android's software GL
	# has no OpenGL ES 2 and Gecko draws in software, as with FX_SOFTWARE.
	cat >> $R/system/b2g/defaults/pref/user.js <<'EOF'
// the GPU when there is one (firefoxos/gpu), layers put together on the main thread
pref("layers.offmainthreadcomposition.enabled", false);
pref("layers.acceleration.disabled", false);
pref("layers.acceleration.force-enabled", true);
pref("layers.async-pan-zoom.enabled", false);
pref("layers.async-video.enabled", false);
EOF
	FXGL="$W/fxgl"
	if [ -n "${FX_PREBUILT:-}" ]; then
		FXGL=$FX_PREBUILT
	else
		PATH="$HOME/nano7/arm-gnu-toolchain-14.2.rel1-darwin-arm64-arm-none-eabi/bin:$PATH" \
			sh "$HERE/gpu/build.sh" "$FXGL" | tail -1
	fi
	cp "$FXGL/libGLES_fxgl.so" $R/system/lib/egl/libGLES_fxgl.so && chmod 644 $R/system/lib/egl/libGLES_fxgl.so
fi
if [ "${FX_DEBUG:-0}" = 1 ]; then
	# looking into it: Marionette (fxquery.sh runs JS in the shell) and dump() to the log
	cat >> $R/system/b2g/defaults/pref/user.js <<'EOF'
pref("marionette.defaultPrefs.enabled", true);
pref("marionette.defaultPrefs.port", 2828);
pref("marionette.force-local", true);
pref("browser.dom.window.dump.enabled", true);
pref("javascript.options.showInConsole", true);
EOF
	cp "$HERE/fxquery.sh" $R/system/bin/fxquery.sh && chmod 755 $R/system/bin/fxquery.sh
fi
# b2g started in place of zygote
cat > $R/system/bin/b2g.sh <<'EOF'
#!/system/bin/sh
# Firefox OS (B2G) in place of Android's zygote
export LD_LIBRARY_PATH=/vendor/lib:/system/lib:/system/b2g
export GRE_HOME=/system/b2g
export MOZ_CRASHREPORTER_NO_REPORT=1
# Gecko's allocator (jemalloc, in libmozglue) for every library in b2g, as
# Mozilla's own b2g.sh: Android's libraries free what Gecko made (a
# GraphicBuffer Gecko let go) and bionic's free then aborts on it
export LD_PRELOAD=/system/b2g/libmozglue.so
[ -f /data/local/b2g.env ] && . /data/local/b2g.env
# The iPod's Power key: stage 1's key layout makes it Android's Back (for
# Android), and Gecko 18 drops a Back from this device (iPod, 14 Dec: Power
# did nothing; NanoEmu: no key event at all). As POWER it is Firefox OS's
# power button (Gaia: a press locks, a hold opens the power menu).
# (busybox's sed, from stage 1; Android 4.0's sh has no test command)
/nano/busybox sed -i -E 's/^key[[:space:]]+116[[:space:]]+BACK/key 116   POWER/' /system/usr/keylayout/iPod_nano_buttons.kl
log -p w -t b2g.sh "starting /system/b2g/b2g"
exec /system/b2g/b2g
EOF
chmod 755 $R/system/bin/b2g.sh
if [ "${FX_DEBUG:-0}" = 1 ]; then
	# a crash's place (PC, LR, their libraries) in the log (firefoxos/gpu/egl.c)
	python3 -I -c 'import sys; p = sys.argv[1]; s = open(p).read(); open(p, "w").write(s.replace("\nexec /system/b2g/b2g", "\nexport FXGL_SEGV=1\nexec /system/b2g/b2g"))' $R/system/bin/b2g.sh
fi
# Android's permission service (system_server's, not run here), for mediaserver's checks
if [ -n "${FX_PREBUILT:-}" ]; then
	cp "$FX_PREBUILT/nano-permission" "$W/nano-permission"
elif [ ! -x "$W/nano-permission" ] || [ "$HERE/nano-permission.c" -nt "$W/nano-permission" ]; then
	PATH="$HOME/nano7/arm-gnu-toolchain-14.2.rel1-darwin-arm64-arm-none-eabi/bin:$PATH" \
	SYSROOT=${SYSROOT:-$HOME/Documents/nano7-os/OSoniPodNano/build/sysroot} \
		sh "$HERE/../tools/musl-cc" -O2 -Wall -Wextra -o "$W/nano-permission" "$HERE/nano-permission.c"
fi
cp "$W/nano-permission" $R/system/bin/nano-permission && chmod 755 $R/system/bin/nano-permission
# Android's volume daemon as far as Firefox OS asks it: the memory card,
# /sdcard, is a folder (stage 1: the iPod's "Firefox OS" folder at /nano/sdcard)
if [ -n "${FX_PREBUILT:-}" ]; then
	cp "$FX_PREBUILT/nano-vold" "$W/nano-vold"
elif [ ! -x "$W/nano-vold" ] || [ "$HERE/nano-vold.c" -nt "$W/nano-vold" ]; then
	PATH="$HOME/nano7/arm-gnu-toolchain-14.2.rel1-darwin-arm64-arm-none-eabi/bin:$PATH" \
	SYSROOT=${SYSROOT:-$HOME/Documents/nano7-os/OSoniPodNano/build/sysroot} \
		sh "$HERE/../tools/musl-cc" -O2 -Wall -Wextra -o "$W/nano-vold" "$HERE/nano-vold.c"
fi
cp "$W/nano-vold" $R/system/bin/nano-vold && chmod 755 $R/system/bin/nano-vold
# the phone radio's socket, so Gecko does not try it every second (firefoxos/nano-ril.c)
if [ -n "${FX_PREBUILT:-}" ]; then
	cp "$FX_PREBUILT/nano-ril" "$W/nano-ril"
elif [ ! -x "$W/nano-ril" ] || [ "$HERE/nano-ril.c" -nt "$W/nano-ril" ]; then
	PATH="$HOME/nano7/arm-gnu-toolchain-14.2.rel1-darwin-arm64-arm-none-eabi/bin:$PATH" \
	SYSROOT=${SYSROOT:-$HOME/Documents/nano7-os/OSoniPodNano/build/sysroot} \
		sh "$HERE/../tools/musl-cc" -O2 -Wall -Wextra -o "$W/nano-ril" "$HERE/nano-ril.c"
fi
cp "$W/nano-ril" $R/system/bin/nano-ril && chmod 755 $R/system/bin/nano-ril
# the iPod's Play button, passed on as a key Gecko 18 knows (firefoxos/nano-keys.c)
if [ -n "${FX_PREBUILT:-}" ]; then
	cp "$FX_PREBUILT/nano-keys" "$W/nano-keys"
elif [ ! -x "$W/nano-keys" ] || [ "$HERE/nano-keys.c" -nt "$W/nano-keys" ]; then
	PATH="$HOME/nano7/arm-gnu-toolchain-14.2.rel1-darwin-arm64-arm-none-eabi/bin:$PATH" \
	SYSROOT=${SYSROOT:-$HOME/Documents/nano7-os/OSoniPodNano/build/sysroot} \
		sh "$HERE/../tools/musl-cc" -O2 -Wall -Wextra -o "$W/nano-keys" "$HERE/nano-keys.c"
fi
cp "$W/nano-keys" $R/system/bin/nano-keys && chmod 755 $R/system/bin/nano-keys
rm -rf "${R:?}/sdcard" && ln -s /nano/sdcard "$R/sdcard"
python3 -I - $R/init.rc <<'PY'
import sys, re
p = sys.argv[1]; s = open(p).read()
for svc in ("zygote", "surfaceflinger", "bootanim"):
    s = re.sub(r"(?m)^service %s .*\n(?:[ \t]+.*\n)*" % svc, "", s)
# the Android image's own helpers (android/mkandroid.py): the launcher's
# layout (it waited 3 minutes for a launcher, a busybox start every 100 ms)
# and the window animations (Android's window service): not here
for svc in ("nanohomescreen", "nanoanim"):
    s = re.sub(r"(?m)^service %s .*\n(?:[ \t]+.*\n)*" % svc, "", s)
    s = re.sub(r"(?m)^on [^\n]*\n[ \t]+start %s\n" % svc, "", s)
    if svc in s:
        sys.exit("STOPPED: %s still in init.rc" % svc)
# vold's socket and place, nano-vold in it (firefoxos/nano-vold.c)
s, k = re.subn(r"(?m)^service vold /system/bin/vold$", "service vold /system/bin/nano-vold", s)
if k != 1:
    sys.exit("STOPPED: no vold service in init.rc")
# the experiment's console runs as root (to look into b2g)
s = re.sub(r"(?m)^(service console /system/bin/sh\n(?:[ \t]+.*\n)*?)[ \t]+user shell\n", r"\1", s)
s += ("\n# Android's permission service, for mediaserver's checks (firefoxos/nano-permission.c)\n"
      "service nanoperm /system/bin/nano-permission\n    class core\n"
      "\n# the phone radio's socket, with no radio behind it (firefoxos/nano-ril.c)\n"
      "service nanoril /system/bin/nano-ril\n    class core\n    socket rilproxy stream 0660 root radio\n"
      "\n# the iPod's Play button, passed on as Menu (firefoxos/nano-keys.c)\n"
      "service nanokeys /system/bin/nano-keys\n    class core\n"
      "\n# Firefox OS (B2G) in place of zygote and surfaceflinger\n"
      "service b2g /system/bin/b2g.sh\n    class main\n    onrestart restart media\n")
open(p, "w").write(s)
PY
printf '"nano/powr/wake_lock" c 666 1000 1000 1 3\n"nano/powr/wake_unlock" c 666 1000 1000 1 3\n"nano/powr/state" c 666 1000 1000 1 3\n"nano/powr/fb_sleep" i 444 0 0 f\n' > pseudo.txt
rm -f "$OUT"
mksquashfs $R "$OUT" -comp lz4 -b 16384 -noappend -no-xattrs -all-root -pf pseudo.txt \
	-all-time 1262304000 -mkfs-time 1262304000 -no-progress -quiet
ls -la "$OUT"
