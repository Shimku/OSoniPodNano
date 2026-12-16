#!/bin/sh
# SPDX-License-Identifier: MIT
# templeos/qemu/nano-ui.c's host test (nano_ui_host_test.c) with the build
# machine's cc. Needs build/font8x8.h (make os-tiles). Ends with NANO_UI_HOST_OK.
set -eu
R=$(cd "$(dirname "$0")/../.." && pwd)
B=${TMPDIR:-/tmp}/nano-ui-host.$$
mkdir -p "$B"
${CC:-cc} -std=gnu99 -O1 -g -Wall -Wextra -Wno-unused-parameter -I"$R/templeos/qemu" -I"$R/build" \
	-o "$B/t" "$R/templeos/tests/nano_ui_host_test.c" "$R/templeos/qemu/nano-ui.c"
"$B/t"
rm -rf "$B"
