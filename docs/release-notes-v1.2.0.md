# Release notes: v1.2.0

**NOT PUBLISHED.** The body is the text below the first `---`; `tools/release_publish.sh`
sends that part to GitHub. This part is the internal record: fill in the table as each
artifact is built, and cut from the body any platform that is not in the release.

| artifact | machine | built from | gates | played by a person |
|---|---|---|---|---|
| macOS zip | | | | |
| Windows zip | | | | |
| Linux tarball | | | | |
| Linux AppImage | | | | |
| Steam Deck tarball | | | | |

Known before building: nothing since v1.1.3 has been built or run on Linux or the Steam
Deck. Drawing the scene once still owes its picture check on macOS, and a look at interiors
and cinematics everywhere (`tile-once.md`).

---

**Case Zero Recomp Forward** picks up where
[wivi514's Dead Rising 2: Case Zero port](https://github.com/wivi514/Dead_Rising_2_Case_Zero_Xenon_Recomp)
ended. wivi514 took the game from an Xbox 360 package to a native PC game you can finish,
alone or in co-op. This project keeps it moving, and its version numbers carry on from
v1.1.3.

## What is new since v1.1.3

- **Faster crowds.** On a Windows laptop (i5-13420H, RTX 4050), drawing the scene once
  instead of twice took a crowd frame from 16.6 to 12.8 ms. On an M4 Pro Mac, the first two
  changes took one from about 12 to about 8 ms.
- **Smoother motion.** Frames are timed to your screen's refresh, and the frame cap offers
  only rates your screen can show evenly. Press **F6** for a live graph.
- **The freeze on Apple Silicon is fixed.**
- **Chuck no longer smears** when the camera is close to him.
- **Macs get MetalFX upscaling** and full Retina resolution.
- **A new launcher and settings menu**: the same three tabs in both, with mouse support, and
  an install that tells you what is wrong when it refuses a file.

The [changelog](https://github.com/pmarcus93/Dead_Rising_2_Case_Zero_Xenon_Recomp/blob/v1.2.0/CHANGELOG.md)
has the full list.

## Which file

| system | download |
|---|---|
| Windows 10 or later | `CaseZeroRecompForward-windows-x86_64.zip` |
| Mac, M1 or newer, macOS 13 or later | `CaseZeroRecompForward-macos-arm64.zip` |
| Linux, glibc 2.35 or newer | `CaseZeroRecompForward-linux-x86_64.AppImage`, or the `.tar.zst` |
| Steam Deck | `CaseZeroRecompForward-steamdeck-x86_64.tar.gz` |

**You need your own copy of the game**, the 825 MB package your Xbox 360 downloaded. No game
data is included. Unpack the download, start it, and choose **INSTALL THE GAME**. The Steam
Deck build has no launcher: put the package in `assets/package/` first.

**On a Mac**, run this once in Terminal before the first start, with the path to your folder.
Apple has not notarised the app, and without this macOS blocks it or hides its files from it:

```
xattr -dr com.apple.quarantine ~/Downloads/CaseZeroRecompForward
```

## Coming from v1.1.3

Your saves and settings carry over by themselves. To avoid installing the game again, move
the `assets` folder from your old `CaseZeroRecomp` folder into the new one, replacing the
one there. For the AppImage, keep `assets` beside the new file.

If your saved frame cap does not divide your screen's refresh rate, the game now runs at the
nearest one that does. 60 on a 144 Hz screen becomes 48.

## Online and co-op

These still run on wivi514's XenonLive service, and its launcher installs the original
v1.1.3. To play this version online, see
[Online play](https://github.com/pmarcus93/Dead_Rising_2_Case_Zero_Xenon_Recomp/blob/v1.2.0/README.md#online-play).
Both players should run the same version. Co-op has not been tested in this release.

## If something goes wrong

Open an issue here and attach `cz_runtime.log`, which is beside the `assets` folder.
