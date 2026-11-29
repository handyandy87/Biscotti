#!/bin/sh
# Runs features.js through the Mac CLoop jsc twice: with the options the engine sets when env.txt
# sets none, then with Temporal and the DisposableStack builtins turned on the way env.txt would.
# Fails on any wrong row, or on a row that isn't on or off where the engine's switches say.
#   jsctest/features-mac.sh [path to jsc]
set -eu
here=$(cd "$(dirname "$0")" && pwd)
jsc=${1:-$here/../build/jsc-native/bin/jsc}
out=${TMPDIR:-/tmp}/jsc-features.$$
mkdir -p "$out"
trap 'rm -rf "$out"' EXIT
failed=0
# The jsc shell turns SharedArrayBuffer on for itself. A page leaves it at the option default, off.
shellopts=--useSharedArrayBuffer=false

expect() {
    if ! grep -qx "features: $2" "$out/$1.txt"; then
        echo "FAIL $1: no line 'features: $2'" >&2
        failed=1
    fi
}

JSC_useIteratorSequencing=1 "$jsc" $shellopts "$here/features.js" > "$out/default.txt"
JSC_useIteratorSequencing=1 JSC_useTemporal=1 JSC_useExplicitResourceManagement=1 "$jsc" $shellopts "$here/features.js" > "$out/optin.txt"

for run in default optin; do
    if grep -v "^features: [0-9]" "$out/$run.txt" | grep -q " wrong$"; then
        grep -v "^features: [0-9]" "$out/$run.txt" | grep " wrong$" | sed "s/^/FAIL $run: /" >&2
        failed=1
    fi
done
for row in "Set.prototype.union on" "Iterator.prototype.map on" "Array.fromAsync on" "Promise.try on" "RegExp.escape on" \
    "Float16Array on" "Math.sumPrecise on" "Map.prototype.getOrInsert on" "Iterator.concat on" "ShadowRealm off" \
    "SharedArrayBuffer off" "using off"; do
    expect default "$row"
    expect optin "$row"
done
expect default "Temporal off"
expect default "DisposableStack off"
expect optin "Temporal on"
expect optin "DisposableStack on"

tail -1 "$out/default.txt" | sed 's/^/default: /'
tail -1 "$out/optin.txt" | sed 's/^/opt-in: /'
if [ "$failed" = 0 ]; then
    echo "jsctest-features-mac: ok"
fi
exit "$failed"
