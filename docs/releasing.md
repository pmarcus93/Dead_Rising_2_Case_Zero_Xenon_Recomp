# Making a release of Case Zero Recomp Forward

How one version goes from `master` to five downloads. `release-plan.md` is the original
project's plan and execution record: read it for why a gate exists, and this for what to do.

## The rules

- **`VERSION` is the only place the number is written.** CMake, the launcher, the log and the
  packagers read it. Versions are `MAJOR.MINOR.PATCH`, tags are `vMAJOR.MINOR.PATCH`, and the
  original project's tags end at `v1.1.3`. PATCH is for fixes, MINOR for anything a player
  would notice as new, MAJOR for something that breaks saves or the speedrun block.
- **Every artifact is built from the tag.** `tools/release_check.sh` says whether a tree is
  the release. Run it on every machine.
- **Configure after the tag exists.** The build string is read by CMake at configure time, so
  an old build directory reports an old commit until `cmake -S runtime -B <dir>` runs again.
- **A published version is never rebuilt in place.** Raise PATCH.
- **No CI runner can build a release**, because none may hold the game. CI compiles the host
  code against a stub, and on this fork it skips even that (it wants a deploy key to clone
  XenonLive, which has since become public).

## What is built where

| artifact (`CaseZeroRecompForward-...`) | machine | command |
|---|---|---|
| `macos-arm64.zip` | an Apple Silicon Mac | `tools/release_build_macos.sh` |
| `windows-x86_64.zip` | a Windows PC | `tools\release_package_windows.ps1` |
| `linux-x86_64.tar.zst`, `linux-x86_64.AppImage`, `steamdeck-x86_64.tar.gz` | an Apple Silicon Mac with Docker Desktop, or x86-64 Linux with podman | `tools/release_build_linux.sh` |

So one Mac can build everything but Windows.

Every machine needs the game package unpacked, the four sibling checkouts (XenonRecomp and
XenosRecomp with `patches/` applied, XenonLive, XenonLive_Launcher) and a **fresh `ppc/`**.

## 1. Prepare, on any machine

1. Move the changelog's entries under `## [X.Y.Z] - YYYY-MM-DD` and set `VERSION`.
2. Write `docs/release-notes-vX.Y.Z.md`. Text below the first `---` becomes the GitHub page.
   Wrap it like any other file: the publish script joins the lines, because GitHub would show
   every break. Text pasted into the page by hand needs one line per paragraph.
3. Merge to `master`, then:

```
tools/release_check.sh --untagged
git tag -a vX.Y.Z -m "Case Zero Recomp Forward vX.Y.Z"
git push origin vX.Y.Z
```

Name `origin`. `upstream` is the original project.

To try the artifacts first, build them before tagging. They work the same, but the log names
a commit instead of the tag, and they must be rebuilt from the tag to ship.

## 2. Build, on each machine

First, everywhere:

```
git fetch --tags && git checkout vX.Y.Z
tools/release_check.sh                 # Windows: from Git Bash
cd config && <XenonRecomp>/build/XenonRecomp/XenonRecomp CaseZero.toml \
    <XenonRecomp>/XenonUtils/ppc_context.h
```

The recompiler's log must have no `jump outside function` and no `ERROR:`. The Linux and
Steam Deck script regenerates `ppc/` and checks the log itself.

### macOS

```
tools/release_build_macos.sh
```

It builds SDL2, the XMA-only ffmpeg, the Vulkan loader and the runtime for **macOS 15.0**, then
packages them. The floor has to be asked for: by default clang targets the Mac it runs on, and
Homebrew's libraries do too. The packager refuses any binary newer than the floor. It needs
Xcode's command line tools and Homebrew's `cmake`, `ninja` and `molten-vk`.

**Gate:** the script verifies the signature and runs `--smoke`. Then unzip the archive into
an empty folder and start that copy, with a package and nothing else: it must install,
reach the title and play. The app is ad-hoc signed; notarising it needs Apple's paid
developer account.

### Windows

`windows-build-setup.md` has the toolchain. From its `vcvars` wrapper:

```
cmake -S runtime -B runtime\build-release -G Ninja -DCMAKE_BUILD_TYPE=Release ...
cmake --build runtime\build-release
powershell -ExecutionPolicy Bypass -File tools\release_package_windows.ps1 `
  -BuildDir runtime\build-release -Sdl2 D:\... -Ffmpeg D:\... -Xenos D:\... -Curl D:\...
