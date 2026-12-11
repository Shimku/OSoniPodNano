#!/bin/sh
# SPDX-License-Identifier: MIT
# sfgl: OUT_DIR/libGLESv2.so.2 (GL and EGL) and OUT_DIR/libEGL.so.1 (its
# name for Qt: it needs libGLESv2.so.2), for Sailfish OS 1.1.6.27 on the
# iPod nano 7G, with sailfish-real/jcc against Jolla's glibc 2.15.
#   SFOS_SYSROOT=DIR sh build.sh OUT_DIR
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:?OUT_DIR}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
CC="$HERE/../jcc"
B="$OUT/obj"; rm -rf "$B"; mkdir -p "$B"
# eglGetProcAddress's table: every gl*/egl* function the sources define
sed -n 's/^E\{0,1\}API([^,]*, *\(e\{0,1\}gl[A-Za-z0-9_]*\),.*/\1/p' "$HERE/gl.c" "$HERE/egl.c" | sort -u > "$B/names.txt"
{
	echo "/* made by build.sh: only these declarations, so the types do not clash */"
	echo "typedef void (*sf_proc)(void);"
	echo "struct sf_procname { const char *name; sf_proc fn; };"
	while read -r n; do echo "extern void $n(void);"; done < "$B/names.txt"
	echo "const struct sf_procname sf_procs[] = {"
	while read -r n; do echo "	{ \"$n\", (sf_proc)$n },"; done < "$B/names.txt"
	echo "};"
	echo "const int sf_nprocs = sizeof(sf_procs) / sizeof(sf_procs[0]);"
} > "$B/procs.c"
CFLAGS="-O2 -fPIC -fvisibility=hidden -Wall -Wextra -Wno-unused-parameter -Werror -std=gnu99 -I$B -I$HERE"
for f in mbx prog draw gl egl wl; do
	"$CC" $CFLAGS -c -o "$B/$f.o" "$HERE/$f.c"
done
"$CC" $CFLAGS -c -o "$B/procs.o" "$B/procs.c"
"$CC" -shared -Wl,-soname,libGLESv2.so.2 -Wl,--no-undefined -o "$OUT/libGLESv2.so.2" \
	"$B/mbx.o" "$B/prog.o" "$B/draw.o" "$B/gl.o" "$B/egl.o" "$B/wl.o" "$B/procs.o" -lpthread -lm -ldl
: > "$B/empty.c"
"$CC" $CFLAGS -c -o "$B/empty.o" "$B/empty.c"
"$CC" -shared -Wl,-soname,libEGL.so.1 -o "$OUT/libEGL.so.1" "$B/empty.o" -L"$OUT" -l:libGLESv2.so.2
n=$(wc -l < "$B/names.txt" | tr -d ' ')
echo "built $OUT/libGLESv2.so.2 ($(wc -c < "$OUT/libGLESv2.so.2" | tr -d ' ') bytes, $n functions) and libEGL.so.1"
