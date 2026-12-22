#!/usr/bin/env bash
# Is this checkout the release that VERSION names? Run on EVERY build machine before
# building an artifact, and by tools/release_publish.sh before uploading.
#
# WHY IT EXISTS. Four machines build one release, and nothing in a built archive forces
# them to agree. A machine one commit behind, or a tree with an uncommitted fix, produces
# an artifact that works, carries the right version number, and is not the release.
#
# Checks: VERSION is well formed; HEAD is exactly the tag v<VERSION>; no tracked file is
# modified; CHANGELOG.md has a dated section for it; the release notes exist.
#
# Usage:  tools/release_check.sh             exit 1 = do not build a release from this tree
#         tools/release_check.sh --untagged  before the tag exists: every check but the tag
set -uo pipefail
cd "$(dirname "$0")/.."
VERSION=$(cat VERSION)
TAG=v$VERSION
bad=0
no() { echo "NO   $*"; bad=1; }
ok() { echo "ok   $*"; }

[[ $VERSION =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] && ok "VERSION is $VERSION" || no "VERSION says '$VERSION'"

if [ "${1:-}" = --untagged ]; then
    git rev-parse -q --verify "refs/tags/$TAG" >/dev/null \
        && no "the tag $TAG already exists; raise VERSION" || ok "the tag $TAG is free"
elif [ "$(git rev-parse HEAD)" = "$(git rev-parse -q --verify "refs/tags/$TAG^{commit}")" ]; then
    ok "HEAD is $TAG ($(git rev-parse --short HEAD))"
else
    no "HEAD ($(git rev-parse --short HEAD)) is not the tag $TAG"
fi

if [ -z "$(git status --porcelain --untracked-files=no)" ]; then ok "no tracked file is modified"
else no "tracked files are modified:"; git status --short --untracked-files=no; fi

grep -qE "^## \[${VERSION//./\\.}\] - [0-9]{4}-[0-9]{2}-[0-9]{2}$" CHANGELOG.md \
    && ok "CHANGELOG.md has a dated section" || no "CHANGELOG.md has no '## [$VERSION] - YYYY-MM-DD'"
[ -f "docs/release-notes-$TAG.md" ] && ok "docs/release-notes-$TAG.md exists" \
    || no "no docs/release-notes-$TAG.md"

[ $bad = 0 ] && echo "RELEASE CHECK PASSED" || echo "RELEASE CHECK FAILED"
exit $bad
