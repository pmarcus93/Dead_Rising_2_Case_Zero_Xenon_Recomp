# Release notes: v1.3.0

**NOT PUBLISHED.** The body is the text below the first `---`; `tools/release_publish.sh`
sends that part to GitHub. This part is the internal record: fill in the table as each
artifact is built, and cut from the body any platform that is not in the release. If it is
published on another day, change the date in `CHANGELOG.md` before tagging.

| artifact | machine | built from | gates | played by a person |
|---|---|---|---|---|
| macOS zip | | | | |
| Windows zip | | | | |
| Linux tarball, AppImage | not in this release | | | |
| Steam Deck tarball | not in this release | | | |

Publish with `--partial`. The iPad build is experimental and has no download (`ipad.md`).

Owed before publishing:

- Windows: a build of this version. The performance panel and the bone-palette fix (`ff65134`)
  have not been built there.
- Windows: a long session, for a rare freeze with one core busy. `-DCZ_PPC_PLAIN=OFF` is the
  first bisection (`perf-more-cores.md`).
- macOS: a play session with this version.
- Both: real PlayStation, Xbox and Nintendo controllers, and a look at cutscenes and interiors.

---

**Case Zero Recomp Forward** v1.3.0 brings button icons for your own controller, a performance
panel and faster crowds.

## What is new since v1.2.0

- **Your controller's own buttons.** The game recognizes PlayStation, Xbox and Nintendo Switch Pro
  controllers and shows their buttons in its prompts. You can also choose the layout in the settings
  menu's Game tab. The game's controls screen still shows the original Xbox 360 controller.
- **A performance panel.** Turn it on in the Game tab or with **F6**: a live frame graph, CPU and
  GPU load, memory and the time each part of the game takes. On a Mac it also shows how hot
  the system is.
- **Faster crowds.** On a Windows laptop (i5-13420H, RTX 4050), two changes took a crowd frame
  from 13.1 to 12.1 ms and, in a separate test, from 11.9 to 11.4 ms. The second one is for
  Windows only.
- **Better menus.** The left stick moves through the in-game settings, closing them with B no
  longer closes the menu behind them, and they are centred on a MacBook's screen.

If you use a Nintendo Switch Pro controller, buttons now go by their position and not by their
letter, so attack is no longer on the top button.

The [changelog](https://github.com/pmarcus93/Dead_Rising_2_Case_Zero_Xenon_Recomp/blob/v1.3.0/CHANGELOG.md)
has the full list.

## Which file

| system | download |
|---|---|
| Windows 10 or later | `CaseZeroRecompForward-windows-x86_64.zip` |
| Mac, M1 or newer, macOS 15 or later | `CaseZeroRecompForward-macos-arm64.zip` |

**Linux and Steam Deck** downloads will follow once this version has been tested there. Until
then, the [original v1.1.3](https://github.com/wivi514/Dead_Rising_2_Case_Zero_Xenon_Recomp/releases)
has both.

**You need your own copy of the game**, as its Xbox 360 package. No game data is
included. Unpack the download, open it, and choose **Install the Game**.
[How to install](https://github.com/pmarcus93/Dead_Rising_2_Case_Zero_Xenon_Recomp/blob/v1.3.0/README.md#how-to-install)
has every step, including the one a Mac needs before the first start.

## Coming from an older version

Your saves and settings carry over by themselves. To avoid installing the game again, move
the `assets` folder from your old game folder into the new one, replacing the one there.

## If something goes wrong

Open an issue here and attach `cz_runtime.log`, which is beside the `assets` folder.
