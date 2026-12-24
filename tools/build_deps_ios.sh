#!/usr/bin/env bash
# Build what the iPad version links: SDL2, the LGPL ffmpeg and XenonRecomp's libraries,
# all static and for iPadOS, plus Khronos' MoltenVK package.
#
# WHY STATIC. On a Mac these are dylibs beside the executable. An iPad app may only load
# code signed inside its own bundle, so every dylib would need embedding and signing for no
# gain. There is no Vulkan loader either: MoltenVK is linked straight in.
#
# The libraries do not depend on each other, so they build at the same time, each with a
# share of the cores. Sources and checksums are those of tools/release_build_macos.sh.
#
# Usage:  tools/build_deps_ios.sh          build what is missing into thirdparty/ios
#         CZ_CLEAN_DEPS=1 tools/...        rebuild everything
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
MIN=${CZ_IOS_MIN:-17.4}   # os_sync_wait_on_address, the fence wait, needs 17.4
TP=$ROOT/thirdparty/ios
WORK=$TP/work
XENON_ROOT=${XENON_ROOT:-$HOME/GithubRepo/XenonRecomp}
JOBS=$(( ($(sysctl -n hw.ncpu) + 2) / 3 ))
fail() { echo "FAIL: $*" >&2; exit 1; }
SDK=$(xcrun --sdk iphoneos --show-sdk-path) || fail "no iOS SDK: install it from Xcode"
[ -z "${CZ_CLEAN_DEPS:-}" ] || rm -rf "$TP"
mkdir -p "$WORK"

# $1 = file name, $2 = URL, $3 = sha256
fetch() {
    [ -f "$WORK/$1" ] || cp "$ROOT/thirdparty/macos/work/$1" "$WORK/$1" 2>/dev/null \
        || { curl -fsSL --retry 3 -o "$WORK/$1.part" "$2" && mv "$WORK/$1.part" "$WORK/$1"; }
    echo "$3  $WORK/$1" | shasum -a 256 -c - >/dev/null || fail "$1 is not the file this script was written for"
}
# $1 = log name; the rest is the command
quiet() { local log=$WORK/$1.log; shift; "$@" >> "$log" 2>&1 || { tail -30 "$log"; fail "$*"; }; }
IOS=(-G Ninja -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos -DCMAKE_OSX_ARCHITECTURES=arm64
     -DCMAKE_OSX_DEPLOYMENT_TARGET="$MIN" -DCMAKE_BUILD_TYPE=Release)

sdl() {
    [ -f "$TP/sdl2/lib/libSDL2.a" ] && return
    fetch SDL2-2.32.10.tar.gz \
        https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz \
        5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165
    rm -rf "$WORK/SDL2-2.32.10" "$WORK/sdl2-build"; tar xf "$WORK/SDL2-2.32.10.tar.gz" -C "$WORK"
    # A CONTROLLER MUST NOT TYPE. UIKit also delivers a pad's presses as interface presses, and
    # SDL turns those into keys, for the Apple TV remote: A is Return, B is Escape, X is Pause,
    # the sticks and the d-pad are the arrows. The game then saw a keyboard played along with the
    # pad, so A was also Start. Keep that table to Apple TV. A real keyboard is not in it.
    # (A GCEventViewController, SDL's own answer on Apple TV, did not stop it on iPadOS 27.3.)
    local view=$WORK/SDL2-2.32.10/src/video/uikit/SDL_uikitview.m
    perl -0pi -e 's/#ifndef SDL_JOYSTICK_DISABLED(\n    \/\* Presses from Apple TV remote)/#if TARGET_OS_TV$1/' "$view"
    grep -B1 'Presses from Apple TV remote' "$view" | grep -q TARGET_OS_TV || fail "SDL's key table was not patched"
    quiet sdl cmake -S "$WORK/SDL2-2.32.10" -B "$WORK/sdl2-build" "${IOS[@]}" \
        -DCMAKE_INSTALL_PREFIX="$TP/sdl2" -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF
    quiet sdl cmake --build "$WORK/sdl2-build" -j"$JOBS"
    quiet sdl cmake --install "$WORK/sdl2-build"
    echo "==> SDL2 2.32.10"
}

ffmpeg() {
    [ -f "$TP/ffmpeg/lib/libavcodec.a" ] && return
    fetch ffmpeg-8.1.2.tar.xz https://ffmpeg.org/releases/ffmpeg-8.1.2.tar.xz \
        464beb5e7bf0c311e68b45ae2f04e9cc2af88851abb4082231742a74d97b524c
    rm -rf "$WORK/ffmpeg-8.1.2" "$WORK/ffmpeg-build"; tar xf "$WORK/ffmpeg-8.1.2.tar.xz" -C "$WORK"
    mkdir -p "$WORK/ffmpeg-build"; cd "$WORK/ffmpeg-build"
    # The flags of tools/build_ffmpeg_lgpl.sh, which says what each is for.
    quiet ffmpeg "$WORK/ffmpeg-8.1.2/configure" --prefix="$TP/ffmpeg" \
        --enable-cross-compile --target-os=darwin --arch=arm64 --sysroot="$SDK" \
        --cc="$(xcrun --sdk iphoneos -f clang)" \
        --extra-cflags="-target arm64-apple-ios$MIN" --extra-ldflags="-target arm64-apple-ios$MIN" \
        --disable-shared --enable-static --disable-everything --disable-autodetect \
        --disable-programs --disable-doc --disable-avdevice --disable-avformat --disable-avfilter \
        --disable-swscale --disable-swresample --disable-network --disable-iconv \
        --enable-decoder=xma1,xma2 --disable-gpl --disable-nonfree --disable-version3
    grep -qE '^#define CONFIG_(GPL|NONFREE) 1' config.h && fail "this ffmpeg is GPL or non-free"
    quiet ffmpeg make -j"$JOBS"
    quiet ffmpeg make install
    echo "==> ffmpeg 8.1.2 (LGPL, xma1 + xma2 only)"
}

xenon() {
    quiet xenon cmake -S "$XENON_ROOT" -B "$TP/xenon-build" "${IOS[@]}"
    quiet xenon cmake --build "$TP/xenon-build" --target XenonUtils fmt xxhash -j"$JOBS"
    echo "==> XenonRecomp's static libraries"
}

moltenvk() {
    [ -d "$TP/MoltenVK" ] && return
    fetch MoltenVK-ios.tar https://github.com/KhronosGroup/MoltenVK/releases/download/v1.4.2/MoltenVK-ios.tar \
        b5d947b1660e6e9fed40b9cd2387e160aaab9e80b775c0cef7e14059405178c1
    tar xf "$WORK/MoltenVK-ios.tar" -C "$WORK"
    mv "$WORK/MoltenVK/MoltenVK" "$TP/MoltenVK"; cp "$WORK/MoltenVK/LICENSE" "$TP/MoltenVK/"
    echo "==> MoltenVK 1.4.2"
}

rm -f "$WORK"/*.log
pids=()
for part in sdl ffmpeg xenon moltenvk; do ( "$part" ) & pids+=($!); done
ok=1; for p in "${pids[@]}"; do wait "$p" || ok=0; done
[ $ok = 1 ] || fail "see $WORK/*.log"
echo "iPadOS $MIN dependencies are in $TP"
