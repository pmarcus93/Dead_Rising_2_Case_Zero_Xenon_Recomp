# The iPad build (experimental)

The game runs on an iPad Air M1 (8 GB, iPadOS 27.3.1), sideloaded with a free Apple ID. It
reached the title screen with a correct picture on 2026-12-24. Nothing past the title screen
has been played yet, so frame rate, heat and memory in a crowd are unknown.

## Build and install

You need Xcode signed in to an Apple ID, the iPad connected with Developer Mode on, a
generated `ppc/`, and an unpacked `assets/` with its shader cache from the Mac version.

```
tools/build_deps_ios.sh                                      # once: SDL2, ffmpeg, MoltenVK
CZ_TEAM=<team id> tools/build_ios.sh --install <device id>   # `xcrun devicectl list devices`
```

The app icon is cut from the box art in your unpacked game when the app is built, and is the
project's own icon when there is none. No game art is in the repository.

Copy the game's data once; reinstalling the app keeps it. The overlay folders
(`game_patched`, `game_kbm`, `game_bootskip`) are optional, the app generates missing ones.

```
for d in game shader_spv; do
  xcrun devicectl device copy to --device <device id> --domain-type appDataContainer \
    --domain-identifier io.github.pmarcus93.casezeropad \
    --source assets/$d --destination Documents/assets/$d
done
```

`tools/run_ios.sh <device id> <out dir> [seconds] [KEY=VALUE ...]` runs it with the log on the
Mac and takes a screenshot. The app also writes `cz_runtime.log` in its Documents folder. An
app signed with a free Apple ID stops opening after 7 days; install it again to renew it.

## What iPadOS does differently

Measured with a small probe app before any of the runtime was touched.

- **Address space, not memory, is the first limit.** The guest needs 4 GB in one piece. A
  plain app got it, but had only 3.8 GB left beside it, and Metal buffers ran out there with
  1.3 GB of its memory allowance unused. The `increased-memory-limit` entitlement raises that to
  63 GB. A free Apple ID may use it; `extended-virtual-addressing` it may not, and it is
  not needed.
- **Memory.** A plain app is killed at 5,120 MB. With the entitlement iPadOS reports 8 GB,
  but on this 8 GB iPad allocation stopped at 5.8 to 6.0 GB. The title screen uses 2.5 GB. The
  runtime logs its footprint every 10 s (`[mem] footprint`), because the kill is silent.
- **`shm_open` is refused**, so the three physical views are made with `vm_remap`
  (`kernel/memory.cpp`). A page read through all three counts three times.
- **There is no Vulkan loader.** MoltenVK is linked in, and refuses an instance that asks for
  `VK_KHR_portability_enumeration`, which is a request to the loader.
- **The SDK stamp.** SDL 2.32 uses UIKit's app-delegate lifecycle, and apps built with the
  iOS 27 SDK must use scenes. `tools/build_ios.sh` marks the binary as built with SDK 26.
- **`~/.cache` cannot be written**; the pipeline cache goes to `Library/Caches`.
- **A controller also types.** UIKit delivers a pad's presses as interface presses too, and
  SDL turned them into keys (A was also Return, which is START; the sticks were also the
  arrows), so every press reached the game twice. `tools/build_deps_ios.sh` patches SDL's
  table out. Trace with a Pro Controller: 66 phantom key presses before; none after, with A, B,
  X and the d-pad all pressed. `CZ_INPUT_TRACE=1` now names keys and mouse buttons.
- **A touch was a mouse click**, which is attack. Touches count only in the settings panel.
- **There is no launcher**, and settings start at 1280x720, 30 fps, no MSAA and zombie detail
  1.0. The in-game settings panel changes them.

## Not done

- **Vertex shaders the cache lacks cannot be translated**: DXC is not built for iPadOS, so
  such geometry would be missing. Watch the log for `no translated shader`.
- Sound by ear, saving, leaving and returning to the app: not tested.
- There are no touch controls. A controller or a keyboard is needed.
- The prompts show keyboard keys until a controller is used.
