#!/usr/bin/env bash
# Build and gate every Linux release file with one command: the tarball, the AppImage and
# the Steam Deck tarball. Runs on x86-64 Linux with podman, and on an Apple Silicon Mac with
# Docker Desktop, where the same x86-64 containers run through Rosetta.
#
# WHY IT EXISTS. The steps are separate scripts, and running them by hand leaves room to
# skip one: a ppc/ left over from another commit, a gate not run, a Deck bundle gated with
# the desktop's rules. Here the order is fixed, the first failure ends the run with a
# nonzero exit, and the summary at the end exists only if every step before it passed.
#
#   1. what the build needs is present        5. the AppImage
#   2. tools/release_check.sh                 6. the Steam Deck build
#   3. ppc/ regenerated, its log checked      7. each file's gate, on a clean Ubuntu 22.04
#   4. the desktop build and its tarball      8. sizes, SHA-256 and gate results
#
# The gates have no graphics card, no sound and no controller: someone still has to play it.
# Nothing is uploaded (tools/release_publish.sh does that).
#
# Usage:  tools/release_build_linux.sh [--untagged] [linux|steamdeck]
#           --untagged   a trial build, before the tag exists; not for shipping
#           linux        only the tarball and the AppImage
#           steamdeck    only the Steam Deck tarball
#   XENON_ROOT / XENOS_ROOT / XLIVE_ROOT / XLIVE_LAUNCHER_ROOT   default ~/GithubRepo/<name>
#   CZ_CONTAINER, CZ_CONTAINER_CPUS                              tools/release/container.sh
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
# shellcheck source=tools/release/container.sh
. "$ROOT/tools/release/container.sh"

CHECK=()
LINUX=1
DECK=1
for a in "$@"; do
    case $a in
        --untagged) CHECK=(--untagged) ;;
        linux) DECK="" ;;
        steamdeck) LINUX="" ;;
        *) sed -n '/^# Usage:/,/^set /p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 2 ;;
    esac
done
[ -n "$LINUX$DECK" ] || cz_die "name linux or steamdeck, or neither to build both"
step() { echo; echo "=== [$((SECONDS / 60)) min] $*"; }

step "what the build needs"
export XENON_ROOT=${XENON_ROOT:-$HOME/GithubRepo/XenonRecomp}
export XENOS_ROOT=${XENOS_ROOT:-$HOME/GithubRepo/XenosRecomp}
export XLIVE_ROOT=${XLIVE_ROOT:-$HOME/GithubRepo/XenonLive}
export XLIVE_LAUNCHER_ROOT=${XLIVE_LAUNCHER_ROOT:-$HOME/GithubRepo/XenonLive_Launcher}
export CZ_DXC_LIB=${CZ_DXC_LIB:-$XENOS_ROOT/thirdparty/dxc-bin/lib/x64/libdxcompiler.so}
RECOMP=$XENON_ROOT/build/XenonRecomp/XenonRecomp
REF=assets/game_patched/data/frontend/fecmn.big
UCODE=${CZ_GATE_UCODE:-$HOME/DR2CZ-troubleshooting/ucode-dumps}
missing=0
# $1 = a file that must exist, $2 = how to get it
need() { [ -f "$1" ] || { echo "MISSING  $1"; echo "         $2"; missing=1; }; }
need "$RECOMP" "build XenonRecomp with patches/ applied, or set XENON_ROOT"
need "$XENON_ROOT/XenonUtils/ppc_context.h" "clone XenonRecomp, or set XENON_ROOT"
need "$XENOS_ROOT/XenosRecomp/shader_recompiler.cpp" "clone XenosRecomp, or set XENOS_ROOT"
need "$XLIVE_ROOT/client/CMakeLists.txt" "clone XenonLive, or set XLIVE_ROOT"
need "$XLIVE_LAUNCHER_ROOT/overlay/CMakeLists.txt" "clone XenonLive_Launcher, or set XLIVE_LAUNCHER_ROOT"
need "$CZ_DXC_LIB" "the x86-64 Linux DXC, from XenosRecomp's thirdparty/dxc-bin, or set CZ_DXC_LIB"
need assets/game/default.xex "unpack the game: python3 tools/extract_stfs.py <package> -o assets/game"
need "$REF" "the gate compares with it: python3 tools/gen_pc_options.py"
if [ -z "${CZ_GATE_PACKAGE:-}" ] && [ -z "$(find assets/package -type f -size +100M 2>/dev/null)" ]; then
    echo "MISSING  the game package under assets/package (or set CZ_GATE_PACKAGE); the gate installs it"
    missing=1
fi
if [ -z "$(find "$UCODE" -maxdepth 1 -name 'ps_*.ucode' 2>/dev/null)" ]; then
    echo "MISSING  $UCODE/ps_*.ucode (or set CZ_GATE_UCODE); the gate translates one shader"
    missing=1
fi
[ $missing = 0 ] || cz_die "add what is missing and run this again"
cz_container_init
export CZ_CONTAINER=$CZ_ENGINE

