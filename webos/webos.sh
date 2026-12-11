#!/bin/sh
# SPDX-License-Identifier: MIT
# webOS 1.4.5 (Palm's own system for the Pixi Plus) on the iPod nano 7G,
# started from the Linux tile's shell:  webos
# (or sh /mnt/ipod/webOS/webos.sh). Hold Home 2 s to go back to the iPod.
#
# webOS runs in a folder of its own (chroot): its image read-only from the
# iPod, everything it writes in RAM, nothing written to the iPod. What the
# iPod is not, it is told here, in RAM:
# - its screen: webOS is laid out for 320 pixels across. LunaSysMgr draws a
#   320 x 576 screen into a RAM file (fbshim.so) and fbscale shows it at 3/4
#   on the iPod's 240 x 432; touches are scaled back (touchhid);
# - its touch screen and buttons: touchhid, in place of hidd's Pixi
#   plugins. Power is Power, Home the card view, Play/Pause Back;
# - its battery (a gauge at 80 %, from powerd's own emulator job), no phone,
#   no network, Palm's low-memory levels, no encrypted app area.
# Every step's result goes to the kernel log (dmesg | grep webos:).
D=/mnt/ipod/webOS
k() { echo "webos: $*" > /dev/kmsg; }
die() { k "STOPPED: $*"; echo "webos: STOPPED: $*"; exit 1; }
[ -f $D/webos.sqfs ] || die "no $D/webos.sqfs (copy the webOS kit first)"
[ -d /proc/sysvipc ] || die "this linux.bin has no System V IPC (webOS needs os-tiles-15 or later)"
k "start (UTC $(date -u '+%Y-%m-%d %H:%M:%S'))"
W=/tmp/w; L=/tmp/wl
# compressed swap: zstd, 80 MB (as Sailfish)
if [ -e /sys/block/zram0 ] && ! grep -q zram0 /proc/swaps; then
  echo zstd > /sys/block/zram0/comp_algorithm 2>/dev/null
  echo 80M > /sys/block/zram0/disksize 2>/dev/null && mkswap /dev/zram0 >/dev/null 2>&1 && swapon /dev/zram0 && k "zram swap 80 MB ($(sed 's/.*\[\(.*\)\].*/\1/' /sys/block/zram0/comp_algorithm))"
fi
# the CPU at 684 MHz, the iOS port's own switch, as Android and Sailfish
# start (webOS stayed at 342 MHz, where the iPod's own system leaves it,
# and took 5 to 6 minutes to its dock). An empty file Android/noboost or
# webOS/noboost keeps 342 MHz.
BOOST=/sys/module/nano7_cpufreq/parameters/ios_boost
mhz() { echo $(( $(cat /sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_cur_freq 2>/dev/null || echo 0) / 1000 )); }
if [ -e /mnt/ipod/Android/noboost ] || [ -e $D/noboost ]; then
  k "CPU stays at $(mhz) MHz (noboost)"
elif [ -e $BOOST ]; then
  echo 1 > $BOOST 2>/dev/null; k "CPU $(mhz) MHz"
fi
mkdir -p $W $L /tmp/wo && mount -t tmpfs -o size=24m tmpfs /tmp/wo && mkdir -p /tmp/wo/up /tmp/wo/work || die "no RAM folder"
mount -t squashfs -o loop,ro $D/webos.sqfs $L || die "the image does not mount"
mount -t overlay overlay -o lowerdir=$L,upperdir=/tmp/wo/up,workdir=/tmp/wo/work $W || die "overlay failed"
mount -t proc proc $W/proc
# /sys: the real folders, plus Palm's display, low-memory and battery files
mount -t tmpfs -o size=1m tmpfs $W/sys
for d in bus block dev kernel firmware power fs class/input class/graphics class/backlight class/tty class/misc class/sound; do
  [ -d /sys/$d ] && mkdir -p $W/sys/$d && mount -o bind /sys/$d $W/sys/$d
