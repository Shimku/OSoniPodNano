#!/bin/sh
# SPDX-License-Identifier: MIT
# sfgl's host test (sfgl_host_test.c) with the build machine's cc: a fake
# /dev/mbx under the real sfgl sources. Ends with SFGL_HOST_OK.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
G="$HERE/../gpu"
B=${TMPDIR:-/tmp}/sfgl-host.$$
mkdir -p "$B"
sed -n 's/^E\{0,1\}API([^,]*, *\(e\{0,1\}gl[A-Za-z0-9_]*\),.*/\1/p' "$G/gl.c" "$G/egl.c" | sort -u > "$B/names.txt"
{
	echo "typedef void (*sf_proc)(void);"
	echo "struct sf_procname { const char *name; sf_proc fn; };"
	while read -r n; do echo "extern void $n(void);"; done < "$B/names.txt"
	echo "const struct sf_procname sf_procs[] = {"
	while read -r n; do echo "	{ \"$n\", (sf_proc)$n },"; done < "$B/names.txt"
	echo "};"
	echo "const int sf_nprocs = sizeof(sf_procs) / sizeof(sf_procs[0]);"
} > "$B/procs.c"
${CC:-cc} -std=gnu99 -O1 -g -Wall -Wno-unused-parameter -Wno-unused-function -I"$G" \
	-DMBX_OPEN=host_open -DMBX_IOCTL=host_ioctl -DMBX_MMAP=host_mmap -DMBX_MUNMAP=host_munmap \
	-o "$B/sfgl_host_test" "$HERE/sfgl_host_test.c" "$G/mbx.c" "$G/prog.c" "$G/draw.c" "$G/gl.c" "$G/egl.c" "$G/wl.c" "$B/procs.c" -lm
"$B/sfgl_host_test"