step "tools/release_check.sh ${CHECK[*]:-}"
tools/release_check.sh ${CHECK[@]+"${CHECK[@]}"}

step "ppc/, from the committed config"
LOGS=$ROOT/thirdparty/oldbase
OLD=$LOGS/ppc-previous
mkdir -p "$LOGS"
rm -rf "$OLD"
[ ! -d ppc ] || mv ppc "$OLD"
mkdir ppc
(cd config && "$RECOMP" CaseZero.toml "$XENON_ROOT/XenonUtils/ppc_context.h") > "$LOGS/recomp.log" 2>&1 \
    || { tail -20 "$LOGS/recomp.log"; cz_die "the recompiler failed ($LOGS/recomp.log)"; }
if grep -E "jump outside function|ERROR:" "$LOGS/recomp.log"; then
    cz_die "the generated code is wrong, see the lines above ($LOGS/recomp.log)"
fi
[ -s ppc/ppc_recomp.0.cpp ] || cz_die "the recompiler wrote no code ($LOGS/recomp.log)"
# A file that came out the same keeps its old date, so a second run compiles only changes.
same=0
total=0
for f in ppc/*; do
    total=$((total + 1))
    if cmp -s "$f" "$OLD/${f#ppc/}"; then mv -f "$OLD/${f#ppc/}" "$f"; same=$((same + 1)); fi
done
rm -rf "$OLD"
echo "    $total files, $same unchanged since the last run"

# The variant switches belong to release_build_steamdeck.sh; one left in the environment
# would change the desktop files without a word.
unset CZ_DECK CZ_BUILD_TAG CZ_PKG_SUFFIX CZ_PKG_TARGZ CZ_PKG_NO_LAUNCHER CZ_PKG_SYSTEM_CXX \
      CZ_PKG_README CZ_PKG_OUT CZ_PKG_EXTRA_DEFAULTS CZ_GATE_SYSTEM_CXX

# The game's log names the build, and a bug report is read by it. $1 = the build directory.
check_build_string() {
    local s
    s=$(sed -n 's/.*Case Zero Recomp Forward .* (\(.*\)).*/\1/p' "$1.configure.log")
    echo "    the game's log will say: $s"
    if [ ${#CHECK[@]} = 0 ]; then
        [ "$s" = "v$(cat VERSION)" ] || cz_die "the build calls itself '$s', not v$(cat VERSION)"
    else
        # v1.2.3-4-gabcdef0: the hash is what follows the last "g".
        case $(git rev-parse HEAD) in
            "${s##*-g}"*) [ -n "$s" ] || cz_die "no build string in $1.configure.log" ;;
            *) cz_die "the build calls itself '$s', which is not this commit" ;;
        esac
    fi
}

FILES=()
RESULTS=()
# $1 = the file, $2 = what the gate runs on, $3 = 1 for the system's C++ library (Deck)
gate() {
    local log
    log=$LOGS/gate-$(basename "$1").log
    step "gate: $(basename "$1")"
    CZ_GATE_SYSTEM_CXX=$3 tools/release_gate_clean_container.sh "$2" docker.io/library/ubuntu:22.04 \
        2>&1 | tee "$log"
    grep -qx "GATE PASSED" "$log" || cz_die "the gate did not say GATE PASSED"
    [ "$(cut -d' ' -f1 "$1.sha256")" = "$(cz_sha256 "$1")" ] || cz_die "$1 does not match its .sha256"
    FILES+=("$1")
    if grep -q "TESTING A COPY" "$log"; then
        RESULTS+=("GATE PASSED on a copy with its three marker bytes zeroed; the file itself was not started")
    else
        RESULTS+=("GATE PASSED")
    fi
}

NAME=CaseZeroRecompForward
if [ -n "$LINUX" ]; then
    step "the desktop build"
    tools/release_build_oldbase.sh
    check_build_string runtime/build-release-oldbase
    step "the AppImage"
    tools/release_package_appimage.sh
fi
if [ -n "$DECK" ]; then
    step "the Steam Deck build"
    tools/release_build_steamdeck.sh
    check_build_string runtime/build-release-oldbase-deck
fi
if [ -n "$LINUX" ]; then
    gate "dist/$NAME-linux-x86_64.tar.zst" "dist/$NAME" ""
    gate "dist/$NAME-linux-x86_64.AppImage" "dist/$NAME-linux-x86_64.AppImage" ""
fi
if [ -n "$DECK" ]; then
    gate "dist-steamdeck/$NAME-steamdeck-x86_64.tar.gz" "dist-steamdeck/$NAME" 1
fi

step "done"
i=0
while [ $i -lt ${#FILES[@]} ]; do
    f=${FILES[$i]}
    echo "$ROOT/$f"
    echo "    $(wc -c < "$f" | tr -d ' ') bytes   sha256 $(cz_sha256 "$f")"
    echo "    ${RESULTS[$i]}"
    i=$((i + 1))
done
echo
echo "Not covered by the gates: the picture, sound, controllers, and an AppImage's FUSE mount."
[ ${#CHECK[@]} = 0 ] || echo "UNTAGGED: a trial. Build again from the tag to ship."
