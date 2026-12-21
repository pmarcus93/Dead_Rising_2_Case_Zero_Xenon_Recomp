#!/bin/bash
# Generate a ppc/ with every register option OFF, for tools/find_local_register_hazards.py.
#
# WHY THIS EXISTS. The hazard check reasons about the `ctx.rN` spelling, so it cannot see
# a register the recompiler already emits as a C++ local. With the options ON in
# config/CaseZero.toml the real ppc/ is blind to exactly the registers the gate is about.
# This writes a copy of the config with the options off (and without local_sync, which
# only matters when they are on) next to the real one, so every relative path in it
# still resolves, and recompiles into a separate directory.
#
# usage: tools/gen_ppc_options_off.sh [OUT_DIR]     (default /tmp/cz_ppc_options_off)
#        python3 tools/find_local_register_hazards.py --ppc OUT_DIR
set -euo pipefail
REPO="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${1:-/tmp/cz_ppc_options_off}"
RECOMP="${XENON_RECOMP:-$HOME/GithubRepo/XenonRecomp/build/XenonRecomp/XenonRecomp}"
CTX="${XENON_CONTEXT:-$HOME/GithubRepo/XenonRecomp/XenonUtils/ppc_context.h}"
mkdir -p "$OUT"
CFG="$REPO/config/.CaseZero_options_off.toml"
trap 'rm -f "$CFG"' EXIT
sed -E \
    -e 's/^(skip_lr|skip_msr|ctr_as_local|xer_as_local|reserved_as_local|cr_as_local|non_argument_as_local|non_volatile_as_local) = true/\1 = false/' \
    -e '/^local_sync_file_path/d' \
    -e "s#^out_directory_path = .*#out_directory_path = \"$OUT\"#" \
    "$REPO/config/CaseZero.toml" > "$CFG"
if grep -qE '_as_local = true|^skip_msr = true|^skip_lr = true' "$CFG"; then
    echo "an option is still on in $CFG" >&2; exit 1
fi
(cd "$REPO/config" && "$RECOMP" "$(basename "$CFG")" "$CTX" > "$OUT/recomp.log" 2>&1)
echo "options-off ppc/ in $OUT ($(ls "$OUT"/ppc_recomp.*.cpp | wc -l | tr -d ' ') files)"
