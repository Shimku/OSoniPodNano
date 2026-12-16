#!/system/bin/sh
# fxquery.sh ['JS']: runs JS in Firefox OS's shell (chrome) through Marionette
# (FX_DEBUG=1 images) and prints the answer. For looking into the experiment.
# Android 4.0 has no printf, grep or sed: busybox (stage 1's, at /nano/busybox).
B=/nano/busybox
pkt() { n=$(printf '%s' "$1" | $B wc -c); $B printf '%s:%s' "$n" "$1"; }
printf() { $B printf "$@"; }
# with no JS: how far the shell and its system app (Gaia's "homescreen" frame) got
q=${1:-'var c = document.getElementById("homescreen"); var d = c && c.contentDocument; return JSON.stringify({shell: typeof shell, src: c && c.getAttribute("src"), homeLoaded: typeof shell == "object" && shell.isHomeLoaded, ready: d && d.readyState, url: d && String(d.location), title: d && d.title})'}
# named questions
case "$q" in
errors) q='var m = {}; var r = Services.console.getMessageArray(m, {}); var a = r || m.value || []; return a.slice(-40).map(function (x) { return x.message || String(x); }).join(" || ");' ;;
start) q='var r = {ready: document.readyState, shellEl: !!document.getElementById("shell"), home: !!document.getElementById("homescreen")}; try { r.homeURL = shell.homeURL; r.manifestURL = shell.manifestURL; shell.start(); r.after = !!document.getElementById("homescreen"); } catch (e) { r.error = String(e); r.stack = String(e.stack); } return JSON.stringify(r);' ;;
apps) q='var reg = Components.utils.import("resource://gre/modules/Webapps.jsm", {}).DOMApplicationRegistry; var apps = Object.keys(reg.webapps).map(function (k) { var a = reg.webapps[k]; return a.manifestURL + " " + a.installState; }); var sys = document.getElementById("homescreen").contentDocument; var frames = Array.prototype.slice.call(sys.querySelectorAll("iframe")).map(function (f) { return f.getAttribute("src"); }); var hf = sys.querySelector("iframe[src*=homescreen]"); var hd = hf && hf.contentDocument; return JSON.stringify({apps: apps, frames: frames, pages: hd && hd.querySelectorAll(".page").length, icons: hd && hd.querySelectorAll(".icon").length, dockIcons: hd && hd.querySelectorAll("#footer .icon").length, hsReady: hd && hd.readyState});' ;;
mgmt) q='var sys = document.getElementById("homescreen").contentDocument; var hf = sys.querySelector("iframe[src*=homescreen]"); var w = hf && hf.contentWindow; var pm = Components.classes["@mozilla.org/permissionmanager;1"].getService(Components.interfaces.nsIPermissionManager); var r = {}; try { r.mgmt = String(w.navigator.mozApps.mgmt); } catch (e) { r.mgmtError = String(e); } try { var p = hf.contentDocument.nodePrincipal; r.webappsManage = pm.testExactPermissionFromPrincipal(p, "webapps-manage"); r.appStatus = p.appStatus; r.appId = p.appId; } catch (e) { r.permError = String(e); } return JSON.stringify(r);' ;;
esac
js=$(printf '%s' "$q" | $B sed 's/\\/\\\\/g; s/"/\\"/g')
F=/data/local/fxq
$B rm -f $F.in $F.out
$B mkfifo $F.in
/system/xbin/nc 127.0.0.1 2828 < $F.in > $F.out &
exec 3> $F.in
sleep 2
pkt '{"to":"root","type":"getMarionetteID"}' >&3
sleep 2
id=$($B grep -o '"id": *"[^"]*"' $F.out | $B sed 's/.*"\([^"]*\)"$/\1/' | $B tail -n 1)
pkt "{\"to\":\"$id\",\"type\":\"newSession\"}" >&3
sleep 6
pkt "{\"to\":\"$id\",\"type\":\"setContext\",\"value\":\"chrome\"}" >&3
sleep 2
pkt "{\"to\":\"$id\",\"type\":\"executeScript\",\"value\":\"$js\",\"args\":[]}" >&3
sleep 10
exec 3>&-
echo "== marionette ($id)"
$B cat $F.out
echo