done
# /sys/devices one by one (class links lead into them), and the Pixi's
# battery gauge on its 1-wire bus, where powerd reads it
for d in /sys/devices/*; do
  mkdir -p $W$d && mount -o bind $d $W$d
done
B1=$W/sys/devices/w1_bus_master1; mkdir -p $B1/32-00084048a7c8
echo 32-00084048a7c8 > $B1/w1_master_slaves; echo 0 > $B1/w1_master_search
( cd $B1/32-00084048a7c8
  echo 99.21875 > getage; echo -100 > getavgcurrent; echo 1140.875 > getcapacity
  echo 912.700 > getcoulomb; echo -100 > getcurrent; echo 1150.000 > getfull40
  echo 80 > getpercent; echo 912.700 > getrawcoulomb; echo 20 > getrsense
  echo 30 > gettemp; echo 3928400 > getvoltage )
mkdir -p $W/sys/class/display/lcd.0 $W/sys/module/lowmemnotify/parameters
echo 1 > $W/sys/class/display/lcd.0/state
# Palm's low-memory levels, % of memory in use: LunaSysMgr reads four, and
# the third is its limit for opening an app ("Too Many Cards" above it)
echo 80,90,95,98 > $W/sys/module/lowmemnotify/parameters/thresholds_enter
mount -o bind /dev $W/dev; mount -t tmpfs -o size=40m tmpfs $W/tmp
mkdir -p $W/dev/pts && mount -t devpts devpts $W/dev/pts
# "qemux86": the name webOS's own jobs take for Palm's emulator
echo qemux86 > $W/etc/hostname
# the big Chinese, Japanese and Korean fallback fonts (30 MB that every
# thread maps): left out
rm -f $W/usr/share/fonts/batang.ttf $W/usr/share/fonts/uming.ttc $W/usr/share/fonts/VL-PGothic-Regular.ttf
# Palm's encrypted app area needs the phone's own key: an empty one instead
mkdir -p $W/media/cryptofs/apps/usr/palm/applications $W/media/cryptofs/apps/usr/lib/BrowserServerPlugins $W/media/cryptofs/apps/etc/palm/autoinstall
printf '#!/bin/sh\nexit 0\n' > $W/usr/bin/mountcfs; chmod 755 $W/usr/bin/mountcfs
# the screen (see above)
sed -i 's/^DisplayWidth=.*/DisplayWidth=320/; s/^DisplayHeight=.*/DisplayHeight=576/; s/^DisplayNumBuffers=.*/DisplayNumBuffers=2/' $W/etc/palm/luna.conf
cp $D/fbshim.so $W/usr/lib/fbshim.so && chmod 755 $W/usr/lib/fbshim.so
# Palm's wallpaper is 320 x 480 (the Pre's screen): on this 576-row screen
# it ended above the dock, a black band below. The kit's copy, made
# 320 x 576 on the Mac from the same picture (mkwebos.py), in its place
[ -f $D/wallpaper.png ] && cp $D/wallpaper.png $W/usr/lib/luna/system/luna-systemui/images/flowers.png
# Phone's green backdrop and Memos' cork board are 320 x 480 too: on 576
# rows they stopped above the bottom, a black (Phone) or grey (Memos) band
# below. A rule added to each app's own style scales the picture to cover
# 320 x 576 (384 x 576, the middle kept), as the wallpaper
A=$W/usr/palm/applications
printf '\n/* iPod (webos.sh): the 320 x 480 backdrop covers 320 x 576, the middle kept */\nbody, body.palm-default { -webkit-background-size: 384px 576px; background-position: -32px 0; }\n' >> $A/com.palm.app.phone/stylesheets/phone.css
printf '\n/* iPod (webos.sh): the 320 x 480 cork board covers 320 x 576, the middle kept */\n.notes-background { -webkit-background-size: 384px 576px !important; background-position: -32px 0 !important; }\n' >> $A/com.palm.app.notes/stylesheets/notes-app.css
# The dock and the launcher: the apps that work here. Palm's dock had
# Contacts, Email and Calendar, and its launcher Messaging, Memos, Tasks,
# Photos, the browser and more: they need webOS's Java services (not
# started: they do not fit in 57 MB), a network, a camera, a phone line or
# files to show; on the iPod (kit-22) Calendar loaded for ever and
# Contacts stayed white. They are hidden ("visible": false in their
# appinfo.json, in RAM). The dock: Phone (offline; it works), Clock,
# Calculator and Help; the launcher: the settings that work. Both through
# webOS's own customization files (/usr/lib/luna/customization).
for a in contacts email calendar messaging notes tasks browser camera photos musicplayer videoplayer \
	maps youtube findapps docviewer pdfviewer wifi bluetooth location updates backup; do
  f=$A/com.palm.app.$a/appinfo.json
  [ -f $f ] || continue
  if grep -q '"visible"' $f; then sed -i 's/"visible"[[:space:]]*:[[:space:]]*"*[a-z]*"*/"visible": false/' $f
  else sed -i '1s/^[[:space:]]*{/{ "visible": false,/' $f; fi
