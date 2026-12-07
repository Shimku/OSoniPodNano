# The kits

What the release download is made of. Each kit is a folder with its own
README.txt (the steps for a person), a copy script with `--check` and
`--undo`, and SHA256SUMS.txt.

| Kit | Made by | Copy script | What it puts on the iPod |
|---|---|---|---|
| os-tiles | `make-os-tiles-kit.sh` | `copy-os-tiles.sh` (`--only` picks tiles) | the four Home tiles, `iOS/linux.bin`, Chat's model |
| android-images | `make-android-images-kit.sh` | `copy-android-images.sh` | the Android images, made on the Mac from Google's downloads, and the apps |
| sfos-real-extra | `make-sfos-real-extra.sh` | `copy-sfos-real.sh` | the Sailfish OS image, made on the Mac from Jolla's packages |

`make-release.sh` puts the three together with `RELEASE-START-HERE.txt` as
the download. `make-nano7-kits.sh` and `START-HERE.txt` bundle kits for a
test on the iPod. BUILDING.md has the commands.
