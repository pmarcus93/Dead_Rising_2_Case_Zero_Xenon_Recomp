# Release notes: v1.3.0

**NOT PUBLISHED.** The body is the text below the first `---`; `tools/release_publish.sh`
sends that part to GitHub. This part is the internal record: fill in the table as each
artifact is built, and cut from the body any platform that is not in the release. If it is
published on another day, change the date in `CHANGELOG.md` before tagging.

| artifact | machine | built from | gates | played by a person |
|---|---|---|---|---|
| macOS zip | | | | |
| Windows zip | | | | |
| Linux tarball, AppImage | Apple Silicon Mac, Docker (x86-64 through Rosetta) | `v1.3.0` | tarball passed on `ubuntu:22.04`; AppImage passed on a copy with its three marker bytes (offset 8) zeroed | no |
| Steam Deck tarball | the same | `v1.3.0` | passed on `ubuntu:22.04` | no |

All five downloads are on the draft. The AppImage gate needed the copy because Docker on a Mac
cannot start a file with those bytes; the uploaded file itself has not been launched. The iPad build is experimental and has no download (`ipad.md`).

Owed before publishing:

- Windows: a build of this version. The performance panel and the bone-palette fix (`ff65134`)
  have not been built there.
- Windows: a long session, for a rare freeze with one core busy. `-DCZ_PPC_PLAIN=OFF` is the
  first bisection (`perf-more-cores.md`).
- macOS: a play session with this version.
- Linux and Steam Deck: a play session on real hardware. The gates have no graphics card, so
  the picture, sound and controllers are untested.
- Windows and macOS: real PlayStation, Xbox and Nintendo controllers, and a look at cutscenes and interiors.

---

**Case Zero Recomp Forward** v1.3.0 brings better menus, button icons for your own controller, a performance panel and faster crowds.

## What is new since v1.2.0

- **Better menus:** the left stick now works in the in-game settings, B closes only the settings, and the menus are centred on a MacBook's screen.
- **Your controller's own buttons:** prompts match your PlayStation, Xbox or Nintendo Switch Pro controller, or the layout you pick in the Game tab. The controls screen still shows the Xbox 360 controller.
- **A performance panel:** press **F6** for a live frame graph, CPU and GPU load, and memory use.
- **Faster crowds:** two changes cut crowd frame times by about 8% and, on Windows only, a further 4%, each measured separately on a Windows laptop.

On a Switch Pro controller, buttons now go by position, not letter, so attack is no longer on the top button.

See the [changelog](https://github.com/pmarcus93/Dead_Rising_2_Case_Zero_Xenon_Recomp/blob/v1.3.0/CHANGELOG.md) for the full list.

## Which file

| system | download |
|---|---|
| Windows 10 or later | `CaseZeroRecompForward-windows-x86_64.zip` |
| Mac, M1 or newer, macOS 15 or later | `CaseZeroRecompForward-macos-arm64.zip` |
| Linux, 64-bit (Ubuntu 22.04 or newer, or equivalent) | `CaseZeroRecompForward-linux-x86_64.AppImage` or `.tar.zst` |
| Steam Deck | `CaseZeroRecompForward-steamdeck-x86_64.tar.gz` |

**Linux and Steam Deck:** these builds passed automated checks but nobody has played them yet. Please report any problems. If one doesn't work for you, use the [original v1.1.3](https://github.com/wivi514/Dead_Rising_2_Case_Zero_Xenon_Recomp/releases).

**You need your own copy of the game**, as its Xbox 360 package. Unpack the download, open it and choose **Install the Game**. Macs need one extra step first: see [how to install](https://github.com/pmarcus93/Dead_Rising_2_Case_Zero_Xenon_Recomp/blob/v1.3.0/README.md#how-to-install).

**On Steam Deck** there is no launcher: follow the README inside the download to add your game package.

## Coming from an older version

Saves and settings carry over. To skip reinstalling the game, move the `assets` folder from your old game folder into the new one, replacing the one there.

## If something goes wrong

Open an issue and attach `cz_runtime.log`, found beside the `assets` folder.
