#!/usr/bin/env bash
# Build the macOS release so it runs on macOS 15, not only on the Mac that built it: the
# sibling of tools/release_build_oldbase.sh, which does the same for Linux and glibc.
#
# WHY IT EXISTS. Clang targets the macOS it runs on unless told otherwise. The first
# v1.2.0 package was stamped for macOS 27.3 throughout while its Info.plist promised 13.0.
# Every check passed, because every check ran on the build machine. Two things go wrong on
# an older Mac: `__builtin_available` guards are compiled away as always true, and the C++
# headers call library functions that system does not have.
#
# So everything linked is built here with one floor: SDL2, the LGPL ffmpeg, the Vulkan
# loader (Homebrew's is built for the current macOS only), and XenonRecomp's static
# libraries, then the runtime. The linker says when an object is newer than the target;
# that is a failure here and not a warning. MoltenVK (12.0) and DXC (15.0) are prebuilt.
# DXC's is why the floor is 15.0: lowering it needs a DXC built for less.
#
# Usage:  tools/release_build_macos.sh            build what is missing, build, package
#         CZ_CLEAN_DEPS=1 tools/...               rebuild the dependencies too
#   XENON_ROOT / XENOS_ROOT / XLIVE_ROOT / XLIVE_LAUNCHER_ROOT   default ~/GithubRepo/<name>
#   CZ_MACOS_MIN                                  the floor, default 15.0
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
fail() { echo "FAIL: $*" >&2; exit 1; }
[ "$(uname -sm)" = "Darwin arm64" ] || fail "this script runs on an Apple Silicon Mac"

export MACOSX_DEPLOYMENT_TARGET=${CZ_MACOS_MIN:-15.0}
MIN=$MACOSX_DEPLOYMENT_TARGET
TP=$ROOT/thirdparty/macos
WORK=$TP/work
JOBS=$(sysctl -n hw.ncpu)
XENON_ROOT=${XENON_ROOT:-$HOME/GithubRepo/XenonRecomp}
XENOS_ROOT=${XENOS_ROOT:-$HOME/GithubRepo/XenosRecomp}
XLIVE_ROOT=${XLIVE_ROOT:-$HOME/GithubRepo/XenonLive}
XLIVE_LAUNCHER_ROOT=${XLIVE_LAUNCHER_ROOT:-$HOME/GithubRepo/XenonLive_Launcher}
for d in "$XENON_ROOT/XenonUtils" "$XENOS_ROOT/XenosRecomp" "$XLIVE_ROOT/client" "$XLIVE_LAUNCHER_ROOT/overlay"; do
    [ -d "$d" ] || fail "no $d (see the usage above for the variable that moves it)"
done
[ -f "$ROOT/ppc/ppc_recomp.0.cpp" ] || fail "no ppc/: regenerate the recompiled code first (docs/releasing.md)"
[ -z "${CZ_CLEAN_DEPS:-}" ] || rm -rf "$TP"
mkdir -p "$WORK"

# $1 = file name, $2 = URL, $3 = sha256
fetch() {
    [ -f "$WORK/$1" ] || { curl -fsSL --retry 3 -o "$WORK/$1.part" "$2" && mv "$WORK/$1.part" "$WORK/$1"; }
    echo "$3  $WORK/$1" | shasum -a 256 -c - >/dev/null || fail "$1 is not the file this script was written for"
}
quiet() { "$@" > "$WORK/step.log" 2>&1 || { tail -30 "$WORK/step.log"; fail "$*"; }; }
minos() { otool -l "$1" | awk '/ minos /{print $2; exit}'; }
have() { [ -f "$1" ] && [ "$(minos "$1")" = "$MIN" ]; }

if ! have "$TP/sdl2/lib/libSDL2-2.0.0.dylib"; then
    echo "==> SDL2 2.32.10"
    fetch SDL2-2.32.10.tar.gz \
        https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz \
        5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165
    rm -rf "$WORK/SDL2-2.32.10" "$WORK/sdl2-build" "$TP/sdl2"
    tar xf "$WORK/SDL2-2.32.10.tar.gz" -C "$WORK"
    quiet cmake -S "$WORK/SDL2-2.32.10" -B "$WORK/sdl2-build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$TP/sdl2" -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST=OFF
    quiet cmake --build "$WORK/sdl2-build"
    quiet cmake --install "$WORK/sdl2-build"
fi

