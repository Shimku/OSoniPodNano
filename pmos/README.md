# postmarketOS on the iPod nano 7G (experiment)

postmarketOS 26.12 (it calls itself Nura since that release) on the OS tiles' Linux: its console
with buffyboard, postmarketOS's touch keyboard, turned sideways. The image is made on a Mac or
Linux from postmarketOS's and Alpine's own armv7 packages, with no VM, no root and no apk. The
postmarketOS kit's README (`kit/pmos-README.txt`) says how to use it.

## What is here

- `make-pmos-image.sh`: the kit's step 1, which makes `pmos.sqfs` with `mkpmos.py`. It downloads
  the packages, checks them (the indexes' signatures with the keys in `keys/`, each package
  against its index), unpacks them the way apk would, does what their install scripts would do
  for this image, and makes one read-only squashfs file.
- `pmos.lock`: the 141 packages of the tested build. `mkpmos.py lock` makes a new one from
  today's indexes; the servers keep only each package's newest build.
- `IMAGE-SHA256SUMS.txt`, `IMAGE-CONTENTS.txt`: the tested image (made with two mksquashfs
  builds, which pack the same files differently) and every file in it, which step 1 compares
  with what it made.
- `rootfs/`: the iPod's own files in the image: its start (`init`), tty1 logged in as `user`,
  the console and buffyboard turned sideways, the iPod's buttons (`ipod.map`: Play is Enter,
  Volume pages up and down) and fastfetch's settings.
- `buffyboard/`: buffybox 3.6.0's buffyboard built again (GPL-3.0) with a 16-pixel font, as
  postmarketOS's 32-pixel one is wider than the nano's keys, and a setting for the keyboard's
  height (`buffyboard-nano.patch`). It makes `rootfs/usr/bin/buffyboard`.
- `tests/pmos_emu.py`: the NanoEmu test. It needs a test image (`PMOS_TEST_SHELL=1`), which adds
  a root shell on the serial console.
- `rootfs-sxmo/`, `sxmo.lock`: an experiment that is not in the kit. `PMOS_UI=sxmo` builds Sxmo,
  postmarketOS's phone interface, on X11 and dwm instead of the console (581 packages, a 349 MB
  image). It ran in NanoEmu with 29 MB free, and nobody has tried it on an iPod.
