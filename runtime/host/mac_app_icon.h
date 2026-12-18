#pragma once
// The macOS .app's Finder/Dock icon, made from the player's own game data.
//
// WHY IT IS MADE AT RUN TIME. The icon is Capcom's box art, so it cannot ship inside the
// release artifact (the same rule that makes overlay_gen.cpp generate the patched assets
// on first run). Without this the bundle shows the generic application icon in Finder,
// Launchpad and the Dock whenever the game is not running; SDL's window icon only covers
// the Dock while it runs.
//
// WHAT IT DOES. Once the game is unpacked, it takes the CENTRED SQUARE of
// X_IMAGEID_GAME_BOXART.PNG (584x800 in Case Zero's package, so a 584x584 crop), lays it
// out on Apple's macOS 11+ icon grid (a 1024 canvas, an 824 rounded-square body, a soft
// drop shadow) and sets it as the bundle's Finder CUSTOM icon through NSWorkspace, the
// same thing Finder's Get Info does. macOS stores that as an "Icon\r" file at the bundle
// root plus a FinderInfo flag, OUTSIDE Contents/, so the ad-hoc signature still verifies
// (`codesign --verify --deep` passes; only `--strict` objects, to Finder metadata as such).
//
// WHEN IT DOES NOTHING: outside a .app (dev builds), when the bundle already has a custom
// icon (ours from an earlier run, or one the player chose), when the bundle is not
// writable (a mounted disk image), or when the box art is missing. Each case after the
// first prints one [appicon] line. CZ_NO_APP_ICON=1 is the off switch. Replacing the .app
// with a new version drops the icon, and the next launch makes it again.

#include <filesystem>

namespace MacAppIcon
{
// gameDir is HostPaths::Game(), the unpacked package. Call on the main thread, after the
// first-run gate has passed (so the box art exists and the first launch's Gatekeeper
// check has already run against the untouched bundle).
void EnsureFromGameData(const std::filesystem::path& gameDir);

// True when the running .app has a Finder custom icon (ours or the player's). On macOS
// SDL_SetWindowIcon replaces the DOCK icon for the whole app, so window.cpp skips its
// 64x64 dashboard tile when this is true and the Dock shows the bundle's icon instead.
// False outside a bundle, where the tile is still the best icon available.
bool BundleHasCustomIcon();
}
