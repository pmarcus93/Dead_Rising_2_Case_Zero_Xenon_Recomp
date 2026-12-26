# Release notes: v1.4.0

**Not published yet.** The body is the text below the first `---`; `tools/release_publish.sh`
sends that part to GitHub. This part is the internal record, filled in as each file is built.

| artifact | machine | built from | gates | played by a person |
|---|---|---|---|---|
| macOS zip | | | | |
| Windows zip | | | | |
| Linux tarball, AppImage | | | | |
| Steam Deck tarball | | | | |

---

**Case Zero Recomp Forward** v1.4.0 brings less input delay at low frame caps, more ways to show the performance panel, tidier menus and a sound fix for PlayStation controllers on Windows.

## What is new since v1.3.0

- **Less input delay:** when the frame cap is below your screen's refresh rate, a finished frame no longer waits longer than it needs to. It matters most at 30 fps: on a Mac, at the title screen in fullscreen, that wait went from 44 to 21 ms.
- **The performance panel your way:** put it in any corner, show the readings under the graph or beside it, and let the game show through its background. The new rows are in the Game tab.
- **Tidier menus:** Leaderboards and Achievements are gone from the pause menu, and so are the prompts to change the storage device. None of them did anything useful here.
- **Sound with a DualSense on Windows:** connecting a DualSense or DualShock 4 with a USB cable no longer silences the game. It keeps playing through your computer's own output.

See the [changelog](https://github.com/pmarcus93/Dead_Rising_2_Case_Zero_Xenon_Recomp/blob/v1.4.0/CHANGELOG.md) for the full list.

## Which file

| system | download |
|---|---|
| Windows 10 or later | `CaseZeroRecompForward-windows-x86_64.zip` |
| Mac, M1 or newer, macOS 15 or later | `CaseZeroRecompForward-macos-arm64.zip` |
| Linux, 64-bit (Ubuntu 22.04 or newer, or equivalent) | `CaseZeroRecompForward-linux-x86_64.AppImage` or `.tar.zst` |
| Steam Deck | `CaseZeroRecompForward-steamdeck-x86_64.tar.gz` |

**You need your own copy of the game**, as its Xbox 360 package. Unpack the download, open it and choose **Install the Game**. Macs need one extra step first: see [how to install](https://github.com/pmarcus93/Dead_Rising_2_Case_Zero_Xenon_Recomp/blob/v1.4.0/README.md#how-to-install).

**On Steam Deck** there is no launcher: follow the README inside the download to add your game package.

## Coming from an older version

Saves and settings carry over. To skip reinstalling the game, move the `assets` folder from your old game folder into the new one, replacing the one there.

## If something goes wrong

Open an issue and attach `cz_runtime.log`, found beside the `assets` folder.
