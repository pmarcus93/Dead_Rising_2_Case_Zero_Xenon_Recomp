#!/usr/bin/env bash
# Gather the artifacts the platforms built and open a DRAFT release on GitHub.
#
# WHY IT EXISTS, each a mistake waiting for a hand-typed `gh release create`:
#   * This repository is a fork, and `gh` run inside a fork picks the ORIGINAL repository
#     by default. The repository is always named here (-R).
#   * SHA256SUMS must describe the files being uploaded. It is computed from them here, and
#     each is also compared with the .sha256 its packager wrote on the machine that built
#     it, which catches a copy cut short between machines.
#   * GitHub shows every line break of a release page, though not of a file. The notes are
#     wrapped at 100 columns, so their paragraphs are joined into one line each here.
#   * A release goes out as a draft. Publishing it is a button a person presses on GitHub.
#
# The release can go out with fewer platforms (some may be built later): it says which are
# missing, and wants --partial to go on.
#
# Usage:  tools/release_publish.sh DIR [--partial] [--dry-run]
#   DIR   holds the archives AND their .sha256 files, copied from every build machine
#   CZ_RELEASE_REPO   where to publish; default: the `origin` remote
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
fail() { echo "FAIL: $*" >&2; exit 1; }

DIR=""; PARTIAL=0; DRY=0
for a in "$@"; do case "$a" in
    --partial) PARTIAL=1 ;; --dry-run) DRY=1 ;; -*) fail "unknown option $a" ;; *) DIR=$a ;;
esac; done
[ -d "$DIR" ] || fail "usage: tools/release_publish.sh DIR [--partial] [--dry-run]"
DIR=$(cd "$DIR" && pwd)

"$ROOT/tools/release_check.sh" || { [ $DRY = 1 ] && echo "(dry run: going on)"; } || exit 1
VERSION=$(cat "$ROOT/VERSION"); TAG=v$VERSION
REPO=${CZ_RELEASE_REPO:-$(git -C "$ROOT" remote get-url origin | sed -E 's#^(git@github\.com:|https://github\.com/)##; s#\.git$##')}
case "$REPO" in */*) ;; *) fail "cannot read a GitHub repository from origin ('$REPO')" ;; esac

sha() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | awk '{print $1}'; }
NAME=CaseZeroRecompForward
FILES=(); MISSING=()
echo "==> artifacts in $DIR"
: > "$DIR/SHA256SUMS.new"
for f in $NAME-windows-x86_64.zip $NAME-macos-arm64.zip $NAME-linux-x86_64.tar.zst \
         $NAME-linux-x86_64.AppImage $NAME-steamdeck-x86_64.tar.gz; do
    if [ ! -f "$DIR/$f" ]; then MISSING+=("$f"); echo "    --       $f"; continue; fi
    [ -f "$DIR/$f.sha256" ] || fail "no $f.sha256: copy it from the machine that built it"
    got=$(sha "$DIR/$f")
    want=$(awk 'NR==1 {print tolower($1)}' "$DIR/$f.sha256" | tr -d '\r')
    [ "$got" = "$want" ] || fail "$f does not match its .sha256 (copied incompletely, or rebuilt)"
    echo "$got  $f" >> "$DIR/SHA256SUMS.new"
    echo "    ${got:0:8} $f"
    FILES+=("$DIR/$f")
done
[ ${#FILES[@]} -gt 0 ] || { rm "$DIR/SHA256SUMS.new"; fail "nothing to publish"; }
mv "$DIR/SHA256SUMS.new" "$DIR/SHA256SUMS"
[ ${#MISSING[@]} = 0 ] || [ $PARTIAL = 1 ] || fail "${#MISSING[@]} artifact(s) missing; --partial publishes without them"

# The body is the text below the first `---`; what is above it is for the maintainer.
NOTES=$(mktemp); trap 'rm -f "$NOTES"' EXIT
# Each paragraph and list item becomes one line. Code blocks, tables, headings, quotes and a
# line ending in two spaces (a break on purpose) stay as they are.
awk '
    function flush() { if (held) print line; held = 0 }
    { sub(/\r$/, "") }
    !on { if (/^---$/) on = 1; next }
    /^ *```/ { flush(); print; code = !code; next }
    code || /^ *$/ || /^ *[#|>]/ { flush(); print; next }
    held && line !~ /  $/ && !/^ *([-*+]|[0-9]+\.) / { sub(/^ +/, ""); line = line " " $0; next }
    { flush(); line = $0; held = 1 }
    END { flush() }
' "$ROOT/docs/release-notes-$TAG.md" > "$NOTES"
[ -s "$NOTES" ] || fail "docs/release-notes-$TAG.md has nothing below a '---' line"

echo "==> draft release $TAG on $REPO"
if [ $DRY = 1 ]; then cat "$NOTES"; echo "    dry run: nothing was sent"; exit 0; fi
git -C "$ROOT" ls-remote --exit-code --tags "https://github.com/$REPO" "$TAG" >/dev/null \
    || fail "$REPO has no tag $TAG yet: git push origin $TAG"
gh release create "$TAG" -R "$REPO" --draft --verify-tag \
    --title "Case Zero Recomp Forward $TAG" --notes-file "$NOTES" "${FILES[@]}" "$DIR/SHA256SUMS"
echo "    a draft. Read it on GitHub, then publish it there."
