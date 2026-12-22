# Case Zero Recomp Forward

Play **Dead Rising 2: Case Zero** (Capcom / Blue Castle Games, 2010), the Xbox 360 exclusive
prologue to Dead Rising 2, as a native program on Windows, Linux, the Steam Deck and Apple
Silicon Macs.

This is not an emulator: the game's code was translated ahead of time with
[XenonRecomp](https://github.com/hedge-dev/XenonRecomp) and
[XenosRecomp](https://github.com/hedge-dev/XenosRecomp), and runs on a purpose-built engine
with a Vulkan renderer.

**No game data is included**: you need your own copy. This project is not affiliated with, or
endorsed by, Capcom or Microsoft.

## Where this comes from

**[wivi514](https://github.com/wivi514) made this port**, and nearly everything you see on
screen is their work. The
[original project](https://github.com/wivi514/Dead_Rising_2_Case_Zero_Xenon_Recomp) ended at
v1.1.3 in October 2026. If it made your day, [sponsor wivi514](https://github.com/sponsors/wivi514).

Case Zero Recomp Forward continues from there: faster crowds, smoother frame pacing, a much
better Mac version, a new launcher, and fixes in the translated code.
[CHANGELOG.md](CHANGELOG.md) has the full list, with measurements.

## How to install

You need:

- your copy of the game as its Xbox 360 package, one file of about 825 MB with no extension;
- a GPU and driver with **Vulkan 1.3** (the Mac app brings its own);
- about 2 GB of free space.

### 1. Download and unpack

Get the file for your system from the [Releases](../../releases) page and unpack it anywhere.

| system | file |
|---|---|
| Windows 10 or later, x86-64 | `CaseZeroRecompForward-windows-x86_64.zip` |
| Mac, M1 or newer, macOS 15 or later | `CaseZeroRecompForward-macos-arm64.zip` |
| Linux and Steam Deck | to follow once tested; until then, the [original v1.1.3](https://github.com/wivi514/Dead_Rising_2_Case_Zero_Xenon_Recomp/releases) |

### 2. Open it

**Windows:** open `cz_runtime.exe`. If Windows says it protected your PC, choose **More info**,
then **Run anyway**: the program is not signed.

**Mac:** Apple has not notarised the app, so macOS blocks it until you do this once:

1. Open **Terminal**, type `xattr -dr com.apple.quarantine` and a space.
2. Drag the unpacked `CaseZeroRecompForward` folder onto the Terminal window and press Enter.
   It prints nothing when it works.
3. Open `CaseZeroRecompForward.app`. Always keep it in the same folder as `assets`.

### 3. Install the game and play

1. In the launcher, choose **INSTALL THE GAME** and pick your game package, or drag it onto
   the window.
2. When it says **GAME INSTALLED**, choose **PLAY**.

The first start takes a little longer, while the game is unpacked and prepared.

### Saves and settings

They live outside the game folder, so you can delete or replace it freely:

- Windows: `Saved Games\Dead Rising 2 Case Zero\`
- Mac: `~/Library/Application Support/Dead Rising 2 Case Zero/`
- Linux: `~/.local/share/Dead Rising 2 Case Zero/`

**Coming from v1.1.3?** They carry over by themselves. To skip installing the game again, move
the old folder's `assets` into the new one, replacing the one there.

## If something goes wrong

The `README.md` in the download has a troubleshooting section. To report a bug, open an
[issue](../../issues) and attach `cz_runtime.log`, which is beside the `assets` folder. For a
picture problem, press **F9** when you see it and attach those files too: the last
`[bugreport]` line of the log says where they are.

Known issues, none of which stop you playing ([full list](docs/open-items.md)):

- Some highlights are dimmer than on the Xbox.
- Some rooftop props and signs pop in and out at a distance, and the "LAS VEGAS 46" sign can
  show holes while the camera moves.
- On an ultrawide screen, the watch and the slot machines have black bars at the sides.

## Features

- The **whole game**, start to finish, with the Xbox 360's own audio.
- **60 fps**, or any other cap your screen can show evenly. **F6** shows a live graph.
- **Level cap raised to 50**, from the original 5, with all fifteen skills.
- **PC settings**, in the launcher and in the game: resolution from 720p to 5K, display mode,
  VSync, shadows, MSAA, field of view, and language.
- **ZOMBIE DETAIL, WORLD DETAIL and SHADOW BIAS**, which show distant zombies, buildings and
  shadows from much further away than the Xbox did.
- **21:9 ultrawide.** Set Field of View to at least **+10**, or Chuck looks stretched.
- **MetalFX upscaling** and full Retina resolution on Macs.

## Controls

- **Keyboard and mouse**, with the Dead Rising 2 PC scheme: WASD to move, mouse to look,
  left-click attack, right-click aim, Space jump, E to use or pick up, Tab for the map, 1/3 to
  cycle items, arrow keys for the d-pad.
- **Any controller SDL recognizes** (Xbox layout), with vibration. On-screen prompts follow
  whichever you touched last.

To change the keys, put a `kbmap.txt` in the game folder, beside `assets`. It replaces the
built-in map, so it needs the full list of `COMMAND_...` lines from
[`runtime/cpu/kbm_default_map.h`](runtime/cpu/kbm_default_map.h), without the quotes and `\n`.

## Online play

**There are no plans to implement online functionality in this project**, so JOIN CO-OP GAME,
LEADERBOARDS and ACHIEVEMENTS are not on the main menu. For online co-op, use the original
v1.1.3 through the [XenonLive launcher](https://github.com/wivi514/XenonLive_Launcher).

## Debug menu (optional)

The game still carries Blue Castle's own development menu. Once turned on, **F4** opens it
(Up/Down move, Enter uses, Left/Right change a value) and **F2** opens a screen that jumps to
any case or mission from the title menu.

To turn it on, start the game with `--debug-menu`:

- **Windows:** make a shortcut to `cz_runtime.exe` and add a space and `--debug-menu` to the
  end of its **Target**. Your normal icon keeps starting the game without it.
- **Mac:** `./CaseZeroRecompForward.app/Contents/MacOS/cz_runtime --debug-menu`, from a
  terminal in the game folder.
- **Linux:** `./cz_runtime --debug-menu`.

On Windows and Linux, a line `CZ_DEBUG_MENU=1` in `cz_defaults.env`, next to the executable,
turns it on for good.

> These are the developers' leftovers: some entries do nothing, and a few can leave the game in
> a strange state. Back up a save you care about first.

## For speedrunners

The game publishes its loading and cutscene state at a fixed address, for load removers and
autosplitters: see [`docs/speedrunning.md`](docs/speedrunning.md). Tools written for v1.1.3
work here.

## For developers and other porters

A build needs your own game package and sibling checkouts of the patched recompilers
(`patches/README.md`). After unpacking the game and generating `ppc/` as `CLAUDE.md` says:

```
python3 tools/gen_import_stubs.py
cmake -S runtime -B runtime/build -G Ninja
cmake --build runtime/build
./runtime/build/cz_runtime --smoke
```

- `docs/windows-build-setup.md` and `docs/macos-build-setup.md`: each system's toolchain.
- `docs/releasing.md`: how a release is made.
- `docs/final-state.md`: the original project's hand-off, and what this one changed.
- `docs/xenia-capture-analysis.md` and `docs/gotchas.md`: where to start if you are porting a
  *different* Xbox 360 game with the same tools.

## Credits and licensing

- **[wivi514](https://github.com/wivi514)**: the original port and its documentation.
- **[pmarcus93](https://github.com/pmarcus93)**: everything after v1.1.3.
- **[hedge-dev](https://github.com/hedge-dev)**: XenonRecomp and XenosRecomp, and
  UnleashedRecomp, which proved the approach (a structural reference only; no GPL code is
  copied).

This repository's own code is under **PolyForm Noncommercial 1.0.0** (`LICENSE`), which allows
non-commercial forks. `THIRD_PARTY.md`, in every download, lists the other components and
their licences. Dead Rising 2: Case Zero is © Capcom Co., Ltd.