if ! have "$TP/ffmpeg-lgpl/lib/libavcodec.62.dylib"; then
    echo "==> ffmpeg 8.1.2 (LGPL, xma1 + xma2 only)"
    fetch ffmpeg-8.1.2.tar.xz https://ffmpeg.org/releases/ffmpeg-8.1.2.tar.xz \
        464beb5e7bf0c311e68b45ae2f04e9cc2af88851abb4082231742a74d97b524c
    rm -rf "$WORK/ffmpeg-8.1.2" "$WORK/ffmpeg-build" "$TP/ffmpeg-lgpl"
    tar xf "$WORK/ffmpeg-8.1.2.tar.xz" -C "$WORK"
    mkdir -p "$WORK/ffmpeg-build"
    # The flags of tools/build_ffmpeg_lgpl.sh, which says what each is for.
    (cd "$WORK/ffmpeg-build" && quiet "$WORK/ffmpeg-8.1.2/configure" --prefix="$TP/ffmpeg-lgpl" \
        --enable-shared --disable-static --disable-everything --disable-autodetect \
        --disable-programs --disable-doc --disable-avdevice --disable-avformat --disable-avfilter \
        --disable-swscale --disable-swresample --disable-network --disable-iconv \
        --enable-decoder=xma1,xma2 --disable-gpl --disable-nonfree --disable-version3
     grep -qE '^#define CONFIG_(GPL|NONFREE) 1' config.h && fail "this ffmpeg is GPL or non-free"
     quiet make -j"$JOBS"
     quiet make install)
fi

LOADER=vulkan-sdk-1.4.363.0
if ! have "$TP/vulkan/lib/libvulkan.1.dylib"; then
    echo "==> the Vulkan loader, $LOADER"
    for r in Vulkan-Headers Vulkan-Loader; do
        rm -rf "${WORK:?}/$r"
        quiet git clone -q --depth 1 -b "$LOADER" "https://github.com/KhronosGroup/$r" "$WORK/$r"
    done
    rm -rf "$WORK/headers-build" "$WORK/loader-build" "$TP/vulkan"
    quiet cmake -S "$WORK/Vulkan-Headers" -B "$WORK/headers-build" -G Ninja -DCMAKE_INSTALL_PREFIX="$TP/vulkan"
    quiet cmake --install "$WORK/headers-build"
    quiet cmake -S "$WORK/Vulkan-Loader" -B "$WORK/loader-build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$TP/vulkan" -DVULKAN_HEADERS_INSTALL_DIR="$TP/vulkan" -DBUILD_TESTS=OFF
    quiet cmake --build "$WORK/loader-build"
    quiet cmake --install "$WORK/loader-build"
fi

echo "==> XenonRecomp's static libraries"
XB=$TP/xenon-build
quiet cmake -S "$XENON_ROOT" -B "$XB" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET="$MIN"
quiet cmake --build "$XB" --target XenonUtils fmt xxhash

BUILD=$ROOT/runtime/build-release-macos
echo "==> the runtime, for macOS $MIN"
quiet cmake -S "$ROOT/runtime" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_DEPLOYMENT_TARGET="$MIN" \
    -DXENON_ROOT="$XENON_ROOT" -DXENON_BUILD="$XB" -DXENOS_ROOT="$XENOS_ROOT" -DXLIVE_ROOT="$XLIVE_ROOT" \
    -DXLIVE_LAUNCHER_ROOT="$XLIVE_LAUNCHER_ROOT" -DCZ_XLIVE_OVERLAY=ON \
    -DCZ_FFMPEG_PREFIX="$TP/ffmpeg-lgpl" -DCZ_SDL2_PREFIX="$TP/sdl2" -DCMAKE_PREFIX_PATH="$TP/vulkan" \
    -DVulkan_LIBRARY="$TP/vulkan/lib/libvulkan.dylib" -DVulkan_INCLUDE_DIR="$TP/vulkan/include" \
    -DCZ_BUNDLE_RPATH=OFF -DCZ_SPLIT_DEBUG=OFF
grep 'Case Zero Recomp Forward' "$WORK/step.log"
grep -q 'XenonLive overlay: on' "$WORK/step.log" || fail "the overlay did not configure on"
rm -f "$BUILD/cz_runtime"     # so the link, and what the linker says, happens every time
cmake --build "$BUILD" > "$WORK/runtime.log" 2>&1 || { tail -30 "$WORK/runtime.log"; fail "the runtime did not build"; }
if grep -E "built for newer" "$WORK/runtime.log"; then fail "something linked is newer than macOS $MIN"; fi

CZ_MACOS_MIN=$MIN CZ_FFMPEG_PREFIX=$TP/ffmpeg-lgpl CZ_SDL2_PREFIX=$TP/sdl2 \
CZ_VULKAN_LIB=$TP/vulkan/lib/libvulkan.1.dylib CZ_FFMPEG_TARBALL=$WORK/ffmpeg-8.1.2.tar.xz \
XENOS_ROOT=$XENOS_ROOT "$ROOT/tools/release_package_macos.sh" "$BUILD"
