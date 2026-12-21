# The Home Screen tiles

The tiles on the iPod's Home Screen (Android, Firefox OS, Sailfish, webOS, TempleOS, postmarketOS, Chat, Linux and Mac OS X) are apps for
nfzerox's [NanoApps](https://github.com/nfzerox/NanoApps). `tiles.patch` holds everything they
add to or change in NanoApps, made against its commit `c4e4210` ("Add support for iOS",
27 Nov 2026):

- `apps/android`, `apps/firefoxos`, `apps/sailfish`, `apps/webos`, `apps/templeos`, `apps/pmos`, `apps/chat`, `apps/linux`, `apps/macosx`: one tile each
  (Firefox OS's image stays in the Android folder, `android-firefoxos.sqfs`: it is Gonk, Android 4.0's
  lower half, with Mozilla's system on it, and starts the way Android does)
- `apps/ios/ios.c` and `n7boot.h`: the code they share, which starts `iOS/linux.bin` with the
  tile's system and, with saving on, finds the flash space Android may write to
- `apps/macosx`: the Mac OS X tile, which starts `iOS/macosx.bin` (nanokern, no Linux) the same way
- `tools/`: host tests for that code

To build them:

    git clone https://github.com/nfzerox/NanoApps && cd NanoApps
    git checkout c4e4210
    git apply /path/to/OSoniPodNano/nanoapps/tiles.patch

then build the apps with NanoApps' own tools (its README). NanoApps is nfzerox's and
MIT-licensed ([LICENSE](LICENSE)), and so are these changes.
