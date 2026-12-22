# Release notes: v1.2.0

**NOT PUBLISHED.** The body is the text below the first `---`; `tools/release_publish.sh`
sends that part to GitHub. This part is the internal record: fill in the table as each
artifact is built, and cut from the body any platform that is not in the release.

| artifact | machine | built from | gates | played by a person |
|---|---|---|---|---|
| macOS zip | | | | |
| Windows zip | | | | |
| Linux tarball, AppImage | not in this release | | | |
| Steam Deck tarball | not in this release | | | |

Linux and the Steam Deck are left out because nothing since v1.1.3 has been built or run on
either. Publish with `--partial`. The Mac app targets macOS 15 but has not been run on it. Drawing the scene once still owes its picture check on macOS, and a look at interiors
and cinematics everywhere (`tile-once.md`).

---

**Case Zero Recomp Forward** picks up where
[wivi514's Dead Rising 2: Case Zero port](https://github.com/wivi514/Dead_Rising_2_Case_Zero_Xenon_Recomp)
ended. wivi514 took the game from an Xbox 360 package to a native PC game you can finish,
alone or in co-op. This project keeps it moving, and its version numbers carry on from
v1.1.3.

## What is new since v1.1.3

- **Faster crowds.** On a Windows laptop (i5-13420H, RTX 4050), drawing the scene once
  instead of twice took a crowd frame from 16.6 to 12.8 ms. On an M4 Pro Mac, preparing Metal
  commands on another thread, and a third frame ahead, took one from about 12 to about 8 ms.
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
| Mac, M1 or newer, macOS 15 or later | `CaseZeroRecompForward-macos-arm64.zip` |

**Linux and Steam Deck** downloads will follow once this version has been tested there. Until
then, the [original v1.1.3](https://github.com/wivi514/Dead_Rising_2_Case_Zero_Xenon_Recomp/releases)
has both.

The Mac app is built for macOS 15 but has only been tested on a newer version. If it does not
start on yours, please open an issue.

**You need your own copy of the game**, as its Xbox 360 package. No game data is
included. Unpack the download, open it, and choose **Install the Game**.
[How to install](https://github.com/pmarcus93/Dead_Rising_2_Case_Zero_Xenon_Recomp/blob/v1.2.0/README.md#how-to-install)
has every step.

**On a Mac**, before the first start, open Terminal, type `xattr -dr com.apple.quarantine` and a
space, drag the unpacked folder onto the window and press Enter. Apple has not notarised the
app, so macOS blocks it until you do.

**On Windows**, if it says it protected your PC, choose **More info**, then **Run anyway**: the
program is not signed.

## Coming from v1.1.3

Your saves and settings carry over by themselves. To avoid installing the game again, move
the `assets` folder from your old `CaseZeroRecomp` folder into the new one, replacing the
one there.

If your saved frame cap does not divide your screen's refresh rate, the game now runs at the
nearest one that does. 60 on a 144 Hz screen becomes 48.

## Online and co-op

There are no plans to implement online functionality in this project. For online co-op, use
wivi514's original v1.1.3 through the
[XenonLive launcher](https://github.com/wivi514/XenonLive_Launcher). Join Co-op Game and
Leaderboards are gone from the main menu, and so is Achievements, which opened a screen that
only an Xbox 360 has.

## If something goes wrong

Open an issue here and attach `cz_runtime.log`, which is beside the `assets` folder.
