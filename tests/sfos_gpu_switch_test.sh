#!/bin/sh
# Tests kit/sfos-gpu.sh against a plain folder standing in for the iPod (no iPod involved).
set -u
H=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok() { echo "PASS $1"; pass=$((pass + 1)); }
bad() { echo "FAIL $1"; fail=$((fail + 1)); }
K="$T/kit"; mkdir -p "$K"; cp "$H/kit/sfos-gpu.sh" "$K/"
V="$T/ipod"; mkdir -p "$V/Apps" "$V/iOS"
echo linux > "$V/iOS/linux.bin"
export IPOD_VOLUME="$V" IPOD_TEST_DIR=1
run() { sh "$K/sfos-gpu.sh" "$@" > "$T/out" 2>&1; }
run on; grep -q "no Sailfish folder" "$T/out" && [ ! -e "$V/Sailfish" ] && ok "no Sailfish folder: stops, makes nothing" || bad "no Sailfish folder"
mkdir -p "$V/Sailfish"
run; grep -q SFOS_GPU_IS_OFF "$T/out" && ok "status: off" || bad "status off"
run on; grep -q SFOS_GPU_ON "$T/out" && [ -f "$V/Sailfish/gpu" ] && [ ! -s "$V/Sailfish/gpu" ] && ok "on: an empty Sailfish/gpu" || { bad "on"; cat "$T/out"; }
run on; grep -q SFOS_GPU_ON "$T/out" && ok "on twice: still on" || bad "on twice"
run; grep -q SFOS_GPU_IS_ON "$T/out" && ok "status: on" || bad "status on"
run off; grep -q SFOS_GPU_OFF "$T/out" && [ ! -e "$V/Sailfish/gpu" ] && ok "off: removed" || bad "off"
run off; grep -q SFOS_GPU_OFF "$T/out" && ok "off twice: still off" || bad "off twice"
echo "something" > "$V/Sailfish/gpu"
run off; grep -q "not the empty file" "$T/out" && [ -s "$V/Sailfish/gpu" ] && ok "off leaves a file with something in it" || bad "non-empty file"
rm -f "$V/Sailfish/gpu"; mkdir "$V/Sailfish/gpu"
run on; grep -q "not a file" "$T/out" && [ -d "$V/Sailfish/gpu" ] && ok "on leaves a folder named gpu alone" || bad "folder named gpu"
rmdir "$V/Sailfish/gpu"
printf '%s  iPod/iOS/linux.bin\n' 0000000000000000000000000000000000000000000000000000000000000000 > "$K/tiles-SHA256SUMS.txt"
echo os-tiles-18 > "$K/tiles-NAME.txt"
run on; grep -q "not os-tiles-18's" "$T/out" && grep -q SFOS_GPU_ON "$T/out" && ok "another linux.bin: says so, switches anyway" || { bad "linux.bin note"; cat "$T/out"; }
run bogus; [ $? = 2 ] 2>/dev/null; sh "$K/sfos-gpu.sh" bogus >/dev/null 2>&1; [ $? = 2 ] && ok "unknown word: usage, exit 2" || bad "usage"
echo "passed $pass, failed $fail"
[ $fail = 0 ]
