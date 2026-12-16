#!/bin/sh
# SPDX-License-Identifier: MIT
# Firefox OS's GL on the build machine (fxgl_host_test.c): sfgl's sources
# with Gecko's conventions and this folder's EGL, a fake /dev/mbx, Gecko's
# own shaders taken from the engine's libxul.so. Ends with FXGL_HOST_OK.
#   sh firefoxos/gpu/host_test.sh b2g-18.0.en-US.eabi-arm.tar.gz
set -eu
[ $# = 1 ] || { sed -n '3,6p' "$0"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
G="$HERE/../../sailfish-real/gpu"
B=${TMPDIR:-/tmp}/fxgl-host.$$
mkdir -p "$B"
tar -xzf "$1" -C "$B" b2g/libxul.so
# every GLSL string in libxul.so, each ended by a NUL
python3 -I - "$B/b2g/libxul.so" "$B/shaders.bin" <<'PY'
import re, sys
b = open(sys.argv[1], "rb").read()
out = []
for m in re.finditer(rb"[\x09\x0a\x0d\x20-\x7e]{20,}", b):
    s = m.group()
    if b"gl_FragColor" in s or b"gl_Position" in s:
        out.append(s + b"\0")
open(sys.argv[2], "wb").write(b"".join(out))
print("host_test: %d shaders from libxul.so" % len(out))
PY
sed -n 's/^E\{0,1\}API([^,]*, *\(e\{0,1\}gl[A-Za-z0-9_]*\),.*/\1/p' "$G/gl.c" "$HERE/egl.c" | sort -u > "$B/names.txt"
{
	echo "typedef void (*sf_proc)(void);"
	echo "struct sf_procname { const char *name; sf_proc fn; };"
	while read -r n; do echo "extern void $n(void);"; done < "$B/names.txt"
	echo "const struct sf_procname sf_procs[] = {"
	while read -r n; do echo "	{ \"$n\", (sf_proc)$n },"; done < "$B/names.txt"
	echo "};"
	echo "const int sf_nprocs = sizeof(sf_procs) / sizeof(sf_procs[0]);"
} > "$B/procs.c"
${CC:-cc} -std=gnu99 -O1 -g -Wall -Wno-unused-parameter -Wno-unused-function -DSF_GECKO=1 -I"$G" -I"$HERE" \
	-DMBX_OPEN=host_open -DMBX_IOCTL=host_ioctl -DMBX_MMAP=host_mmap -DMBX_MUNMAP=host_munmap \
	-o "$B/fxgl_host_test" "$HERE/fxgl_host_test.c" "$G/mbx.c" "$G/prog.c" "$G/draw.c" "$G/gl.c" "$HERE/egl.c" "$B/procs.c" -lm
"$B/fxgl_host_test" "$B/shaders.bin"
rm -rf "$B"
