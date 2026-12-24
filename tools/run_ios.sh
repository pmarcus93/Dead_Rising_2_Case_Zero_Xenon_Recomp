#!/usr/bin/env bash
# Run the installed iPad app for a while, with its log on this Mac and a screenshot at the
# end: the picture is the evidence, since a black screen logs much the same as a good one.
#
# Usage:  tools/run_ios.sh <device id> <out dir> [seconds] [KEY=VALUE ...]
#   The KEY=VALUE pairs are environment variables for that run (docs/instruments.md).
set -euo pipefail
DEV=$1; OUT=$2; SECS=${3:-45}; shift $(( $# < 3 ? $# : 3 ))
mkdir -p "$OUT"
ENVS=()   # devicectl refuses an empty dictionary
if [ $# -gt 0 ]; then
    ENVS=(--environment-variables "$(python3 -c \
        'import json,sys; print(json.dumps(dict(a.split("=",1) for a in sys.argv[1:])))' "$@")")
fi
xcrun devicectl device process launch --console --terminate-existing --device "$DEV" \
    ${ENVS[@]+"${ENVS[@]}"} "${CZ_BUNDLE_ID:-io.github.pmarcus93.casezeropad}" > "$OUT/run.log" 2>&1 &
P=$!
for ((i = 0; i < SECS; i++)); do sleep 1; kill -0 $P 2>/dev/null || break; done
if kill -0 $P 2>/dev/null; then echo "still running after ${i}s"; else echo "ENDED after ${i}s"; fi
xcrun devicectl device capture screenshot --device "$DEV" --destination "$OUT/screen.png" | tail -1
kill $P 2>/dev/null || true