done
# The time zone: the iPod's iOS/timezone (one line, an IANA name such as
# Europe/London: the OS tiles kit writes it from the computer's zone, and
# it can be edited) when webOS knows that zone (its list,
# /usr/palm/ext-timezones.json, and a zoneinfo file), else UTC. webOS
# took Los Angeles, its default for a phone with no network to say where
# it is (8 to 9 hours behind London on the iPod). It goes where webOS
# keeps its zone: the timeZone preference, the zone's own entry from that
# list (and "useNetworkTimeZone": false), in its default preferences, which
# LunaSysService puts in its new preferences file at every start (/var is
# in RAM) and applies (/var/luna/preferences/localtime, the file
# /etc/localtime points to) before LunaSysMgr starts.
# The kernel's clock is UTC (Linux takes it from the PMU). Linux moves it by
# a zone's offset at the first zone any program gives it after boot (for
# PC clocks kept in local time): webOS's tzset gives one when LunaSysService
# sets its zone, and the clock jumped (NanoEmu: an hour back for London,
# four hours on for New York). busybox's hwclock --systz -u gives that
# first one, with no offset and no clock read, so the clock stays right.
hwclock --systz -u 2>/dev/null || k "hwclock --systz -u failed: the clock may move when webOS sets its zone"
TZL=$W/usr/palm/ext-timezones.json
tz=$(head -n 1 /mnt/ipod/iOS/timezone 2>/dev/null | tr -d '\r\t ')
zone=
case "$tz" in
  ""|*..*|/*|*[!A-Za-z0-9_/+-]*) ;;
  *) [ -f $W/usr/share/zoneinfo/$tz ] &&
       zone=$(sed 's|\\/|/|g' $TZL | grep -m 1 "\"ZoneID\": *\"$tz\"" | sed 's/^[[:space:]]*//; s/[[:space:]]*,[[:space:]]*$//') ;;
esac
case "$zone" in
  "{"*"}") k "time zone $tz (iOS/timezone)" ;;
  *) zone=$(sed 's|\\/|/|g' $TZL | grep -m 1 '"ZoneID": *"Etc/GMT-0"' | sed 's/^[[:space:]]*//; s/[[:space:]]*,[[:space:]]*$//')
     case "$zone" in "{"*"}") ;; *) zone='{"Country": "", "CountryCode": "", "ZoneID": "Etc/GMT-0", "City": "", "Description": "GMT", "offsetFromUTC": 0, "supportsDST": 0}' ;; esac
     k "time zone UTC (iOS/timezone: ${tz:-none}${tz:+, not a zone webOS knows})" ;;
