# The kits

What the release download is made of. Each kit is a folder with its own
README.txt (the steps for a person), a copy script with `--check` and
`--undo`, and SHA256SUMS.txt.

| Kit | Made by | Copy script | What it puts on the iPod |
|---|---|---|---|
| os-tiles | `make-os-tiles-kit.sh` | `copy-os-tiles.sh` (`--only` picks tiles) | the Android, Firefox OS, Sailfish, Chat and Linux tiles, `iOS/linux.bin`, Chat's model |
| android-images | `make-android-images-kit.sh` | `copy-android-images.sh` | the Android images, made on your computer from Google's downloads, and the apps |
| sfos-real-extra | `make-sfos-real-extra.sh` | `copy-sfos-real.sh` | the Sailfish OS image, made on your computer from Jolla's packages, and its wallpaper |
| webos | `make-webos-kit.sh` | `copy-webos.sh` | the webOS tile and image, made on your computer from Palm's webOS Doctor |
| android-save | `make-android-save-kit.sh` | `copy-android-save.sh` | saving for Android (optional): one data file per version |
| firefoxos | `make-firefoxos-kit.sh` | `copy-firefoxos.sh` | the Firefox OS image, made on your computer from Mozilla's archive and the Android 4.0 image |
| pmos | `make-pmos-kit.sh` | `copy-pmos.sh` | the postmarketOS tile and image, made on your computer from postmarketOS's and Alpine's packages |
| templeos | `make-templeos-kit.sh` | `copy-templeos.sh` | the TempleOS tile and image: QEMU, its PC saved at TempleOS's command line, and TempleOS's CD |
| macosx | `make-macosx-kit.sh` | `copy-macosx.sh` | the Mac OS X tile, nanokern (`iOS/macosx.bin`) and QEMU's PowerPC Mac, with Mac OS X 10.1 made and saved on your computer from the Internet Archive's copy |

`make-release.sh` puts the nine together with `RELEASE-START-HERE.txt` as
the download. `eject-ipod.sh` ejects the iPod on a Mac or Linux, and
`android-gpu.sh` and `sfos-gpu.sh` switch the GPU on for Android and
Sailfish. `make-nano7-kits.sh` and `START-HERE.txt` bundle kits for a test
on the iPod, and the save-test kits were the saving self-tests before
saving shipped. BUILDING.md has the commands.