```

The four paths default to the original maintainer's folders. Two traps:

- **ffmpeg must be the XMA-only build** (section 7 of that document, needs MSYS2). The script
  reads the DLL's own configure line and refuses a prebuilt one, even an LGPL one.
- **libcurl is required**: unpack curl-for-win's whole archive (<https://curl.se/windows/>),
  since the packager also ships the licences in its `dep\` folder. The inherited XenonLive
  code links it, and CMake does not find it by itself: configure with
  `-DCURL_INCLUDE_DIR=<curl>/include -DCURL_LIBRARY=<curl>/lib/libcurl.dll.a`. Without
  them the build succeeds with a warning and does not use the DLL.

**Gate:** the script runs `--smoke` on the staged copy. Then unzip it on a machine or an
account without the development tree and go through the first run.

### Linux and Steam Deck

```
tools/release_build_linux.sh               # all three files; add linux or steamdeck for one
tools/release_build_linux.sh --untagged    # a trial, before the tag exists
```

It checks what the build needs, runs `release_check.sh`, regenerates `ppc/`, builds inside an
Ubuntu 22.04 container (so the files run on glibc 2.35 and up), runs a gate on each file, and
prints sizes, SHA-256 and gate results. It stops at the first failure. The files are in `dist/`
and `dist-steamdeck/`. Nothing is uploaded.

`--untagged` still needs `VERSION` to name a version that has no tag yet.

**It needs**, besides the game and the four checkouts:

- Docker Desktop (Mac) or podman (Linux). `CZ_CONTAINER=docker` or `podman` chooses by hand.
- XenosRecomp's x86-64 Linux `libdxcompiler.so` (`thirdparty/dxc-bin/lib/x64/`), on a Mac too.
- For the gates: `assets/game_patched/` (from `tools/gen_pc_options.py`) and a folder of
  microcode dumps (`~/DR2CZ-troubleshooting/ucode-dumps`, or `CZ_GATE_UCODE`).

**On a Mac:**

- Docker Desktop must run x86-64 containers through Rosetta (its settings, under General).
- Docker's virtual machine has all the cores but little memory, and a build with one compiler
  per core runs out. `tools/release/container.sh` allows one core for each 1.25 GB: six for the
  default 8 GB. `CZ_CONTAINER_CPUS=N` overrides it.
- Docker there cannot start an AppImage. The format puts three marker bytes at offset 8, and
  the rule that hands x86-64 programs to Rosetta expects zeros. When the engine refuses those
  bytes on a program known to work, the checks use a copy with only those bytes zeroed, and
  the output and the summary say so. The file that ships keeps them and has **not** been started.

The steps can be run alone: `release_build_oldbase.sh`, then `release_package_appimage.sh`;
`release_build_steamdeck.sh`; and `release_gate_clean_container.sh PATH IMAGE` for a gate, with
`CZ_GATE_SYSTEM_CXX=1` for the Steam Deck folder.

**What the gates prove:** on a clean Ubuntu 22.04, the bundle finds its libraries, translates a
shader, installs the game from its package, and boots far enough to read it. **What they do not:**
the container has no graphics card, sound or controller, and does not mount the AppImage the way
a double-click does. Someone still has to play it, on a Deck for the Deck one.

## 3. Publish

Copy every archive **and its `.sha256`** into one folder on a machine with `gh`, and record
each build in the table at the top of the release notes. Then:

```
tools/release_publish.sh FOLDER --dry-run
tools/release_publish.sh FOLDER            # --partial if a platform is not ready
```

The dry run prints the page's text. The script checks the files against the machines that built
them, writes `SHA256SUMS`, and opens a **draft** on `origin`. Do not use `gh release create` by hand: inside a fork, `gh` picks the
original repository. Read the draft on GitHub, then press Publish.

A platform left out can join later with `gh release upload vX.Y.Z FILE -R <repository>`.
Upload the regenerated `SHA256SUMS` with it (`--clobber`).

## What the name does not change

- The executable is `cz_runtime` and the environment variables start with `CZ_`.
- Saves stay in `Dead Rising 2 Case Zero`, so a player moves over without doing anything.
- The speedrun block's address and layout (`speedrun-block.md`).
- The bug-report folder and `capture.json`, which follow XenonLive's format.

Online functionality is not planned here. The inherited XenonLive code is still compiled in,
which is why the build needs its checkouts and libcurl, but it is not a feature of these
releases. The XenonLive launcher installs the original project's v1.1.3, not this one.