esac
# No network time either: the iPod's clock (Linux takes it from the PMU)
# is right, and webOS, waiting for a phone network's time, set the clock
# itself (NanoEmu: an hour or more off, both ways, by 41 s after start)
sed -i "s|\"useNetworkTimeZone\":[[:space:]]*true|\"useNetworkTimeZone\":	false|; s|\"useNetworkTime\":[[:space:]]*true|\"useNetworkTime\":	false|; s|\"AllowNTPTime\"[[:space:]]*:[[:space:]]*true|\"AllowNTPTime\" : false|; s|^\([[:space:]]*\"preferences\":[[:space:]]*{\)|\1\n		\"timeZone\": $zone,|" $W/etc/palm/defaultPreferences.txt
C=$W/usr/lib/luna/customization; mkdir -p $C
printf '{\n\t"quicklauncher": [\n\t\t"com.palm.app.phone_default",\n\t\t"com.palm.app.clock_default",\n\t\t"com.palm.app.calculator_default",\n\t\t"com.palm.app.help_default"\n\t]\n}\n' > $C/default-dock-positions.json
printf '[\n\t[\n\t "com.palm.app.screenlock_default", "com.palm.app.dateandtime_default", "com.palm.app.soundsandalerts_default",\n\t "com.palm.app.deviceinfo_default", "com.palm.app.languagepicker_default"\n\t]\n]\n' > $C/default-launcher-page-layout.json
# the Pixi's MSM data mover: Piranha only checks that it opens
[ -e /dev/msm_adm ] || ln -s /dev/null /dev/msm_adm
# apps at start: only Phone (it gives the lock screen its PIN window), none
# kept in memory (five of them in 57 MB would not fit)
sed -i '/^\[LaunchAtBoot\]/,/^\[/ s/^Applications=.*/Applications=com.palm.app.phone/; /^\[KeepAlive\]/,/^\[/ s/^Applications=.*/Applications=com.palm.app.phone/; /^\[KeepAliveUntilMemPressure\]/,/^\[/ s/^Applications=.*/Applications=/' $W/etc/palm/luna.conf $W/etc/palm/luna-platform.conf
# the buses also listen on TCP (any address): no IPv6 here, and that stops them
sed -i '/<listen>tcp:/d' $W/etc/dbus-1/system.conf $W/etc/dbus-1/session.conf
# webOS's /var/tmp is a link to /tmp: seen from out here that would be this
# system's /tmp, so its hidd folder is made in webOS's /tmp itself
mkdir -p $W/tmp/hidd $W/var/preferences/com.palm.power
mkdir -p $W/var/luna/preferences $W/var/home/root $W/var/run/dbus $W/var/lib/dbus $W/var/log $W/tmp/misc-props $W/media/internal
touch $W/var/luna/preferences/ran-first-use
echo 8564ef71cceddcecee092de2386d4386 > $W/var/lib/dbus/machine-id
# the Linux tile's terminal stops drawing (webOS has the screen now)
[ -f /tmp/term.pid ] && kill -USR1 $(cat /tmp/term.pid) 2>/dev/null
run() { n=$1; shift; chroot $W /usr/bin/env HOME=/var/home/root "$@" > /tmp/wo/$n.log 2>&1 & k "started $n ($!)"; }
waitfor() { i=0; while [ ! -S $W$1 ] && [ $i -lt 60 ]; do sleep 1; i=$((i+1)); done; k "$1 after $i s"; }
run pmsyslogd /usr/bin/pmsyslogd -z -f 6 -m
sleep 2
run dbus-system /usr/bin/dbus-daemon --nofork --system
waitfor /var/run/dbus/system_bus_socket
run dbus-session /usr/bin/dbus-daemon --nofork --session
waitfor /tmp/session_bus_socket
run prefs /usr/bin/luna-prefs-service
run hidd /usr/bin/hidd -v -f /etc/hidd/HidPlugins.xml
chroot $W /bin/sh -c 'cd /tmp && exec /usr/bin/env HOME=/var/home/root /usr/sbin/powerd -b' > /tmp/wo/powerd.log 2>&1 &
k "started powerd ($!)"
sleep 3
run lunasysservice /usr/bin/LunaSysService
sleep 8
# what webOS's programs now take for the time (its zone applied by LunaSysService)
k "webOS's time: $(chroot $W /bin/date '+%Y-%m-%d %H:%M %Z' 2>&1); UTC $(date -u '+%H:%M')"
echo 1 > /proc/sys/vm/overcommit_memory   # as LunaSysMgr's own job does
$D/fbscale $W 2 > /tmp/wo/fbscale.log 2>&1 &
k "fbscale started ($!)"
sleep 1
run lunasysmgr /usr/bin/env LD_PRELOAD=/usr/lib/fbshim.so /usr/bin/LunaSysMgr -s
LP=$!
$D/touchhid $W 320 576 > /tmp/wo/touchhid.log 2>&1 &
k "touchhid started ($!)"
# the screen stays on for 10 minutes without a touch (Palm's default is 1)
( sleep 60; chroot $W /usr/bin/luna-send -n 1 palm://com.palm.display/control/setProperty '{"timeout":600}' > /dev/null 2>&1 &
  p=$!; sleep 10; kill $p 2>/dev/null ) &
wait $LP
k "LunaSysMgr ended ($?)"
