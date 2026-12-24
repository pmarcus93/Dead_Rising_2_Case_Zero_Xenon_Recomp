#!/usr/bin/env bash
# Build, sign and optionally install the iPad app (docs/ipad.md).
#
# Two steps because no one tool does both: Ninja compiles the runtime with the flags of
# every other platform, then a small Xcode project (tools/ios) wraps and signs it.
#
# THE SDK STAMP. Apps marked as built with the iOS 27 SDK must use UIKit's scene lifecycle
# or they are stopped at launch, and SDL 2.32 uses the older app-delegate one. The system
# reads the SDK version out of the executable, so vtool writes 26.0 there after the link.
#
# Usage:  CZ_TEAM=<Apple team id> tools/build_ios.sh [--install <device id>]
#   XENON_ROOT / XENOS_ROOT / XLIVE_ROOT   default ~/GithubRepo/<name>
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
fail() { echo "FAIL: $*" >&2; exit 1; }
TP=$ROOT/thirdparty/ios
MIN=${CZ_IOS_MIN:-17.4}
BUILD=$ROOT/runtime/build-ios
SHELL_BUILD=$ROOT/runtime/build-ios-app
[ -f "$TP/sdl2/lib/libSDL2.a" ] || fail "run tools/build_deps_ios.sh first"

if [ ! -f "$BUILD/build.ninja" ]; then
    cmake -S "$ROOT/runtime" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
        -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos -DCMAKE_OSX_ARCHITECTURES=arm64 \
        -DCMAKE_OSX_DEPLOYMENT_TARGET="$MIN" -DCMAKE_MACOSX_BUNDLE=OFF \
        -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY -DCMAKE_FIND_ROOT_PATH="$TP" \
        -DXENON_ROOT="${XENON_ROOT:-$HOME/GithubRepo/XenonRecomp}" -DXENON_BUILD="$TP/xenon-build" \
        -DXENOS_ROOT="${XENOS_ROOT:-$HOME/GithubRepo/XenosRecomp}" \
        -DXLIVE_ROOT="${XLIVE_ROOT:-$HOME/GithubRepo/XenonLive}" -DXLIVE_WITH_CURL=OFF -DCZ_XLIVE_OVERLAY=OFF \
        -DSDL2_DIR="$TP/sdl2/lib/cmake/SDL2" -DCZ_FFMPEG_PREFIX="$TP/ffmpeg" -DCZ_MOLTENVK="$TP/MoltenVK"
fi
cmake --build "$BUILD" --target cz_runtime
vtool -set-build-version ios "$MIN" 26.0 -replace -output "$BUILD/cz_runtime.stamped" "$BUILD/cz_runtime" 2>&1 \
    | grep -v "code signature" || true
[ -f "$BUILD/cz_runtime.stamped" ] || fail "vtool wrote nothing"

[ -n "${CZ_TEAM:-}" ] || { echo "compiled; set CZ_TEAM to sign and package"; exit 0; }
swift "$ROOT/tools/ios/make_icon.swift" "$ROOT" "$SHELL_BUILD/Assets.xcassets"
cmake -S "$ROOT/tools/ios" -B "$SHELL_BUILD" -G Xcode -DCMAKE_SYSTEM_NAME=iOS \
    -DCMAKE_OSX_DEPLOYMENT_TARGET="$MIN" -DCZ_RUNTIME="$BUILD/cz_runtime.stamped" > /dev/null
rm -rf "$SHELL_BUILD/Release-iphoneos"
xcodebuild -project "$SHELL_BUILD/CaseZeroPad.xcodeproj" -target CaseZero -configuration Release \
    -sdk iphoneos -allowProvisioningUpdates DEVELOPMENT_TEAM="$CZ_TEAM" > "$SHELL_BUILD/sign.log" 2>&1 \
    || { grep -E "error:" "$SHELL_BUILD/sign.log" | sort -u; fail "signing, see $SHELL_BUILD/sign.log"; }
APP=$SHELL_BUILD/Release-iphoneos/CaseZero.app
codesign --verify --strict "$APP" || fail "the signature does not verify"
echo "app: $APP"
if [ "${1:-}" = "--install" ]; then
    xcrun devicectl device install app --device "$2" "$APP" | grep -iE "installed|error"
fi
